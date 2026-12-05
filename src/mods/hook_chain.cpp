// SecondSonPC — a plugin's hooks and patches (see hook_chain.h).
#include "mods/hook_chain.h"

#include <cstring>

#include <Zydis/Zydis.h>
#include <fmt/format.h>
#include <windows.h>

#include "engine/guest_hooks.h"
#include "engine/guest_probe.h"
#include "mods/regs_stub.h"

namespace SecondSon::Mods {

namespace {

constexpr u8 kJump[6] = {0xFF, 0x25, 0, 0, 0, 0}; // InstallJump's jmp qword [rip+0]; dq target

Engine::GuestFunction Pin(const SspcFunction& f) {
    return {f.rva, f.size, f.fnv1a64};
}

bool WriteCode(u64 at, const void* bytes, size_t size, std::string& error) {
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), size, PAGE_EXECUTE_READWRITE, &old)) {
        error = fmt::format("{:#x}: VirtualProtect failed ({})", at, GetLastError());
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(at), bytes, size);
    DWORD unused = 0;
    VirtualProtect(reinterpret_cast<void*>(at), size, old, &unused);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), size);
    return true;
}

} // namespace

bool CheckPrologue(const u8* code, u32 size, std::string& error) {
    ZydisDecoder decoder;
    ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
    u32 at = 0;
    while (at < size) {
        ZydisDecodedInstruction insn;
        ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, code + at, size - at, &insn, ops))) {
            error = fmt::format("prologue: byte {} does not start a whole instruction inside the {} bytes", at, size);
            return false;
        }
        if (insn.meta.branch_type != ZYDIS_BRANCH_TYPE_NONE || insn.mnemonic == ZYDIS_MNEMONIC_RET ||
            insn.mnemonic == ZYDIS_MNEMONIC_CALL || insn.mnemonic == ZYDIS_MNEMONIC_JMP) {
            error = fmt::format("prologue: a branch at byte {}", at);
            return false;
        }
        if ((insn.attributes & ZYDIS_ATTRIB_IS_RELATIVE) != 0) {
            error = fmt::format("prologue: a RIP-relative operand at byte {}", at);
            return false;
        }
        at += insn.length;
    }
    return true;
}

struct HookBatch::Request {
    enum class Kind { Typed, Regs, Replace, Patch } kind;
    SspcFunction function{};
    void* target = nullptr;
    void** original = nullptr;
    RegsHook* regs = nullptr; // (Regs: made at Commit, never freed - the stub reads it while the game runs)
    SspcRegsCallback pre = nullptr, post = nullptr;
    void* user = nullptr;
    u64 rva = 0;
    std::vector<u8> expected, bytes;
};

HookBatch::HookBatch(u64 module_base) : base_{module_base} {}
HookBatch::~HookBatch() = default;

int HookBatch::CheckFunction(const SspcFunction& f, bool hook, std::string& error) const {
    if (f.size == 0) {
        error = fmt::format("eboot+{:#x}: size 0", f.rva);
        return SSPC_E_BAD_ARGUMENT;
    }
    std::vector<u8> code;
    if (!Engine::ReadPristineGuestFunction(base_, Pin(f), code, error)) {
        return SSPC_E_HASH;
    }
    if (const u64 h = Engine::HashBytes(code.data(), code.size()); h != f.fnv1a64) {
        error = fmt::format("eboot+{:#x} ({} bytes): hash {:#018x}, expected {:#018x} (another game version)", f.rva,
                            f.size, h, f.fnv1a64);
        return SSPC_E_HASH;
    }
    if (!hook) {
        return SSPC_OK;
    }
    if (f.prologue < 14 || f.prologue > f.size || f.prologue > sizeof(Engine::ProbeRecord::replaced)) {
        error = fmt::format("eboot+{:#x}: prologue of {} bytes (14..{} and within the function)", f.rva, f.prologue,
                            sizeof(Engine::ProbeRecord::replaced));
        return SSPC_E_PROLOGUE;
    }
    if (std::string why; !CheckPrologue(code.data(), f.prologue, why)) {
        error = fmt::format("eboot+{:#x}: {}", f.rva, why);
        return SSPC_E_PROLOGUE;
    }
    if (f.stack_arg_bytes % 8 != 0 || f.stack_arg_bytes > 256) {
        error = fmt::format("eboot+{:#x}: stack_arg_bytes {} (a multiple of 8, at most 256)", f.rva, f.stack_arg_bytes);
        return SSPC_E_BAD_ARGUMENT;
    }
    return SSPC_OK;
}

int HookBatch::Verify(const SspcFunction& f, std::string& error) const {
    return CheckFunction(f, false, error);
}

int HookBatch::AddTyped(const SspcFunction& f, void* detour, void** original, std::string& error) {
    if (detour == nullptr || original == nullptr) {
        error = "hook_typed: detour and original are required";
        return SSPC_E_BAD_ARGUMENT;
    }
    if (const int r = CheckFunction(f, true, error); r != SSPC_OK) {
        return r;
    }
    auto req = std::make_unique<Request>();
    req->kind = Request::Kind::Typed;
    req->function = f;
    req->target = detour;
    req->original = original;
    requests_.push_back(std::move(req));
    return SSPC_OK;
}

int HookBatch::AddRegs(const SspcFunction& f, SspcRegsCallback pre, SspcRegsCallback post, void* user,
                       std::string& error) {
    if (pre == nullptr) {
        error = "hook_regs: a pre callback is required";
        return SSPC_E_BAD_ARGUMENT;
    }
    if (const int r = CheckFunction(f, true, error); r != SSPC_OK) {
        return r;
    }
    auto req = std::make_unique<Request>();
    req->kind = Request::Kind::Regs;
    req->function = f;
    req->pre = pre;
    req->post = post;
    req->user = user;
    requests_.push_back(std::move(req));
    return SSPC_OK;
}

int HookBatch::AddReplace(const SspcFunction& f, void* target, std::string& error) {
    if (target == nullptr) {
        error = "replace: a target is required";
        return SSPC_E_BAD_ARGUMENT;
    }
    if (const int r = CheckFunction(f, true, error); r != SSPC_OK) {
        return r;
    }
    auto req = std::make_unique<Request>();
    req->kind = Request::Kind::Replace;
    req->function = f;
    req->target = target;
    requests_.push_back(std::move(req));
    return SSPC_OK;
}

int HookBatch::AddPatch(u64 rva, const void* expected, const void* bytes, size_t size, std::string& error) {
    if (expected == nullptr || bytes == nullptr || size == 0 || size > 4096) {
        error = "patch: expected and bytes are required, 1..4096 bytes";
        return SSPC_E_BAD_ARGUMENT;
    }
    auto req = std::make_unique<Request>();
    req->kind = Request::Kind::Patch;
    req->rva = rva;
    req->expected.assign(static_cast<const u8*>(expected), static_cast<const u8*>(expected) + size);
    req->bytes.assign(static_cast<const u8*>(bytes), static_cast<const u8*>(bytes) + size);
    requests_.push_back(std::move(req));
    return SSPC_OK;
}

bool HookBatch::Commit(std::string& error) {
    for (const auto& r : requests_) { // patches first checked, so a mismatch applies nothing
        if (r->kind == Request::Kind::Patch &&
            std::memcmp(reinterpret_cast<const void*>(base_ + r->rva), r->expected.data(), r->expected.size()) != 0) {
            error = fmt::format("patch at eboot+{:#x}: the bytes there are not the expected ones", r->rva);
            return false;
        }
    }
    for (const auto& r : requests_) {
        if (r->kind == Request::Kind::Patch) {
            if (!WriteCode(base_ + r->rva, r->bytes.data(), r->bytes.size(), error)) {
                return false;
            }
            continue;
        }
        const SspcFunction& f = r->function;
        void* target = r->target;
        if (r->kind == Request::Kind::Regs) {
            r->regs = new RegsHook{r->pre, r->post, r->user, f.stack_arg_bytes, nullptr};
            target = BuildRegsStub(r->regs, error);
            if (target == nullptr) {
                return false;
            }
        }
        const u64 entry = base_ + f.rva;
        void* previous = nullptr;
        if (std::memcmp(reinterpret_cast<const void*>(entry), kJump, sizeof(kJump)) == 0) {
            // already hooked: go on top, the previous jump's target is this hook's original
            std::memcpy(&previous, reinterpret_cast<const void*>(entry + sizeof(kJump)), sizeof(previous));
            if (!Engine::InstallJump(entry, target, error)) {
                return false;
            }
        } else {
            previous = Engine::InstallEntryProbe(base_, Engine::ProbeSite{Pin(f), f.prologue}, target, error);
            if (previous == nullptr) {
                return false;
            }
        }
        if (r->kind == Request::Kind::Typed) {
            *r->original = previous;
        } else if (r->kind == Request::Kind::Regs) {
            r->regs->original = previous;
        }
    }
    requests_.clear();
    return true;
}

size_t HookBatch::Size() const {
    return requests_.size();
}

size_t HookBatch::Hooks() const {
    size_t n = 0;
    for (const auto& r : requests_) {
        n += r->kind != Request::Kind::Patch;
    }
    return n;
}

} // namespace SecondSon::Mods
