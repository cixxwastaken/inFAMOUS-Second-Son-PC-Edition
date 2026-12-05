// SecondSonPC — the register hook's stub (see regs_stub.h).
//
// Frame (rbp = the entry rsp - 8, 16-aligned because a System V call leaves rsp = 8 mod 16):
//   [rbp + 16 ...]          the caller's stack arguments
//   [rbp + 8]               the return address
//   [rbp]                   the caller's rbp
//   [rbp - 256, rbp)        SspcRegs
//   [rsp, rsp + area)       Windows x64 shadow space for the callbacks; the copied stack arguments for the original
// The callee-saved registers (rbx, rbp, r12..r15) are never loaded from SspcRegs: the stub does not change them and
// both the callbacks (Windows x64) and the original (System V) keep them, so a plugin's edits to them are ignored.
#include "mods/regs_stub.h"

#include <cstddef>

#include <fmt/format.h>
#include <xbyak/xbyak.h>

namespace SecondSon::Mods {

namespace {

constexpr int kRegs = 256; // sizeof(SspcRegs)
static_assert(sizeof(SspcRegs) == kRegs);

constexpr int Gpr(int index) { // rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp, r8..r15
    return -kRegs + index * 8;
}
constexpr int Xmm(int index) {
    return -kRegs + 128 + index * 16;
}
enum : int { kRax = 0, kRbx, kRcx, kRdx, kRsi, kRdi, kRbp, kRsp, kR8, kR9, kR10, kR11, kR12, kR13, kR14, kR15 };

struct Stub : Xbyak::CodeGenerator {
    explicit Stub(const RegsHook* hook) : Xbyak::CodeGenerator(4096) {
        using namespace Xbyak::util;
        const u32 copy = (hook->stack_arg_bytes + 15) & ~15u;
        const u32 area = copy > 32 ? copy : 32;
        const auto hook_address = reinterpret_cast<u64>(hook);

        push(rbp);
        mov(rbp, rsp);
        sub(rsp, kRegs + area);

        // the registers at the entry
        mov(ptr[rbp + Gpr(kRax)], rax);
        mov(ptr[rbp + Gpr(kRbx)], rbx);
        mov(ptr[rbp + Gpr(kRcx)], rcx);
        mov(ptr[rbp + Gpr(kRdx)], rdx);
        mov(ptr[rbp + Gpr(kRsi)], rsi);
        mov(ptr[rbp + Gpr(kRdi)], rdi);
        mov(ptr[rbp + Gpr(kR8)], r8);
        mov(ptr[rbp + Gpr(kR9)], r9);
        mov(ptr[rbp + Gpr(kR10)], r10);
        mov(ptr[rbp + Gpr(kR11)], r11);
        mov(ptr[rbp + Gpr(kR12)], r12);
        mov(ptr[rbp + Gpr(kR13)], r13);
        mov(ptr[rbp + Gpr(kR14)], r14);
        mov(ptr[rbp + Gpr(kR15)], r15);
        mov(rax, ptr[rbp]);
        mov(ptr[rbp + Gpr(kRbp)], rax);
        lea(rax, ptr[rbp + 8]);
        mov(ptr[rbp + Gpr(kRsp)], rax);
        for (int i = 0; i < 8; ++i) {
            movdqu(ptr[rbp + Xmm(i)], Xbyak::Xmm(i));
        }

        // pre(regs, user)
        mov(rax, hook_address);
        lea(rcx, ptr[rbp - kRegs]);
        mov(rdx, ptr[rax + offsetof(RegsHook, user)]);
        call(ptr[rax + offsetof(RegsHook, pre)]);
        Xbyak::Label skip;
        cmp(eax, SSPC_SKIP_ORIGINAL);
        je(skip, T_NEAR);

        if (hook->post == nullptr) {
            LoadArguments();
            leave();
            mov(r11, hook_address);
            jmp(ptr[r11 + offsetof(RegsHook, original)]); // the original returns to the caller
        } else {
            for (u32 k = 0; k < hook->stack_arg_bytes; k += 8) {
                mov(r11, ptr[rbp + 16 + k]);
                mov(ptr[rsp + k], r11);
            }
            LoadArguments();
            mov(r11, hook_address);
            call(ptr[r11 + offsetof(RegsHook, original)]);
            mov(ptr[rbp + Gpr(kRax)], rax);
            mov(ptr[rbp + Gpr(kRdx)], rdx);
            movdqu(ptr[rbp + Xmm(0)], xmm0);
            movdqu(ptr[rbp + Xmm(1)], xmm1);
            // post(regs, user)
            mov(rax, hook_address);
            lea(rcx, ptr[rbp - kRegs]);
            mov(rdx, ptr[rax + offsetof(RegsHook, user)]);
            call(ptr[rax + offsetof(RegsHook, post)]);
        }

        // return with what SspcRegs holds
        L(skip);
        mov(rax, ptr[rbp + Gpr(kRax)]);
        mov(rdx, ptr[rbp + Gpr(kRdx)]);
        movdqu(xmm0, ptr[rbp + Xmm(0)]);
        movdqu(xmm1, ptr[rbp + Xmm(1)]);
        leave();
        ret();
    }

    /// The argument and scratch registers from SspcRegs (not r11: the jump / call to the original uses it).
    void LoadArguments() {
        using namespace Xbyak::util;
        mov(rax, ptr[rbp + Gpr(kRax)]);
        mov(rcx, ptr[rbp + Gpr(kRcx)]);
        mov(rdx, ptr[rbp + Gpr(kRdx)]);
        mov(rsi, ptr[rbp + Gpr(kRsi)]);
        mov(rdi, ptr[rbp + Gpr(kRdi)]);
        mov(r8, ptr[rbp + Gpr(kR8)]);
        mov(r9, ptr[rbp + Gpr(kR9)]);
        mov(r10, ptr[rbp + Gpr(kR10)]);
        for (int i = 0; i < 8; ++i) {
            movdqu(Xbyak::Xmm(i), ptr[rbp + Xmm(i)]);
        }
    }
};

} // namespace

void* BuildRegsStub(RegsHook* hook, std::string& error) {
    if (hook == nullptr || hook->pre == nullptr || hook->stack_arg_bytes % 8 != 0 || hook->stack_arg_bytes > 256) {
        error = "register hook: no pre callback, or stack_arg_bytes not a multiple of 8 up to 256";
        return nullptr;
    }
    try {
        auto* stub = new Stub(hook); // lives as long as the hook (the process)
        stub->setProtectModeRE();
        return const_cast<u8*>(stub->getCode());
    } catch (const std::exception& e) {
        error = fmt::format("register hook: the stub was not made ({})", e.what());
        return nullptr;
    }
}

} // namespace SecondSon::Mods
