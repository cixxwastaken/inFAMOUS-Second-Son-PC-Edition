# Plugin Loader (mod loader layer 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Load native DLL plugins from `<game>\mods\<Mod>\` that hook the game's functions (typed SysV hooks and compiler-agnostic register hooks) before the game starts.

**Architecture:** A new `src/mods/` module scans `mods\`, reads each `mod.json`, loads `plugin.dll`, and hands it a versioned C API (`sdk/include/sspc_plugin.h`). Hook and patch requests made during `sspc_plugin_load` are validated at once and **committed only after the plugin returns 0** (a failing plugin leaves no trace, so no probe removal is needed). Several hooks on one function chain *on top*: the newest hook's jump goes at the entry and its "original" is whatever the entry jumped to before (a built-in probe's host function, an earlier plugin hook, or the trampoline), so built-in installs are not touched.

**Tech Stack:** C++23, clang-cl, CMake/Ninja, Zydis (already linked), fmt, toml11; plain C for the SDK header.

**Spec:** `docs/superpowers/specs/2026-12-05-plugin-loader-design.md`

## Global Constraints

- Branch: `feature/plugin-loader` off `main`. Commit after each task.
- Nothing outside `src/bridge/` includes shadPS4 headers (the boundary check fails the build otherwise).
- `mod.json` `game` must be `"iss"`; `api` major is `1`; `mod.json` over 1 MB is refused; junctions/symlinks in `mods\` are skipped.
- `[Mods]` lives in `SecondSonPC.toml` only: `enabled = true`, `dir = "mods"`, `disabled = []`.
- Hook / patch calls work only inside `sspc_plugin_load`; afterwards they return `SSPC_E_TOO_LATE`.
- No `mods\` folder, `enabled = false`, or no mod with a plugin ⇒ no binding change, no per-frame work.
- Example plugins are **not** copied into `game\` / the release zip.
- Mods load only on the SecondSonPC loader path (`RunSspcLoader`); other paths log "mods are not loaded with this bootstrap".
- Design change from the spec (implementation detail, same behaviour): chaining is on top of existing entry jumps and commits are transactional, so the spec's "pass original_slot in built-ins" and "probe removal" are not needed. Task 7 updates the spec's text.

## Review Focus

1. A plugin that hooks a function a built-in already probes (camera integrator `0x14d6f0` with the mouse camera on): both run, the built-in still works → Task 4 test `ChainOnTopOfExistingJump`.
2. A plugin built for another game version (hash mismatch): that hook is refused, the plugin's load is failed and nothing of it is committed, the game starts → Task 4 test `HashMismatchRefused`, Task 5 test `FailedPluginCommitsNothing`.
3. A plugin that faults (access violation) inside `sspc_plugin_load`: it is unloaded, others load → Task 5 test `FaultingPluginIsSkipped`.
4. A register hook on a function with stack arguments (7+ integer args): `pre` sees and can change arguments, the original gets the right stack args, `post` sees the return → Task 3 test `SevenArgsWithPost`.
5. Malformed `mod.json` (bad JSON, wrong `game`, path escaping the folder in `plugin`, wrong `api`): that mod is skipped with a reason, others load → Task 2 tests.

---

### Task 1: Test target, log category, `[Mods]` config

**Files:**
- Create: `tests/mods/test_main.cpp` (tiny runner: `TEST(name)` registration macro, `CHECK(expr)`, exit code = failures)
- Modify: `CMakeLists.txt` (new `sspc_mods_core` static lib listing `src/mods/*.cpp` except `plugin_loader.cpp`, linked into `sspc_runtime`; new executable `sspc_mods_tests` from `tests/mods/*.cpp` + `sspc_mods_core`, linking `fmt::fmt` and `Zydis::Zydis`)
- Modify: `src/base/log.h` (add `Mods` to `Category` before `Count`) and the category name table in `src/base/log.cpp`
- Modify: `src/app/config.h` (`[Mods]` fields), `src/app/config.cpp` (parse), `game/SecondSonPC.toml` (documented `[Mods]` table)
- Modify: `src/app/product.h` (`inline constexpr const char* kModGameId = "iss";`)

**Interfaces:**
- Produces: `App::Config::mods_enabled` (bool, default true), `App::Config::mods_dir` (`std::filesystem::path`, resolved against the game folder, default `"mods"`), `App::Config::mods_disabled` (`std::vector<std::string>`); `Log::Category::Mods`; `kModGameId`; target `sspc_mods_tests` that runs every `TEST`.

- [ ] Step 1: Create branch `feature/plugin-loader`.
- [ ] Step 2: Add the runner and one `TEST(Runner_Smoke) { CHECK(1 + 1 == 2); }`; add the CMake targets.
- [ ] Step 3: Add the config fields; parse with `r.Bool("Mods","enabled",…)`, `r.String("Mods","dir",…)`, `r.Strings("Mods","disabled",…)`; resolve `dir` relative to `c.game_dir` like the other paths.
- [ ] Step 4: Build: `powershell -ExecutionPolicy Bypass -File build.ps1 -NoPackage` then `cmake --build build --target sspc_mods_tests` and run `build\bin\sspc_mods_tests.exe` (or wherever the target lands). Expected: build succeeds, `1 passed, 0 failed`.
- [ ] Step 5: Commit `Mods: test target, [Mods] config, log category`.

### Task 2: `mod.json` reader

**Files:**
- Create: `src/mods/mod_manifest.h`, `src/mods/mod_manifest.cpp`, `tests/mods/test_manifest.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace SecondSon::Mods {
  struct Manifest { std::string game, name, author, version; std::filesystem::path plugin; /* empty: none */ int api = 0; };
  /// `text`: mod.json's bytes; `folder`: the mod's folder. nullopt with `error` (one line, why) when it is refused.
  std::optional<Manifest> ParseManifest(std::string_view text, const std::filesystem::path& folder, std::string& error);
  }
  ```
  A minimal JSON reader inside the .cpp: one top-level object; string (with `\" \\ \/ \n \t \uXXXX` escapes), number, `true/false/null` values; nested objects/arrays are skipped (later layers add keys such as `image`, `karma_levels`). Unknown keys ignored.

- [ ] Step 1: Write tests:
  - `Manifest_Valid`: `{"game":"iss","name":"Laser Beam","author":"a","version":"0.1","plugin":"plugin.dll","api":1}` → fields equal; `plugin == folder / "plugin.dll"`.
  - `Manifest_NoPlugin`: no `plugin` key → ok, `plugin.empty()`.
  - `Manifest_WrongGame`: `"game":"inf2"` → nullopt, error contains `"iss"`.
  - `Manifest_PluginEscapes`: `"plugin":"..\\x.dll"` and `"plugin":"C:\\x.dll"` → nullopt.
  - `Manifest_WrongApi`: plugin present and `"api":2` (or missing) → nullopt, error contains `"api"`.
  - `Manifest_BadJson`: `{"game":"iss",` → nullopt.
  - `Manifest_NestedSkipped`: `{"game":"iss","name":"n","karma_levels":{"Hero":"x"},"api":1}` → ok.
  - `Manifest_MissingName`: no `name` → nullopt.
- [ ] Step 2: Run `sspc_mods_tests` — the new tests fail (unresolved / failing).
- [ ] Step 3: Implement `ParseManifest`. `plugin` must be relative, without `..` components, and stay inside `folder` after `lexically_normal`.
- [ ] Step 4: Run — all pass.
- [ ] Step 5: Commit `Mods: mod.json reader`.

### Task 3: SDK header and the register-hook stub

**Files:**
- Create: `sdk/include/sspc_plugin.h`, `src/mods/regs_stub.h`, `src/mods/regs_stub.cpp`, `tests/mods/test_regs_stub.cpp`

**Interfaces:**
- Produces `sdk/include/sspc_plugin.h` (C, `#pragma pack` default, `stdint.h`):
  ```c
  #define SSPC_API_VERSION_MAJOR 1
  #define SSPC_API_VERSION_MINOR 0
  #define SSPC_OK 0
  #define SSPC_E_TOO_LATE 1      /* hook/patch after sspc_plugin_load returned */
  #define SSPC_E_HASH 2          /* function bytes don't match (another game version) */
  #define SSPC_E_PROLOGUE 3      /* prologue not whole instructions / has branch or RIP-relative operand */
  #define SSPC_E_BAD_ARGUMENT 4
  #define SSPC_E_PATCH_MISMATCH 5
  #define SSPC_E_INTERNAL 6
  #define SSPC_CALL_ORIGINAL 0
  #define SSPC_SKIP_ORIGINAL 1
  enum { SSPC_LOG_DEBUG, SSPC_LOG_INFO, SSPC_LOG_WARNING, SSPC_LOG_ERROR };
  typedef struct SspcFunction { uint64_t rva; uint32_t size; uint32_t prologue; uint64_t fnv1a64; uint32_t stack_arg_bytes; uint32_t reserved; } SspcFunction;
  typedef struct SspcRegs {
      uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp, r8, r9, r10, r11, r12, r13, r14, r15;
      uint64_t xmm[8][2];   /* xmm0..xmm7, low 128 bits */
  } SspcRegs;             /* System V argument order: rdi, rsi, rdx, rcx, r8, r9, xmm0..7, then the stack at rsp+8 */
  typedef int (*SspcRegsCallback)(SspcRegs* regs, void* user);
  typedef struct SspcApi {
      uint32_t size, version;   /* version = major << 16 | minor */
      uint64_t (*game_base)(void);
      uint64_t (*game_size)(void);
      int (*verify)(const SspcFunction* f, char* error, size_t error_size);
      int (*hook_typed)(const SspcFunction* f, void* sysv_detour, void** original);
      int (*hook_regs)(const SspcFunction* f, SspcRegsCallback pre, SspcRegsCallback post, void* user);
      int (*replace)(const SspcFunction* f, void* sysv_target);
      int (*patch)(uint64_t rva, const void* expected, const void* bytes, size_t size);
      void (*log)(int level, const char* text);
      int (*on_frame)(void (*callback)(void* user), void* user);
      int (*key_down)(uint16_t sdl_scancode);
  } SspcApi;
  #define SSPC_PLUGIN_EXPORT __declspec(dllexport)
  /* The one export: 0 = loaded; anything else = unload me (nothing it asked for is applied). */
  typedef int (*SspcPluginLoad)(const SspcApi* api);
  #define SSPC_TYPED_HOOK __attribute__((sysv_abi))   /* clang only; typed hooks need clang-cl */
  ```
  `*original` (typed hooks) is written when the plugin's requests are committed, after `sspc_plugin_load` returns 0 — document that in the header.
- Produces `src/mods/regs_stub.h`:
  ```cpp
  namespace SecondSon::Mods {
  struct RegsHook { SspcRegsCallback pre; SspcRegsCallback post; void* user; u32 stack_arg_bytes; void* original; /* SysV callee */ };
  /// Executable code (SysV-callable) that runs `hook` around hook->original; `hook` must outlive it. nullptr + error on failure.
  void* BuildRegsStub(RegsHook* hook, std::string& error);
  }
  ```
  `original` is read through the `RegsHook*` at call time (so the chain can set it at commit).

  Stub behaviour (encoding is the implementer's; emit bytes or use xbyak, which the build already has): keep `rbp` frame; save all 16 GPRs and xmm0–7 into an `SspcRegs` on a 16-aligned stack area (`rsp` field = caller's `rsp` at entry, i.e. pointing at the return address); call `pre(regs, user)` with Win64 convention (rcx, rdx, 32-byte shadow space); reload every register from `SspcRegs`; on `SSPC_SKIP_ORIGINAL` return with `rax`/`xmm0` from `SspcRegs`; on `SSPC_CALL_ORIGINAL` with `post == nullptr` restore `rsp/rbp` and **tail-jump** to `original` (stack arguments untouched); with `post`, copy `stack_arg_bytes` from caller `rsp+8` to the new stack top, `call original`, store `rax`/`xmm0` into `SspcRegs`, call `post`, return with `rax`/`xmm0` from `SspcRegs`. Preserve `rbx, rbp, r12–r15` for the SysV caller. Pages: allocate RW, write, flip to RX, `FlushInstructionCache`.

- [ ] Step 1: Tests, using host functions declared `SSPC_SYSV_ABI` and called through the stub cast to a SysV function pointer:
  - `RegsStub_PassThrough`: original `s64 Add2(s64 a, s64 b) { return a + b; }`, `pre` returns CALL_ORIGINAL → `stub(2,3) == 5`, `pre` called once with `regs->rdi == 2 && regs->rsi == 3`.
  - `RegsStub_ChangeArgs`: `pre` sets `regs->rsi = 10` → `stub(2,3) == 12`.
  - `RegsStub_Skip`: `pre` sets `regs->rax = 99`, returns SKIP → `99`, original not called.
  - `RegsStub_Float`: original `double Scale(double x) { return x * 2; }`, `pre` reads `xmm[0]` as double `== 1.5` → result `3.0`.
  - `SevenArgsWithPost`: original `s64 Sum7(s64 a..g)` (g on the stack), `stack_arg_bytes = 8`, `post` reads `regs->rax == 28` and sets it to `100` → `stub(1..7) == 100`; without `post` (tail jump) `== 28`.
  - `RegsStub_CalleeSavedKept`: `pre` writes `0xdead` into `regs->rbx`, `rbp`, `r12`–`r15`; a SysV caller written with GNU inline asm loads known values into those registers, calls the stub, and returns whether they are unchanged → true. (Rule, documented in the header: edits to callee-saved registers are ignored; the stub restores its own saved copies before returning.)
- [ ] Step 2: Run — fail.
- [ ] Step 3: Implement `BuildRegsStub`.
- [ ] Step 4: Run — pass.
- [ ] Step 5: Commit `Mods: SDK header and register-hook stub`.

### Task 4: Hook chain (verify, prologue check, commit)

**Files:**
- Create: `src/mods/hook_chain.h`, `src/mods/hook_chain.cpp`, `tests/mods/test_hook_chain.cpp`
- Modify: `src/engine/guest_hooks.h/.cpp` — add read-only `bool HashGuestFunctionPristine(u64 module_base, const GuestFunction& f, u64& hash, std::string& error)` that hashes the pristine copy when one covers the function, else the live bytes with the first 14 bytes taken from `FindEntryProbe(entry)->replaced` (or, for an entry that is an `InstallJump` without a probe record, refuses with "replaced by a native function"). Never calls `RestoreRedZoneEntries`.
- Modify: `src/engine/guest_probe.cpp` — `g_probes` becomes `std::deque<ProbeRecord>` (no 32 limit; pointers stay valid).

**Interfaces:**
- Consumes: `RegsHook`, `BuildRegsStub` (Task 3); `InstallEntryProbe`, `FindEntryProbe`, `InstallJump`, `BuildTrampoline` (engine).
- Produces:
  ```cpp
  namespace SecondSon::Mods {
  /// A plugin's requests, validated when made, applied by Commit.
  class HookBatch {
  public:
      explicit HookBatch(u64 module_base);
      int Verify(const SspcFunction& f, std::string& error) const;              // SSPC_OK / SSPC_E_HASH / SSPC_E_BAD_ARGUMENT
      int AddTyped(const SspcFunction& f, void* detour, void** original, std::string& error);
      int AddRegs(const SspcFunction& f, SspcRegsCallback pre, SspcRegsCallback post, void* user, std::string& error);
      int AddReplace(const SspcFunction& f, void* target, std::string& error);
      int AddPatch(u64 rva, const void* expected, const void* bytes, size_t size, std::string& error);
      /// Applies every request in order; false + error if one fails (requests before it stay applied — they were
      /// all validated, so this means an OS failure; the loader logs it as fatal for that mod).
      bool Commit(std::string& error);
      size_t Size() const;
  };
  /// Prologue rules (Zydis): `size` bytes are whole instructions, none is a branch/call/ret, none has a RIP-relative operand.
  bool CheckPrologue(const u8* code, u32 size, std::string& error);
  }
  ```
  Commit per hook at entry `E = base + rva`:
  - entry not jumped yet: `InstallEntryProbe(base, {f, prologue}, target)` → trampoline is the original.
  - entry already starts with `FF 25 00 00 00 00` (an earlier probe / replacement / plugin hook): original = the 8-byte target at `E+6`; then `InstallJump(E, target)`.
  - typed: `target = detour`, `*original = previous`; regs: allocate a `RegsHook` (lives forever), `hook->original = previous`, `target = BuildRegsStub(hook)`; replace: `target`, no original.
  - patch: compare `expected` to the live bytes at commit time (refuse with SSPC_E_PATCH_MISMATCH), then write with `VirtualProtect`.
  - Validation at `Add*`: `prologue >= 14`, `prologue <= size`, `CheckPrologue` on the pristine bytes, hash via `HashGuestFunctionPristine`, `stack_arg_bytes % 8 == 0 && <= 256`.

- [ ] Step 1: Tests on a fake "module": a `VirtualAlloc` RWX buffer holding copied code of a real host SysV function (compile a small `SSPC_SYSV_ABI` function whose first ≥14 bytes are position-independent — or hand-assemble one: `push rbp; mov rbp,rsp; push rbx; push r12; push r13; push r14; mov rax,rdi; add rax,rsi; pop…; ret` padded so the 14-byte prologue is whole instructions), base = buffer start:
  - `CheckPrologue_RejectsBranch` (`E8 rel32` in range), `CheckPrologue_RejectsRipRelative` (`48 8B 05 …`), `CheckPrologue_RejectsSplitInstruction` (size cuts an instruction), `CheckPrologue_Accepts` (the fake function, 14+).
  - `HashMismatchRefused`: wrong `fnv1a64` → `AddTyped` returns `SSPC_E_HASH`, `Size() == 0`.
  - `TypedHookCommits`: detour adds 100 to the original's result → after `Commit`, calling the fake function returns `a+b+100`; before `Commit`, `*original == nullptr`.
  - `ChainOnTopOfExistingJump`: hook once (typed +100), commit; second batch on the same function (regs `pre` sets `rdi += 1`), commit → result `a+1+b+100`; the second batch's hash check still passes (it used the probe record's `replaced` bytes).
  - `PatchMismatchRefused`: expected bytes differ → `SSPC_E_PATCH_MISMATCH` at commit.
- [ ] Step 2: Run — fail.
- [ ] Step 3: Implement; deque change in `guest_probe.cpp`.
- [ ] Step 4: Run — pass.
- [ ] Step 5: Commit `Mods: hook chain with transactional commit`.

### Task 5: Plugin loader

**Files:**
- Create: `src/mods/plugin_loader.h`, `src/mods/plugin_loader.cpp` (in `sspc_runtime`), `tests/mods/test_plugin_loader.cpp`, `tests/mods/plugins/ok_plugin.c`, `tests/mods/plugins/fail_plugin.c`, `tests/mods/plugins/fault_plugin.c` (built as test DLLs by CMake)
- Modify: `src/bridge/shadps4/bootstrap.cpp` — in the SecondSonPC-loader path: `Mods::Scan(cfg)` before the bindings are applied to the eboot (before `LoadModule`), `Mods::WrapFlipImports(bindings)` when `Scan` found ≥1 plugin, and `Mods::LoadPlugins(base)` right after `NativeEngine::InstallFromEnvironment(...)` and before `linker.Execute`. The other bootstrap paths log once: `mods are not loaded with this bootstrap`.

**Interfaces:**
- Consumes: `ParseManifest` (Task 2), `HookBatch` (Task 4), config fields (Task 1).
- Produces:
  ```cpp
  namespace SecondSon::Mods {
  struct FoundMod { std::filesystem::path folder; Manifest manifest; };
  /// Reads <mods_dir>: folders in name order (case-insensitive), skips junctions/symlinks, files > 1 MB, `disabled`.
  std::vector<FoundMod> Scan(const std::filesystem::path& mods_dir, const std::vector<std::string>& disabled);
  /// Remembers Scan's result for LoadPlugins (bootstrap calls this form).
  void Scan(const App::Config& cfg);
  /// Swaps the eboot's sceGnmSubmitAndFlipCommandBuffers / …ForWorkload bindings (NIDs xbxNatawohc, Ga6r7H6Y0RI)
  /// for SysV wrappers that run the on_frame callbacks, then call the original implementation.
  void WrapFlipImports(/* the bindings collection bootstrap.cpp builds */);
  /// Loads each plugin: LoadLibraryExW(LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS),
  /// GetProcAddress("sspc_plugin_load"), call under __try/__except; 0 ⇒ HookBatch::Commit, else FreeLibrary.
  /// Logs one summary line: "mods: N found, N loaded, N refused, N hooks".
  struct LoadSummary { u32 found, loaded, refused, hooks; };
  LoadSummary LoadPlugins(u64 eboot_base, u64 eboot_size, const std::vector<FoundMod>& mods);
  void LoadPlugins(u64 eboot_base); // bootstrap form (uses Scan's result)
  }
  ```
  The `SspcApi` given to each plugin routes to that plugin's `HookBatch`; a thread-local "current plugin" pointer is set during `sspc_plugin_load` and cleared after, so later calls return `SSPC_E_TOO_LATE`. `log` prefixes `[<mod name>]` under `Log::Category::Mods`. `on_frame` callbacks are collected per plugin and only added to the global list on commit. `key_down` → `SDL_GetKeyboardState`, out-of-range scancode → 0 (`SDL` is reachable from `sspc_runtime`; if not, route through `Input` the same way `keyboard_mouse.cpp` does).

- [ ] Step 1: Tests (fake module from Task 4's helper; plugins built from `tests/mods/plugins/*.c` and copied by CMake into `<build>/tests/mods/<Name>/plugin.dll` with a `mod.json`):
  - `Scan_OrderAndDisabled`: folders `b`, `A`, `c` with valid manifests, `disabled = {"c"}` → names `A`, `b`.
  - `Scan_SkipsOversizeManifest`: a 1 MB + 1 byte `mod.json` → skipped.
  - `OkPluginLoads`: `ok_plugin` hooks the fake function (typed, +100) → summary `{1,1,0,1}`, result `a+b+100`.
  - `FailedPluginCommitsNothing`: `fail_plugin` requests a hook then returns 1 → `{1,0,1,0}`, fake function unchanged, DLL unloaded (`GetModuleHandleW` null).
  - `FaultingPluginIsSkipped`: `fault_plugin` writes to address 0 in `sspc_plugin_load`; with `ok_plugin` also present → `{2,1,1,1}`.
  - `TooLateAfterLoad`: `ok_plugin` saves the api pointer and exports `try_hook_later()`; calling it after load returns `SSPC_E_TOO_LATE`.
- [ ] Step 2: Run — fail.
- [ ] Step 3: Implement; wire into `bootstrap.cpp`.
- [ ] Step 4: Run tests — pass. Build the whole game: `build.ps1 -NoPackage` — succeeds.
- [ ] Step 5: Commit `Mods: plugin loader wired into the SecondSonPC loader`.

### Task 6: Example plugins and SDK guide

**Files:**
- Create: `sdk/examples/hello_hooks/hello_hooks.c`, `sdk/examples/hello_hooks/mod.json`, `sdk/examples/laser_beam/laser_beam.c`, `sdk/examples/laser_beam/mod.json`, `sdk/README.md`
- Modify: `CMakeLists.txt` (targets `sspc_example_hello_hooks`, `sspc_example_laser_beam` → `build/sdk/mods/<Name>/plugin.dll` + `mod.json`; **not** copied by `build.ps1` into `dist`)

**Interfaces:**
- Consumes: `sspc_plugin.h` (Task 3).
- hello_hooks: `SspcFunction kIntegrate = {0x14d6f0, 0x593, 17, 0x724cebb9e1f76f99ull, 0, 0}`; a typed hook (`SSPC_TYPED_HOOK` detour that counts calls and forwards all arguments — the integrator's 8 arguments are pointers/floats in registers per `mouse_camera.cpp:288-294`; declare it as `(void*, void*, void*, void*, float*, float*, float, float)` and verify against that comment) and a register hook (`pre` counts, returns CALL_ORIGINAL); `on_frame` logs `hello_hooks: typed N, regs N calls in the last second` once a second.
- laser_beam: a table `static const SspcFunction kPowerFunctions[] = { /* filled by the power-system research */ };`; with zero entries it logs `laser_beam: power-system addresses not set (see sdk/README.md)` and returns 0.
- `sdk/README.md`: folder layout, `mod.json` fields, building a plugin with clang-cl (typed hooks) or any compiler (register hooks), the hash/prologue rules and how to compute `fnv1a64` (FNV-1a 64 over the function's bytes in `eboot.bin`), the "hooks only during load / `*original` set after load" rule, chaining order (newest first, before built-ins), and that mods need the default SecondSonPC loader.

- [ ] Step 1: Write both examples and the guide; add CMake targets.
- [ ] Step 2: Build both targets — DLLs and `mod.json` appear under `build/sdk/mods/`.
- [ ] Step 3: Commit `Mods: example plugins and SDK guide`.

### Task 7: Install into the fresh game folder and verify in the game

**Files:**
- Modify: `docs/superpowers/specs/2026-12-05-plugin-loader-design.md` (chaining on top + transactional commit replace the original_slot / probe-removal text)
- Modify: `README.md` (a short "Mods (code plugins)" section linking `sdk/README.md`)

- [ ] Step 1: `build.ps1` (with package). Copy `dist\SecondSonPC\*` into `C:\Games\Infamous PC Ports\dev\inFAMOUS Second Son Remastered` (check `eboot.bin` is there first; never touch the game's own files).
- [ ] Step 2: Run with no `mods\` folder via `play.cmd`; reach gameplay; quit. Expected log: no `Mods` lines except `mods: no mods folder` at Info; no flip wrap.
- [ ] Step 3: Copy `build\sdk\mods\Hello Hooks` into the game's `mods\`. Run, move the camera in gameplay, quit. Expected in `logs\SecondSonPC.log`: `mods: 1 found, 1 loaded, 0 refused, 2 hooks`, then `[Hello Hooks] hello_hooks: typed N, regs N` with N > 0 and equal, once a second; the mouse camera still works.
- [ ] Step 4: Add `Laser Beam` too. Expected: `mods: 2 found, 2 loaded, 0 refused, 2 hooks` and the "addresses not set" line.
- [ ] Step 5: Set `disabled = ["Hello Hooks"]` in the installed `SecondSonPC.toml`; expected `1 found` (Laser Beam only). Restore.
- [ ] Step 6: Update the spec and README; commit `Mods: docs`.
