/* Paper: a fifth power set, built from neon's powers (docs/superpowers/specs/2026-12-05-paper-power-set-design.md,
 * docs/superpowers/plans/2026-12-05-paper-mod.md, tools/ghidra/README.md "Paper: what the mod needs").
 *
 * Paper is set id 5 (the set enum's "Unused"; Steel's id 2 stays free for restoring Steel). It is never a layer over
 * neon: Delsin is on set 5, with its own slots.
 *
 *   F3  unlocks Paper (puts its bit into the mask of sets the game may switch to)
 *   F4  switches to Paper, and from Paper back to the set before it (smoke when there is none)
 *
 * Nothing is saved by the mod: the unlock lasts until the game is closed, and a save made on Paper loads with the mod
 * off (the game moves Delsin to a set it has, eboot+0x3de4b0).
 *
 * Threads: keys are read on the render thread (on_frame); the switch runs on the game thread, from the power owner's
 * per-frame update (eboot+0x20ab30). */
#include <stdio.h>

#include <sspc_plugin.h>

#include "paper_logic.h"

static const SspcFunction kGameFrame = {0x20ab30, 1237, 20, 0x51c33a00da53670eull, 0, 0}; /* owner in rdi */
static const SspcFunction kSwitchSet = {0x2143d0, 349, 18, 0x576009e19434ecc4ull, 0, 0};  /* owner rdi, set esi */
static const SspcFunction kCheckMask = {0x3de4b0, 369, 15, 0xbf52efa3834f458full, 0, 0};  /* mask in edi */
static const uint64_t kPowerState = 0xefacf8; /* unlock flags at +0xe8 + slot * 4 */
static const uint64_t kCurrentSet = 0xe4;     /* int, in the power state */
static const uint64_t kUnlockFlags = 0xe8;
static const uint64_t kSetMask = 0x7d3bd04; /* uint, bit 1 << set */
enum { kKeyF3 = 60, kKeyF4 = 61 };

typedef void(SSPC_TYPED_HOOK* SwitchSetFn)(uint64_t owner, int set);

static const SspcApi* g_api;
static PaperState g_state = {0, -1};
static PaperKeys g_keys;
static volatile int g_switch_requested; /* set on the render thread, taken on the game thread */
static volatile int g_unlocked;         /* g_state.unlocked, readable from the game thread */

static void Log(const char* text) {
    g_api->log(SSPC_LOG_INFO, text);
}

static int CurrentSet(void) {
    return *(const volatile int*)(g_api->game_base() + kPowerState + kCurrentSet);
}

/* the mask is far into the image's zero-filled data: use it only if the image is mapped that far */
static volatile unsigned* SetMask(void) {
    return kSetMask + 4 <= g_api->game_size() ? (volatile unsigned*)(g_api->game_base() + kSetMask) : NULL;
}

static void AddPaperToMask(void) {
    volatile unsigned* mask = SetMask();
    if (mask != NULL) {
        *mask |= PAPER_SET_BIT;
    }
}

static void PaperFrame(void* user) {
    (void)user;
    int f3, f4;
    PaperKeyEdges(&g_keys, g_api->key_down(kKeyF3), g_api->key_down(kKeyF4), &f3, &f4);
    if (f3 && PaperOnF3(&g_state)) {
        g_unlocked = 1;
        AddPaperToMask();
        Log("paper: unlocked");
    }
    if (f4) {
        g_switch_requested = 1;
    }
}

static int GameFramePre(SspcRegs* regs, void* user) {
    (void)user;
    static int logged;
    char line[200];
    if (!logged) {
        logged = 1;
        const volatile int* flags = (const volatile int*)(g_api->game_base() + kPowerState + kUnlockFlags);
        snprintf(line, sizeof(line),
                 "paper: game frame (owner 0x%llx); unlock flags of slots 114-118: %d %d %d %d %d",
                 (unsigned long long)regs->rdi, flags[114], flags[115], flags[116], flags[117], flags[118]);
        Log(line);
    }
    if (!g_switch_requested) {
        return SSPC_CALL_ORIGINAL;
    }
    g_switch_requested = 0;
    const int from = CurrentSet();
    const int to = PaperOnF4(&g_state, from);
    if (to < 0) {
        Log("paper: F3 unlocks Paper first");
        return SSPC_CALL_ORIGINAL;
    }
    snprintf(line, sizeof(line), "paper: set %d -> %d", from, to);
    Log(line);
    ((SwitchSetFn)(uintptr_t)(g_api->game_base() + kSwitchSet.rva))(regs->rdi, to);
    return SSPC_CALL_ORIGINAL;
}

/* the game rebuilds the mask from its grant list, which has no Paper bit: keep the bit, so a rebuild neither drops
 * Paper nor moves Delsin off it */
static int CheckMaskPre(SspcRegs* regs, void* user) {
    (void)user;
    if (g_unlocked) {
        regs->rdi |= PAPER_SET_BIT;
        AddPaperToMask();
    }
    return SSPC_CALL_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    const SspcFunction* pins[] = {&kGameFrame, &kSwitchSet, &kCheckMask};
    for (int i = 0; i < 3; ++i) {
        if (api->verify(pins[i], error, sizeof(error)) != SSPC_OK) {
            api->log(SSPC_LOG_ERROR, error);
            return 1;
        }
    }
    if (api->hook_regs(&kGameFrame, &GameFramePre, NULL, NULL) != SSPC_OK ||
        api->hook_regs(&kCheckMask, &CheckMaskPre, NULL, NULL) != SSPC_OK || api->on_frame(&PaperFrame, NULL) != SSPC_OK) {
        return 1;
    }
    Log("paper: set 5; F3 unlocks Paper, F4 switches to it and back");
    return 0;
}
