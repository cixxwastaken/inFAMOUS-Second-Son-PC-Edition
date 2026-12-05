# Paper power set, part 1: research Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Find out how inFAMOUS: Second Son stores, switches and sizes its power sets and how a power chooses its
effects, and decide between a real fifth set (approach 1), a reserved set id (approach 2), or stopping.

**Architecture:** Ghidra exports (`tools/ghidra/ExportFunctions.java`, read in this session; ChatGPT has no uploads
left) find the code; small log-only SecondSonPC mods (`sdk/examples/*_probe`) confirm it in the running game. Every
finding goes into `tools/ghidra/README.md`; the outcome goes into the spec's new "Research outcome" section, from which
part 2 (the Paper mod) is planned.

**Tech Stack:** Ghidra 11.4.3 headless (`C:\ghidra`, project `C:\Temp\ghidra_iss` / `iss`, image base 0x100000),
Python 3 (`toolchain\python\python.exe -I`) over `C:\Temp\eboot.elf` and `art\cache\*.xpps`, C plugins against
`sdk/include/sspc_plugin.h`, CMake + Ninja (MSVC environment + `C:\Program Files\LLVM\bin` on PATH).

**Spec:** `docs/superpowers/specs/2026-12-05-paper-power-set-design.md`

## Global Constraints

- Never changing the game's files (eboot.bin, art): all changes are made in memory by the mod.
- Probe mods change nothing: every hook returns `SSPC_CALL_ORIGINAL` and writes no game memory. The one exception is
  Task 5's Effect Probe, which changes one argument of one call and says so in its `mod.json`.
- POWERK slot = name index − 2; power objects at owner + 0xff0 + slot * 8; other data from owner + 0x16e0.
- Rvas are eboot rvas; Ghidra's `FUN_00XXXXXX` is rva 0x00XXXXXX − 0x100000.
- `mod.json` files are written without a byte-order mark (the loader refuses one).
- Dev install: `C:\Games\Infamous PC Ports\dev\inFAMOUS Second Son Remastered` (its `mods\` folder is ours; its log is
  `logs\SecondSonPC.log`).

## Review Focus

- A probe hook's pin must come from the export's pins file (size, FNV-1a, a prologue of ≥14 bytes with no branch or
  RIP-relative operand); a wrong pin makes the probe refuse to load, which is the safe failure, not a crash.
- A probe that keeps a game pointer (an owner, a set object) and reads it on a later frame can read freed memory after
  a save is loaded; probes read only inside hooks, from the registers of that call.
- Set ids seen in the game must cover all four shipped sets (smoke, neon, video, concrete), or the table-size work
  rests on a guess.
- "Four entries" must be shown in code (an array bound, a loop limit, a compare), not assumed from four names.
- The outcome must name every table found with its owner offset and size; approach 1's plan depends on the full list.

---

### Task 1: Find where the current power set lives

**Files:**
- Modify: `tools/ghidra/ExportFunctions.java` (add `depth:N` for callees N levels deep, default 1)
- Modify: `tools/ghidra/README.md` (new section "Power sets")

**Interfaces:**
- Produces: the set field (owner or player offset, type), the set-switch function (rva, pin), the set ids as the code
  compares them.

- [x] **Step 1: Export the drain natives and their callees two levels deep**

Run: `analyzeHeadless … ExportFunctions.java C:\Temp\powers_out sets1 0x1adc0 0x216e0 0x1c430 0x22cc0 callees depth:2`
(DRAIN_POWER_SOURCE, IS_DRAINABLE, SET_DRAIN_PARAMS, SET_DRAIN_HANDLER)
Expected: `sets1_decomp.txt` with those four handlers and their callees.

- [x] **Step 2: Read it and find the write of the current set**

Find the function that stores a new set id (an int compared with small constants, written to a fixed offset of the
power owner or the hero) and any per-set lookup it does. Record the field, the function's rva and its pin, and the id
values in the README's "Power sets" section.

- [ ] **Step 3: Commit**

```bash
git add tools/ghidra/ExportFunctions.java tools/ghidra/README.md
git commit -m "Research: where the current power set lives"
```

### Task 2: Set Probe, confirming the set ids in the game

**Files:**
- Create: `sdk/examples/set_probe/set_probe.c`, `sdk/examples/set_probe/mod.json` (name "Set Probe")
- Modify: `CMakeLists.txt` (the examples foreach: `set_probe` → mod "Set Probe")

**Interfaces:**
- Consumes: Task 1's set-switch function (rva, pin) and its argument registers.
- Produces: the id of each shipped set, confirmed in the log.

- [ ] **Step 1: Write the probe**

`sspc_plugin_load` verifies and register-hooks the set-switch function; the pre callback logs
`set_probe: set <old> -> <new>` (old read from the set field through the call's own registers) and returns
`SSPC_CALL_ORIGINAL`.

- [ ] **Step 2: Build and install**

Run the MSVC + LLVM environment build of target `sspc_example_set_probe`, copy `build\sdk\mods\Set Probe` into the dev
install's `mods\`.
Expected: `[2/3] Linking C shared library "sdk\mods\Set Probe\plugin.dll"`; `mod.json` starts with `{`.

- [ ] **Step 3: In the game (user), drain one source of each set the save has**

Expected in `logs\SecondSonPC.log`: `Set Probe 0.1 … loaded, 1 hook(s)`, then one `set_probe: set A -> B` line per
drain, with a distinct id for each set drained.

- [ ] **Step 4: Record the ids in the README and commit**

```bash
git add sdk/examples/set_probe CMakeLists.txt tools/ghidra/README.md
git commit -m "Research: Set Probe, the power set ids"
```

### Task 3: Every per-set table and its size

**Files:**
- Modify: `tools/ghidra/ExportFunctions.java` (add `field:0xNNN`: every function with a memory operand of that
  displacement)
- Modify: `tools/ghidra/README.md` ("Power sets": a table list)

**Interfaces:**
- Consumes: Task 1's set field offset.
- Produces: a list of `{owner offset, entry size, entry count, functions that index it}`.

- [ ] **Step 1: Export every function that reads the set field**

Run: `… sets2 field:<set field offset>`
Expected: `sets2_decomp.txt`; the run log names the count.

- [ ] **Step 2: Find each array indexed by the set id and its bound**

For each, the base offset, the stride, and the count shown by code (a compare with 4 or 5, a loop limit, an array
followed by another field at base + 4 * stride). Include the shield code's owner + 0x1f788 + set * 8. Record them.

- [ ] **Step 3: Commit**

```bash
git add tools/ghidra/ExportFunctions.java tools/ghidra/README.md
git commit -m "Research: the per-set tables"
```

### Task 4: Is there a reserved set id?

**Files:**
- Modify: `tools/ghidra/README.md` ("Power sets": the id list)

**Interfaces:**
- Consumes: Tasks 1–3 (ids, tables).
- Produces: every set id the game defines, used or not, with its name if one exists.

- [ ] **Step 1: Find the set id names**

Search the big name table (rva 0xdac120) for the family holding Smoke / Neon (or Laser) / Tv / Concrete in id order,
and the scripts' `Power_Set_*` debug functions in `hero_rig_powers.sprig` (calls in `core_common.sprig.xpps`, decoded
like the `SET_POWER_TRAIT` blocks) for the ids each one passes; note `Power_Set_IONIC`'s.

- [ ] **Step 2: Record whether an id exists that no shipped set uses and whether the tables of Task 3 have room for it**

- [ ] **Step 3: Commit**

```bash
git add tools/ghidra/README.md
git commit -m "Research: the set ids, used and reserved"
```

### Task 5: How a power chooses its effects

**Files:**
- Create: `sdk/examples/effect_probe/effect_probe.c`, `sdk/examples/effect_probe/mod.json` (name "Effect Probe")
- Modify: `CMakeLists.txt` (`effect_probe` → mod "Effect Probe")
- Modify: `tools/ghidra/README.md` (section "Power effects")

**Interfaces:**
- Consumes: `SET_POWER_TRAIT` (eboot+0x213b50: owner rdi, slot esi, role edx, xmm0, ecx, r8, r9, four stack
  arguments) as in Power Logger; LaserBeamTest showed copying slot 106's handler record also copies its look.
- Produces: which argument or record field names a power's effects.

- [ ] **Step 1: Write the probe**

On neon's bolt (slot 90, role 10), the pre callback replaces one `SET_POWER_TRAIT` argument with the value video's bolt
(slot 147) passes, chosen by a number in `effect_probe.txt` next to the plugin (0 = none, 1 = ecx, 2 = r8, 3 = stack 1,
4 = stack 3); it logs `effect_probe: neon bolt arg <n> 0x<old> -> 0x<new>`. This probe changes the game, so it is
named as an experiment in its `mod.json` description.

- [ ] **Step 2: Build, install, and run once per choice (user)**

Expected: the log line for each run, and the user's note of how neon's bolt looked in that run.

- [ ] **Step 3: Record which argument carries the look and commit**

```bash
git add sdk/examples/effect_probe CMakeLists.txt tools/ghidra/README.md
git commit -m "Research: how a power chooses its effects"
```

### Task 6: Decision

**Files:**
- Modify: `docs/superpowers/specs/2026-12-05-paper-power-set-design.md` (new section "Research outcome")

- [ ] **Step 1: Write the outcome**

From Tasks 1–5: approach 1 (with the list of tables to grow and the code that bounds them), approach 2 (the reserved
id), or stop (why). Say which Paper powers can get Celia's effects.

- [ ] **Step 2: Commit, and write part 2's plan (the Paper mod) from it**

```bash
git add docs/superpowers/specs/2026-12-05-paper-power-set-design.md
git commit -m "Paper: research outcome"
```
