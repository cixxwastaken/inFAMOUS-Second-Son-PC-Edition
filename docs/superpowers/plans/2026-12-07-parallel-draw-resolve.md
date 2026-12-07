# Parallel Draw Resolve Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lower the recording thread's per-draw CPU cost in the city (now `par_busy` p50 15.7 ms at ~9.5k draws)
by computing each draw's register-derived state on worker threads ahead of it, with a command stream identical to
today's.

**Architecture:** "Parallel recording" in the Vulkan sense (secondary command buffers) would not help: the `vkCmd*`
calls already run on the emitter thread (`vk_emit.cpp`). What costs the time is the executor's own work per draw
(`BindStage` 9 %, `RecordDraw` 8 %, `GuestRangeImpl` 6 %, the register journal 5 %, then a long flat tail), and it
splits into two parts:
- **resolve**: values computed only from the draw's registers and its frontend preparation. Examples are the
  viewports and scissors, the target key, vertex input descriptions, sampler parameters, texture memo keys and buffer
  ranges.
- **commit**: everything that reads or changes the executor's caches and command state. Examples are buffer and image
  lookups, uploads, barriers, layouts, render passes and the commands themselves.

The plan has two stages:
1. Carve resolve out of `RecordDraw`/`BindStage` as a pure function, still called inline, and measure its share. This
   step is lossless on its own.
2. If the share is worth it, let 2 resolver threads compute resolves ahead of the recording thread, each from its own
   register replica (the queue's journal replayed), while the recording thread commits in order.

The recording thread never waits long for a resolver. A draw nobody has resolved yet is resolved inline by the
recording thread itself.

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
- `SSPC_PAR_RESOLVE_WORKERS=1..4`, default `2`.
- Resolver threads run at normal priority (they are on the frame's critical path). Each is named
  `SecondSonPC:GpuResolve<N>` and registered with `StallTrace` and `R10::SpreadThisThread`.
- Waits follow the queue's existing pattern: a bounded spin (`spin_ticks_`), then `std::atomic::wait`.
- No new dependencies. Build: `cmake --build build` with the VS 18 vcvars64 and `C:\Program Files\LLVM\bin` first on
  PATH.
- Experiments-page text in `src/launcher/app.cpp` is written in Russian, like its neighbours.

## Review Focus

1. **Journal ring wrap with a slow resolver.** Thread 1 may reuse journal words only once every resolver has replayed
   past them, not just once `head_` has. Otherwise a resolver replays overwritten registers. Test: Task 4's stress
   test, which uses a tiny journal.
2. **`kOpReset` / `kOpLoad` journal ops** (a context reset or load) must be replayed by resolvers exactly as by
   `ApplyJournal`. Test: Task 4, a reset in the middle of the stream.
3. **Records that are not plain draws** must always take the inline path: joined run members (`joined`), a run lead
   with `members`, `SSPC_CITY_BATCH` batches, and filtered draws. Their registers are not the record's own. Test:
   Task 5's verify run covers them (mismatch counter by record type).
4. **Executor-state adjustments** must stay on the commit side, applied to the resolved values: the movie 16:9
   viewport (`movie_hit_`), upscaler jitter (`up_`, `jitter_draw_`), render scale and `max_viewport_width`. Otherwise
   resolutions or movies differ with resolvers on. Test: Task 1's test checks that `ComputeDynamicState` takes them
   as inputs; Task 6 adds a movie and a resolution change to the verify run.
5. **Shutdown mid-claim and slot reuse.** The recording thread must not move `head_` past a slot that a resolver is
   still reading, and `Stop` must join resolvers that are waiting or working. Test: Task 4's stress test, with stop
   during load.

---

### Task 1: Dynamic state computed apart from its commands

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
  struct DynamicStateInputs {   // executor state the values depend on (Review Focus 4)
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

### Task 2: The whole draw resolve, still inline, with its time measured

**Files:**
- Modify: `src/runtime/gpu/vulkan/vk_draw_resolve.h/.cpp`, `vk_executor.cpp` (`RecordDraw` from :5611,
  `BindStage` from :3595), `vk_executor.h`, `src/runtime/gpu/frame_log.h/.cpp` (a `resolve_ms` column)
- Test: `tests/record/test_draw_resolve.cpp`

**Interfaces:**
- Consumes: Task 1's `DynamicStateValues`, `ComputeDynamicState`.
- Produces:
  ```cpp
  struct StageResolve {                  // one stage's plan, cache-free
      struct Buffer { u64 address, size, align; bool written; };
      std::vector<Buffer> buffers;       // BindStage's GuestRange arguments, in plan order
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
      DynamicStateValues dynamic;        // with the inputs Task 1 named filled at commit (Review Focus 4)
      StageResolve vs, ps;
      bool operator==(const DrawResolve&) const = default;
  };
  void ResolveDraw(const Cp::RegisterFile& r, const Cp::DrawDescriptor& d, const PreparedCommand& pc,
                   const ResolveContext& ctx, DrawResolve& out); // `out`'s vectors keep their capacity
  ```
  - `TargetKeyInputs` is today's `Executor::TargetInputs` (`vk_executor.h:530`), moved into `vk_draw_resolve.h`
    with `epoch` left for commit to fill.
  - `VertexInputResolve` is a new struct holding one `vbind` entry, one `vattr` entry (with the types those vectors
    have today) and `u64 address, size`: what the `vs.plan.vertices` loop builds, without the `VkBuffer`.
  - `SamplerParams` (`vk_formats.h:150`) gets a defaulted `operator==` if it has none.
  - `ResolveContext` holds the device limits that resolve reads (`min_storage_buffer_alignment`, viewport maxima).
    These are constant after startup.
  - `Executor::RecordDraw(const Cp::DrawDescriptor&, const PreparedCommand&, u64 t0, const DrawResolve& res)` and
    `BindStage(..., const StageResolve& res)` read their inputs from `res`.
  - The old `RecordDraw` signature calls `ResolveDraw` into a member `DrawResolve inline_res_`, then the new one.

- [ ] **Step 1: Write the failing tests.**
  - `resolve_is_deterministic`: one register file and preparation resolved twice into two `DrawResolve`s compare
    equal.
  - `resolve_reuses_capacity`: resolving a draw with 8 buffers, then one with 2, into the same object leaves
    `vs.buffers.size() == 2` and the capacity at 8 or more.
  - `resolve_filtered_draw`: a draw `DrawFiltered` refuses (primitive None) has `filtered == true` and empty
    stages.
  - Build the `PreparedCommand` from a `GS::StageView` with a hand-made `plan`: 2 buffers, 1 image, 1 sampler.
- [ ] **Step 2: Run them and make sure they fail.** Expect a build failure: `ResolveDraw` undefined.
- [ ] **Step 3: Implement `ResolveDraw`.** Move each cache-free computation named in `DrawResolve` out of
  `RecordDraw`/`BindStage`. Anything that reads `images_`, `buffers_`, `tex_memo_`, `target_cache_` contents,
  `cur_`, `rendering_` or the stream ring stays in commit. Time `ResolveDraw` with `__rdtsc` on the recording thread
  and add the result to the frame log as `resolve_ms`.
- [ ] **Step 4: Run the tests and the full build** (exit 0 for both).
- [ ] **Step 5: Commit** with the message "Record: a draw's resolve apart from its commit (inline), resolve_ms in the
  frame log".

### Task 3: Gate: is resolve worth moving?

- [ ] **Step 1: Run the measurement.** The user plays Chinatown on the Task 2 build (the same route as session
  `2026-12-06_19-34-54`) and closes the game with Alt+F4.
- [ ] **Step 2: Read the numbers.** Take city frames only (`draws >= 8000`) and compute the p50 of `resolve_ms`,
  `par_busy_ms` and `record_ms`.
- [ ] **Step 3: Decide.**
  - **Go** if `resolve_ms` p50 is 3 ms or more. That cuts the 15.7 ms by about 20 %, so thread 1 (about 10 ms busy)
    and the frontend (11.6 ms) become the next limit, at about 80 FPS in the city.
  - **Stop** otherwise. Write the result into §7 of the research notes and plan the cache side instead: concurrent
    hit-only lookups in `BufferCache`/`ImageCache`, a plan of its own.
  - Either way, `par_busy_ms` must not have risen by more than 0.3 ms compared with `2026-12-06_19-34-54`, since the
    refactor alone should cost nothing.

### Task 4: The claim protocol between the recording thread and resolvers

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
  - `stress_order_and_wrap` (Review Focus 1 and 5): one producer, 2 resolver threads and one consumer over 2,000,000
    seqs on `ResolveSlots(16)`. Each resolver writes `seq * 3` into a result array, and the consumer checks every
    value it takes as `Resolved` and computes the rest itself. Assert:
    - the consumer saw every seq exactly once and in order;
    - every `Resolved` value is `seq * 3`;
    - no resolver ever finished a seq after the consumer had passed it.
  - The same stress test runs a second time with a stop at seq 1,000,000: every thread joins within 1 s.
- [ ] **Step 2: Run them and make sure they fail.** Expect a build failure: `resolve_slots.h` not found.
- [ ] **Step 3: Implement both classes.** Use one `std::atomic<u64>` per slot, aligned to 64 bytes, with CAS on
  `(seq << 2) | state`. `JournalReaders` keeps one 64-byte-aligned atomic per reader, and `Oldest` is their minimum.
- [ ] **Step 4: Run the tests 10 times in a row.** Run `for /L %i in (1,1,10) do build\bin\sspc_record_tests.exe`;
  every run must exit 0.
- [ ] **Step 5: Commit** with the message "Record: the resolve slots' claim protocol".

### Task 5: Resolver threads in the parallel command processor

**Files:**
- Modify: `src/runtime/gpu/parallel_cp.h/.cpp` (the threads, the journal bound, `Loop`'s take),
  `src/runtime/gpu/r10/spread.h/.cpp` (`Heavy::Resolve0 = 6`, then `Resolve0 + n`),
  `src/runtime/gpu/stall_trace.h` (`Role::Resolve`), `src/runtime/gpu/frame_log.h/.cpp` (columns `res_used`,
  `res_inline`, `res_mismatch`)

**Interfaces:**
- Consumes: `ResolveDraw`, `DrawResolve`, `RecordDraw(..., const DrawResolve&)` (Task 2); `ResolveSlots`,
  `JournalReaders` (Task 4).
- Produces: `ParallelTotals::res_used`, `res_inline`, `res_mismatch`, `res_mismatch_by_kind[4]` (plain, lead,
  member, batch), and `ParallelCp::ResolverLoop(u32 n)`.

- [ ] **Step 1: Resolver loop.** `ResolverLoop(n)` keeps its own `Cp::RegisterFile` and replays every journal record
  in order, including `kOpReset`/`kOpLoad`, with the same code as `ApplyJournal`. Factor that code out to take the
  file and the cursor as arguments. Over records in `[head_, source)`, where `source` is `fhead_` in frontend-thread
  mode and `tail_` otherwise:
  - It considers only `Kind::Draw` records with no `joined`, no `members` and not batched (Review Focus 3).
  - Records where `seq % workers == n` are resolved with `TryClaim` → `ResolveDraw` into
    `resolves_[seq & slot_mask_]` → `Finish`.
  - After each journal record it calls `JournalReaders::Advance(n, word)`.
- [ ] **Step 2: Journal bound.** Thread 1's journal room check uses
  `min(the current bound, JournalReaders::Oldest())` when resolvers run.
- [ ] **Step 3: The recording thread's take.** In `Loop`, before executing a draw record, call
  `TakeFor(h, spin_ticks_)`:
  - On `Resolved`, record with `resolves_[slot]`.
  - On `Inline`, call `ResolveDraw` into `inline_res_` as today.
  - In `verify` mode, a `Resolved` draw is also resolved inline and compared with `==`. A difference counts
    `res_mismatch` by kind, logs the first 8 differences with the record's seq, and records the inline result.
- [ ] **Step 4: Start and stop.**
  - Start `SSPC_PAR_RESOLVE_WORKERS` resolvers next to the recording thread when `SSPC_PAR_RESOLVE` is `verify` or
    `on`.
  - `Stop` sets a flag, wakes the resolvers and joins them before the recording thread exits (Review Focus 5).
  - With the switch `off`, no resolver exists and `Loop` takes the inline path without touching `ResolveSlots`.
- [ ] **Step 5: Build and run the tests** (exit 0 for both).
- [ ] **Step 6: Commit** with the message "ParallelCp: resolver threads resolve draws ahead of the recording thread
  (SSPC_PAR_RESOLVE, off by default)".

### Task 6: Switch, launcher and verify run

**Files:**
- Modify: `src/launcher/app.cpp` (the experiments list, near `SSPC_VK_EMIT_BATCH` at :296),
  `docs/superpowers/plans/2026-12-05-performance-mod-research.md` (§8)

- [ ] **Step 1: Add the experiments entry.**
  `{"SSPC_PAR_RESOLVE", "Параллельная подготовка отрисовок", "Значения каждой отрисовки вычисляются заранее в 2 потоках; поток записи только записывает команды."}`.
  Leave `launch.cpp` unchanged for now.
- [ ] **Step 2: Verify run.** The user runs `SSPC_PAR_RESOLVE=verify` for 5 minutes: Chinatown, a fight, one movie,
  and a resolution change in the menu (Review Focus 4). Expect:
  - `res_mismatch` is 0 for the whole session;
  - `res_used` is more than 50 % of city draws;
  - no error in the session log.
- [ ] **Step 3: Measure run.** The user runs `SSPC_PAR_RESOLVE=on` on the same route as `2026-12-06_19-34-54`.
  Compare city-frame p50 values with that session: `par_busy_ms`, `cp_ms`, `front_busy_ms` and frame time.
  - Expect `par_busy_ms` to drop by at least 2/3 of Task 3's `resolve_ms`.
  - Look at the whole frame too: the next limit is thread 1 or the frontend.
- [ ] **Step 4: Default on**, only if Steps 2 and 3 pass: add `{"SSPC_PAR_RESOLVE", "on"}` to `launch.cpp`'s defaults
  next to `SSPC_VK_EMIT_BATCH`.
- [ ] **Step 5: Record the results.** Write the verify and measure numbers into §8 of the research notes, including
  which thread limits the frame now.
- [ ] **Step 6: Commit** with the message "Parallel draw resolve: verified (0 mismatches) and measured; on by default"
  (or "...; off" with the reason).
