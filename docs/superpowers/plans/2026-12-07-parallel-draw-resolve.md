# Parallel Draw Resolve Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lower the recording thread's per-draw CPU cost in the city (`par_busy` p50 14.7–15.7 ms at ~9.5k draws) by
computing each draw's register-derived state, and the residency of its small buffers, on worker threads ahead of it,
with a command stream identical to today's.

**Architecture:** "Parallel recording" in the Vulkan sense (secondary command buffers) would not help: the `vkCmd*`
calls already run on the emitter thread (`vk_emit.cpp`). What costs the time is the executor's own work per draw.
The stage-timing run of 2026-12-07 (city, 55 FPS) split the recording thread's 11.9 ms per frame into binding 6.7
(buffers 3.4, images 1.0, the rest 2.3), vertex/index 1.2, commands 1.7, targets, pipeline and barriers 0.5 each.
Each draw splits into two parts:
- **resolve**: values computed only from the draw's registers and its frontend preparation (viewports and
  scissors, the target key, vertex input descriptions, sampler parameters, texture memo keys, buffer ranges), plus a
  **speculative classification** of each small read-only buffer range against `BufferCache`: whether all its pages
  are in video memory, stamped with the cache's residency generation.
- **commit**: everything that changes the executor's caches and command state, in stream order: streaming into the
  ring, promotion, `BufferCache::Prepare` (uploads, barriers), image lookups, layouts, render passes and the
  commands. Commit takes a speculative classification only if the residency generation has not moved since it was
  made; otherwise it classifies again, exactly as today.

Why only classification of the buffer work moves: streaming allocates from the batch's ring and copies guest bytes
whose value depends on when the copy runs; `Prepare` records uploads and barriers. Both must stay in stream order.
Classification is a read of the block table, and the generation makes a stale read detectable for the cost of one
load. Images stay on commit: `ImageCache::Find` touches, uploads and evicts, and the texture memo hit is already the
cheap path (its key moves to resolve).

The plan has three stages:
1. Count how often a classification made some draws ahead would still hold (Task 2), and carve resolve out as a pure
   function still called inline, with its time measured (Task 3). Both are lossless.
2. A gate on those two numbers (Task 4).
3. If it passes, 2 resolver threads resolve draws ahead of the recording thread, each from its own register replica
   (the queue's journal replayed), while the recording thread commits in order (Tasks 5–7). A draw nobody has
   resolved yet is resolved inline by the recording thread itself.

**Expected gain, stated honestly:** resolve about 2–3 ms plus classification about 0.6 ms of the 14.7 ms, so
`par_busy` near 11.5 ms. The frontend (11.2 ms) and thread 1 then limit the frame: about 65–70 FPS in the city, not
more, unless a later plan moves those.

**Tech Stack:** C++23, clang-cl 23, Ninja, CMake; Vulkan backend in `src/runtime/gpu`. Tests are plain executables
returning their failure count, like `tests/pc_performance`.

**Spec:** `docs/superpowers/plans/2026-12-05-performance-mod-research.md` (§1 measurements, §7 profile and the
`/Ob2`/`-mcx16` result). Machine: Ryzen 7 7800X3D (8C/16T), RTX 4070. Six busy threads exist today: the game's main
thread, the command processor, frontend, recording, emitter and present threads.

## Global Constraints

- Lossless: the commands recorded with resolvers on must equal those recorded with them off. No quality trades
  (memory `perf-work-must-keep-visuals`).
- Switch: `SSPC_PAR_RESOLVE=off|verify|on`. It stays `off` by default until a verify run in Chinatown shows 0
  mismatches. Only then does `src/launcher/launch.cpp` default it to `on`.
- `SSPC_PAR_RESOLVE_WORKERS=1..4`, default `2`. `SSPC_PAR_RESOLVE_SPEC=off` turns the speculative classification off
  (resolvers then leave every buffer to commit).
- Resolver threads run at normal priority (they are on the frame's critical path). Each is named
  `SecondSonPC:GpuResolve<N>` and registered with `StallTrace` and `R10::SpreadThisThread`.
- Waits follow the queue's existing pattern: a bounded spin (`spin_ticks_`), then `std::atomic::wait`.
- `BufferCache` stays single-writer (the recording thread). Resolvers only read it, through `ClassifyShared`.
- No new dependencies. Build: `cmake --build build` with the VS 18 vcvars64 and `C:\Program Files\LLVM\bin` first on
  PATH. Never `-t clean`.
- `src/` must not name the bridge's namespace: write `GS::` (`namespace GS = Gpu::Shader;`), not `Shader::`.
- Experiments-page text in `src/launcher/app.cpp` is written in Russian, like its neighbours.

## Review Focus

1. **A residency change that does not bump the generation.** Every write to a `Block`'s `valid` or `bound`, every
   new leaf, and every applied invalidation must bump `residency_gen_` after the write. One missed site lets commit
   take a stale "all resident" and bind video memory the CPU has since overwritten: wrong textures or geometry.
   Test: Task 2's `SSPC_DIAG_SPEC=verify` compares `ClassifyShared` with `Classify` on every call in the gate run;
   Task 7's verify run compares whole resolves.
2. **Journal ring wrap with a slow resolver.** Thread 1 may reuse journal words only once every resolver has replayed
   past them, not just once `head_` has. Test: Task 5's stress test with a tiny ring.
3. **`kOpReset` / `kOpLoad` journal ops** must be replayed by resolvers exactly as by `ApplyJournal`. Test: Task 6's
   verify mode (mismatch counter), and Task 5's stress test with a reset mid-stream.
4. **Records that are not plain draws** always take the inline path: joined run members, a run lead with `members`,
   `SSPC_CITY_BATCH` batches, filtered draws, instanced batches (`inst_bind_`). Test: Task 7's verify run (mismatch
   counter by record kind).
5. **Shutdown mid-claim and slot reuse.** The recording thread must not move `head_` past a slot a resolver is still
   writing, and `Stop` must join resolvers that are waiting or working. Test: Task 5's stress test, with stop during
   load.

---

### Task 1: Dynamic state computed apart from its commands

Done in commits 2753e74..b7a6477 (19 checks pass; checked in game).

**Files:**
- Create: `src/runtime/gpu/vulkan/vk_draw_resolve.h`, `src/runtime/gpu/vulkan/vk_draw_resolve.cpp`
- Modify: `src/runtime/gpu/vulkan/vk_executor.cpp:4303` (`SetDynamicStateWhole`), the `SetDynamicState`
  incremental variant beside it, and `CMakeLists.txt` (the sources, plus a new `sspc_record_tests` target linking
  `sspc_runtime`)
- Test: `tests/record/test_draw_resolve.cpp`

**Interfaces:**
- Produces:
  ```cpp
  namespace SecondSon::Gpu::Vk {
  struct DynamicStateInputs {   // executor state the values depend on (movie box, jitter, stencil override: commit-side inputs)
      u32 max_viewport_width, max_viewport_height;
      bool movie_fit;           // movie_hit_: the centred 16:9 box
      u32 target_w, target_h;   // for the movie box
      // + the render-scale / jitter fields RecordDraw applies today, by name
  };
  struct DynamicStateValues {   // exactly what the commands are given
      std::array<VkViewport, 16> viewports; std::array<VkRect2D, 16> scissors; u32 count;
      float depth_bias_constant, depth_bias_clamp, depth_bias_slope;
      std::array<float, 4> blend_constants;
      u32 stencil_front_ref, stencil_back_ref, stencil_front_cmp, stencil_back_cmp,
          stencil_front_write, stencil_back_write;
      // + every other value SetDynamicStateWhole passes to a vkCmdSet*
      bool operator==(const DynamicStateValues&) const = default;
  };
  DynamicStateValues ComputeDynamicState(const Cp::RegisterFile& r, const GS::GraphicsPipelineState& st,
                                         bool indexed, const DynamicStateInputs& in);
  }
  ```
  - `Executor::EmitDynamicState(const DynamicStateValues&)` issues the commands.
  - `SetDynamicStateWhole` becomes `EmitDynamicState(ComputeDynamicState(...))`.
  - The incremental `SetDynamicState` compares against the last emitted `DynamicStateValues`.

- [ ] **Step 1: Write the failing test** in `tests/record/test_draw_resolve.cpp`. It uses a `CHECK(cond)` macro that
  counts failures, and `main` returns the count.
  - `dynamic_viewport_minus_w_to_w`: viewport 0 has xscale 960, xoffset 960, yscale -540, yoffset 540, zscale 0.5 and
    zoffset 0.5; VTE has the z scale/offset bits set; `PA_CL_CLIP_CNTL` bit 19 is 0. Expect `count == 1`,
    `viewports[0].minDepth == 0.0f` and `maxDepth == 1.0f`.
  - `dynamic_scissor_intersection`: screen 0,0–1920,1080, window 0,0–1280,720, generic 100,100–4000,4000. Expect
    scissor 100,100–1280,720.
  - `dynamic_movie_fit_changes_only_viewport`: the same registers with `movie_fit` false and then true, on a 2560×1080
    target. The scissors are equal and viewport 0 is the centred 16:9 box (x 320, width 1920).
  - `dynamic_values_equal_is_fieldwise`: two values that differ only in `stencil_back_ref` compare unequal.
- [ ] **Step 2: Run it and make sure it fails.** Run `cmake --build build --target sspc_record_tests` and expect a
  build failure: `vk_draw_resolve.h` not found.
- [ ] **Step 3: Implement `ComputeDynamicState` and `EmitDynamicState`.** Move the arithmetic of
  `SetDynamicStateWhole` verbatim and move only the `Fn()` calls to the emit side. Every executor member it read
  becomes a field of `DynamicStateInputs`.
- [ ] **Step 4: Run the tests and the full build.** Run `build\bin\sspc_record_tests.exe` (expect exit 0) and
  `cmake --build build` (expect exit 0).
- [ ] **Step 5: Check in game.** Play 2 minutes in Chinatown and play one in-engine movie; the image looks
  unchanged and `hitches.txt` shows no new error.
- [ ] **Step 6: Commit** `vk_draw_resolve.*`, `vk_executor.cpp`, `CMakeLists.txt` and `tests/record` with the message
  "Record: dynamic state computed apart from its commands".


### Task 2: Residency generation, shared classification and the hold counters

**Files:**
- Modify: `src/runtime/gpu/vulkan/vk_buffer_cache.h/.cpp` (`leaves_`, the `Block` writers at today's lines 275,
  325, 750, 797, 1062, 1512–1513, `GetBlock`, `ApplyInvalidations`), `vk_draw_resolve.h` (`SpecWindow`),
  `vk_executor.h/.cpp` (`GuestRangeImpl`'s classify, `RecordDraw`'s entry), `src/runtime/gpu/native_backend.cpp`
  (a log line beside "buffers per frame")
- Test: `tests/record/test_draw_resolve.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // BufferCache
  u64 ResidencyGen() const;      // residency_gen_.load(acquire); bumped (release) after every valid/bound write,
                                 // new leaf and applied invalidation batch
  void ApplyPending();           // public ApplyInvalidations (commit calls it before comparing generations)
  // Thread-safe against the single writer; never applies invalidations, never changes state.
  Residency ClassifyShared(u64 addr, u64 size, Range& out, u64& gen) const; // gen: ResidencyGen() read first

  // vk_draw_resolve.h: the last 64 generations seen at draw starts
  class SpecWindow {
  public:
      void Push(u64 gen);
      bool HeldFor(u32 draws_back, u64 now) const; // the generation `draws_back` draws ago equals `now`
  };
  ```
  - `leaves_` becomes `std::vector<std::atomic<Leaf*>>` (sized once, as today at line 110) plus
    `std::vector<std::unique_ptr<Leaf>> owned_leaves_`; `GetBlock` stores the new pointer with release.
  - Writers of `valid`/`bound` go through `std::atomic_ref` relaxed stores; `ClassifyShared` reads with
    `std::atomic_ref` relaxed loads, so the race is defined. Shadow writes (`sh.valid`, `d.sh->valid`) are not
    residency and stay as they are.
- [ ] **Step 1: Write the failing tests.**
  - `spec_window_holds_when_unchanged`: push 7 twenty times; `HeldFor(16, 7)` is true and `HeldFor(16, 8)` false.
  - `spec_window_short_history_does_not_hold`: after 3 pushes of 7, `HeldFor(4, 7)` is false.
  - `spec_window_wraps`: push 1..100; `HeldFor(1, 100)` is false, `HeldFor(1, 99)` true, `HeldFor(64, 36)` true,
    `HeldFor(65, 35)` false.
- [ ] **Step 2: Run them and make sure they fail.** Expect a build failure: `SpecWindow` undefined.
- [ ] **Step 3: Implement `SpecWindow`, `ResidencyGen`, `ApplyPending` and `ClassifyShared`.** `ClassifyShared` is
  `Classify` without `ApplyInvalidations`, reading leaves and blocks atomically.
- [ ] **Step 4: Add the diagnostic `SSPC_DIAG_SPEC=1|verify`** (off by default, read once).
  - `RecordDraw`'s entry pushes `buffers_.ResidencyGen()` into a member `SpecWindow`.
  - In `GuestRangeImpl`, after `Classify` returns `All`, count `spec_all` and, for k in 4, 16 and 64, `spec_held[k]`
    when `HeldFor(k, ResidencyGen())`.
  - `verify` also calls `ClassifyShared` beside each `Classify` and counts `spec_shared_mismatch` when the
    residency or the range differs.
  - Every 10 s, `native_backend.cpp` logs "speculation per frame: all-resident classifications N, would hold 4/16/64
    draws ahead A/B/C %, shared mismatches M".
- [ ] **Step 5: Run the tests and the full build** (exit 0 for both).
- [ ] **Step 6: Commit** with the message "BufferCache: residency generation and a thread-safe classification
  (SSPC_DIAG_SPEC counters)".

### Task 3: The whole draw resolve, still inline, with its time measured

**Files:**
- Modify: `src/runtime/gpu/vulkan/vk_draw_resolve.h/.cpp`, `vk_executor.cpp` (`RecordDraw` from about :5438,
  `BindStage` from :3563, `GuestRangeImpl` from :2442), `vk_executor.h`, `src/runtime/gpu/frame_log.h/.cpp`
  (a `resolve_ms` column)
- Test: `tests/record/test_draw_resolve.cpp`

**Interfaces:**
- Consumes: Task 1's `DynamicStateValues`, `ComputeDynamicState`; Task 2's `ClassifyShared`, `ResidencyGen`,
  `ApplyPending`.
- Produces:
  ```cpp
  struct SpecRange {                     // a speculative classification
      bool all = false;                  // Residency::All when made
      u64 gen = 0;                       // ResidencyGen() it was made at
      VkBuffer buffer = VK_NULL_HANDLE;
      u64 offset = 0, avail = 0;
      bool operator==(const SpecRange&) const = default;
  };
  struct StageResolve {                  // one stage's plan
      struct Buffer { u64 address, size; bool written; SpecRange spec; bool operator==(const Buffer&) const = default; };
      std::vector<Buffer> buffers;       // plan.buffers' Guest entries, in plan order
      std::vector<u64> tex_memo_keys;    // TexMemoKey(desc.raw, flags), in plan.images order
      std::vector<SamplerParams> samplers; // BuildSamplerParams' result, in plan.samplers order
      u64 layout_signature;
      bool operator==(const StageResolve&) const = default;
  };
  struct DrawResolve {
      u64 record_seq;                    // the queue index it was resolved for (0: inline)
      bool filtered;                     // Executor::DrawFiltered
      TargetKeyInputs targets;           // what target_cache_.in is built from, minus images_.Epoch()
      std::vector<VertexInputResolve> vertices; // vbind/vattr descriptions + guest ranges, no VkBuffer
      DynamicStateValues dynamic;        // with the inputs Task 1 named filled at commit
      StageResolve vs, ps;
      bool operator==(const DrawResolve&) const = default;
  };
  void ResolveDraw(const Cp::RegisterFile& r, const Cp::DrawDescriptor& d, const PreparedCommand& pc,
                   const ResolveContext& ctx, const BufferCache* spec_cache, DrawResolve& out);
  ```
  - `spec_cache == nullptr` leaves every `spec.all` false (`SSPC_PAR_RESOLVE_SPEC=off`). Only ranges that are
    read-only and at most 16 KiB (`kStreamMax`) are classified.
  - `TargetKeyInputs` is today's `Executor::TargetInputs` (`vk_executor.h:530`), moved into `vk_draw_resolve.h`
    with `epoch` left for commit to fill.
  - `VertexInputResolve` holds one `vbind` entry, one `vattr` entry (the types those vectors have today) and
    `u64 address, size`.
  - `SamplerParams` (`vk_formats.h:150`) gets a defaulted `operator==` if it has none.
  - `ResolveContext` holds the constant device limits resolve reads (`min_storage_buffer_alignment`, viewport
    maxima).
  - `GuestRange(..., const SpecRange* spec)`: at its top, `buffers_.ApplyPending()`; if `spec && spec->all &&
    spec->gen == buffers_.ResidencyGen()`, take `spec`'s buffer, offset and avail and count `spec_used`; else run
    today's path and count `spec_stale` when `spec->all` was set.
  - `RecordDraw(const Cp::DrawDescriptor&, const PreparedCommand&, u64 t0, const DrawResolve& res)` and
    `BindStage(..., const StageResolve& res)` read their inputs from `res`. The old `RecordDraw` signature resolves
    into a member `inline_res_` and calls the new one.
- [ ] **Step 1: Write the failing tests.**
  - `resolve_is_deterministic`: one register file and preparation resolved twice compare equal.
  - `resolve_reuses_capacity`: a draw with 8 buffers, then one with 2, into the same object: `vs.buffers.size() ==
    2`, capacity 8 or more.
  - `resolve_filtered_draw`: a draw `DrawFiltered` refuses (primitive None) has `filtered == true` and empty
    stages.
  - `resolve_without_cache_has_no_spec`: with `spec_cache == nullptr`, every `vs.buffers[i].spec.all` is false.
  - Build the `PreparedCommand` from a `GS::StageView` with a hand-made `plan`: 2 buffers, 1 image, 1 sampler.
- [ ] **Step 2: Run them and make sure they fail.** Expect a build failure: `ResolveDraw` undefined.
- [ ] **Step 3: Implement `ResolveDraw` and the commit side.** Move each computation named in `DrawResolve` out of
  `RecordDraw`/`BindStage`. Anything that writes `buffers_`, reads or writes `images_`, `tex_memo_`, `target_cache_`
  contents, `cur_`, `rendering_` or the stream ring stays in commit. Time `ResolveDraw` with `__rdtsc` and add it to
  the frame log as `resolve_ms`; add `spec_used`/`spec_stale` per frame to the speculation log line.
- [ ] **Step 4: Run the tests and the full build** (exit 0 for both).
- [ ] **Step 5: Check in game.** 2 minutes in Chinatown and one movie with `SSPC_DIAG_SPEC=verify`: the image looks
  unchanged, `shared mismatches` stays 0, and `spec_used` is most of the all-resident small classifications.
- [ ] **Step 6: Commit** with the message "Record: a draw's resolve apart from its commit (inline), resolve_ms in the
  frame log".

### Task 4: Gate: is resolve worth moving?

- [ ] **Step 1: Run the measurement.** The user runs `timings_city.cmd` with `SSPC_DIAG_SPEC=verify` added, in
  Chinatown for at least 2 minutes (several 10 s windows), and closes the game with Alt+F4.
- [ ] **Step 2: Read the numbers.** City frames only (`draws >= 8000`): p50 of `resolve_ms`, `par_busy_ms`,
  `front_busy_ms`; the speculation lines' hold at 16 draws and shared mismatches.
- [ ] **Step 3: Decide.**
  - Shared mismatches above 0: a missed generation bump (Review Focus 1). Fix it in Task 2's code first.
  - **Go with speculation** if `resolve_ms` p50 is 3 ms or more and hold at 16 is 70 % or more.
  - **Go without speculation** (`SSPC_PAR_RESOLVE_SPEC=off` becomes the default, and the classification time leaves
    the projection) if `resolve_ms` p50 minus `t_classify` is still 3 ms or more.
  - **Stop** otherwise. Write the result into §7 of the research notes; the next plan would look at the frontend
    and thread 1 instead.
  - Either way, `par_busy_ms` must not have risen by more than 0.3 ms compared with `2026-12-07_04-20-53`, since the
    refactor alone should cost nothing.

### Task 5: The claim protocol between the recording thread and resolvers

**Files:**
- Create: `src/runtime/gpu/resolve_slots.h` (header-only)
- Test: `tests/record/test_resolve_slots.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // One state word per queue slot: (seq << 2) | state.
  enum class SlotState : u8 { Pending = 0, Working = 1, Done = 2, Inline = 3 };
  class ResolveSlots {
  public:
      explicit ResolveSlots(u32 slots);           // a power of two (ParallelCp::kSlots)
      void Publish(u64 seq);                      // thread 1 / frontend: record `seq` may be resolved
      bool TryClaim(u64 seq);                     // resolver: Pending(seq) -> Working(seq)
      void Finish(u64 seq);                       // resolver: Working(seq) -> Done(seq) (notifies)
      // recording thread: Done -> use the resolver's result; Pending -> claimed Inline, resolve yourself;
      // Working -> waits (spin, then atomic wait) until Done
      enum class Take : u8 { Resolved, Inline };
      Take TakeFor(u64 seq, u64 spin_ticks);
  };
  // Journal space: the oldest word any reader still needs.
  class JournalReaders {
  public:
      explicit JournalReaders(u32 readers);
      void Advance(u32 reader, u64 word);         // reader replayed up to `word`
      u64 Oldest() const;                         // thread 1 may reuse words below this
  };
  ```

- [ ] **Step 1: Write the failing tests.**
  - `slot_inline_when_pending`: after `Publish(5)`, `TakeFor(5)` returns `Inline`, and a later `TryClaim(5)` returns
    false.
  - `slot_resolved_when_done`: after `Publish(5)`, `TryClaim(5)` and `Finish(5)`, `TakeFor(5)` returns `Resolved`.
  - `slot_seq_guards_reuse`: with `ResolveSlots(8)`, after `Publish(3)`, `TryClaim(11)` (the same slot, a later lap)
    returns false.
  - `journal_oldest_is_min`: readers at 100, 40 and 70 give `Oldest() == 40`.
  - `stress_order_and_wrap` (Review Focus 2 and 5): one producer, 2 resolver threads and one consumer over 2,000,000
    seqs on `ResolveSlots(16)`. Each resolver writes `seq * 3` into a result array, and the consumer checks every
    value it takes as `Resolved` and computes the rest itself. Assert:
    - the consumer saw every seq exactly once and in order;
    - every `Resolved` value is `seq * 3`;
    - no resolver ever finished a seq after the consumer had passed it.
  - The same stress test runs a second time with a stop at seq 1,000,000: every thread joins within 1 s.
- [ ] **Step 2: Run them and make sure they fail.** Expect a build failure: `resolve_slots.h` not found.
- [ ] **Step 3: Implement both classes.** One `std::atomic<u64>` per slot, aligned to 64 bytes, with CAS on
  `(seq << 2) | state`. `JournalReaders` keeps one 64-byte-aligned atomic per reader; `Oldest` is their minimum.
- [ ] **Step 4: Run the tests 10 times in a row.** `for /L %i in (1,1,10) do build\bin\sspc_record_tests.exe`;
  every run must exit 0.
- [ ] **Step 5: Commit** with the message "Record: the resolve slots' claim protocol".

### Task 6: Resolver threads in the parallel command processor

**Files:**
- Modify: `src/runtime/gpu/parallel_cp.h/.cpp` (the threads, the journal bound, `Loop`'s take),
  `src/runtime/gpu/r10/spread.h/.cpp` (`Heavy::Resolve0 = 6`, then `Resolve0 + n`),
  `src/runtime/gpu/stall_trace.h` (`Role::Resolve`), `src/runtime/gpu/frame_log.h/.cpp` (columns `res_used`,
  `res_inline`, `res_mismatch`, `spec_used`, `spec_stale`)

**Interfaces:**
- Consumes: `ResolveDraw`, `DrawResolve`, `RecordDraw(..., const DrawResolve&)` (Task 3); `ResolveSlots`,
  `JournalReaders` (Task 5); `BufferCache::ClassifyShared` (Task 2).
- Produces: `ParallelTotals::res_used`, `res_inline`, `res_mismatch`, `res_mismatch_by_kind[4]` (plain, lead,
  member, batch), and `ParallelCp::ResolverLoop(u32 n)`.

- [ ] **Step 1: Resolver loop.** `ResolverLoop(n)` keeps its own `Cp::RegisterFile` and replays every journal record
  in order, including `kOpReset`/`kOpLoad`, with the same code as `ApplyJournal`, factored out to take the file and
  the cursor as arguments. Over records in `[head_, source)`, where `source` is `fhead_` in frontend-thread mode
  and `tail_` otherwise:
  - It considers only `Kind::Draw` records with no `joined`, no `members` and not batched (Review Focus 4).
  - Records where `seq % workers == n` are resolved with `TryClaim` → `ResolveDraw` (with the executor's
    `BufferCache` unless speculation is off) into `resolves_[seq & slot_mask_]` → `Finish`.
  - After each journal record it calls `JournalReaders::Advance(n, word)`.
- [ ] **Step 2: Journal bound.** Thread 1's journal room check uses `min(the current bound,
  JournalReaders::Oldest())` when resolvers run.
- [ ] **Step 3: The recording thread's take.** In `Loop`, before executing a draw record, call
  `TakeFor(h, spin_ticks_)`:
  - On `Resolved`, record with `resolves_[slot]`.
  - On `Inline`, call `ResolveDraw` into `inline_res_` as today.
  - In `verify` mode, a `Resolved` draw is also resolved inline. The two are compared with `==` after clearing
    every `spec` field (speculations legitimately differ in `gen`); `GuestRange` separately asserts that a taken
    speculation equals what `Classify` returns now. A difference counts `res_mismatch` by kind, logs the first 8
    with the record's seq, and records the inline result.
- [ ] **Step 4: Start and stop.**
  - Start `SSPC_PAR_RESOLVE_WORKERS` resolvers next to the recording thread when `SSPC_PAR_RESOLVE` is `verify` or
    `on`.
  - `Stop` sets a flag, wakes the resolvers and joins them before the recording thread exits (Review Focus 5).
  - With the switch `off`, no resolver exists and `Loop` takes the inline path without touching `ResolveSlots`.
- [ ] **Step 5: Build and run the tests** (exit 0 for both).
- [ ] **Step 6: Commit** with the message "ParallelCp: resolver threads resolve draws ahead of the recording thread
  (SSPC_PAR_RESOLVE, off by default)".

### Task 7: Switch, launcher, verify and measure runs

**Files:**
- Modify: `src/launcher/app.cpp` (the experiments list, near `SSPC_VK_EMIT_BATCH` at :296),
  `src/launcher/launch.cpp` (only in Step 4), `docs/superpowers/plans/2026-12-05-performance-mod-research.md` (§8)

- [ ] **Step 1: Add the experiments entry.**
  `{"SSPC_PAR_RESOLVE", "Параллельная подготовка отрисовок", "Значения каждой отрисовки и размещение её буферов вычисляются заранее в 2 потоках; поток записи только записывает команды."}`.
- [ ] **Step 2: Verify run.** The user runs `SSPC_PAR_RESOLVE=verify` for 5 minutes: Chinatown, a fight, one movie,
  and a resolution change in the menu. Expect:
  - `res_mismatch` is 0 for the whole session;
  - `res_used` is more than 50 % of city draws;
  - no error in the session log.
- [ ] **Step 3: Measure run.** The user runs `SSPC_PAR_RESOLVE=on` in Chinatown with `SSPC_GPU_TIMINGS` unset.
  Compare city-frame p50 values with session `2026-12-06_19-34-54`: `par_busy_ms`, `cp_ms`, `front_busy_ms` and
  frame time.
  - Expect `par_busy_ms` to drop by at least 2/3 of Task 4's `resolve_ms`.
  - Name the thread that limits the frame now.
- [ ] **Step 4: Default on**, only if Steps 2 and 3 pass: add `{"SSPC_PAR_RESOLVE", "on"}` to `launch.cpp`'s defaults
  next to `SSPC_VK_EMIT_BATCH`.
- [ ] **Step 5: Record the results** in §8 of the research notes, including the speculation hit rate.
- [ ] **Step 6: Commit** with the message "Parallel draw resolve: verified (0 mismatches) and measured; on by default"
  (or "...; off" with the reason).
