/* Effect Probe: a research mod for the Paper power set (docs/superpowers/plans/2026-12-05-paper-power-set-research.md,
 * Task 5). It finds which setup argument decides how a power looks, by giving neon's bolt (slot 90, role 10) one of
 * video's bolt's (slot 147) arguments. THIS CHANGES THE GAME: neon's bolt may look or behave like video's.
 *
 * The power setup worker eboot+0x213b50 takes (xmm0, owner rdi, slot esi, role edx, rcx, r8, r9, three on the stack).
 * Neon's bolt and video's bolt differ only in rcx (a 64-bit pointer into the script data) and r8 (a script function
 * hash); their stack arguments are the same. Neon's bolt is set up before video's on every load, so the probe saves
 * what it sees in one run (effect_probe_values.txt next to the plugin) and uses it in the next:
 *
 *   effect_probe.txt (next to the plugin), one number: 0 = change nothing, 1 = rcx, 2 = r8, 3 = both
 *
 * It swaps only when this run's neon rcx equals the saved one, so a pointer from another run is never used when the
 * script data moved. Log lines start with "effect_probe:". Both bolts' rcx records are logged (0x200 bytes each).
 *
 * Found in 0.1: choice 1 (video's rcx with neon's r8) crashes the game when the bolt fires (eboot+0x5ae5ae reads
 * through a null pointer): rcx is the power's data record and r8's script function needs its own record. */
#include <stdio.h>
#include <windows.h>

#include <sspc_plugin.h>

static const SspcFunction kCreatePower = {0x213b50, 310, 17, 0xb63efcbbb4a8c8b1ull, 0, 0};
enum { kNeonBolt = 90, kVideoBolt = 147, kBoltRole = 10 };

static const SspcApi* g_api;
static char g_dir[MAX_PATH];
static int g_choice;
static int g_have_saved;
static unsigned long long g_saved_neon_rcx, g_saved_video_rcx, g_saved_video_r8;
static unsigned long long g_neon_rcx; /* this run's */

static void Log(const char* text) {
    g_api->log(SSPC_LOG_INFO, text);
}

static void PathOf(char* out, size_t size, const char* name) {
    snprintf(out, size, "%s\\%s", g_dir, name);
}

static void ReadFiles(void) {
    char path[MAX_PATH + 32];
    FILE* f;
    PathOf(path, sizeof(path), "effect_probe.txt");
    if (fopen_s(&f, path, "r") == 0) {
        if (fscanf_s(f, "%d", &g_choice) != 1 || g_choice < 0 || g_choice > 3) {
            g_choice = 0;
        }
        fclose(f);
    }
    PathOf(path, sizeof(path), "effect_probe_values.txt");
    if (fopen_s(&f, path, "r") == 0) {
        g_have_saved = fscanf_s(f, "%llx %llx %llx", &g_saved_neon_rcx, &g_saved_video_rcx, &g_saved_video_r8) == 3;
        fclose(f);
    }
}

static void SaveValues(unsigned long long video_rcx, unsigned long long video_r8) {
    char path[MAX_PATH + 32];
    FILE* f;
    PathOf(path, sizeof(path), "effect_probe_values.txt");
    if (fopen_s(&f, path, "w") == 0) {
        fprintf(f, "%llx %llx %llx\n", g_neon_rcx, video_rcx, video_r8);
        fclose(f);
    }
}

/* Logs the first 0x200 bytes of the record rcx points to (read only, from this call's own register), 32 per line. */
static void DumpRecord(const char* name, uint64_t record) {
    char line[160];
    for (int off = 0; off < 0x200; off += 32) {
        const unsigned char* p = (const unsigned char*)(uintptr_t)(record + off);
        int n = snprintf(line, sizeof(line), "effect_probe: %s +0x%03x ", name, off);
        for (int i = 0; i < 32 && n < (int)sizeof(line) - 3; ++i) {
            n += snprintf(line + n, sizeof(line) - n, "%02x", p[i]);
        }
        g_api->log(SSPC_LOG_INFO, line);
    }
}

static int CreatePowerPre(SspcRegs* regs, void* user) {
    (void)user;
    const int slot = (int)(uint32_t)regs->rsi, role = (int)(uint32_t)regs->rdx;
    char line[256];
    if (slot == kNeonBolt && role == kBoltRole) {
        g_neon_rcx = regs->rcx;
        snprintf(line, sizeof(line), "effect_probe: neon bolt rcx 0x%llx r8 0x%llx (choice %d)",
                 (unsigned long long)regs->rcx, (unsigned long long)regs->r8, g_choice);
        Log(line);
        DumpRecord("neon record", regs->rcx);
        if (g_choice == 0) {
            return SSPC_CALL_ORIGINAL;
        }
        if (!g_have_saved || g_saved_neon_rcx != regs->rcx) {
            Log(g_have_saved ? "effect_probe: the script data moved since the saved run; nothing changed, run once more"
                             : "effect_probe: no saved video values yet; nothing changed, run once more");
            return SSPC_CALL_ORIGINAL;
        }
        if (g_choice & 1) {
            snprintf(line, sizeof(line), "effect_probe: neon bolt rcx 0x%llx -> 0x%llx", (unsigned long long)regs->rcx,
                     g_saved_video_rcx);
            Log(line);
            regs->rcx = g_saved_video_rcx;
        }
        if (g_choice & 2) {
            snprintf(line, sizeof(line), "effect_probe: neon bolt r8 0x%llx -> 0x%llx", (unsigned long long)regs->r8,
                     g_saved_video_r8);
            Log(line);
            regs->r8 = g_saved_video_r8;
        }
    } else if (slot == kVideoBolt && role == kBoltRole) {
        snprintf(line, sizeof(line), "effect_probe: video bolt rcx 0x%llx r8 0x%llx (saved for the next run)",
                 (unsigned long long)regs->rcx, (unsigned long long)regs->r8);
        Log(line);
        DumpRecord("video record", regs->rcx);
        if (g_neon_rcx != 0) {
            SaveValues(regs->rcx, regs->r8);
        }
    }
    return SSPC_CALL_ORIGINAL;
}

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    g_api = api;
    HMODULE self = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&CreatePowerPre, &self) ||
        GetModuleFileNameA(self, g_dir, sizeof(g_dir)) == 0) {
        api->log(SSPC_LOG_ERROR, "effect_probe: cannot find the plugin's folder");
        return 1;
    }
    char* slash = strrchr(g_dir, '\\');
    if (slash != NULL) {
        *slash = '\0';
    }
    ReadFiles();
    char error[256];
    if (api->verify(&kCreatePower, error, sizeof(error)) != SSPC_OK) {
        api->log(SSPC_LOG_ERROR, error);
        return 1;
    }
    if (api->hook_regs(&kCreatePower, &CreatePowerPre, NULL, NULL) != SSPC_OK) {
        return 1;
    }
    char line[160];
    snprintf(line, sizeof(line), "effect_probe: choice %d (0 none, 1 rcx, 2 r8, 3 both), saved values %s", g_choice,
             g_have_saved ? "found" : "none yet");
    Log(line);
    return 0;
}
