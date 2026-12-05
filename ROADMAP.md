# Roadmap

Where the modding work on SecondSonPC stands and what comes next. The long-term aim: 4K / 8K textures, lighting
mods, custom content, custom missions and custom powers, all as mods that leave the game's files unchanged.

## Done

### Mod loader (layer 1)
- [x] `mods\<Mod>\mod.json` + `plugin.dll`, loaded in folder-name order before the game starts
- [x] Pinned hooks: every request names the function's address, size and FNV-1a 64 hash; another game build is refused
- [x] Typed (System V) hooks, register hooks, replacements, byte patches, frame callbacks
- [x] All-or-nothing loads: a mod with any refused request is not loaded
- [x] `[Mods]` switches (`enabled`, `disabled = [...]`) and the launcher's Mods page
- [x] SDK: `sdk/include/sspc_plugin.h`, `sdk/README.md`, examples, 48 tests

### Research tools
- [x] SELF → ELF converter and Ghidra export scripts (`tools/ghidra/`)
- [x] The power system mapped: POWERK names (slot = name index − 2), power creation (eboot+0x213b50), handler records
      (eboot+0x213c90), role lists (eboot+0x213db0), unlock checks (eboot+0x1e2e70), the scripts' power setup in
      `core_common.sprig.xpps`
- [x] Power Logger: logs every power the game sets up, and the shield's values
- [x] LaserBeamTest: a cut power slot (LaserBeam, 96) created, armed and fired on neon's missile button
- [x] Skip Splash: skips the start-up splash movie (the start-up sequence asked for the step after the movie)
- [x] Set Probe and Effect Probe: the power set ids, and what decides a power's look (its data record with its script)

## In progress

### Cut powers
- [x] LaserBeam: the slot works but has no behaviour of its own; `CLaserBeam` is a visual-only world object (likely a
      level prop, not the power)
- [x] PassiveShield: the shield system is live in the shipped game: 115 / 115 points, 6 s recharge delay (Power Logger
      0.2); owner + 0x1ee50 current / + 0x1ee54 max, absorbs damage first. Likely kept as an automatic buffer before
      real damage, with the PassiveShield power and its upgrades scrapped
- [ ] DrainObject, HealOther, TvSummonAngel, ConcretePull, TvMeleeGood / Evil: names only so far
- [ ] **Steel, a cut power set.** The set list (name index 5118) is Laser 0, Smoke 1, **Steel 2**, TV 3, Concrete 4,
      Unused 5; id 2 still has its per-set table entries and room in every per-set array, but no power slots, no code
      that names it, and no assets (every "Steel" in the packages is a world surface material). Restoring it means
      giving it powers, a look and drain sources, the same work as Paper; keep id 2 free for it

### Paper: a fifth power set
Spec: [docs/superpowers/specs/2026-12-05-paper-power-set-design.md](docs/superpowers/specs/2026-12-05-paper-power-set-design.md).
A real fifth set using the game's spare set id **5 ("Unused")**; id 2 stays free for Steel. Never a layer over neon. Neon's moves in Paper's own slots,
Celia's paper effects, F3 unlocks Paper and F4 makes it active.

Part 1, research ([plan](docs/superpowers/plans/2026-12-05-paper-power-set-research.md)):
- [x] 1. Where the current power set lives: eboot + 0xefacf8 + 0xe4; switched by eboot + 0x2143d0
- [x] 2. Set Probe: neon 0, smoke 1 confirmed (video 3 and concrete 4 need a later save); unlocked-set mask at eboot + 0x7d3bd04
- [x] 3. Every per-set table and its size: all sized for 8 sets, none needs growing
- [x] 4. Reserved set ids: the enum is Laser 0, Smoke 1, **Steel 2 (cut)**, TV 3, Concrete 4, **Unused 5**
- [x] 5. How a power chooses its effects: its data record (rcx) with its script (r8); smoke's on neon's bolt button fired smoke's bolt, look and sound
- [x] 6. Decision: go, as a fifth set on id 5 (spec: Research outcome)

Part 2, the Paper mod (planned from part 1's outcome):
- [ ] Paper as a set the game knows, with its per-set entries
- [ ] Paper's five powers (dash, bolt, grenade, missile, Karma Bomb) in unused slots, set up from neon's
- [ ] Celia's effects on the powers whose effects can be switched
- [ ] F3 / F4 debug keys

## Next

- [ ] Paper drain sources in the world (new drainable objects)
- [ ] Paper's section on the Upgrades page, its HUD icon and sounds
- [ ] Whole new power types beyond Paper, on what Paper proves
- [ ] Texture replacement (4K / 8K texture packs)
- [ ] Lighting mods
- [ ] Custom content and custom missions

## Follow-ups

- [ ] The mod loader accepts a `mod.json` that starts with a UTF-8 byte-order mark (Windows editors write one)
- [ ] The built-in launcher (`--launcher`) in English
- [ ] The `--selftest` crash
