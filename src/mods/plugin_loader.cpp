// SecondSonPC — the code plugins (see plugin_loader.h).
#include "mods/plugin_loader.h"

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>

#include <SDL3/SDL_keyboard.h>
#include <windows.h>
#include <intrin.h>

#include "base/log.h"
#include "mods/hook_chain.h"

namespace SecondSon::Mods {

namespace fs = std::filesystem;

namespace {

constexpr uintmax_t kMaxManifest = 1024 * 1024;

/// The plugin whose sspc_plugin_load runs on this thread: hook / patch / on_frame requests go to its batch.
struct Loading {
    HookBatch* batch;
    std::vector<std::pair<void (*)(void*), void*>> frames;
};
thread_local Loading* t_loading = nullptr;

u64 g_base = 0, g_size = 0;
std::vector<std::pair<void (*)(void*), void*>> g_frames; // (added only while plugins load, before the game runs)

std::mutex g_names_lock;
std::map<HMODULE, std::string> g_names; // a loaded plugin's module -> its mod's name (log prefixes)

std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

std::string Utf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

/// A junction or a symbolic link (any reparse point): not followed.
bool IsReparsePoint(const fs::path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

/// The mod's name for log lines from the module that called the API (by its return address).
std::string CallerName(void* return_address) {
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(return_address), &module)) {
        std::lock_guard lock(g_names_lock);
        if (const auto it = g_names.find(module); it != g_names.end()) {
            return it->second;
        }
    }
    return "plugin";
}

/// " 1.2" (or nothing without a version) after a mod's name in log lines.
std::string Version(const Manifest& m) {
    return m.version.empty() ? std::string() : " " + m.version;
}

int Refuse(int code, const std::string& error) {
    SSPC_LOG(Mods, Warning, "  {}", error);
    return code;
}

// ---- the API given to plugins ----

uint64_t ApiGameBase() {
    return g_base;
}
uint64_t ApiGameSize() {
    return g_size;
}
int ApiVerify(const SspcFunction* f, char* error, size_t error_size) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    if (f == nullptr) {
        return SSPC_E_BAD_ARGUMENT;
    }
    std::string why;
    const int r = t_loading->batch->Verify(*f, why);
    if (error != nullptr && error_size > 0) {
        const size_t n = std::min(why.size(), error_size - 1);
        std::memcpy(error, why.data(), n);
        error[n] = '\0';
    }
    return r;
}
int ApiHookTyped(const SspcFunction* f, void* detour, void** original) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    std::string error;
    const int r = f == nullptr ? SSPC_E_BAD_ARGUMENT : t_loading->batch->AddTyped(*f, detour, original, error);
    return r == SSPC_OK ? r : Refuse(r, error);
}
int ApiHookRegs(const SspcFunction* f, SspcRegsCallback pre, SspcRegsCallback post, void* user) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    std::string error;
    const int r = f == nullptr ? SSPC_E_BAD_ARGUMENT : t_loading->batch->AddRegs(*f, pre, post, user, error);
    return r == SSPC_OK ? r : Refuse(r, error);
}
int ApiReplace(const SspcFunction* f, void* target) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    std::string error;
    const int r = f == nullptr ? SSPC_E_BAD_ARGUMENT : t_loading->batch->AddReplace(*f, target, error);
    return r == SSPC_OK ? r : Refuse(r, error);
}
int ApiPatch(uint64_t rva, const void* expected, const void* bytes, size_t size) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    std::string error;
    const int r = t_loading->batch->AddPatch(rva, expected, bytes, size, error);
    return r == SSPC_OK ? r : Refuse(r, error);
}
void ApiLog(int level, const char* text) {
    const std::string name = CallerName(_ReturnAddress());
    const char* t = text != nullptr ? text : "";
    switch (level) {
    case SSPC_LOG_DEBUG: SSPC_LOG(Mods, Debug, "[{}] {}", name, t); break;
    case SSPC_LOG_WARNING: SSPC_LOG(Mods, Warning, "[{}] {}", name, t); break;
    case SSPC_LOG_ERROR: SSPC_LOG(Mods, Error, "[{}] {}", name, t); break;
    default: SSPC_LOG(Mods, Info, "[{}] {}", name, t); break;
    }
}
int ApiOnFrame(void (*callback)(void*), void* user) {
    if (t_loading == nullptr) {
        return SSPC_E_TOO_LATE;
    }
    if (callback == nullptr) {
        return SSPC_E_BAD_ARGUMENT;
    }
    t_loading->frames.emplace_back(callback, user);
    return SSPC_OK;
}
int ApiKeyDown(uint16_t scancode) {
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    return keys != nullptr && scancode < count && keys[scancode] ? 1 : 0;
}

const SspcApi kApi = {
    sizeof(SspcApi), SSPC_API_VERSION, &ApiGameBase, &ApiGameSize, &ApiVerify, &ApiHookTyped, &ApiHookRegs,
    &ApiReplace,     &ApiPatch,        &ApiLog,      &ApiOnFrame,  &ApiKeyDown,
};

/// sspc_plugin_load under a structured exception guard (no C++ objects with destructors in this frame).
int CallLoad(SspcPluginLoad load, DWORD& fault) {
    __try {
        return load(&kApi);
    } __except (fault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

} // namespace

std::vector<FoundMod> Scan(const fs::path& mods_dir, const std::vector<std::string>& disabled) {
    std::vector<FoundMod> mods;
    std::error_code ec;
    if (!fs::is_directory(mods_dir, ec)) {
        SSPC_LOG(Mods, Info, "mods: no mods folder ({})", Utf8(mods_dir));
        return mods;
    }
    std::vector<std::wstring> off;
    for (const auto& d : disabled) {
        off.push_back(Lower(fs::path(std::u8string(d.begin(), d.end())).wstring()));
    }
    for (fs::directory_iterator it(mods_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path folder = it->path();
        const std::string name = Utf8(folder.filename());
        if (!it->is_directory(ec) || IsReparsePoint(folder)) {
            continue;
        }
        if (std::find(off.begin(), off.end(), Lower(folder.filename().wstring())) != off.end()) {
            SSPC_LOG(Mods, Info, "mods: {}: turned off ([Mods] disabled)", name);
            continue;
        }
        const fs::path manifest = folder / "mod.json";
        std::error_code mec;
        if (!fs::is_regular_file(manifest, mec) || IsReparsePoint(manifest)) {
            SSPC_LOG(Mods, Warning, "mods: {}: no mod.json, skipped", name);
            continue;
        }
        if (fs::file_size(manifest, mec) > kMaxManifest) {
            SSPC_LOG(Mods, Warning, "mods: {}: mod.json is over 1 MB, skipped", name);
            continue;
        }
        std::ifstream in(manifest, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        auto m = ParseManifest(text, folder, error);
        if (!m) {
            SSPC_LOG(Mods, Warning, "mods: {}: {}, skipped", name, error);
            continue;
        }
        mods.push_back({folder, std::move(*m)});
    }
    std::sort(mods.begin(), mods.end(), [](const FoundMod& a, const FoundMod& b) {
        return Lower(a.folder.filename().wstring()) < Lower(b.folder.filename().wstring());
    });
    return mods;
}

LoadSummary LoadPlugins(u64 eboot_base, u64 eboot_size, const std::vector<FoundMod>& mods) {
    g_base = eboot_base;
    g_size = eboot_size;
    LoadSummary s;
    s.found = static_cast<u32>(mods.size());
    for (const FoundMod& mod : mods) {
        const std::string& name = mod.manifest.name;
        if (mod.manifest.plugin.empty()) {
            SSPC_LOG(Mods, Info, "mods: {}{} (no plugin)", name, Version(mod.manifest));
            continue;
        }
        std::error_code ec;
        if (!fs::is_regular_file(mod.manifest.plugin, ec) || IsReparsePoint(mod.manifest.plugin)) {
            SSPC_LOG(Mods, Warning, "mods: {}: {} not found, not loaded", name, Utf8(mod.manifest.plugin));
            ++s.refused;
            continue;
        }
        const HMODULE dll =
            LoadLibraryExW(mod.manifest.plugin.c_str(), nullptr,
                           LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (dll == nullptr) {
            SSPC_LOG(Mods, Warning, "mods: {}: LoadLibrary failed ({}), not loaded", name, GetLastError());
            ++s.refused;
            continue;
        }
        const auto load = reinterpret_cast<SspcPluginLoad>(GetProcAddress(dll, "sspc_plugin_load"));
        if (load == nullptr) {
            SSPC_LOG(Mods, Warning, "mods: {}: no sspc_plugin_load export, not loaded", name);
            FreeLibrary(dll);
            ++s.refused;
            continue;
        }
        {
            std::lock_guard lock(g_names_lock);
            g_names[dll] = name;
        }
        HookBatch batch(eboot_base, eboot_size);
        Loading loading{&batch, {}};
        t_loading = &loading;
        DWORD fault = 0;
        const int result = CallLoad(load, fault);
        t_loading = nullptr;
        const size_t hooks = batch.Hooks();
        std::string error;
        if (fault != 0) {
            SSPC_LOG(Mods, Error, "mods: {}: crashed while loading (exception {:#x}), not loaded", name, fault);
        } else if (result != 0) {
            SSPC_LOG(Mods, Warning, "mods: {}: sspc_plugin_load returned {}, not loaded", name, result);
        } else if (batch.Refused() != 0) {
            // all or nothing: a plugin that went on after a refused request (another game version) is not half-applied
            SSPC_LOG(Mods, Warning, "mods: {}: {} request(s) refused (above), not loaded", name, batch.Refused());
        } else if (!batch.Commit(error)) {
            // (every request was checked when asked for, so this is an OS failure part-way: hooks may point into the
            // plugin, which then stays loaded)
            SSPC_LOG(Mods, Error, "mods: {}: {}; not loaded", name, error);
            ++s.refused;
            continue;
        } else {
            g_frames.insert(g_frames.end(), loading.frames.begin(), loading.frames.end());
            SSPC_LOG(Mods, Info, "mods: {}{} by {}: loaded, {} hook(s), {} frame callback(s)", name,
                     Version(mod.manifest), mod.manifest.author.empty() ? "?" : mod.manifest.author, hooks,
                     loading.frames.size());
            ++s.loaded;
            s.hooks += static_cast<u32>(hooks);
            continue;
        }
        ++s.refused;
        {
            std::lock_guard lock(g_names_lock);
            g_names.erase(dll);
        }
        FreeLibrary(dll);
    }
    SSPC_LOG(Mods, Info, "mods: {} found, {} loaded, {} refused, {} hooks", s.found, s.loaded, s.refused, s.hooks);
    return s;
}

void RunFrameCallbacks() {
    for (const auto& [callback, user] : g_frames) {
        callback(user);
    }
}

bool HasFrameCallbacks() {
    return !g_frames.empty();
}

} // namespace SecondSon::Mods
