/* SecondSonPC plugin API (sdk/README.md). Plain C; any compiler that makes a Windows x64 DLL can use it.
 *
 * A plugin is <game>\mods\<Mod>\plugin.dll with a mod.json beside it. It exports one function:
 *
 *     SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api);
 *
 * called once, after the game's code is loaded and before it starts. Return 0 to stay loaded; anything else unloads
 * the plugin and NOTHING it asked for is applied.
 *
 * Hooks and patches can only be asked for inside sspc_plugin_load (afterwards: SSPC_E_TOO_LATE). They are checked
 * when asked for and applied together after sspc_plugin_load returned 0 - so a typed hook's *original is written
 * then, not during the call. Every game function is pinned by its size and FNV-1a 64 hash: on another game version
 * the request fails with SSPC_E_HASH. Any refused request fails the whole load, even if sspc_plugin_load returns 0:
 * check optional hooks with verify (read only, never fails the load) before asking for them.
 *
 * Several hooks on one function stack: the newest runs first and its original is the previous one (another plugin,
 * or SecondSonPC's own hook, or the game's function).
 *
 * The API only grows at its end; check api->size before using a member added in a later minor version.
 */
#ifndef SSPC_PLUGIN_H
#define SSPC_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SSPC_API_VERSION_MAJOR 1
#define SSPC_API_VERSION_MINOR 0
#define SSPC_API_VERSION ((SSPC_API_VERSION_MAJOR << 16) | SSPC_API_VERSION_MINOR)

/* results */
#define SSPC_OK 0
#define SSPC_E_TOO_LATE 1       /* a hook or patch asked for after sspc_plugin_load returned */
#define SSPC_E_HASH 2           /* the function's bytes are not the ones pinned (another game version) */
#define SSPC_E_PROLOGUE 3       /* prologue: not whole instructions, or a branch / RIP-relative operand in it */
#define SSPC_E_BAD_ARGUMENT 4
#define SSPC_E_PATCH_MISMATCH 5 /* the bytes at the patch's place are not the expected ones */
#define SSPC_E_INTERNAL 6

/* what a register hook's pre callback returns */
#define SSPC_CALL_ORIGINAL 0
#define SSPC_SKIP_ORIGINAL 1 /* return at once, with rax / xmm0 from SspcRegs */

enum { SSPC_LOG_DEBUG = 0, SSPC_LOG_INFO = 1, SSPC_LOG_WARNING = 2, SSPC_LOG_ERROR = 3 };

/* A function of the game's eboot.bin. */
typedef struct SspcFunction {
    uint64_t rva;             /* address relative to the eboot's base */
    uint32_t size;            /* bytes from the entry to the end of its body */
    uint32_t prologue;        /* bytes moved to the trampoline: whole instructions covering >= 14 bytes, no branch,
                                 no RIP-relative operand, and no branch of the game may target them */
    uint64_t fnv1a64;         /* FNV-1a 64 of the `size` bytes as eboot.bin has them */
    uint32_t stack_arg_bytes; /* register hooks with a post callback: bytes of arguments passed on the stack
                                 (a multiple of 8, at most 256; 0 when every argument is in a register) */
    uint32_t reserved;        /* 0 */
} SspcFunction;

/* The registers at a hooked function's entry (pre) or return (post). The game's code uses the System V ABI:
 * integer arguments in rdi, rsi, rdx, rcx, r8, r9; floating-point ones in xmm0..xmm7; the rest on the stack,
 * the first at rsp + 8 (rsp points at the return address). Changes to rax..r10 and xmm0..7 are passed on;
 * changes to r11 (the stub uses it) and the callee-saved rbx, rbp, rsp, r12..r15 are ignored. After the
 * original (post) rax, rdx, xmm0 and xmm1 hold its return value; a pre that skips the original sets them. */
typedef struct SspcRegs {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t xmm[8][2]; /* xmm0..xmm7: low and high 64 bits */
} SspcRegs;

typedef int (*SspcRegsCallback)(SspcRegs* regs, void* user);

typedef struct SspcApi {
    uint32_t size;    /* sizeof(SspcApi) of the SecondSonPC that loaded the plugin */
    uint32_t version; /* SSPC_API_VERSION of that SecondSonPC */

    uint64_t (*game_base)(void); /* the eboot's base address */
    uint64_t (*game_size)(void); /* its mapped size */

    /* checks a function against its pin (read only); 0 or SSPC_E_*, with the reason in error */
    int (*verify)(const SspcFunction* f, char* error, size_t error_size);
    /* typed hook: `sysv_detour` has the function's own signature and the System V ABI (SSPC_TYPED_HOOK);
       *original receives what to call for the original once the plugin's requests are applied */
    int (*hook_typed)(const SspcFunction* f, void* sysv_detour, void** original);
    /* register hook: any compiler; pre runs before the function (may change its arguments or skip it), post (may
       be NULL) after it, with its return registers */
    int (*hook_regs)(const SspcFunction* f, SspcRegsCallback pre, SspcRegsCallback post, void* user);
    /* replaces the function: `sysv_target` runs instead and the original is never called */
    int (*replace)(const SspcFunction* f, void* sysv_target);
    /* writes `size` bytes at eboot + rva when the bytes there are `expected` */
    int (*patch)(uint64_t rva, const void* expected, const void* bytes, size_t size);

    /* SecondSonPC.log, [Mods], prefixed with the mod's name; any time, any thread */
    void (*log)(int level, const char* text);
    /* `callback` runs once per game frame on the game's render thread (only while loading, like hooks) */
    int (*on_frame)(void (*callback)(void* user), void* user);
    /* 1 while the key (an SDL scancode) is held, else 0; any time, any thread */
    int (*key_down)(uint16_t sdl_scancode);
} SspcApi;

typedef int (*SspcPluginLoad)(const SspcApi* api);

#define SSPC_PLUGIN_EXPORT __declspec(dllexport)

/* A typed hook's detour and the original it calls use the game's System V ABI (clang / clang-cl only). */
#if defined(__clang__)
#define SSPC_TYPED_HOOK __attribute__((sysv_abi))
#endif

#ifdef __cplusplus
}
#endif

#endif /* SSPC_PLUGIN_H */
