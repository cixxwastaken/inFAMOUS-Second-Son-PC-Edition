/* Effect Probe: a research mod for the Paper power set (docs/superpowers/plans/2026-12-05-paper-power-set-research.md,
 * Task 5). It finds which setup argument decides how a power looks, by giving neon's bolt (slot 90, role 10) smoke's
 * bolt's (slot 26) arguments. THIS CHANGES THE GAME: neon's bolt may look or behave like smoke's.
 *
 * The power setup worker eboot+0x213b50 takes (xmm0, owner rdi, slot esi, role edx, rcx, r8, r9, three on the stack).
 * Two bolts differ only in rcx (a 64-bit pointer to the power's data record in the script data) and r8 (a script
 * function hash); their stack arguments are the same. Smoke's bolt is set up before neon's in every load, so its
 * values are copied in the same run (the script data moves between runs):
 *
 *   effect_probe.txt (next to the plugin), one number: 0 = change nothing, 1 = rcx, 2 = r8, 3 = both
 *
 * Log lines start with "effect_probe:". Both bolts' records are logged (0x200 bytes each), with the text behind
 * every pointer in them that leads to readable text (names of effects, sounds, scripts).
 *
 * Found in 0.1: choice 1 (video's rcx with neon's r8) crashes the game when the bolt fires (eboot+0x5ae5ae reads
 * through a null pointer): rcx is the power's data record and r8's script function needs its own record.
 *
 * 0.2: the script data moved by 0xc0 between two runs, so values saved from an earlier run are not usable.
 * 0.3: both of video's values (rcx and r8) on neon's bolt also crash on firing, in the same place: eboot+0x220be0,
 * which launches the bolt's projectile, got no projectile object - most likely because video's effects are not loaded
 * in a save without video. 0.4 uses SMOKE's bolt (slot 26), which the save has and which is set up before neon's in
 * every load, so its exact values are copied in the same run. */
#include <stdio.h>
#include <string.h>
#include <windows.h>

#include <sspc_plugin.h>

static const SspcFunction kCreatePower = {0x213b50, 310, 17, 0xb63efcbbb4a8c8b1ull, 0, 0};
enum { kSmokeBolt = 26, kNeonBolt = 90, kBoltRole = 10 };

static const SspcApi* g_api;
static int g_choice;
static uint64_t g_smoke_rcx, g_smoke_r8; /* this load's smoke bolt, set up before neon's */

static void Log(const char* text) {
    g_api->log(SSPC_LOG_INFO, text);
}

static void ReadChoice(void) {
    HMODULE self = NULL;
    char path[MAX_PATH + 32];
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&ReadChoice, &self) ||
        GetModuleFileNameA(self, path, MAX_PATH) == 0) {
        return;
    }
    char* slash = strrchr(path, '\\');
    if (slash == NULL) {
        return;
    }
    strcpy_s(slash + 1, sizeof(path) - (size_t)(slash + 1 - path), "effect_probe.txt");
    FILE* f;
    if (fopen_s(&f, path, "r") == 0) {
        if (fscanf_s(f, "%d", &g_choice) != 1 || g_choice < 0 || g_choice > 3) {
            g_choice = 0;
        }
        fclose(f);
    }
}

/* true when [p, p + size) is committed, readable memory */
static int Readable(uint64_t p, size_t size) {
    MEMORY_BASIC_INFORMATION mbi;
    if (p < 0x10000 || VirtualQuery((LPCVOID)(uintptr_t)p, &mbi, sizeof(mbi)) != sizeof(mbi)) {
        return 0;
    }
    const DWORD ok = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE;
    return mbi.State == MEM_COMMIT && (mbi.Protect & ok) && !(mbi.Protect & PAGE_GUARD) &&
           p + size <= (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}

/* Logs the first 0x200 bytes of the record rcx points to (read only), 32 per line, then the text behind each pointer
 * in it that leads to at least 4 printable characters. */
static void DumpRecord(const char* name, uint64_t record) {
    char line[200];
    if (!Readable(record, 0x200)) {
        snprintf(line, sizeof(line), "effect_probe: %s 0x%llx is not readable", name, (unsigned long long)record);
        Log(line);
        return;
    }
    for (int off = 0; off < 0x200; off += 32) {
        const unsigned char* p = (const unsigned char*)(uintptr_t)(record + off);
        int n = snprintf(line, sizeof(line), "effect_probe: %s +0x%03x ", name, off);
        for (int i = 0; i < 32; ++i) {
            n += snprintf(line + n, sizeof(line) - n, "%02x", p[i]);
        }
        Log(line);
    }
    for (int off = 0; off < 0x200; off += 8) {
        const uint64_t q = *(const uint64_t*)(uintptr_t)(record + off);
        if (!Readable(q, 64)) {
            continue;
        }
        const char* t = (const char*)(uintptr_t)q;
        int len = 0;
        while (len < 63 && t[len] >= 32 && t[len] < 127) {
            ++len;
        }
        if (len >= 4) {
            snprintf(line, sizeof(line), "effect_probe: %s +0x%03x -> 0x%llx \"%.*s\"", name, off,
                     (unsigned long long)q, len, t);
            Log(line);
        }
    }
}

static int CreatePowerPre(SspcRegs* regs, void* user) {
    (void)user;
    const int slot = (int)(uint32_t)regs->rsi, role = (int)(uint32_t)regs->rdx;
    char line[256];
    if (role != kBoltRole) {
        return SSPC_CALL_ORIGINAL;
    }
    if (slot == kSmokeBolt) {
        g_smoke_rcx = regs->rcx;
        g_smoke_r8 = regs->r8;
        snprintf(line, sizeof(line), "effect_probe: smoke bolt rcx 0x%llx r8 0x%llx", (unsigned long long)regs->rcx,
                 (unsigned long long)regs->r8);
        Log(line);
        DumpRecord("smoke record", regs->rcx);
    } else if (slot == kNeonBolt) {
        snprintf(line, sizeof(line), "effect_probe: neon bolt rcx 0x%llx r8 0x%llx (choice %d)",
                 (unsigned long long)regs->rcx, (unsigned long long)regs->r8, g_choice);
        Log(line);
        DumpRecord("neon record", regs->rcx);
        if (g_choice == 0) {
            return SSPC_CALL_ORIGINAL;
        }
        if (g_smoke_rcx == 0 || !Readable(g_smoke_rcx, 8) || !Readable(regs->rcx, 8) ||
            *(const uint64_t*)(uintptr_t)g_smoke_rcx != *(const uint64_t*)(uintptr_t)regs->rcx) {
            Log("effect_probe: smoke's bolt was not set up first in this load (or is another class); nothing changed");
            return SSPC_CALL_ORIGINAL;
        }
        if (g_choice & 1) {
            snprintf(line, sizeof(line), "effect_probe: neon bolt rcx 0x%llx -> 0x%llx", (unsigned long long)regs->rcx,
                     (unsigned long long)g_smoke_rcx);
            Log(line);
            regs->rcx = g_smoke_rcx;
        }
        if (g_choice & 2) {
            snprintf(line, sizeof(line), "effect_probe: neon bolt r8 0x%llx -> 0x%llx", (unsigned long long)regs->r8,
                     (unsigned long long)g_smoke_r8);
            Log(line);
            regs->r8 = g_smoke_r8;
        }
    }
    return SSPC_CALL_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    ReadChoice();
    char error[256];
    if (api->verify(&kCreatePower, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error);
        return 1;
    }
    if (api->hook_regs(&kCreatePower, &CreatePowerPre, NULL, NULL) != SSPC_OK) {
        return 1;
    }
    char line[96];
    snprintf(line, sizeof(line), "effect_probe: choice %d (0 none, 1 rcx, 2 r8, 3 both)", g_choice);
    Log(line);
    return 0;
}
