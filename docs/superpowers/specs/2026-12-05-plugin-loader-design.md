# Mod loader, layer 1: native code plugins — design

Date: 2026-12-05 · Status: draft for approval

## Intent

SecondSonPC has no way for anyone outside the project to change the game. The goal is a mod loader that grows to cover
everything from texture packs to custom content, **custom powers** and **custom scripted missions**. The inFAMOUS 2
port (github.com/SamiEnazi/infamous2-port, `engine/docs/MODS.md`) has a data-only loader (whole `.xpps` files, texture
and byte patches inside packs, `mod.json`, an in-game F2 › Mods menu); it has no code mods.

Powers and missions are code, so the first layer built is **native code plugins**: DLLs that hook the game's own
functions. The cut powers still in the game's power list (`POWERK_LaserBeam`, `HealOther`, `PassiveShield`,
`TvSummonAngel`, `DrainObject`, … — `cut-content/README.md` § Powers) are the placeholder target that proves the layer.

Later layers, not in this design but which the folder layout below must leave room for: file / pack replacement
(`/app0` overlay in `src/runtime/filesystem`), texture replacement by content hash in the GPU backend, shader
replacement, an in-game / launcher mods list.

## Goals

1. A `mods\` folder where each mod is a folder with a `mod.json`; a mod may carry a `plugin.dll`.
2. A C plugin API (one header, `sdk/include/sspc_plugin.h`) that lets a plugin, before the game starts:
   - verify a game function by address, size and hash (the existing `GuestFunction` pinning);
   - **typed hooks**: put a host function with the game's (System V) calling convention in front of a game function
     and call the original through a trampoline (built on `InstallEntryProbe`, `src/engine/guest_probe.h`);
   - **register hooks**: get a callback with the standard Windows x64 convention and a register snapshot, so a
     plugin built with MSVC, Rust or Zig can hook without `sysv_abi`;
   - replace a game function outright (`InstallJump`);
   - patch bytes with an expected-bytes check;
   - and at any time: get the eboot's base, log to `SecondSonPC.log`, get a per-frame callback, read keyboard state.
3. An example plugin that builds from the repo, and a `LaserBeam` placeholder plugin wired up to receive the power
   system's addresses once they are found.
4. A short modder's guide (`sdk/README.md`).

## Non-goals (this layer)

- Finding the power or mission code in the eboot. That is a separate research step (Ghidra on the user's
  `eboot.bin`); its output is a list of `GuestFunction`s and data offsets the LaserBeam plugin fills in.
- File / texture / shader mods, Lua or any scripting, a mods UI in the launcher or the game menu.
- Hooks installed after the game has started.
- Sandboxing plugins.

## Anti-goals (a failure even if it works)

- A plugin built for another game version silently patching the wrong code. Every hook is hash-pinned; a mismatch
  refuses that hook, logs why, and the game still starts.
- A broken plugin stopping the game from starting. A plugin whose load function fails or throws is unloaded and logged;
  the others still load.
- Any cost to players without mods: no `mods\` folder (or `[Mods] enabled = false`) means no extra work at start and
  none per frame.
- Changing behaviour of the built-in engine hooks (mouse camera, game fixes, render installs).

## Constraints found in the code

- The game's code calls the host with the System V ABI; SecondSonPC is clang-cl only (`CMakeLists.txt:8`,
  `SSPC_SYSV_ABI` in `src/base/abi.h`). Typed hooks therefore need clang-cl in the plugin too; register hooks do not.
- Hooks may only be written while no guest thread runs: the window in `src/bridge/shadps4/bootstrap.cpp` after the
  eboot is loaded (line ~882, the `Engine::*::Install` calls) and before it starts. Plugins load at the **end** of that
  list, after every built-in install.
- An entry probe moves whole instructions covering the first 14 bytes to a trampoline; they must have no branch and no
  RIP-relative operand, and nothing may branch into them. The built-in probes check this in Ghidra and pin it with the
  function hash. A plugin supplies the prologue length; the loader decodes it with Zydis (already linked, used by
  `src/native_engine/guest_code_clone.cpp`) and refuses a prologue that isn't whole instructions, contains a branch or
  a RIP-relative operand. "Nothing branches into it" stays the plugin author's check, pinned by the hash.
- A function may already be probed by a built-in install (e.g. the camera integrator `0x14d6f0`,
  `src/engine/mouse_camera.cpp:294`). Chaining below a probe needs its `original_slot`, which the built-ins do not pass
  today (`mouse_camera.cpp:410`; `native_function_registry.cpp:193` refuses such a probe). The plan passes each
  built-in's own original variable as its slot (what the probe calls does not change), and the plugin loader keeps its
  own chain per function so several plugin hooks stack: the newest runs first, each one's "original" is the next.
- `src/engine/guest_probe.cpp` records at most 32 probes (`kMaxProbes`) and silently stops recording after that, and
  nothing removes a probe. The plan makes the record list grow and adds removal (entry bytes restored; used when a
  plugin's load fails).
- The hook window exists only with SecondSonPC's own loader (the default, `RunSspcLoader`); with the older bootstrap
  paths (`--stock-bootstrap`) mods are not loaded, and the log says so.
- The game's tests are not in this tree (`CMakeLists.txt:370`); verification is a build plus a run with an example
  plugin, read from the log.

## Approaches considered

| | Approach | Verdict |
|---|---|---|
| A | Native DLL plugins with a C API (typed + register hooks) | **Chosen.** Full reach for powers and missions; reuses the hash-pinned probe machinery. |
| B | Lua (or other) scripting | Later, on top of A. Every game object would have to be bound by hand, and it is slow in hot code. |
| C | Data-only byte-patch files | Rejected: cannot express powers or missions. |

Within A the user chose **both hook styles**: typed hooks for clang-cl plugins, register hooks for any compiler.

## Design

### Folder and manifest

```
<game folder>\mods\
  Laser Beam\
    mod.json
    plugin.dll
  Hello Hooks\
    mod.json
    plugin.dll
```

`mod.json` keeps the inFAMOUS 2 Mod Manager's fields so a later file layer can share it:

```json
{
  "game": "iss",
  "name": "Laser Beam",
  "author": "...",
  "version": "0.1",
  "plugin": "plugin.dll",
  "api": 1
}
```

- `game` must be `"iss"`, a constant next to the window title in `src/app/product.h` (First Light lives in its own
  repository; its id would be `"isfl"`, set there).
- `plugin` is optional (a data-only mod in a later layer has none); a path inside the mod folder only.
- `api` is the plugin API's major version the mod was built for; a different major is refused with a log line.
- Load order: by folder name, case-insensitive. Mods do not depend on each other in this layer.

### Configuration

A new `[Mods]` table in `SecondSonPC.toml` only (the config rejects unknown keys, so it is added to the parser in
`src/app/config.cpp`). The user `settings.toml` is not used: it only stores settings of the in-game settings registry,
which has no list type and would show every key as a menu row.

```toml
[Mods]
enabled = true          # false: the mods folder is not read
dir = "mods"            # relative to the game folder
disabled = []           # folder names of mods not to load
```

### API (C, versioned, append-only)

`sdk/include/sspc_plugin.h`, plain C so any language can bind it. A plugin exports one function:

```c
SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api); // 0 = loaded; anything else = unload me
```

`SspcApi` starts with `u32 size, u32 version` and only grows at the end. Its members (names indicative):

- `game_base()`, `game_size()`;
- `verify(const SspcFunction* f, char* err, size_t n)` — `SspcFunction { u64 rva; u32 size; u64 fnv1a64; u32 prologue;
  u32 stack_arg_bytes; }`. `verify` is **load-time and read-only**: a new check that hashes the stored pristine copy
  of the code (`AddPristineCode`), not `VerifyGuestFunction`, which also restores red-zone entries the CPU patcher
  redirected (`Cpu::RestoreRedZoneEntries`) and so writes code. The hook calls do that restore themselves, as the
  built-ins do;
- `hook_typed(const SspcFunction*, void* sysv_detour, void** original)`;
- `hook_regs(const SspcFunction*, SspcRegsCallback pre, SspcRegsCallback post, void* user)` where the callback gets
  `SspcRegs*` (rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp, r8–r15, xmm0–xmm7, and the six integer argument registers in
  System V order for convenience) and returns `SSPC_CALL_ORIGINAL` or `SSPC_SKIP_ORIGINAL` (return value taken from
  `rax` / `xmm0`); `post` sees the original's return registers. `pre` works on any function; `post` needs
  `stack_arg_bytes` (the bytes of arguments the function takes on the stack, 0 for register-only functions), which the
  stub copies when it calls the original;
- `replace(const SspcFunction*, void* sysv_target)`;
- `patch(u64 rva, const void* expected, const void* bytes, size_t n)`;
- `log(int level, const char* text)` — written under a new `Mods` log category, prefixed with the mod's name;
- `on_frame(void (*cb)(void* user), void* user)` — once per game frame;
- `key_down(u16 sdl_scancode)`.

The hook calls (`verify` excepted) work only inside `sspc_plugin_load`; afterwards they return an error. Every call
returns 0 on success or an error code, with the reason also logged.

### Register-hook stub

Per hook, the loader writes a small stub into executable memory it owns: the probe's target. It saves all integer
registers and xmm0–7 into an `SspcRegs` on the stack, aligns the stack, calls `pre` with the Windows x64 convention,
reloads the (possibly changed) registers, then either jumps into the trampoline (call original, then `post` on the
way out) or returns with `rax` / `xmm0` from `SspcRegs`. Implemented in assembly or emitted bytes; not with
`sysv_abi` C++, so the plugin's compiler never matters.

### Loading sequence

1. After the built-in installs in `bootstrap.cpp`, `Mods::LoadPlugins(eboot_base, cfg)` (new `src/mods/`).
2. Scan `<game>\<dir>`; read and validate each `mod.json` (size cap 1 MB; skip junctions / symlinks, as the
   inFAMOUS 2 port does); skip `disabled`.
3. `LoadLibraryExW` the DLL with `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`; find
   `sspc_plugin_load`; call it inside a SEH guard.
4. If it returns non-zero or faults: undo that plugin's hooks and patches (entry bytes restored from the probe
   record), `FreeLibrary`, log. Other plugins go on.
5. Close the hook window; log a summary: mods found, loaded, refused (with reasons), hooks installed.

### Example plugins (built by CMake into the SDK, **not** shipped in `game\mods\`: players get no mods by default)

- `sdk/examples/hello_hooks`: a typed hook and a register hook on a function the repo already pins (the camera
  integrator `0x14d6f0`, hash `0x724cebb9e1f76f99`, prologue 17, all arguments in registers), counting calls and
  logging once a second from `on_frame`. Two hooks on one function also exercise stacking and, with the default mouse
  camera on, chaining below a built-in. This is what verification runs, copied by hand into `mods\`.
- `sdk/examples/laser_beam`: the placeholder. Built and loadable, with its `SspcFunction` table empty and documented;
  with an empty table it logs "power-system addresses not set" and returns 0. Filled in by the research step.

## What is left to the builder

- Exact struct layouts and names in the header, error codes, the stub's encoding.
- Where `on_frame` fires: one point both GPU backends share (the game's SubmitFlip path in
  `src/runtime/gpu/gnm/gnm_driver.cpp` serves the native backend; the bridge backend needs an equivalent).
- Where `key_down` reads from (SDL keyboard state is safe from any thread).
- How chaining below an existing built-in probe is done with `original_slot`.
- Packaging the SDK in the release zip.

## Calls made by Claude (check these)

- `game` id `"iss"`; config lives in a `[Mods]` table of `SecondSonPC.toml` only; mods load in folder-name order.
- Examples are SDK-only, not shipped enabled to players.
- `verify` is load-time and read-only; `post` hooks need `stack_arg_bytes`, in the header from version 1.
- Built-in probes get an original slot so plugins can chain below them (no behaviour change for the built-ins); the
  probe record list grows and probes can be removed.
- No launcher / in-game mods list in this layer; `disabled` in the TOML is the only switch.
- Hooks only before the game starts.
- The camera integrator is the example's hook target because it is the one already pinned and documented in the repo.
