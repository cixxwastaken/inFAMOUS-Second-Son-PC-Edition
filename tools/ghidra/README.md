# Cut-powers research: Ghidra export

`ExportPowers.java` finds every `POWERK_*` name in the eboot, the code that uses it, and that code's callers. It is
read-only and writes three files:

| File | What it is | Goes to |
|---|---|---|
| `powers_decomp.txt` | decompiled C of those functions (large) | ChatGPT, with the prompt below |
| `powers_pins.txt` | per function: rva, size, FNV-1a 64, first instructions (small, exact) | Claude, as is |
| `powers_names.txt` | each name, where it is used, its index in a name table (= enum value) | both |

## Run

Ghidra 11+ (needs a JDK 21). The eboot must be the decrypted ELF; if Ghidra does not recognise it, a PS4 loader
extension (e.g. GhidraOrbis) is needed. The first analysis takes a while (CPU only).

```powershell
& "<ghidra>\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -import "<game>\eboot.bin" -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportPowers.java C:\Temp\powers_out
```

Already imported once? Re-run only the script: replace `-import "<game>\eboot.bin"` with `-process eboot.bin -noanalysis`.

## Second pass: the script functions about powers (ExportPowerLeads.java)

The eboot registers 851 script functions ("natives": records of name, hash, handler); 46 are about powers
(`ENABLE_POWER`, `SET_POWER_HANDLER`, `SET_POWER_INFO`, `SET_POWER_TRAIT`, `SET_POWERK_VAR`, …). The game's scripts
appear to set powers up through them. This pass exports 21 of their handlers and what those call, two levels deep:
`leads_decomp.txt`, `leads_pins.txt`, `leads_calls.txt`.

```
"C:\ghidra\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -process eboot.elf -noanalysis -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportPowerLeads.java C:\Temp\powers_out
```

Prompt for ChatGPT (attach leads_decomp.txt, leads_calls.txt and powers_names.txt):

> Second pass on inFAMOUS Second Son (PS4, decompiled with Ghidra). The game has a script VM; these are the handlers
> of its script functions about powers, named in each `// ====` line ("script native ENABLE_POWER" etc.), plus what
> they call. A handler looks like `(object, args, flags)`. The POWERK enum is the table at 0xdb1b00 in
> powers_names.txt (index = value; LaserBeam 98, HealOther 11, PassiveShield 15, DrainObject 12, ConcretePull 193,
> TvSummonAngel 167, TvMeleeGood 204, TvMeleeEvil 205).
> Quoting functions only by the `rva=0x…` in their `// ====` line (never invent an address):
> 1. For each native: its arguments (how they are read from the args), what it reads or writes, with object
>    offsets (e.g. ENABLE_POWER: a list at +0x408, 0x68-byte entries, an enabled byte at +0x4d).
> 2. Reconstruct the power object / power list layout as far as the code shows (a C struct with offsets).
> 3. How a power is identified in these calls: a POWERK value, a hash, a name, or an object.
> 4. What SET_POWER_HANDLER registers (a script function? a C++ object?) and how firing a power reaches it
>    (FIRE_CURRENT_POWER, REQUEST_TRIGGER_POWER).
> 5. What a mod would need to call or change to give the player a power that the scripts never set up
>    (e.g. LaserBeam = 98), and what is still unknown.
> Mark guesses as guesses.

## Any functions: ExportFunctions.java

Arguments after the output folder: a file prefix, then rvas (Ghidra's `FUN_00313c90` is rva `0x213c90`: its address
minus the image base 0x100000), `store:0x408` (every function writing a pointer to `[reg + 0x408]`), `callees`.

```
"C:\ghidra\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -process eboot.elf -noanalysis -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportFunctions.java C:\Temp\powers_out pass3 0x213c90 0x213b50 0x22d580 0x22b5a0 0x22d1a0 0x2067d0 0x2120f0 0x2123f0 0x21cf60 0x21cf90 0x21e270 store:0x408
```

Third-pass prompt (attach pass3_decomp.txt; the second-pass answer is the context):

> Third pass. Attached: the functions you asked for (FUN_00313c90, FUN_00313b50, FUN_0032d580, FUN_0032b5a0,
> FUN_0032d1a0, FUN_003067d0, FUN_003120f0, FUN_003123f0, FUN_0031cf60, FUN_0031cf90, FUN_0031e270), and every
> function that stores a pointer at +0x408 (its `// ====` line says "stores a pointer to +0x408 at …"; some may store
> to +0x408 of unrelated objects). Ghidra's FUN_00XXXXXX is rva 0x00XXXXXX - 0x100000.
> 1. Which of the +0x408 writers builds the ENABLE_POWER list (PowerList: entries at +0x10, count at +0x18, 0x68-byte
>    entries, enabled at +0x4d, the pointer at +0x60 whose first 8 bytes are the id)? Where do the entries and that
>    id come from (a data file, a hash of a name, a POWERK value)?
> 2. What SET_POWER_HANDLER (FUN_00313c90) registers, and how the id relates to the PowerList id.
> 3. How the current power object (+0x18f0) is chosen and created: the factory / class selection, and what decides
>    which class (vtable) a power gets.
> 4. Updated answer to "what would a mod need to give the player LaserBeam (98)?", and the next functions to export
>    (by FUN_ name) with why.
> Quote functions only by the `rva=0x…` of their `// ====` line or their FUN_ name; mark guesses as guesses.

Fourth pass (`pass4 0x219b20 0x212810 0x213db0 0x22b8b0 0x22c210 0x212000 0x20b070 0x21de20`): attach
pass4_decomp.txt and ask for the four questions of the third pass again, with these functions (FUN_00319b20,
FUN_00312810, FUN_00313db0, FUN_0032b8b0, FUN_0032c210, FUN_00312000, FUN_0030b070, FUN_0031de20). Add: the slot
index looks like the POWERK value (slot 10, refused, is `Ping`; slot 0xC0, the special class, is `ConcreteBolt`).

## The game's own power setup (scripts in the packages)

The script calls are data in the uncompressed `art\cache\*.xpps` packages (magic `KCAP`): 48-byte call records of
the native's hash (the third qword of its record in the eboot), 0, a constant, the argument count, and the offset and
size of the argument data. `core_common.sprig.xpps` holds 23 `SET_POWER_TRAIT` and 24 `SET_POWER_HANDLER` calls (the
player's power setup), `hero.xpps` 6 more `SET_POWER_HANDLER`; `ENABLE_POWER` is called from 63 mission packages.
Decoding those calls' arguments tells which slots (powers) the game sets up and with which values.

## Prompt for ChatGPT, first pass (attach powers_decomp.txt and powers_names.txt)

> These are decompiled functions from a PS4 game (inFAMOUS Second Son). Its power enum `POWERK_*` is the name table
> at 0xdb1b00 in powers_names.txt: the enum value is the index (Walk = 0 … RedirectTag = 238). Cut powers and their
> values: HealOther 11, DrainObject 12, PassiveShield 15, UpgradePassiveShieldOvercharge 16, TwoPowerSets 17,
> ThreePowerSets 18, LaserBeam 98, TvSummonAngel 167, ConcretePull 193, TvMeleeGood 204, TvMeleeEvil 205; also
> SpyCamera. Each function's `// ====` line says why it was picked. Most were picked only because they compare with
> or pass one of those numbers, and many of those are about other enums: first sort them into "about powers" (give
> your evidence) and "unrelated", and use only the first group below.
> Answer, quoting each function by the `rva=0x…` in its `// ====` header line (never invent an address):
> 1. Which function(s) decide whether the player has / may use a power? How is the power stored (bitmask, array,
>    object field; offsets)?
> 2. How does input reach the active power: the function(s) that dispatch on the power kind (switch / table)?
> 3. For each cut power: does it have its own case / code path (say which function), only a name / data entry,
>    or nothing? Quote the lines that show it.
> 4. Any upgrade / unlock table that lists powers, and where an unlock is written (likely saved).
> 5. Functions worth exporting next (callees not included here) and why.
> Be explicit when something is a guess.

## CLaserBeam (the cut beam's world object)

What the power experiments showed (LaserBeamTest, `sdk/examples/laser_beam_test`):

- The power slots are the POWERK name index **minus 2** (LaserBeam = slot 96; the numbers in the prompts above are
  name indexes). The scripts set up 21 powers through `SET_POWER_TRAIT` (eboot+0x213b50) and `SET_POWER_HANDLER`
  (eboot+0x213c90); none of them is a cut power except SignalHunt.
- Slot 96 can be made a working power (created in neon's role 12, LaserHeavy's handler record copied to it, its unlock
  check answered for slot 106), but it then fires LaserHeavy's missile: a power's behaviour comes from its settings
  (the script function it fires through, its handler record), not from its slot.

The beam itself is a world-object class, found through the class records (128 bytes each; id = index in the big name
table at rva 0xdac120):

| | object | settings |
|---|---|---|
| name (index) | `LASER_BEAM` (119), class `CLaserBeam` | `LASER_BEAM_DATA` (631), `SLaserBeamData` |
| record | rva 0xce9200 | rva 0xcf9200 |
| size | 0x140 (allocated 0x150) | 0xb0 (allocated 0xd0) |
| create / destroy | 0x2c7230 / 0x2c72a0 | 0x2d3850 / 0x2d3880 |
| constructor | 0x3e5c20 (vtable rva 0xd64588, 44 entries) | 0x3e5bc0 |
| parent | `FLARE` (record 0xce9180) | `FLARE_DATA` |

Hero animation names in the same name table: `LaserBeamFire`, `LaserBeamRetract`, `LaserBeamMsnCbcAtrium` (a mission's
use of the beam).

```
"C:\ghidra\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -process eboot.elf -noanalysis -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportFunctions.java C:\Temp\powers_out beam2 range:0x3e5bc0-0x3e7700 0x3e5cb0 0x3e5d40 0x3e5f60 0x3e7600 0x3e7640 0x2c7230 0x2d3850 callees
```

Prompt for ChatGPT (attach beam2_decomp.txt):

> inFAMOUS Second Son (PS4), decompiled with Ghidra (FUN_00XXXXXX = rva 0x00XXXXXX - 0x100000). The game had a cut
> neon power, LaserBeam. Its world object survives as the class CLaserBeam (0x140 bytes, derived from CFlare, a light
> object), with a settings struct SLaserBeamData (0xb0 bytes, type LASER_BEAM_DATA). Attached: its create function
> (rva 0x2c7230), its settings' create function (rva 0x2d3850), its constructor (rva 0x3e5c20, which sets the vtable
> PTR_LAB_00e64588), every function in rva 0x3e5bc0..0x3e7700 (the class's code is somewhere in that block; some
> functions may belong to neighbouring classes) and what they call. Its own vtable entries are at rva 0x3e5cb0
> (+0x50), 0x3e5d40 (+0x158), 0x3e5f60 (+0xf8), 0x3e7600 (+0x10), 0x3e7640 (+0x18); the rest are inherited.
> Quoting functions only by the `rva=0x…` of their `// ====` line or their FUN_ name:
> 1. Which functions belong to CLaserBeam and which to its settings; what each does (init from settings, per-frame
>    update, aiming / raycast, damage, rendering, start / stop).
> 2. The layout of CLaserBeam (0x140) and SLaserBeamData (0xb0) as far as the code shows: a C struct with offsets
>    (length, width, damage, colour, owner / target, state).
> 3. How a beam is started, aimed and stopped: what a caller must set or call (a world position and direction? an owner
>    object? a target?), and whether it damages what it hits by itself.
> 4. What creating one from outside needs: the create function's argument, how the settings are attached, and how the
>    object is added to the world (any register / spawn call seen here).
> 5. Functions worth exporting next (callers of the create function, the code that reads SLaserBeamData, whatever
>    spawns it in a mission) and why.
> Mark guesses as guesses.

### Second CLaserBeam pass (beam4)

The first answer mixed four classes. The block 0x3e5bc0..0x3e7700 holds four vtables (rva 0xd64588 CLaserBeam,
0xd646f8, 0xd648c8, 0xd64a38, each with its own destructor pair) and the classes next to LASER_BEAM in the class
records are the proxy sites (PROXY_SITE_BASE .. SYSTEMIC_MISSION_PROXY_SITE, create 0x2c72b0..0x2c7540); the state
machine 0x3e6390 / 0x3e66f0 / 0x3e6760 and the proximity code belong to them. CLaserBeam's own vtable entries are
only 0x3e7600 / 0x3e7640 (destructors), 0x3e5cb0 (+0x50), 0x3e5f60 (+0xf8), 0x3e5d40 (+0x158, builds an effect
through 0x3e55f0); the other 39 come from CFlare and the base object. Nothing calls the create functions directly
(they are reached through the class records) and no package names the beam in text.

```
"C:\ghidra\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -process eboot.elf -noanalysis -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportFunctions.java C:\Temp\powers_out beam4 0x2c7230 0x3e5c20 0x3e5cb0 0x3e5d40 0x3e5f60 0x3e7600 0x3e7640 0x3e55f0 0x5aa400 0x5aa490 0x5aa510 0x5aa530 0x5ab020 0x5ad880 0x5ad890 0x5ad420 0x5ad430 0x5ae010 0x5ae020 0x5ae2c0 0x5ae530 0x5ae5d0 0x6acc80 callees
```

Prompt for ChatGPT (attach beam4_decomp.txt):

> Second pass on CLaserBeam (inFAMOUS Second Son, PS4; FUN_00XXXXXX = rva 0x00XXXXXX - 0x100000). Correction to your
> last answer: the block 0x3e5bc0..0x3e7700 holds four classes, and 0x3e6390 / 0x3e66f0 / 0x3e6760 / 0x3e6af0 belong
> to the proxy-site classes, not to CLaserBeam. CLaserBeam (class record: size 0x140, allocated 0x150 by its create
> function rva 0x2c7230; derived from CFlare, a light-effect object) has only these functions of its own: constructor
> 0x3e5c20 (vtable PTR_LAB_00e64588), destructors 0x3e7600 / 0x3e7640, vtable +0x50 = 0x3e5cb0, +0xf8 = 0x3e5f60,
> +0x158 = 0x3e5d40 (which calls 0x3e55f0). The other vtable entries are inherited; the attached file has the CFlare
> ones (0x5aa400 is the CFlare constructor; 0x5aa490 .. 0x5ae5d0 are its vtable entries), 0x6acc80, and the callees
> of all of these. Its settings type LASER_BEAM_DATA (type id 0x277) is built by 0x2d3850 / 0x3e5bc0 (fields 0x90 ..
> 0xc4 on top of a base). Quoting functions only by the `rva=0x…` of their `// ====` line or FUN_ name:
> 1. What CFlare is and does: its fields, how it is placed (transform, parent object / bone), shown and updated.
> 2. What CLaserBeam adds: what 0x3e5d40 / 0x3e55f0 build (geometry? a ray? its length from a raycast or from the
>    settings?), what 0x3e5cb0 and 0x3e5f60 do, which settings fields it reads (offset, use).
> 3. Whether anything here hits or damages what the beam touches (raycast, collision, damage call), or if it is
>    visual only.
> 4. What code outside the game would need to show a beam from a point in a direction: create (0x2c7230), the
>    settings pointer (+0x28?), the transform fields, and the call that adds it to the world / starts updating it.
> 5. Functions to export next and why.
> Mark guesses as guesses.

### What beam4 shows (read without ChatGPT)

- **The FLARE family displays a resource at a place.** `0x3e55f0` is shared by every object of type 118..126 (FLARE,
  LASER_BEAM, the proxy sites: `type - 0x76 < 9`). It takes a resource from the registry at eboot+0x1e2cfd0, makes an
  instance of its parts (the list at resource+0x10, 0x20 bytes each; count at +0x18 / +0x28) and places them at the
  object's world matrix (vtable +0x100) times a local matrix.
- **CFlare's placement:** position at +0x100, rotation quaternion at +0x110 (`0x5ab020`, vtable +0x100, builds the
  matrix); it can hang from another object: parent at +0x38, bone index at +0xec (-1 = none). Vtable +0x30
  (`0x5ae530`) sets the parent and bone, then calls +0x150 (`0x5ae5d0`).
- **CLaserBeam adds only the build:** settings at +0x28. `0x3e5cb0` (vtable +0x50) calls +0x158 when the settings'
  state (+0xc0) is 1. `0x3e5d40` (+0x158) looks the resource up by two 64-bit ids in the settings (+0x00 and +0xb0,
  both -1 when new), with a local offset vector at settings +0xa0 and settings +0x90, and keeps the built instance
  (+0x130 is checked before rebuilding; +0x140 is passed along). `0x3e5f60` (+0xf8) hangs a 16-byte helper at +0xd0.
- **No hits or damage:** nothing in CLaserBeam or the CFlare code exported here raycasts, collides or damages. The beam
  object is a visual that can be attached to a bone; a beam power's damage would come from the power that fires it.
- **The missing piece is the resource:** which resource ids a LaserBeam settings object held. No package names the
  beam in text, so the original beam effect may not ship; a substitute (another neon effect) can be given instead.

## Other cut powers

By what survives in the eboot's big name table (rva 0xdac120) and code:

- **PassiveShield**: natives `SHIELD` (used only by concrete_bishop.xpps, on another object) and `MAX_SHIELD_POINTS`
  (called by core_common.sprig and hero.xpps), events `ShieldUp` / `ShieldDamage` / `ShieldDown`, a hint
  `ShieldMonitor`, names `SmokeShield` .. `TvShieldBreak`. Live code: the power owner's +0x1ee50 (current) / +0x1ee54
  (max, from `MAX_SHIELD_POINTS`), +0x1ee58 (recharge delay), +0x1ee5c (rate), curves at +0x1ee60 / +0x1ee70 /
  +0x1ee80; damage absorbed first in 0x215530, recharged per frame in 0x20ab30, refilled by 0x213680 and on a power
  switch (0x2067d0). Not yet known whether the shipped game sets a non-zero maximum (Power Logger 0.2 logs it).
- **LaserBeam**: probably not the power's own object; `LaserBeamFire` / `LaserBeamRetract` / `LaserBeamMsnCbcAtrium`
  sit with `GlassPlatform`, `Searching`, `Alert`, `Spin`, `E3Demo` (a level object's states).
- **DrainObject**: events `DrainStart` / `DrainObject` / `DrainFailed`, native `SET_DRAIN_HANDLER`; slot 10 is refused
  by the power factory.
- **TvSummonAngel, HealOther, ConcretePull, TvMeleeGood / Evil**: names only.
- **Paper (Paper Trail)**: `celia.xpps` (Celia, effects `pwr_paper_flutter_pages_*`), two scenes, four hero flavours;
  no paper power code or POWERK entry.

## Power sets

Found from the drain natives (`sets1`–`sets1d`, read without ChatGPT):

```
"C:\ghidra\support\analyzeHeadless.bat" C:\Temp\ghidra_iss iss -process eboot.elf -noanalysis -scriptPath "C:\Games\repo\inFAMOUS-Second-Son-PC-Edition\tools\ghidra" -postScript ExportFunctions.java C:\Temp\powers_out sets1 0x1adc0 0x216e0 0x1c430 0x22cc0 callees depth:2
... sets1b 0x3e0430 0x22d580 0x22b490 0x22b4f0 0x22b760 0x22b7e0 0x22d930 0x22d790 0x22d820 0x22d9c0 0x22b820 0x22faf0 field:0x1040 field:0x1a5b8
... sets1c 0x2143d0 0x20cef0 0x2b5950 0x214c60 0x214e30 0x214e40 callers:0x2143d0
... sets1d 0x1e35f0 0x1e3600 0x1e2eb0 0x5f8eb0 0x2064e0
```

**Where the current set lives.** One `int` in the game's global power state, the same object as the unlock flags:
**eboot + 0xefacf8 + 0xe4**. It is not in the power owner, so it belongs with the save's power data.

| rva | What | Pin |
|---|---|---|
| 0x1e35f0 | get the current set: `return [rdi + 0xe4]` (rdi = eboot + 0xefacf8) | 7 bytes, too short to hook |
| 0x1e3600 | write it; when it changes and `+0x20ac9` is set, counts a change at `+0x20acc` / `+0x20ad0` (save tracking) | branch at byte 6, not hookable |
| 0x20cef0 | wrapper: get the current set | 12 bytes |
| 0x2143d0 | **switch set**: owner rdi, new set esi. Does nothing if unchanged; else writes it (0x1e3600), sends a script event (hash 0x1ac77d737a6da446), refreshes the hero's per-set items (0x2064e0), special-cases set 4 on either side, posts message 0x87 with old and new set | size 349, FNV `0x576009e19434ecc4`, prologue 18 (no branch) |
| 0x2b5950 | set id → bit: `1 << id` | |

**Who switches sets** (every caller of 0x2143d0):
- 0x22d9c0, the drain controller's update: when the drained source's set (`source settings + 0x50`, copied to
  controller + 0x440) is not 6 or 7, its bit is in the mask at eboot + 0x7d3bd04, and it differs from the current
  set. Then it also refills energy (0x214c60, owner + 0x1a1e8) and checks one unlock slot per set: set 0 → slot 79,
  1 → 20, 3 → 141, 4 → none, others → none.
- 0x2013d0, switching between sets with buttons: a table at eboot + 0x99eb40 of `{unlock slot, button, set}`:
  `{19, 0x23, 1}`, `{78, 0x24, 0}`, `{140, 0x25, 3}`; a second mode cycles the same three sets (table at 0x99eb20,
  `{set, slot}` pairs, `% 3`).
- 0x3de4b0: picks a random set among those whose bit is in a mask, over ids **0 to 5**; writes it directly with
  0x1e3600 (no event) when eboot + 0x1d0cfe0 is 0.

**Set ids, as the code uses them:** neon 0, smoke 1, video 3 (the button table). Concrete is not in the button table
and is the one set special-cased by the switch, so likely 4 (Set Probe confirms). **Id 2 is not used by any shipped
set but has entries in the per-set tables.**

**Per-set tables found so far:**

| Where | Entries | Content |
|---|---|---|
| eboot + 0xda0a70 (data) | 8 (`0x56a4c0(…, 8, table)`) | 138, 141, **139**, 140, 142, −1, −1, −1: ids 0–4 have a value, 5–7 none |
| eboot + 0x9a0220 (rodata) | 8 | floats 1.3, 0.4, 0, 1.3, 0, 0, 0.4, 0.4 (per set, used by the drain controller's finish) |
| drain controller (owner + 0x1040, 0x4c0 bytes, made by 0x22cc0 / 0x214290) | **8** (count 8 written at +0x428) | per-set drain blocks of 0x78 bytes from +0x68: up to 2 effect entries of 0x20 at +0x70 (count at +0xb0, `< 2`), parameters at +0xc0..+0xd8; filled by SET_DRAIN_PARAMS (0x22d650) and SET_DRAIN_HANDLER (0x22d580) with the set as their first argument |
| owner + 0x1a0a0 (array, count + 0x1a0a8) | any | `{set or −1, item, value}` of 0x18 bytes: the hero's items, refreshed by 0x2064e0 for the current set and for −1 (all sets) |

**The shield is live:** Power Logger 0.2 in the same run logged `shield 115.00 / 115.00 (recharge delay 6.00, rate
1.00)` once the save loaded, so the shipped game gives Delsin a 115-point shield (owner + 0x1ee50 / + 0x1ee54). The likely
reading: the shipped game kept the shield as a buffer Delsin always has, absorbed before real damage (0x215530) and
refilled after a delay, and dropped the PassiveShield power and its upgrades: `MAX_SHIELD_POINTS` is set once, as a
flat value, in the shared scripts, and the only upgrade checks left in the damage code are concrete's
`ConcreteUpgradeReduceDamage1/2`.

**Confirmed in the game (Set Probe 0.1, a save with smoke and neon):** draining neon logged `switch 1 -> 0`, draining
smoke `switch 0 -> 1`, so **smoke is 1 and neon is 0**. The set mask (eboot + 0x7d3bd04) read 0x00 while loading, 0xff
for one frame, then **0xc3** for the rest of the run: bits 0 and 1 (neon and smoke, the sets this save has) plus 6 and
7 (the two ids a drain never switches to). Video (bit 3) and concrete (bit 4) are absent because the save has not got
them yet, so the mask is the set of **unlocked** sets, and unlocking Paper is likely setting its bit there. Video 3
and concrete 4 still need a save that has them.

So the drain code is built for 8 sets and the per-set data table for 8, with ids 0–4 filled. A fifth set (approach 1)
may need no table growth at all, and id 2 is the first candidate for approach 2.

### The set ids, used and reserved (Task 4)

The big name table (rva 0xdac120) holds the set enum in id order at index **5118**: `Laser, Smoke, Steel, TV,
Concrete, Unused`. It matches both ids confirmed in the game (neon 0, smoke 1) and the button table (video 3):

| Id | Name | Shipped | Unlock slot checked on drain (0x22d9c0) | eboot + 0xda0a70 |
|---|---|---|---|---|
| 0 | Laser (neon) | yes | 79 | 138 |
| 1 | Smoke | yes | 20 | 141 |
| **2** | **Steel** | **no: a cut set** | none | 139 |
| 3 | TV (video) | yes | 141 | 140 |
| 4 | Concrete | yes (special-cased by the switch) | none | 142 |
| **5** | **Unused** | no | none | −1 |
| 6, 7 | (no name) | always in the unlock mask; a drain never switches to them | | −1 |

(Another family at index 4444, `Laser, Steel, TV, Smoke, Concrete`, is a damage-type list in another order.)

**The unlock mask** (eboot + 0x7d3bd04) belongs to the drainable-source manager at eboot + 0x7d3bc80. 0x3de0b0
rebuilds it: for each grant in the list at +0x68 (`{owner, bits to add (+8), bits to remove (+0xc)}`, 0x10 bytes), it
ORs the added bits and clears the removed ones into +0x84; drainable sources whose set's bit changed are refreshed
(linked list from +0x58, each source's set at `settings + 0x50`). Then 0x3de4b0 makes sure the current set is in the
mask, picking a random one of ids 0–5 if not.

The `Power_Set_*` debug entries in `core_common.sprig.xpps` (offsets 0x794ce–0x795c6, from `hero_rig_powers.sprig`)
are only names next to data offsets; their code is not decoded, so `Power_Set_IONIC`'s id is unknown. "Ionic" is
neon's Karma Bomb (LaserIonic) and the dive-bomb animations (`IonicFlyIn`, `IonicDiveBomb`), not a set in the enum.

**Steel in the packages:** every match for "Steel" in `art\cache\*.xpps` is a world surface material
(`g_Steel_H/M/L`, `s_Steel_…`, `Hs_Steel_H` in the level packages); nothing for a power (no effects, scripts or
textures). What survives of the Steel set is its id, its name and its table entries.

**For Paper:** two ids no shipped set uses, each already counted by the drain code (8 sets), the mask (32 bits) and the
random pick (0–5): **2 (Steel, a cut set, with a value in every table found so far)** and **5 (Unused, named as a
spare)**. Neither needs a table grown so far; Task 3 checks every other place the set indexes.

### Every per-set table (Task 3)

```
... sets2 callers:0x1e35f0 callers:0x20cef0 callers:0xefaddc callers:0x2b5950 callers:0xda0a70 callers:0x9a0220 callers:0x7d3bd04
... sets3 0x219b20 0x214530 0x2a82c0 0x2a6a70 0x20fca0 0x20c650 field:0x1f740 field:0x1f748 field:0x1f778 field:0x1f780 field:0x1f788
```

44 functions read the current set (43 callers of the getter 0x1e35f0, 11 of its wrapper 0x20cef0; none read
eboot + 0xefaddc directly), 20 turn a set into a bit (0x2b5950), and 7 + 4 + 6 use the tables and the mask. Every
array they index by set:

| Where | Entry | Count | Shown by |
|---|---|---|---|
| owner + 0x16e0 + set × 0x18 | a power list (`{array, count, capacity}`; capacity word 0x51 at +0xc) | **8** (to 0x17a0, where the shared list starts) | the owner constructor 0x204c40 sets all 8; 0x219b20 reads the current set's list (`owner + 0x16e0 + set * 0x18`), so the "group" in LaserBeamTest's notes is the set: neon's heavy is in list 0 because neon is set 0 |
| owner + 0x1f740 + set × 8 | an object pointer, reference counted (setter 0x214f40) | **8** (count at + 0x1f780) | 0x204c40: `if (count < 8)` fills to 8; read by the damage code 0x215530 and 0x2150f0 for the current set |
| owner + 0x1f788 + set × 8 | an object pointer, reference counted (setter 0x214fa0) | **8** (count at + 0x1f7c8) | 0x204c40: fills to 8; read by 0x215530 |
| drain controller (owner + 0x1040) + 0x68 + set × 0x78 | drain effects and parameters | **8** (count 8 at + 0x428) | constructor 0x22d1a0 |
| eboot + 0xda0a70 | int | **8** | `0x56a4c0(…, 8, table)` in 0x2064e0; ids 0–4 filled, 5–7 −1 |
| eboot + 0x9a0220 | float | **8** | drain finish 0x22dbe0, indexed by the drained set |
| eboot + 0x7d3bd04 | the unlock mask | 32 bits | |
| eboot + 0xce2ce0 (16-byte `{count, table}`) | a lookup `0x2a82c0(kind, set)` used by 0x485d10 | per kind | bounds-checked: returns 0 when `set >= count` |

**No array indexed by set is shorter than 8**, and nothing found loops over "4" or "5" sets except the random pick
(0x3de4b0, ids 0–5). So ids 2 and 5 already have room everywhere; neither approach needs a table moved or grown.

**Code that names sets one by one** (a compare or a switch); Paper falls to the default path in each, which part 2
has to check case by case:

| rva | What it does per set |
|---|---|
| 0x22d9c0 | drain: unlock slot checked per set (0 → 79, 1 → 20, 3 → 141); others: none |
| 0x2013d0 | button switching: only smoke, neon, video |
| 0x2143d0 | the switch: extra step when leaving or entering 4 (concrete) |
| 0x2e5e0, 0x20deb0, 0x2590b0, 0x266310, 0x208520, 0x20d790, 0x210360, 0x4e9d60, 0x4f4210, 0x4f8ef0 | `== 0 / 1 / 3 / 4` checks: per-set behaviour (concrete's 4 the most common) |
| 0x264430, 0x265600, 0x556090 | pass the set on (HUD / messages: 0x5f8000, 0x365b20) |

## Power effects (Task 5, Effect Probe)

What decides how a power looks and sounds, found by giving neon's bolt (slot 90, role 10) another bolt's setup
arguments with `sdk/examples/effect_probe` (choice in `mods\Effect Probe\effect_probe.txt`):

| Run | Neon's bolt got | Result |
|---|---|---|
| 0.1 | video's rcx only | crash on firing: eboot+0x5ae5ae reads through a null pointer |
| 0.3 | video's rcx and r8 | the same crash, inside eboot+0x220be0 (launches the bolt's projectile): no projectile object |
| 0.4 | **smoke's rcx and r8** | **neon's bolt button fired smoke's bolt, its look and its sound**; no crash |

- **rcx is the power's data record** (a 64-bit pointer into the script data, 0x200+ bytes, one class for all bolts:
  same first qword), **r8 the script function** that runs it (a hash). They belong together: a record with another
  power's script crashes.
- The slot, role and everything the owner keeps per slot stay neon's: the swapped bolt fired from neon's bolt button,
  as a neon power.
- Video's bolt crashed where smoke's worked most likely because a set's projectiles and effects are only loaded once
  the save has the set (this save had smoke and neon only; concrete's bolt, also not unlocked, uses the very record
  video's does). **Paper's effects must be loaded before a Paper power uses them.**
- The script data moves between runs (by 0xc0 once), so records are found in the run, never saved.
- The record holds pointers to other records in the script data (+0x40, +0x48, +0x80 to +0xb8, +0x100) and, from about
  +0x148, a list of `{type, entry}` pairs (neon's type 0x200837068, smoke's 0x200837170, video's 0x2008367d0, entries
  0x219c7xxxx). None of these points to readable text: the names are elsewhere. Which of them name the effects and
  sounds is part 2's first question.

Log of the smoke run, for the record fields: `smoke bolt rcx 0x22a0c9180 r8 0x7d91df2c367da7`,
`neon bolt rcx 0x22a0c9900 r8 0xf7c7315f03ad536`, then the 0x200-byte dumps (`effect_probe: smoke record +0x...`).

## Start-up sequence (Skip Splash)

`... splash1 callers:0xadfbcc` (the string `splash_%s`, next to `v_sp_logo`), then `splash2 range:0x506c00-0x507800
callers:0x5071f0 callers:0x5070c0`.

A step machine (step at + 0x28, time at + 0x2c); eboot + 0x5070c0(sequence, step) runs each step, eboot + 0x507560
moves it on each frame:

| Step | What | Moves on when |
|---|---|---|
| 1 | 0x5071f0: the movie's name, `v_sp_logo` (region mode 2) or `splash_<region>` (e.g. `splash_europe`), at + 0x30 | at once |
| 2 | starts loading (0x5856e0 on eboot + 0x7f00ba0) | loading state (eboot + 0x7f00cb4) is 4 |
| 3 | 0x5073b0: creates and starts the movie (kept at + 0x38) | the movie has ended (0x38ad00), or there is none |
| 4 | 0x39d0a0, a counter at eboot + 0x1d0cbd0 | loading state is 4 |
| 5, 6 | | the counter at + 0x40 reaches 2, then 4 |
| 7 | 0x531200, 0x608aa0: finish | → 8, done |

`sdk/examples/skip_splash` asks for step 4 whenever step 3 is asked for. 0x5073b0 itself cannot be hooked: its
fourteenth byte is inside `MOV R15, [rip + …]` (Ghidra prints RIP-relative operands as `[0x…]`, which
ExportFunctions.java now marks with `!` too).

## Paper: what the mod needs (part 2, Task 1)

Export `paper1` (0x213c90 0x214530 0x20ab30 0x2064e0 `callers:0x20ab30` `field:0x1a20c`) and `paper1b` (0x46a4c0
0x469a50; Ghidra shows rva + 0x100000, so `FUN_0056a4c0` is eboot+0x46a4c0).

- **`kRecordSetOffset = 0x14`.** A power's handler record is 0x58 bytes at owner + 0x1a1f8 + slot × 0x58. eboot+0x213c90
  (the SET_POWER_HANDLER worker; not hookable, RIP-relative at byte 9) writes its 12th argument, the group, to
  owner + 0x1a20c + slot × 0x58 (= record + 0x14). eboot+0x214530(owner, slot) reads it back and returns the current
  set when it is −1.
- **The list.** 0x213c90 picks owner + 0x16e0 + group × 0x18 (the shared list owner + 0x17a0 when the group is −1) and
  adds the slot with eboot+0x213db0(list, &slot). It links record + 0x50 → object and object + 0x38 → record.
  eboot+0x2138a0 removes a slot, reading + 0x14 the same way. Neon's powers are group 0, smoke's group 1: the group is
  the set. The handler is a separate native call after the setup (eboot+0x213b50), so Paper's slot needs both: the object
  (0x213b50) and the record + list entry (what 0x213c90 does, done by hand: copy neon's record, + 0x14 = 5, relink,
  add to list 5).
- **`kGameFrame = 0x20ab30`** (owner in rdi; pin 1237 / `0x51c33a00da53670e` / prologue 20, all clean). Its only caller
  is eboot+0x207420, the owner's per-frame update. Being the game thread is confirmed in game by Task 3's log (thread
  id against the setup's).
- **eboot+0xda0a70** (8 ints: 138, 141, 139, 140, 142, −1, −1, −1). eboot+0x2064e0(owner) runs on a set change: it
  removes all 8 values from the int list at (owner + 0x28) + 0x60 (eboot+0x46a4c0) and adds the current set's value
  (eboot+0x469a50) unless it is −1, then rebuilds the effect list at owner + 0xb18 from the entries at owner + 0x1a0a0
  whose set is −1 or the current one. The values look like per-set tags (an id per set; Steel, id 2, has 139). Set 5 has −1,
  so nothing is added: Paper runs without a tag unless Task 5 shows it needs neon's 138.
- **Slots 114–118** are never set up: the Power Logger log of a full load lists slots 26 37 41 45 50 85 90 99 106 112
  147 150 153 157 163 190 192 193 197 198 200 and none of 114–118. Their unlock flags (power state + 0xe8 + slot × 4)
  are read at run time by Task 3's mod, which logs them once.

### Set 5 through the code that names sets (part 2, Task 5)

Each function of "Code that names sets one by one" (above), on set 5, with what the game showed (Paper 0.2 / 0.3):

| rva | Set 5's path | Matters? |
|---|---|---|
| 0x22d9c0 (drain) | no unlock slot checked; a drain never switches *to* 5 (its source sets are 0–4) | no |
| 0x2013d0 (buttons) | not in the table: buttons never pick 5 (F4 does) | no |
| 0x2143d0 (switch) | concrete's extra step skipped; **gives set 5 an energy maximum of 0** (owner + 0x1a1f0: 117 on smoke → 0 on 5 → 117 back) | **yes: fixed in Paper 0.3** (the maximum is held at the last shipped set's, neon's when seen) |
| 0x2e5e0 | `== 0 / 3 / 1` branches: set 5 takes neither | no crash; neon-only extras there are not given to Paper |
| 0x20deb0 | `!= 1 && != 4`, then `== 0` / `== 3` extras | as above |
| 0x266310 | `== 1 / 0 / 3 / 4` per-set values, else the default label | as above |
| 0x2590b0, 0x208520, 0x20d790, 0x210360, 0x4e9d60, 0x4f4210, 0x4f8ef0 | `== 3` / `== 4` (video, concrete) only | no |
| 0x264430, 0x265600, 0x556090, 0x485d10 (HUD) | pass the set on; the HUD's per-set lookup (0x2a82c0) returns its default for 5 | cosmetic: **the power meter is white** on Paper |

The per-set items list (owner + 0x1a0a0, applied by 0x2064e0) holds upgrade and effect entries, not the energy: making
0x2064e0 see set 0 on Paper did not change the maximum (run of Paper 0.3-dev), so Paper 0.3 does not do it.
In the game (Paper 0.3): every power fires as neon's, one bolt spends about one shot of energy, the energy survives a
switch back, no crash.
