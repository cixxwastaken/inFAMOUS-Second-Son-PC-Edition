/* Set Probe: a research mod for the Paper power set (docs/superpowers/plans/2026-12-05-paper-power-set-research.md,
 * tools/ghidra/README.md "Power sets"). It logs the game's power set ids so each shipped set's id can be read from
 * the log:
 *
 *     [Set Probe] set_probe: switch 1 -> 0 (owner 0x...)
 *     [Set Probe] set_probe: current set 0, set mask 0x0b
 *
 * - The switch (eboot+0x2143d0, owner rdi, new set esi) is logged with the set before it.
 * - Twice a second the current set (eboot+0xefacf8 + 0xe4) and the mask of sets a drain may switch to
 *   (eboot+0x7d3bd04) are logged when they change, which also catches the paths that write the set without the
 *   switch (loading a save, eboot+0x3de4b0).
 *
 * Both are globals of the game image, so reading them on a later frame is safe. It changes nothing (the original
 * always runs). */
#include <stdio.h>

#include <sspc_plugin.h>

static const SspcFunction kSwitchSet = {0x2143d0, 349, 18, 0x576009e19434ecc4ull, 0, 0};
static const uint64_t kPowerState = 0xefacf8; /* unlock flags at +0xe8 + slot * 4 */
static const uint64_t kCurrentSet = 0xe4;     /* int, in the power state */
static const uint64_t kSetMask = 0x7d3bd04;   /* uint, bit 1 << set */

static const SspcApi* g_api;

static int CurrentSet(void) {
    return *(const volatile int*)(g_api->game_base() + kPowerState + kCurrentSet);
}

static int SwitchSetPre(SspcRegs* regs, void* user) {
    (void)user;
    char line[160];
    snprintf(line, sizeof(line), "set_probe: switch %d -> %d (owner 0x%llx)", CurrentSet(), (int)(uint32_t)regs->rsi,
             (unsigned long long)regs->rdi);
    g_api->log(SSPC_LOG_INFO, line);
    return SSPC_CALL_ORIGINAL;
}

static void SetFrame(void* user) {
    (void)user;
    static int last_set = -2;
    static unsigned last_mask = 0xffffffffu;
    static unsigned frames;
    if (++frames % 30 != 0) {
        return;
    }
    const int set = CurrentSet();
    /* the mask is far into the image's zero-filled data: read it only if the image is mapped that far */
    const unsigned mask =
        kSetMask + 4 <= g_api->game_size() ? *(const volatile unsigned*)(g_api->game_base() + kSetMask) : 0xffffffffu;
    if (set == last_set && mask == last_mask) {
        return;
    }
    last_set = set;
    last_mask = mask;
    char line[96];
    snprintf(line, sizeof(line), "set_probe: current set %d, set mask 0x%02x", set, mask);
    g_api->log(SSPC_LOG_INFO, line);
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    char error[256];
    if (api->verify(&kSwitchSet, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error);
        return 1;
    }
    if (api->hook_regs(&kSwitchSet, &SwitchSetPre, NULL, NULL) != SSPC_OK ||
        api->on_frame(&SetFrame, NULL) != SSPC_OK) {
        return 1;
    }
    api->log(SSPC_LOG_INFO, "set_probe: logging the power set (eboot+0x2143d0, eboot+0xefacf8 + 0xe4)");
    return 0;
}
