/* Paper: a fifth power set, built from neon's powers (docs/superpowers/specs/2026-12-05-paper-power-set-design.md,
 * docs/superpowers/plans/2026-12-05-paper-mod.md, tools/ghidra/README.md "Paper: what the mod needs").
 *
 * Paper is set id 5 (the set enum's "Unused"; Steel's id 2 stays free for restoring Steel). It is never a layer over
 * neon: Delsin is on set 5, with its own slots.
 *
 *   F3  unlocks Paper (puts its bit into the mask of sets the game may switch to)
 *   F4  switches to Paper, and from Paper back to the set before it (smoke when there is none)
 *
 * Its five powers are neon's dash, bolt, grenade, missile and Karma Bomb, set up again in slots 114-118 (the unused
 * LaserPowerUnused1-5) on set 5's own list; neon's slots are not touched.
 *
 * Nothing is saved by the mod: the unlock lasts until the game is closed, and a save made on Paper loads with the mod
 * off (the game moves Delsin to a set it has, eboot+0x3de4b0).
 *
 * Threads: keys are read on the render thread (on_frame); the switch runs on the game thread, from the power owner's
 * per-frame update (eboot+0x20ab30). */
#include <stdio.h>
#include <string.h>

#include <sspc_plugin.h>

#include "paper_logic.h"

static const SspcFunction kGameFrame = {0x20ab30, 1237, 20, 0x51c33a00da53670eull, 0, 0}; /* owner in rdi */
static const SspcFunction kSwitchSet = {0x2143d0, 349, 18, 0x576009e19434ecc4ull, 0, 0};  /* owner rdi, set esi */
static const SspcFunction kCheckMask = {0x3de4b0, 369, 15, 0xbf52efa3834f458full, 0, 0};  /* mask in edi */
/* power setup (SET_POWER_TRAIT): xmm0, owner rdi, slot esi, role edx, rcx (the power's data record), r8 (its script
 * function), r9, four qwords on the stack */
static const SspcFunction kCreatePower = {0x213b50, 310, 17, 0xb63efcbbb4a8c8b1ull, 32, 0};
/* the unique insert of a slot into one of the owner's slot lists (list, const int* slot) */
static const SspcFunction kAddToList = {0x213db0, 412, 17, 0xe467c94a30ec6bc5ull, 0, 0};
/* is the slot unlocked (power state rdi, slot esi) */
static const SspcFunction kUnlocked = {0x1e2e70, 55, 18, 0x63ad23515e872e27ull, 0, 0};
static const uint64_t kPowerState = 0xefacf8; /* unlock flags at +0xe8 + slot * 4 */
static const uint64_t kCurrentSet = 0xe4;     /* int, in the power state */
static const uint64_t kUnlockFlags = 0xe8;
static const uint64_t kSetMask = 0x7d3bd04; /* uint, bit 1 << set */
enum { kKeyF3 = 60, kKeyF4 = 61 };

enum {
    kObjects = 0xff0,     /* owner: power objects, 8 bytes per slot */
    kRecords = 0x1a1f8,   /* owner: handler records, 0x58 bytes per slot */
    kRecordSize = 0x58,
    kRecordSet = 0x14,    /* record: its set (the list it is in) */
    kRecordObject = 0x50, /* record: its power object */
    kObjectSlot = 0x18,   /* object: its slot id (the active power's, eboot+0x20fca0) */
    kObjectRecord = 0x38, /* object: its handler record */
    kLists = 0x16e0,      /* owner: a slot list per set, 0x18 bytes each */
    kListSize = 0x18,
    kFirstPaperSlot = 114,
    kPaperSlots = 5,
};

typedef void(SSPC_TYPED_HOOK* SwitchSetFn)(uint64_t owner, int set);
typedef void(SSPC_TYPED_HOOK* CreatePowerFn)(float, uint64_t owner, int slot, int role, uint64_t rcx, uint64_t r8,
                                             uint64_t r9, uint64_t s0, uint64_t s1, uint64_t s2, uint64_t s3);
typedef void(SSPC_TYPED_HOOK* AddToListFn)(uint64_t list, const int* slot);

/* a neon power's setup, kept to set its Paper slot up the same way on the next game frame */
typedef struct PendingPower {
    volatile int pending;
    int neon_slot, role;
    float x;
    uint64_t owner, rcx, r8, r9, stack[4];
} PendingPower;
static PendingPower g_pending[kPaperSlots]; /* index: Paper slot - 114 */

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

/* neon's setup of one of the five powers: keep it (the Paper slot is set up on the next game frame, once neon's
 * handler is in place); Paper's own setups (slots 114-118) pass through */
static int CreatePowerPre(SspcRegs* regs, void* user) {
    (void)user;
    const int neon_slot = (int)(uint32_t)regs->rsi, role = (int)(uint32_t)regs->rdx;
    const int paper_slot = PaperSlotFor(neon_slot, role);
    if (paper_slot < 0) {
        return SSPC_CALL_ORIGINAL;
    }
    PendingPower* p = &g_pending[paper_slot - kFirstPaperSlot];
    p->pending = 0;
    p->neon_slot = neon_slot;
    p->role = role;
    memcpy(&p->x, &regs->xmm[0][0], sizeof(float));
    p->owner = regs->rdi;
    p->rcx = regs->rcx;
    p->r8 = regs->r8;
    p->r9 = regs->r9;
    memcpy(p->stack, (const void*)(uintptr_t)(regs->rsp + 8), sizeof(p->stack));
    __atomic_thread_fence(__ATOMIC_RELEASE); /* the arguments before the flag (another thread may read them) */
    p->pending = 1;
    return SSPC_CALL_ORIGINAL;
}

/* Sets a Paper slot up as a copy of its neon power, in Paper's set: the object (eboot+0x213b50 with neon's
 * arguments), then what SET_POWER_HANDLER (eboot+0x213c90) does, by hand: neon's record copied, its set 5, linked
 * with the new object, and the slot added to set 5's list. Waits while neon's own handler is not in place yet. */
static void SetUpPaperSlot(int paper_slot) {
    PendingPower* p = &g_pending[paper_slot - kFirstPaperSlot];
    const uint64_t owner = p->owner;
    uint8_t* neon_record = (uint8_t*)(uintptr_t)(owner + kRecords + (uint64_t)p->neon_slot * kRecordSize);
    const uint64_t neon_object = *(const uint64_t*)(uintptr_t)(owner + kObjects + (uint64_t)p->neon_slot * 8);
    if (neon_object == 0 || *(const uint64_t*)(neon_record + kRecordObject) != neon_object) {
        return; /* neon's handler is not set yet */
    }
    p->pending = 0;
    const uint64_t base = g_api->game_base();
    ((CreatePowerFn)(uintptr_t)(base + kCreatePower.rva))(p->x, owner, paper_slot, p->role, p->rcx, p->r8, p->r9,
                                                          p->stack[0], p->stack[1], p->stack[2], p->stack[3]);
    const uint64_t object = *(const uint64_t*)(uintptr_t)(owner + kObjects + (uint64_t)paper_slot * 8);
    char line[200];
    if (object == 0) {
        snprintf(line, sizeof(line), "paper: slot %d was not created from neon's %d (role %d)", paper_slot,
                 p->neon_slot, p->role);
        g_api->log(SSPC_LOG_WARNING, line);
        return;
    }
    uint8_t* record = (uint8_t*)(uintptr_t)(owner + kRecords + (uint64_t)paper_slot * kRecordSize);
    memcpy(record, neon_record, kRecordSize);
    *(int*)(record + kRecordSet) = PAPER_SET;
    *(uint64_t*)(record + kRecordObject) = object;
    *(uint64_t*)(uintptr_t)(object + kObjectRecord) = (uint64_t)(uintptr_t)record;
    const int slot = paper_slot;
    ((AddToListFn)(uintptr_t)(base + kAddToList.rva))(owner + kLists + (uint64_t)PAPER_SET * kListSize, &slot);
    /* the grenade's and the Karma Bomb's scripts spawn them only when the active power says neon's slot id: the object
     * (still in Paper's slot and list) says it; what the game then reads by that id is neon's twin (same record) */
    if (PaperUsesNeonSlotId(paper_slot)) {
        *(int*)(uintptr_t)(object + kObjectSlot) = p->neon_slot;
    }
    snprintf(line, sizeof(line), "paper: slot %d set up from neon's %d (role %d)%s", paper_slot, p->neon_slot, p->role,
             PaperUsesNeonSlotId(paper_slot) ? ", says neon's slot id" : "");
    Log(line);
}

/* Paper's slots have never been unlocked: asked about one, answer for its neon slot (nothing is written, so nothing
 * reaches a save) */
static int UnlockedPre(SspcRegs* regs, void* user) {
    (void)user;
    const int neon_slot = PaperNeonSlotOf((int)(uint32_t)regs->rsi);
    if (neon_slot >= 0 && regs->rdi == g_api->game_base() + kPowerState) {
        regs->rsi = (regs->rsi & ~0xffffffffull) | (uint32_t)neon_slot;
    }
    return SSPC_CALL_ORIGINAL;
}

static void KeepEnergyMax(uint64_t owner);

static int GameFramePre(SspcRegs* regs, void* user) {
    (void)user;
    static int logged;
    char line[200];
    KeepEnergyMax(regs->rdi);
    for (int i = 0; i < kPaperSlots; ++i) {
        if (g_pending[i].pending && g_pending[i].owner == regs->rdi) {
            SetUpPaperSlot(kFirstPaperSlot + i);
        }
    }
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
    KeepEnergyMax(regs->rdi);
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

/* Energy (owner + 0x1a1e8) is one value for every set, clamped to its maximum (owner + 0x1a1f0) on every change. The
 * game sets the maximum per set when the set changes, and gives set 5 a maximum of 0 (the first shot then emptied the
 * energy, for neon too). While on Paper, the maximum is held at the one the game last gave a shipped set (neon's when
 * it has been seen), right after the switch and on every frame before the game's own update. */
enum { kEnergyMax = 0x1a1f0 };
static float g_shipped_max, g_neon_max; /* game thread only */

static void KeepEnergyMax(uint64_t owner) {
    float* max = (float*)(uintptr_t)(owner + kEnergyMax);
    const int set = CurrentSet();
    if (set != PAPER_SET) {
        if (*max > 0.0f) {
            g_shipped_max = *max;
            if (set == 0) {
                g_neon_max = *max;
            }
        }
        return;
    }
    const float want = g_neon_max > 0.0f ? g_neon_max : g_shipped_max;
    if (want > 0.0f && *max != want) {
        char line[128];
        snprintf(line, sizeof(line), "paper: energy maximum %.2f -> %.2f on Paper", *max, want);
        Log(line);
        *max = want;
    }
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    const SspcFunction* pins[] = {&kGameFrame, &kSwitchSet, &kCheckMask, &kCreatePower, &kAddToList, &kUnlocked};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        if (api->verify(pins[i], error, sizeof(error)) != SSPC_OK) {
            api->log(SSPC_LOG_ERROR, error);
            return 1;
        }
    }
    if (api->hook_regs(&kGameFrame, &GameFramePre, NULL, NULL) != SSPC_OK ||
        api->hook_regs(&kCheckMask, &CheckMaskPre, NULL, NULL) != SSPC_OK ||
        api->hook_regs(&kCreatePower, &CreatePowerPre, NULL, NULL) != SSPC_OK ||
        api->hook_regs(&kUnlocked, &UnlockedPre, NULL, NULL) != SSPC_OK || api->on_frame(&PaperFrame, NULL) != SSPC_OK) {
        return 1;
    }
    Log("paper: set 5; F3 unlocks Paper, F4 switches to it and back");
    return 0;
}
