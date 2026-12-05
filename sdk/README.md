# SecondSonPC mod SDK

Code plugins for SecondSonPC: Windows x64 DLLs that hook the game's own code. The API is the C header
[`include/sspc_plugin.h`](include/sspc_plugin.h); two examples are in [`examples/`](examples).

Mods load only with SecondSonPC's default loader. With `--loader shadps4` the log says
`mods: not loaded with the shadPS4 loader` and nothing is loaded.

## Folder layout

```
<game folder>\
  SecondSonPC.exe
  SecondSonPC.toml
  mods\
    Hello Hooks\
      mod.json
      plugin.dll
    Laser Beam\
      mod.json
      plugin.dll
```

Each folder in `mods\` is one mod. Mods load in folder-name order (case-insensitive). The `[Mods]` table in
`SecondSonPC.toml` controls them:

```toml
[Mods]
enabled = true       # false: no mod is looked at
dir = "mods"         # relative to the game folder, or an absolute path
disabled = ["Laser Beam"]   # folder names to skip
```

Folders that are junctions or symbolic links are skipped, and so is a `mod.json` over 1 MB.

## mod.json

```json
{
    "name": "Hello Hooks",
    "version": "1.0",
    "author": "you",
    "description": "What it does.",
    "game": "iss",
    "plugin": "plugin.dll",
    "api": 1
}
```

| field | |
|---|---|
| `name` | required; the prefix of the mod's log lines |
| `game` | required; must be `"iss"` |
| `plugin` | optional; a DLL path relative to the mod's folder, which cannot leave the folder. Without it the mod is data only |
| `api` | required when `plugin` is given; must be `1` |
| `version`, `author`, `description` | optional text |

Other keys are ignored.

## Writing a plugin

A plugin exports one function:

```c
#include <sspc_plugin.h>

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    api->log(SSPC_LOG_INFO, "hello");
    return 0; /* 0: stay loaded; anything else: unloaded, nothing it asked for is applied */
}
```

`sspc_plugin_load` runs once, after the game's code is loaded and before the game starts.

- **Hooks, patches and frame callbacks can only be requested inside `sspc_plugin_load`.** A request made later
  returns `SSPC_E_TOO_LATE`.
- **Requests are applied together, and only if `sspc_plugin_load` returns 0.** Each request is checked when it is
  made. A plugin that returns non-zero, or crashes while loading (the crash is caught and logged), leaves the game
  unchanged. So a typed hook's `*original` is written after `sspc_plugin_load` returns, not during the call.
- `log` and `key_down` can be called at any time, from any thread. Frame callbacks run once per frame on the game's
  render thread.

### Two hook styles

- **Typed hook** (`hook_typed`, clang or clang-cl only). The detour has the game function's own signature and the
  System V ABI the game's code uses: mark it, and the pointer to the original, with `SSPC_TYPED_HOOK`.
  See `examples/hello_hooks`.
- **Register hook** (`hook_regs`, any compiler). `pre(SspcRegs*, user)` runs before the function. It can change
  the argument registers, or return `SSPC_SKIP_ORIGINAL` to return at once with `rax` and `xmm0` from `SspcRegs`.
  An optional `post` runs after the function and sees its return registers.
  - With a `post` callback, set `stack_arg_bytes` to the bytes of arguments the function takes on the stack, so they
    can be passed to the original.
  - Changes to `r11` and to the callee-saved registers (`rbx`, `rbp`, `rsp`, `r12`–`r15`) are ignored.
- `replace` puts your own System V function in place of the game's. `patch` writes bytes, but only where the bytes
  already there are the ones you expected.

### Pinning game functions

Every game function a plugin touches is described by an `SspcFunction`:

```c
static const SspcFunction kIntegrate = {
    0x14d6f0,               /* rva: address relative to the eboot's base */
    0x593,                  /* size in bytes, entry to the end of the body */
    17,                     /* prologue: bytes moved to the trampoline */
    0x724cebb9e1f76f99ull,  /* FNV-1a 64 of those `size` bytes in eboot.bin */
    0,                      /* stack_arg_bytes: register hooks with a post callback */
    0,
};
```

**The hash.** The hash is FNV-1a 64 over the function's `size` bytes as `eboot.bin` has them:

- start from `0xcbf29ce484222325`;
- for each byte, `h ^= byte; h *= 0x100000001b3`.

Hash the bytes of the decrypted, loaded eboot: the module at the base plus the rva. With another game version
(another eboot) the hash differs: requests fail with `SSPC_E_HASH`. Call `api->verify` first, log the reason and
return non-zero.

A load is all or nothing: if any hook or patch request is refused, the plugin is not loaded even when it returns 0,
and nothing it asked for is applied. For an optional hook, check it with `api->verify` (which never fails the load)
and ask for it only when that returns 0.

`on_frame` callbacks run on the game's flip thread with no fault guard: a crash there ends the game.

**The prologue** is the number of bytes from the function's entry that are copied to a trampoline. It must:

- be whole instructions covering at least 14 bytes (at most 32);
- contain no branch, call or return, and no RIP-relative operand;
- not be the target of any branch in the game.

The loader checks the first two rules (`SSPC_E_PROLOGUE`). The third one is yours to check in a disassembler.

### Several hooks on one function

Hooks on the same function stack, and the newest one runs first:

- Plugins load after SecondSonPC's own hooks (the mouse camera, the game fixes and others), so a plugin's hook runs
  before them.
- Its original is the previous hook, or the game's function if nothing else hooked it.
- A function SecondSonPC *replaced* with a native one (not hooked) has no original to hook, and requests on it fail
  with `SSPC_E_HASH`.

## Building

With clang-cl (needed for typed hooks), from a Visual Studio x64 developer prompt:

```
clang-cl /LD /O2 /I <repo>\sdk\include hello_hooks.c /Fe:plugin.dll
```

Register hooks need only a C compiler that makes Windows x64 DLLs; MSVC's `cl /LD` works too.

Inside this repository, the example targets `sspc_example_hello_hooks` and `sspc_example_laser_beam` build to
`build\sdk\mods\<Mod>\plugin.dll` with `mod.json` beside them. They are not part of the game package: copy the
folder into `<game>\mods\` to try one.

## The log

Everything goes to `SecondSonPC.log` under `[Mods]`:

```
[Mods] mods: Hello Hooks 1.0 by SecondSonPC: loaded, 2 hook(s), 1 frame callback(s)
[Mods] mods: 2 found, 2 loaded, 0 refused, 2 hooks
[Mods] [Hello Hooks] hello_hooks: typed 60, regs 60 calls in the last second
```

A refused request logs why: the hash, the prologue, or the patch's bytes.
