// SecondSonPC — hook chain tests (src/mods/hook_chain.h) on the fake eboot (fake_module.h).
#include <string>

#include <windows.h>

#include "engine/guest_hooks.h"
#include "fake_module.h"
#include "mods/hook_chain.h"
#include "test_main.h"

using SecondSon::Mods::CheckPrologue;
using SecondSon::Mods::HookBatch;
using SecondSon::Tests::FakeModule;

using namespace SecondSon;

namespace {
using AddFn = s64(SSPC_SYSV_ABI*)(s64, s64);
AddFn g_original = nullptr;
SSPC_SYSV_ABI s64 Plus100(s64 a, s64 b) {
    return g_original(a, b) + 100;
}
SSPC_SYSV_ABI s64 Multiply(s64 a, s64 b) {
    return a * b;
}
} // namespace

TEST(CheckPrologue_Accepts) {
    const FakeModule m = FakeModule::Make();
    std::string error;
    CHECK(CheckPrologue(reinterpret_cast<const u8*>(m.base + m.add.rva), 14, error));
}

TEST(CheckPrologue_RejectsBranch) {
    // call rel32; nop x9 = 14 bytes
    const u8 code[] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    std::string error;
    CHECK(!CheckPrologue(code, sizeof(code), error));
    CHECK(!error.empty());
    const u8 jcc[] = {0x74, 0x02, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    CHECK(!CheckPrologue(jcc, sizeof(jcc), error));
}

TEST(CheckPrologue_RejectsRipRelative) {
    // mov rax, [rip+0]; nop x7
    const u8 code[] = {0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    std::string error;
    CHECK(!CheckPrologue(code, sizeof(code), error));
}

TEST(CheckPrologue_RejectsSplitInstruction) {
    // nop x10, then mov rax, imm64 (10 bytes) cut at 14
    const u8 code[] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
                       0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8};
    std::string error;
    CHECK(!CheckPrologue(code, 14, error));
    CHECK(CheckPrologue(code, 20, error));
}

TEST(HashMismatchRefused) {
    const FakeModule m = FakeModule::Make();
    SspcFunction f = m.add;
    f.fnv1a64 ^= 1;
    HookBatch batch(m.base, m.size);
    void* original = nullptr;
    std::string error;
    CHECK(batch.AddTyped(f, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_E_HASH);
    CHECK(batch.Size() == 0);
    CHECK(batch.Verify(f, error) == SSPC_E_HASH);
    CHECK(batch.Verify(m.add, error) == SSPC_OK);
}

TEST(PrologueTooShortRefused) {
    const FakeModule m = FakeModule::Make();
    SspcFunction f = m.add;
    f.prologue = 11;
    HookBatch batch(m.base, m.size);
    std::string error;
    CHECK(batch.AddRegs(f, [](SspcRegs*, void*) { return SSPC_CALL_ORIGINAL; }, nullptr, nullptr, error) ==
          SSPC_E_PROLOGUE);
    f = m.add;
    f.stack_arg_bytes = 12;
    CHECK(batch.AddRegs(f, [](SspcRegs*, void*) { return SSPC_CALL_ORIGINAL; }, nullptr, nullptr, error) ==
          SSPC_E_BAD_ARGUMENT);
}

TEST(TypedHookCommits) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    void* original = nullptr;
    std::string error;
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_OK);
    CHECK(original == nullptr);
    CHECK(m.CallAdd(2, 3) == 5); // nothing applied before Commit
    CHECK(batch.Commit(error));
    CHECK(original != nullptr);
    g_original = reinterpret_cast<AddFn>(original);
    CHECK(m.CallAdd(2, 3) == 105);
}

TEST(ChainOnTopOfExistingJump) {
    const FakeModule m = FakeModule::Make();
    std::string error;
    HookBatch first(m.base, m.size);
    void* original = nullptr;
    CHECK(first.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_OK);
    CHECK(first.Commit(error));
    g_original = reinterpret_cast<AddFn>(original);

    HookBatch second(m.base, m.size);
    CHECK(second.AddRegs(
              m.add,
              [](SspcRegs* r, void*) {
                  r->rdi += 1;
                  return SSPC_CALL_ORIGINAL;
              },
              nullptr, nullptr, error) == SSPC_OK);
    CHECK(second.Commit(error));
    CHECK(m.CallAdd(2, 3) == 106); // regs (+1 to a) -> typed (+100) -> the function
}

TEST(ReplaceCommits) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    CHECK(batch.AddReplace(m.add, reinterpret_cast<void*>(&Multiply), error) ==
          SSPC_OK);
    CHECK(batch.Commit(error));
    CHECK(m.CallAdd(4, 5) == 20);
}

TEST(PatchApplies) {
    const FakeModule m = FakeModule::Make();
    // "add rax, rsi" (48 01 F0) at the end of the prologue -> "sub rax, rsi" (48 29 F0)
    const u64 rva = m.add.rva + 14;
    const u8 expected[3] = {0x48, 0x01, 0xF0};
    const u8 bytes[3] = {0x48, 0x29, 0xF0};
    HookBatch batch(m.base, m.size);
    std::string error;
    CHECK(batch.AddPatch(rva, expected, bytes, 3, error) == SSPC_OK);
    CHECK(m.CallAdd(9, 4) == 13);
    CHECK(batch.Commit(error));
    CHECK(m.CallAdd(9, 4) == 5);
}

// ---- a plugin's mistakes are refused when asked for, never found part-way through Commit ----

TEST(PatchOutsideModuleRefused) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    const u8 any[2] = {0x90, 0x90};
    CHECK(batch.AddPatch(m.size - 1, any, any, 2, error) == SSPC_E_BAD_ARGUMENT);
    CHECK(batch.AddPatch(m.base + m.add.rva, any, any, 2, error) == SSPC_E_BAD_ARGUMENT); // an address, not an rva
    CHECK(batch.AddPatch(~u64{0}, any, any, 2, error) == SSPC_E_BAD_ARGUMENT);           // rva + size overflows
    CHECK(batch.Size() == 0);
    CHECK(batch.Refused() == 3);
}

TEST(PatchMismatchRefusedWhenAsked) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    const u8 wrong[2] = {0x00, 0x00};
    const u8 bytes[2] = {0x90, 0x90};
    CHECK(batch.AddPatch(m.add.rva, wrong, bytes, 2, error) == SSPC_E_PATCH_MISMATCH);
    CHECK(batch.Refused() == 1);
}

TEST(BadOriginalPointerRefused) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), reinterpret_cast<void**>(0x10), error) ==
          SSPC_E_BAD_ARGUMENT);
    // read-only memory: the eboot's own code page is writable here, so use a read-only page
    void* ro = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY);
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), static_cast<void**>(ro), error) ==
          SSPC_E_BAD_ARGUMENT);
    CHECK(batch.Size() == 0);
}

TEST(PatchOverHookedFunctionRefused) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    void* original = nullptr;
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_OK);
    const u8 expected[3] = {0x48, 0x01, 0xF0}; // "add rax, rsi", inside the hooked function
    const u8 bytes[3] = {0x48, 0x29, 0xF0};
    CHECK(batch.AddPatch(m.add.rva + 14, expected, bytes, 3, error) == SSPC_E_BAD_ARGUMENT);
    CHECK(batch.Refused() == 1);
}

TEST(HookOverPatchedBytesRefused) {
    const FakeModule m = FakeModule::Make();
    HookBatch batch(m.base, m.size);
    std::string error;
    const u8 expected[3] = {0x48, 0x01, 0xF0};
    const u8 bytes[3] = {0x48, 0x29, 0xF0};
    CHECK(batch.AddPatch(m.add.rva + 14, expected, bytes, 3, error) == SSPC_OK);
    void* original = nullptr;
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_E_BAD_ARGUMENT);
}

TEST(RewrittenEntryRefusedWhenAsked) {
    // the static CPU patcher rewrote the entry: the pristine copy still hashes right, the live entry does not
    const FakeModule m = FakeModule::Make();
    const u64 entry = m.base + m.add.rva;
    Engine::AddPristineCode(entry, reinterpret_cast<const void*>(entry), m.add.size);
    *reinterpret_cast<u8*>(entry + 1) ^= 0xFF;
    HookBatch batch(m.base, m.size);
    std::string error;
    void* original = nullptr;
    CHECK(batch.AddTyped(m.add, reinterpret_cast<void*>(&Plus100), &original, error) == SSPC_E_HASH);
    CHECK(error.find("static CPU patcher") != std::string::npos);
    CHECK(batch.Refused() == 1);
}
