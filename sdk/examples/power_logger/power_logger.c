/* Power Logger: a research mod for the cut-powers work (tools/ghidra/README.md). It logs every power object the game
 * creates - eboot+0x213b50, reached from the script function SET_POWER_TRAIT - with its slot, the slot's name from the
 * game's own POWERK name table, and the other arguments, so the game's real power setup can be read from the log:
 *
 *     [Power Logger] power_logger: slot 99 LaserStasisGrenade owner 0x... role 2 rcx 0x... r8 0x... r9 0x... | ...
 *
 * It changes nothing (the original always runs). */
#include <stdio.h>
#include <windows.h>

#include <sspc_plugin.h>

/* FUN_00313b50: the machine code shows owner in rdi (mov r13,rdi), slot in esi (mov r15d,esi; cmp r15d,10;
 * cmp r15d,0xc0) and a float in xmm0 (Ghidra's param_1); then edx (a per-set role: 10, 2, 11, 12, 13), rcx (64-bit), r8, r9,
 * and four more on the stack. */
static const SspcFunction kCreatePower = {0x213b50, 310, 17, 0xb63efcbbb4a8c8b1ull, 0, 0};
/* POWERK name table: 8-byte pointers. A slot's name is entry slot + 2: the slots match the game's scripts
 * (core_common.sprig.xpps) as 26 SmokeBolt, 85 LaserDash, 96 LaserBeam (never set up), 192 SpyCamera. */
static const uint64_t kPowerNames = 0xdb1b00;
static const int kNameOffset = 2;
static const int kPowerCount = 239;

static const SspcApi* g_api;
static volatile uint64_t g_owner; /* the power owner, from the last power created */

static const char* PowerName(int slot) {
    if (slot < 0 || slot + kNameOffset >= kPowerCount) {
        return "?";
    }
    const uint64_t base = g_api->game_base(), end = base + g_api->game_size();
    const uint64_t p = *(const uint64_t*)(base + kPowerNames + 8ull * (uint64_t)(slot + kNameOffset));
    return (p >= base && p < end) ? (const char*)p : "?";
}

static int CreatePowerPre(SspcRegs* regs, void* user) {
    (void)user;
    const uint64_t* stack = (const uint64_t*)(regs->rsp + 8);
    const int slot = (int)(uint32_t)regs->rsi;
    char line[384];
    snprintf(line, sizeof(line),
             "power_logger: slot %d %s owner 0x%llx role %u rcx 0x%llx r8 0x%llx r9 0x%llx | s0 0x%llx s1 0x%llx "
             "s2 0x%llx s3 0x%llx",
             slot, PowerName(slot), (unsigned long long)regs->rdi, (unsigned)regs->rdx, (unsigned long long)regs->rcx,
             (unsigned long long)regs->r8, (unsigned long long)regs->r9, (unsigned long long)stack[0],
             (unsigned long long)stack[1], (unsigned long long)stack[2], (unsigned long long)stack[3]);
    g_api->log(SSPC_LOG_INFO, line);
    g_owner = regs->rdi;
    return SSPC_CALL_ORIGINAL;
}

/* The shield block of the power owner (written by the script native MAX_SHIELD_POINTS, used by eboot+0x215530 when
 * Delsin takes damage): current points at +0x1ee50, maximum at +0x1ee54. Logged whenever they change, at most twice
 * a second, to see whether the shipped game uses it. */
static void ShieldFrame(void* user) {
    (void)user;
    static float last_cur = -1.0f, last_max = -1.0f;
    static unsigned frames;
    if (g_owner == 0 || ++frames % 30 != 0) {
        return;
    }
    const float cur = *(const float*)(g_owner + 0x1ee50), max = *(const float*)(g_owner + 0x1ee54);
    if (cur == last_cur && max == last_max) {
        return;
    }
    last_cur = cur;
    last_max = max;
    char line[160];
    snprintf(line, sizeof(line), "power_logger: shield %.2f / %.2f (recharge delay %.2f, rate %.2f)", cur, max,
             *(const float*)(g_owner + 0x1ee58), *(const float*)(g_owner + 0x1ee5c));
    g_api->log(SSPC_LOG_INFO, line);
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    if (api->verify(&kCreatePower, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error);
        return 1;
    }
    if (api->hook_regs(&kCreatePower, &CreatePowerPre, NULL, NULL) != SSPC_OK ||
        api->on_frame(&ShieldFrame, NULL) != SSPC_OK) {
        return 1;
    }
    api->log(SSPC_LOG_INFO, "power_logger: logging the game's power objects (eboot+0x213b50)");
    return 0;
}
