/* LaserBeamTest: an experiment toward the cut power LaserBeam (tools/ghidra/README.md, "The game's own power setup").
 *
 * The game's scripts (core_common.sprig.xpps) set every power up with two calls, and LaserBeam (slot 96) gets neither:
 *   1. SET_POWER_TRAIT -> eboot+0x213b50 creates the power object, at owner + 0xff0 + slot * 8;
 *   2. SET_POWER_HANDLER -> eboot+0x213c90 fills the slot's 0x58-byte handler record (owner + 0x1a1f8 + slot * 0x58),
 *      links it with the object (object + 0x38 -> record, record + 0x50 -> object) and adds the slot to a list
 *      (owner + 0x16e0 + group * 0x18, or owner + 0x17a0) through eboot+0x213db0.
 * Neon's five roles are all taken, so this mod swaps one: neon's LaserHeavy (slot 106, role 12, the missile button).
 *   - 1: the slot is changed to 96 before the original runs, so a LaserBeam object is created instead;
 *   - unlock: the "can fire" check asks eboot+0x1e2e70 whether the slot is unlocked; for slot 96 it is asked about
 *     slot 106 instead (nothing is written, so saves are not touched);
 *   - 2: 0x213c90 cannot be hooked at its entry (a RIP-relative load in its first bytes), so the hook is on 0x213db0,
 *     where slot 106's record is already written: it is copied to slot 96's record, linked with the LaserBeam object,
 *     and 96 goes into the list instead of 106.
 *
 * Gated: only those exact calls are changed (slot 106 created in role 12 with LaserHeavy's function hash; then slot
 * 106 added to a list of that same owner); anything else, and a game build whose code differs from the pins, leaves
 * the game as it is. Switch the mod off in the launcher's Mods page (or [Mods] disabled = ["LaserBeamTest"]) to go
 * back to the shipped neon. Log lines are prefixed "laser_beam_test:" in logs\SecondSonPC.log. */
#include <stdio.h>
#include <string.h>

#include <sspc_plugin.h>

/* FUN_00313b50: owner rdi, slot esi, role edx, a float in xmm0, ecx, r8 (a script function's hash), r9, and four
 * arguments on the stack (32 bytes, needed for the post callback) */
static const SspcFunction kCreatePower = {0x213b50, 310, 17, 0xb63efcbbb4a8c8b1ull, 32, 0};
/* FUN_00313db0(list, const int* slot): the unique insert of a slot into one of the owner's slot lists */
static const SspcFunction kAddToList = {0x213db0, 412, 17, 0xe467c94a30ec6bc5ull, 0, 0};
/* FUN_002e2e70(table, slot, mode): is the slot unlocked (flags at table + 0xe8 + slot * 4); the first check of a
 * power's "can fire" (vtable +0x38, FUN_0032ba80), always with the table at eboot + 0xefacf8 */
static const SspcFunction kUnlocked = {0x1e2e70, 55, 18, 0x63ad23515e872e27ull, 0, 0};
static const uint64_t kUnlockTable = 0xefacf8;

enum { kSlotLaserHeavy = 106, kSlotLaserBeam = 96, kRoleHeavy = 12 };
static const uint64_t kHeavyHash = 0x007d91df2c367da7ull; /* LaserHeavy's (and SmokeBolt's) r8 in the scripts */

enum {
    kObjects = 0xff0,       /* owner: power objects, 8 bytes per slot */
    kRecords = 0x1a1f8,     /* owner: handler records, 0x58 bytes per slot */
    kRecordSize = 0x58,
    kRecordObject = 0x50,   /* record: its power object */
    kObjectRecord = 0x38,   /* object: its handler record */
    kListsFirst = 0x16e0,   /* owner: slot lists, 0x18 bytes each, up to the one at 0x17a0 */
    kListsLast = 0x17a0,
};

static const SspcApi* g_api;
static volatile uint64_t g_owner;   /* the owner whose LaserHeavy was swapped (0: none yet) */
static volatile long g_swapped;     /* set by the pre of the swapped creation, read by its post (same thread) */

static void Log(int level, const char* text) {
    g_api->log(level, text);
}

static int CreatePowerPre(SspcRegs* regs, void* user) {
    (void)user;
    g_swapped = 0;
    if ((uint32_t)regs->rsi != kSlotLaserHeavy || (uint32_t)regs->rdx != kRoleHeavy || regs->r8 != kHeavyHash) {
        return SSPC_CALL_ORIGINAL;
    }
    regs->rsi = (regs->rsi & ~0xffffffffull) | kSlotLaserBeam;
    g_owner = regs->rdi;
    g_swapped = 1;
    char line[256];
    snprintf(line, sizeof(line),
             "laser_beam_test: neon role %u: creating slot %d (LaserBeam) instead of %d (LaserHeavy), owner 0x%llx",
             (unsigned)regs->rdx, kSlotLaserBeam, kSlotLaserHeavy, (unsigned long long)regs->rdi);
    Log(SSPC_LOG_INFO, line);
    return SSPC_CALL_ORIGINAL;
}

static int CreatePowerPost(SspcRegs* regs, void* user) {
    (void)user;
    if (!g_swapped) {
        return 0;
    }
    g_swapped = 0;
    char line[160];
    snprintf(line, sizeof(line), "laser_beam_test: slot %d created, object 0x%llx", kSlotLaserBeam,
             (unsigned long long)regs->rax);
    Log(SSPC_LOG_INFO, line);
    return 0;
}

static int AddToListPre(SspcRegs* regs, void* user) {
    (void)user;
    const uint64_t owner = g_owner;
    int* slot = (int*)regs->rsi;
    if (owner == 0 || slot == NULL || *slot != kSlotLaserHeavy || regs->rdi < owner + kListsFirst ||
        regs->rdi > owner + kListsLast) {
        return SSPC_CALL_ORIGINAL;
    }
    uint8_t* heavy = (uint8_t*)(owner + kRecords + (uint64_t)kSlotLaserHeavy * kRecordSize);
    uint8_t* beam = (uint8_t*)(owner + kRecords + (uint64_t)kSlotLaserBeam * kRecordSize);
    const uint64_t object = *(const uint64_t*)(owner + kObjects + (uint64_t)kSlotLaserBeam * 8);
    memcpy(beam, heavy, kRecordSize);
    *(uint64_t*)(beam + kRecordObject) = object;
    if (object != 0) {
        *(uint64_t*)(object + kObjectRecord) = (uint64_t)beam;
    }
    *slot = kSlotLaserBeam;
    char line[256];
    const uint64_t list = regs->rdi - owner;
    snprintf(line, sizeof(line),
             "laser_beam_test: handler of slot %d copied to slot %d (record 0x%llx, object 0x%llx), list owner+0x%llx "
             "(%s %lld) gets %d",
             kSlotLaserHeavy, kSlotLaserBeam, (unsigned long long)(uint64_t)beam, (unsigned long long)object,
             (unsigned long long)list, list == kListsLast ? "no group" : "group",
             list == kListsLast ? -1ll : (long long)((list - kListsFirst) / 0x18), kSlotLaserBeam);
    Log(object != 0 ? SSPC_LOG_INFO : SSPC_LOG_WARNING, line);
    return SSPC_CALL_ORIGINAL;
}

/* LaserBeam has never been unlocked, so slot 96's unlock flags say no. Asked about slot 96, the lookup answers for
 * slot 106 instead: LaserBeam is available exactly when LaserHeavy is. Nothing is written, so nothing reaches a
 * save. */
static volatile long g_unlockLogged;

static int UnlockedPre(SspcRegs* regs, void* user) {
    (void)user;
    if (g_owner == 0 || (uint32_t)regs->rsi != kSlotLaserBeam || regs->rdi != g_api->game_base() + kUnlockTable) {
        return SSPC_CALL_ORIGINAL;
    }
    regs->rsi = (regs->rsi & ~0xffffffffull) | kSlotLaserHeavy;
    if (!g_unlockLogged) {
        g_unlockLogged = 1;
        const uint32_t* flags = (const uint32_t*)(regs->rdi + 0xe8);
        char line[200];
        snprintf(line, sizeof(line),
                 "laser_beam_test: unlock of slot %d asked (mode %u): answered for slot %d (flags 0x%x, slot %d's 0x%x)",
                 kSlotLaserBeam, (unsigned)regs->rdx, kSlotLaserHeavy, flags[kSlotLaserHeavy], kSlotLaserBeam,
                 flags[kSlotLaserBeam]);
        Log(SSPC_LOG_INFO, line);
    }
    return SSPC_CALL_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    if (api->verify(&kCreatePower, error, sizeof(error)) != SSPC_OK ||
        api->verify(&kAddToList, error, sizeof(error)) != SSPC_OK ||
        api->verify(&kUnlocked, error, sizeof(error)) != SSPC_OK) {
        Log(SSPC_LOG_ERROR, error);
        return 1;
    }
    if (api->hook_regs(&kCreatePower, &CreatePowerPre, &CreatePowerPost, NULL) != SSPC_OK ||
        api->hook_regs(&kAddToList, &AddToListPre, NULL, NULL) != SSPC_OK ||
        api->hook_regs(&kUnlocked, &UnlockedPre, NULL, NULL) != SSPC_OK) {
        return 1;
    }
    Log(SSPC_LOG_INFO, "laser_beam_test: neon's LaserHeavy (slot 106, role 12) will be set up as LaserBeam (96)");
    return 0;
}
