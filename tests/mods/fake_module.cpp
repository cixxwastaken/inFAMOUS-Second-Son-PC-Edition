// SecondSonPC — the tests' fake eboot (fake_module.h), and the one runtime function the hook code needs that the
// tests do not link: the CPU patcher's red-zone entries (none in the tests).
#include "fake_module.h"

#include <cstring>

#include <windows.h>
#include <xbyak/xbyak.h>

#include "engine/guest_hooks.h"

namespace SecondSon::Cpu {
u64 RestoreRedZoneEntries(u64, u64) {
    return 0;
}
void OverlayRedZoneOriginals(u64, u8*, u64) {}
} // namespace SecondSon::Cpu

namespace SecondSon::Tests {

namespace {
struct AddCode : Xbyak::CodeGenerator {
    AddCode() {
        using namespace Xbyak::util;
        push(rbp);        // 1
        mov(rbp, rsp);    // 3
        push(rbx);        // 1
        push(r12);        // 2
        push(r13);        // 2
        push(r14);        // 2
        mov(rax, rdi);    // 3: 14 bytes so far
        add(rax, rsi);
        pop(r14), pop(r13), pop(r12), pop(rbx), pop(rbp);
        ret();
    }
};
constexpr u64 kRva = 0x100;
} // namespace

FakeModule FakeModule::Make() {
    static AddCode code;
    FakeModule m;
    m.size = 0x1000;
    m.base = reinterpret_cast<u64>(VirtualAlloc(nullptr, m.size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    std::memset(reinterpret_cast<void*>(m.base), 0xCC, m.size);
    std::memcpy(reinterpret_cast<void*>(m.base + kRva), code.getCode(), code.getSize());
    m.add.rva = kRva;
    m.add.size = static_cast<u32>(code.getSize());
    m.add.prologue = 14;
    m.add.fnv1a64 = Engine::HashBytes(code.getCode(), code.getSize());
    return m;
}

s64 FakeModule::CallAdd(s64 a, s64 b) const {
    return reinterpret_cast<s64(SSPC_SYSV_ABI*)(s64, s64)>(base + add.rva)(a, b);
}

} // namespace SecondSon::Tests
