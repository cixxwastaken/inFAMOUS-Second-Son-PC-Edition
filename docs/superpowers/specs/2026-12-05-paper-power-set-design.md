# Paper: a fifth power set (design)

## Intent

A mod that adds **Paper** to inFAMOUS: Second Son (SecondSonPC) as a real, fifth power set next to smoke, neon,
video and concrete. It is not a texture pack and not a re-skin of an existing set: the game itself knows Paper as an
element, Paper has its own powers, and neon stays exactly as shipped. The user wants whole new power *types*, and
Paper is the first; what is learned here is the way later types get built.

## Goals (first version)

1. **A real fifth set.** The game's own power-set state holds Paper; every per-set table the game keeps has an entry
   for it (lead approach) or Paper uses a set id the game reserves but never uses (backup approach).
2. **Neon's moves in Paper's own slots.** Paper has the five roles of a set (dash, bolt, grenade, missile, Karma
   Bomb: roles 2, 10, 11, 12, 13), each a power slot of its own taken from the unused POWERK entries, set up with
   neon's behaviour (the same script functions and handler settings as neon's slots 85, 90, 99, 106, 112).
3. **Paper's look, where it can be had.** Celia's paper effects (`celia.xpps`, e.g. `pwr_paper_flutter_pages_*`)
   replace neon's effects on Paper's powers wherever the research finds how a power chooses its effects. A power whose
   effects cannot be switched yet keeps neon's and is listed as such.
4. **Debug keys.** F3 unlocks Paper (the game then treats it as a set Delsin has); F4 makes it the active set. Neither
   writes a save on its own.
5. **Neon untouched.** With the mod off, or with Paper never unlocked, the game behaves as shipped.

## Non-goals (first version)

- Paper drain sources in the world (posters, newspaper stands): the next version, as new drainable objects.
- The Upgrades (DNA / blast shard) page section, the HUD icon, Paper sounds, Paper animations for Delsin.
- New behaviour (new script code): Paper's moves are neon's.

## Anti-goals

- **Never a layer over neon** (the "virtual set" where the game believes Delsin has neon and the mod pretends
  otherwise). If neither a real fifth set nor a reserved set id works, the project stops and reports, rather than
  falling back to that.
- Never changing the game's files (eboot.bin, art): all changes are made in memory by the mod.
- Never corrupting saves: a save made with Paper unlocked or active must still load with the mod off (Paper's state
  may be lost; nothing else may be).

## Constraints

- Mods are SecondSonPC plugins (C, `sdk/include/sspc_plugin.h`): pinned typed or register hooks, `patch`,
  `on_frame`; a batch of requests is all-or-nothing.
- Power slots: the owner's power-object array is owner + 0xff0 + slot * 8 and other data starts at owner + 0x16e0,
  so slots stop at about 221; Paper's slots come from the unused POWERK entries (slot = POWERK name index - 2).
- How a power is set up and armed is known (Power Logger, LaserBeamTest): eboot+0x213b50 creates the object,
  eboot+0x213c90 fills its 0x58-byte handler record and adds it to a role list through eboot+0x213db0, and the unlock
  table at eboot+0xefacf8 (+0xe8 + slot * 4) gates "can fire" through eboot+0x1e2e70.
- Per-set data is known to exist in the power owner (e.g. owner + 0x1f788 + set * 8, read by the shield code); its
  sizes are not known yet.

## Approaches

| | Approach | Trade-off | Decision |
|---|---|---|---|
| 1 | **Real fifth set**: Paper gets a new set id; every per-set table gets a fifth entry, moved to a larger place in memory where it has exactly four | the cleanest result; the riskiest work (finding every per-set table and every place that assumes four) | **lead** |
| 2 | **Reserved set id**: take a set id the game defines but never uses in play (candidates: `Power_Set_IONIC` in hero_rig_powers.sprig, `TwoPowerSets` / `ThreePowerSets`), whose table entries already exist | much less risk; only if such an id exists | **backup** |
| 3 | Layer over neon (the game believes neon, the mod keeps Paper's state) | works with what is known today | **rejected by the user** |

## The how, as decided

1. **Research first**, written up in `tools/ghidra/README.md` like the earlier passes: where the current set is stored;
   the code that switches sets (draining, the debug functions `Power_Set_*`); every table and loop indexed by set or
   bounded by the number of sets, with sizes; the set ids and their names (smoke, neon, video, concrete, IONIC?);
   how a set's powers are tied to it (POWERK families: SmokeFamily 19, LaserFamily 79, TvFamily 141, ConcreteFamily
   217); how a power chooses its effects. The outcome picks approach 1 or 2, or stops the project (anti-goal 1).
2. **Then the mod** (`sdk/examples/paper_set`, mod "Paper"): the set id (new or reserved), the per-set entries,
   Paper's five slots set up from neon's arguments when neon's are set up, their unlock answered by the mod, F3 / F4,
   and Celia's effects on the powers whose effects can be switched. Log lines prefixed `paper:`; a pinned hook per
   game function, so a different game build leaves the game as it is.

## Calls made in writing this (check them)

- F3 / F4 because F1 and F5–F12 are taken by the launcher, the game menu and the port's debug keys.
- F4 does nothing until F3 has unlocked Paper; pressed while Paper is active, it switches back to the set Delsin had
  before.
- Paper's numbers (damage, costs, ranges, ammo) are neon's in the first version.
- **Paper's set id is 5** (the game's own "Unused" id), decided by the user after the research found the set list
  Laser 0, Smoke 1, Steel 2, TV 3, Concrete 4, Unused 5. Id 2 is the cut Steel set and stays free for restoring it.
  Id 5 has room in every per-set array; its entry in eboot + 0xda0a70 is −1 and may need a value.

## Left to the builder

- Which unused POWERK entries become Paper's slots (any five unused ones not inside another set's range checks).
- How F3 / F4 are read (`on_frame` and the window's key state) and debounced.
- The order of research inside step 1, the Ghidra passes, and how findings are tested in the game (log-only mods like
  Power Logger first).
- What "unlocks Paper" writes, as long as anti-goal 3 holds.

## Research outcome

From part 1 (`tools/ghidra/README.md`, sections "Power sets" and "Power effects"):

- **Approach 1, a real fifth set, on set id 5** (the game's "Unused"). No table has to be moved or grown: every array
  indexed by set holds 8 entries (owner + 0x16e0 power lists, owner + 0x1f740 and + 0x1f788, the drain controller's
  blocks, eboot + 0xda0a70, eboot + 0x9a0220), the unlock mask is 32 bits and the random pick covers 0 to 5. Id 5's
  entry in eboot + 0xda0a70 is −1 (no value); part 2 checks what that table feeds and gives Paper a value if needed.
- **The current set** is one int at eboot + 0xefacf8 + 0xe4; **the switch** is eboot + 0x2143d0 (owner, set);
  **unlocking** is a bit in the mask at eboot + 0x7d3bd04, rebuilt from a grant list by eboot + 0x3de0b0. F3 adds
  Paper's bit (a grant, or the bit after each rebuild); F4 calls the switch with 5, or with the previous set.
- **Paper's powers** go in Paper's own power list (owner + 0x16e0 + 5 × 0x18), set up through eboot + 0x213b50 in
  unused POWERK slots with neon's arguments, and unlocked through the unlock check (as LaserBeamTest did).
- **Looks:** a power's look and sound come from its data record (rcx) with its script (r8); smoke's pair on neon's
  bolt fired smoke's bolt. So a Paper power gets its look from **its own record**: a copy of neon's record whose
  effect references point at Celia's paper effects. Which record fields reference effects, and how Celia's effects
  get loaded (a set's effects appear to load only once the save has the set), are part 2's first research step. Until
  then every Paper power keeps neon's look.
- **Code that names sets one by one** (about 15 functions: drain unlock checks, button switching, concrete's special
  cases, HUD and messages) sends Paper down its default path; part 2 checks each.
- Not a layer over neon: Paper is its own set id with its own list and slots.
