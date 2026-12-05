// SecondSonPC — register-hook stub tests (src/mods/regs_stub.h): the stub is called as a System V function, like the
// game calls a hooked function, and runs host functions as the "original".
#include <cstring>

#include <xbyak/xbyak.h>

#include "base/abi.h"
#include "mods/regs_stub.h"
#include "test_main.h"

using SecondSon::Mods::BuildRegsStub;
using SecondSon::Mods::RegsHook;

using namespace SecondSon;

namespace {

SSPC_SYSV_ABI s64 Add2(s64 a, s64 b) {
    return a + b;
}
SSPC_SYSV_ABI double Scale(double x) {
    return x * 2;
}
int g_original_calls = 0;
SSPC_SYSV_ABI s64 Sum7(s64 a, s64 b, s64 c, s64 d, s64 e, s64 f, s64 g) {
    ++g_original_calls;
    return a + b + c + d + e + f + g;
}

using Fn2 = s64(SSPC_SYSV_ABI*)(s64, s64);
using FnD = double(SSPC_SYSV_ABI*)(double);
using Fn7 = s64(SSPC_SYSV_ABI*)(s64, s64, s64, s64, s64, s64, s64);

struct Seen {
    int calls = 0;
    u64 rdi = 0, rsi = 0;
    double x0 = 0;
    u64 post_rax = 0;
};

int PassPre(SspcRegs* r, void* user) {
    auto* s = static_cast<Seen*>(user);
    ++s->calls;
    s->rdi = r->rdi;
    s->rsi = r->rsi;
    return SSPC_CALL_ORIGINAL;
}

template <typename F>
F Stub(RegsHook& hook) {
    std::string error;
    void* code = BuildRegsStub(&hook, error);
    CHECK(code != nullptr);
    return reinterpret_cast<F>(code);
}

} // namespace

TEST(RegsStub_PassThrough) {
    Seen seen;
    RegsHook hook{&PassPre, nullptr, &seen, 0, reinterpret_cast<void*>(&Add2)};
    const auto f = Stub<Fn2>(hook);
    CHECK(f(2, 3) == 5);
    CHECK(seen.calls == 1);
    CHECK(seen.rdi == 2 && seen.rsi == 3);
}

TEST(RegsStub_ChangeArgs) {
    RegsHook hook{[](SspcRegs* r, void*) {
                      r->rsi = 10;
                      return SSPC_CALL_ORIGINAL;
                  },
                  nullptr, nullptr, 0, reinterpret_cast<void*>(&Add2)};
    CHECK(Stub<Fn2>(hook)(2, 3) == 12);
}

TEST(RegsStub_Skip) {
    g_original_calls = 0;
    RegsHook hook{[](SspcRegs* r, void*) {
                      r->rax = 99;
                      return SSPC_SKIP_ORIGINAL;
                  },
                  nullptr, nullptr, 0, reinterpret_cast<void*>(&Sum7)};
    CHECK(Stub<Fn7>(hook)(1, 2, 3, 4, 5, 6, 7) == 99);
    CHECK(g_original_calls == 0);
}

TEST(RegsStub_Float) {
    Seen seen;
    RegsHook hook{[](SspcRegs* r, void* user) {
                      std::memcpy(&static_cast<Seen*>(user)->x0, &r->xmm[0][0], 8);
                      return SSPC_CALL_ORIGINAL;
                  },
                  nullptr, &seen, 0, reinterpret_cast<void*>(&Scale)};
    CHECK(Stub<FnD>(hook)(1.5) == 3.0);
    CHECK(seen.x0 == 1.5);
}

TEST(RegsStub_FloatSkip) {
    RegsHook hook{[](SspcRegs* r, void*) {
                      const double v = 7.25;
                      std::memcpy(&r->xmm[0][0], &v, 8);
                      return SSPC_SKIP_ORIGINAL;
                  },
                  nullptr, nullptr, 0, reinterpret_cast<void*>(&Scale)};
    CHECK(Stub<FnD>(hook)(1.5) == 7.25);
}

TEST(SevenArgsWithPost) {
    Seen seen;
    RegsHook with_post{[](SspcRegs*, void*) { return SSPC_CALL_ORIGINAL; },
                       [](SspcRegs* r, void* user) {
                           static_cast<Seen*>(user)->post_rax = r->rax;
                           r->rax = 100;
                           return SSPC_CALL_ORIGINAL;
                       },
                       &seen, 8, reinterpret_cast<void*>(&Sum7)};
    CHECK(Stub<Fn7>(with_post)(1, 2, 3, 4, 5, 6, 7) == 100);
    CHECK(seen.post_rax == 28);

    RegsHook tail{[](SspcRegs*, void*) { return SSPC_CALL_ORIGINAL; }, nullptr, nullptr, 0,
                  reinterpret_cast<void*>(&Sum7)};
    CHECK(Stub<Fn7>(tail)(1, 2, 3, 4, 5, 6, 7) == 28);
}

TEST(RegsStub_StackArgSeenInPre) {
    // the 7th integer argument is at rsp + 8 at the function's entry
    static u64 seventh = 0;
    RegsHook hook{[](SspcRegs* r, void*) {
                      std::memcpy(&seventh, reinterpret_cast<const void*>(r->rsp + 8), 8);
                      return SSPC_CALL_ORIGINAL;
                  },
                  nullptr, nullptr, 0, reinterpret_cast<void*>(&Sum7)};
    CHECK(Stub<Fn7>(hook)(1, 2, 3, 4, 5, 6, 77) == 98);
    CHECK(seventh == 77);
}

namespace {
// A System V caller (made with xbyak): loads known values into the callee-saved registers, calls `stub(1, 2)`, and
// returns 1 when they came back unchanged.
struct CalleeSavedCaller : Xbyak::CodeGenerator {
    CalleeSavedCaller() {
        using namespace Xbyak::util;
        Xbyak::Label bad;
        push(rbx), push(rbp), push(r12), push(r13), push(r14), push(r15);
        mov(rax, rdi); // the stub
        mov(rcx, rsp);
        and_(rsp, -16);
        push(rcx); // the unaligned rsp, restored at the end
        sub(rsp, 8);
        mov(rbx, 0x1111), mov(rbp, 0x2222), mov(r12, 0x3333), mov(r13, 0x4444), mov(r14, 0x5555), mov(r15, 0x6666);
        mov(edi, 1), mov(esi, 2);
        call(rax);
        xor_(eax, eax);
        cmp(rbx, 0x1111), jne(bad), cmp(rbp, 0x2222), jne(bad), cmp(r12, 0x3333), jne(bad);
        cmp(r13, 0x4444), jne(bad), cmp(r14, 0x5555), jne(bad), cmp(r15, 0x6666), jne(bad);
        mov(eax, 1);
        L(bad);
        add(rsp, 8);
        pop(rsp);
        pop(r15), pop(r14), pop(r13), pop(r12), pop(rbp), pop(rbx);
        ret();
    }
};

int CalleeSavedSurvive(void* stub) {
    static CalleeSavedCaller caller;
    return caller.getCode<int(SSPC_SYSV_ABI*)(void*)>()(stub);
}
} // namespace

TEST(RegsStub_CalleeSavedKept) {
    const auto clobber = [](SspcRegs* r, void*) {
        r->rbx = r->rbp = r->r12 = r->r13 = r->r14 = r->r15 = 0xdead;
        return SSPC_CALL_ORIGINAL;
    };
    RegsHook pre_only{clobber, nullptr, nullptr, 0, reinterpret_cast<void*>(&Add2)};
    std::string error;
    CHECK(CalleeSavedSurvive(BuildRegsStub(&pre_only, error)) == 1);
    RegsHook with_post{clobber, clobber, nullptr, 0, reinterpret_cast<void*>(&Add2)};
    CHECK(CalleeSavedSurvive(BuildRegsStub(&with_post, error)) == 1);
    RegsHook skip{[](SspcRegs* r, void*) {
                      r->rbx = 0xdead;
                      return SSPC_SKIP_ORIGINAL;
                  },
                  nullptr, nullptr, 0, reinterpret_cast<void*>(&Add2)};
    CHECK(CalleeSavedSurvive(BuildRegsStub(&skip, error)) == 1);
}
