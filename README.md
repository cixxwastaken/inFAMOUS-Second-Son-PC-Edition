# inFAMOUS: Second Son — PC Edition, modding fork

**Mods for inFAMOUS: Second Son on PC: a mod loader, an SDK, and work toward custom powers.**

This fork builds on **[inFAMOUS: Second Son — PC Edition](https://github.com/kam0n4ik/inFAMOUS-Second-Son-PC-Edition)**
by kam0n4ik, which runs the original PlayStation 4 game on Windows with its own runtime (SecondSonPC): no CPU
emulation, its own Vulkan renderer, a launcher, PC settings and keyboard / mouse support. Everything about the port
itself (how it works, its settings, benchmarks, known issues and roadmap) is documented there.

What this fork adds:

- **A mod loader.** Code mods (`plugin.dll`) that hook the game's own functions, pinned so that a mod made for other
  code is refused instead of crashing the game.
- **An SDK** for writing them, with examples and tests.
- **Research tools and findings** on the game's power system, toward reviving cut powers and adding new power types.

Where it is going: **[ROADMAP.md](ROADMAP.md)**.

<p align="center">
  <img src=".github/readme/pc-edition-banner.png" alt="inFAMOUS: Second Son — PC Edition" width="100%">
</p>

## Installation

**This project does not distribute the game, its executable, assets or any copyrighted content.** You need your own,
legally obtained copy of inFAMOUS: Second Son and must prepare its files yourself.

1. **The game's folder.** A decrypted dump of your copy of **CUSA00004** with **update 01.07** applied: one folder
   with `eboot.bin`, `sce_module`, `sce_sys` and `art` (about 30 GB). The European release is the one tested.
2. **SecondSonPC.** [Build it](#building-from-source) and copy `dist\SecondSonPC\` **into the game's folder**, next to
   `eboot.bin`. None of the game's files are replaced.
3. **The Visual C++ runtime:** the [Microsoft Visual C++ 2015–2022 Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe).
4. **Start `SecondSonPC.exe`** and press **Play** in the launcher. The first start prepares the game's shaders once
   (several minutes).
5. **Mods:** put each mod's folder into `mods\` in the game's folder (create it if missing).

Saves are in `userdata\` (backed up before every start by the launcher and `play.cmd`); the log is
`logs\SecondSonPC.log`.

## Requirements

| | Required |
|---|---|
| OS | Windows 10 or 11, 64-bit |
| CPU | x86-64 with AVX, F16C, BMI1, LZCNT, MOVBE: any AMD Ryzen, or an Intel Core of the 4th generation or later |
| GPU | Vulkan 1.3 (tested: NVIDIA GeForce RTX 2060 6 GB) |
| RAM | 32 GB tested; keep the Windows page file on |
| Disk | the game (~30 GB) + about 1.6 GB for the shader cache |

## Mods

Each mod is a folder in `mods\` next to `SecondSonPC.exe`, with a `mod.json` and, for a code mod, a `plugin.dll` that
runs inside the game: **install only mods you trust.**

- Mods load in folder-name order, after the port's own engine hooks and before the game starts.
- Every hook is pinned to the bytes of the function it changes (its address, size and hash). A mod built for other
  code is refused with a line in the log, and the game still starts.
- A mod loads whole or not at all: if any of its requests is refused, none of them is applied.
- `[Mods]` in `SecondSonPC.toml` turns the loader off (`enabled = false`) or skips mods by folder name
  (`disabled = ["Mod Name"]`). The launcher's **Mods** page has a switch for each mod and one for all, shows what each
  did in the last run, and writes the same keys to `%LOCALAPPDATA%\SecondSonPC\settings.toml`, which wins.
- Mods load only with SecondSonPC's own loader (the default, not `--loader shadps4`). Without a `mods\` folder
  nothing extra runs.
- `mod.json` must be plain UTF-8 **without a byte-order mark**, or the mod is skipped.

```json
{
    "name": "Power Logger",
    "version": "0.2",
    "author": "SecondSonPC",
    "description": "Research: logs every power the game sets up (slot, name, arguments). Changes nothing.",
    "game": "iss",
    "plugin": "plugin.dll",
    "api": 1
}
```

### Writing a mod

The C API (`sdk/include/sspc_plugin.h`), the two hook styles (typed System V hooks and register hooks), pinning and
the build are in **[sdk/README.md](sdk/README.md)**. The examples build with the project into `build\sdk\mods\`:

| Example | Mod | What it does |
|---|---|---|
| `sdk/examples/hello_hooks` | Hello Hooks | both hook styles on the follow camera's per-frame function, and a frame callback that logs how often each ran |
| `sdk/examples/power_logger` | Power Logger | logs every power the game sets up (slot, name, role, arguments) and the shield's values; changes nothing |
| `sdk/examples/laser_beam_test` | LaserBeamTest | experiment: creates the cut power LaserBeam in neon's missile role, with LaserHeavy's settings |
| `sdk/examples/skip_splash` | Skip Splash | skips the start-up splash movie |
| `sdk/examples/set_probe` | Set Probe | research: logs every power set switch, the current set and the unlocked sets; changes nothing |
| `sdk/examples/effect_probe` | Effect Probe | experiment: gives neon's bolt smoke's bolt's data record and script (choice in `effect_probe.txt`; 0 changes nothing) |
| `sdk/examples/laser_beam` | Laser Beam | placeholder for a full LaserBeam mod |

### Research tools

`tools/ghidra/` holds the tools used to map the game's code: `self_to_elf.py` (turns the decrypted `eboot.bin` into an
ELF that Ghidra reads) and Ghidra export scripts (`ExportFunctions.java` exports chosen functions, their callers,
callees or a range, with the pins a mod needs). **[tools/ghidra/README.md](tools/ghidra/README.md)** has the commands
and everything found so far: the power system, the cut powers, `CLaserBeam`, the shield.

## Building from source

| Tool | Version |
|---|---|
| Git | any recent (`build.ps1` clones shadPS4 with its submodules, ~4 GB) |
| Visual Studio 2022+ or Build Tools | *Desktop development with C++*, a Windows 11 SDK; brings CMake and Ninja |
| LLVM | 20 or later (`clang-cl`, `lld-link`; MSVC's `cl.exe` is not supported) |
| Disk | ~8 GB |

```powershell
git clone https://github.com/cixxwastaken/inFAMOUS-Second-Son-PC-Edition.git
cd inFAMOUS-Second-Son-PC-Edition
powershell -ExecutionPolicy Bypass -File build.ps1
```

`build.ps1` clones shadPS4 at its pinned commit (the configure step applies the patches in `patches\shadps4`), sets up
the compiler environment, builds `build\bin\SecondSonPC.exe` and packs `dist\SecondSonPC\` and
`dist\SecondSonPC-win64.zip`. Options: `-Config RelWithDebInfo|Release|Debug`, `-Fresh`, `-NoPackage`. DLSS / FSR need
the vendors' SDKs in `third_party\upscalers` (see the original project's README); without them the build works without
upscaling.

## Cut content

**[Cut content →](cut-content/README.md)** ⚠️ *Story spoilers.* What the retail game still carries from its
development, documented by the original project.

## Legal notice

This is an independent, unofficial project and is not affiliated with, endorsed by, or sponsored by Sony Interactive
Entertainment or Sucker Punch Productions. inFAMOUS and inFAMOUS: Second Son are trademarks and/or copyrighted works of
their respective owners. Apart from the short research clips in `cut-content\` (unused voice lines and videos,
documented there), no original game content is distributed by this repository; users must supply their own legally
obtained game files.

Third-party components remain under their own licences. These include shadPS4 (GPL-2.0) and its libraries; the NVIDIA
DLSS SDK, Streamline and Reflex; and the AMD FidelityFX SDK, whose licence texts are in `licenses\` of the release
package. The Roboto fonts are under the OFL / Apache 2.0.

## Acknowledgements

- kam0n4ik and **[inFAMOUS: Second Son — PC Edition](https://github.com/kam0n4ik/inFAMOUS-Second-Son-PC-Edition)**,
  the port this fork is built on.
- The shadPS4 project, whose emulator core the port started from and still builds on.
- The axylpup shadPS4 fork for Second Son, and the BBPort (Bloodborne PC) and uncharted_pc projects.
- Ghidra, LLVM and the authors of the open-source Vulkan tools and libraries used here.
- Researchers documenting PlayStation 4 hardware, GCN and executable formats.

## Disclaimer

This is experimental software: features may be incomplete and regressions may occur. Mods run code inside the game;
install only mods you trust, and back up your save data.
