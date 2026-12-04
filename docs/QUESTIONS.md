# Open questions and decisions for the owner

Each entry is a place where the spec did not settle something, or where following it literally
would have been wrong. The simplest safe option was taken; code is marked `// QUESTION(#n)`.
Nothing in "Public API" was changed except where noted (#3: private members only).

## 1. Where the project lives
(In this standalone copy the workflow is already at `.github/workflows/ci.yml`, without the
subdirectory settings.)

The only repository available was `Stock-research`, so poolguard is in `poolguard/` inside it.
GitHub only runs workflows from the repository root, so CI is
`.github/workflows/poolguard-ci.yml` (with `working-directory: poolguard`) instead of
`poolguard/.github/workflows/ci.yml`. Moving poolguard to its own repo = move the folder, move the
workflow into it, drop `working-directory` and the `paths:` filters.

## 2. ARM64 CI uses the spec's fallback (cross-compile + qemu-user)
The repository is private; GitHub's free `ubuntu-24.04-arm` runners are only guaranteed for public
repos, and a job on an unavailable label queues forever. The `arm64` job cross-compiles with
`g++-aarch64-linux-gnu` (`cmake/aarch64-linux-gnu.cmake`) and runs every test under qemu-user.
Verified locally (see DESIGN_LOG M11). Switch to a native matrix entry if ARM runners are enabled.
`consumer.find_package` is skipped there (it would re-configure without the toolchain file).

## 3. Stacks start at the user's call site (not a fixed `skip`)  — QUESTION(#3)
With a fixed `skip`, reports showed `#0 Pool::try_allocate  #1 Pool::allocate  #2 make_order`, and
in release builds inlining/tail calls changed the depth. Fix: each public entry point passes its own
return address (`__builtin_return_address(0)`, macro `POOLGUARD_CALLER()`), and `capture_stack`
drops every frame above the one that returns to it; it falls back to the spec's `skip` when the
address is not found (other compilers, LTO inlining). This added, all private:
`Pool::allocate_from/deallocate_from`, `Arena::allocate_from`, `Slab::allocate_from`, a
`friend class Slab;` in `Pool`, and a defaulted `caller` parameter on the Registry and field-hook
functions. Behaviour matches the pseudocode; `Pool.StackStartsAtCaller` and
`Field.UseAfterFreeKills` fail if the trimming is removed (checked by mutation).

## 4. Extra private headers
`src/constants.hpp` (`kChunkAlign`, `kRedzoneAlign`, `effective_redzone`) and
`src/guard/report.hpp` (`emit_report`, `check_failed`, `POOLGUARD_CHECK`, `install_asan_hook`).
The spec's tree has no home for these shared internals.

## 5. M7 acceptance check cannot fail as written
"`RealtimeNoHeap.Loop` fails if you temporarily remove the `free_.reserve` from the constructor":
it does not, because the spec's own `add_chunk` pseudocode reserves `free_` while the constructor
preallocates, so the constructor reserve is redundant for real-time pools. The test is not
toothless: injecting real heap use into `deallocate` (`free_.shrink_to_fit()`) makes it fail with
200 216 vs 216 allocations. Suggest rewording the acceptance check to that mutation.

## 6. HeapUpstream details  — QUESTION(#6)
* `deallocate_chunk` uses the unsized `::operator delete(p, std::align_val_t)`: Clang before 19 does
  not enable sized deallocation by default, so the sized form did not compile with clang-18.
* `heap_upstream()` builds the object with placement new in static storage instead of
  `new HeapUpstream`: same "never destroyed" effect, but cannot throw inside a `noexcept` function.

## 7. Field mode details  — QUESTION(#7)
* A fault on the data page of a never-used slot is reported as `wild access` (there is no block
  to describe), not `invalid access`.
* Misuse reports (double free, wrong pool, size mismatch, not a live block) include the
  allocated/freed stacks after the first line; the first lines are exactly the spec formats.
* `Field.Threads` runs in every preset where field mode is on (not only tsan): it is cheap.
* Tests run with `TSAN_OPTIONS=handle_segv=0`: under TSan, TSan claims every SIGSEGV and exits
  with status 66, so `Field.OtherSegvStillCrashes` could never see SIGSEGV. The variable is
  ignored outside TSan.
* `field_demo` is built with `-fno-optimize-sibling-calls`: `cancel_order` ends with a tail call to
  `deallocate`, which removes its frame from every backtrace in `-O3`. The README recommends the
  same flag for field-mode builds (ASan's documentation gives the same advice).

## 8. Valgrind
* memcheck reports the planted use-after-free as `Invalid write` (the acceptance check), but
  describes the address as inside the enclosing *chunk* (a heap block), not the 48-byte pooled
  block. `VALGRIND_CREATE_MEMPOOL_EXT(..., VALGRIND_MEMPOOL_METAPOOL)` was tried and changed
  nothing, so the prescribed `VALGRIND_CREATE_MEMPOOL` stays.
* The valgrind CTest runs skip `Sync.ManyThreads`, `Field.Threads` and `Field.RateIsRoughlyRight`
  (memcheck serialises threads; minutes each). TSan and the normal runs cover them.

## 9. Tests added beyond the spec's lists
`Smoke.StatusStrings`, `Math.*`, `Stack.EmptyStackSaysSo`, `Pool.Preallocate`, `Pool.Invariants`,
`Pool.StackStartsAtCaller`, `Pool.WrongPoolSaysWhichOwner`, `Arena.RejectsBadOptions`,
`Arena.UsedCountsPaddingAndRedzones`, `Arena.DeallocateThenResetIsFine`, `Slab.NamesItsPools`,
`Sync.TryAllocate`, `Realtime.BytesHelperOverflowIsZero`, `Realtime.NeverSamples`,
`CApi.NotOwnedInEveryMode`, `Field.DescribeOutsideRegionIsFalse`, the examples and
`field_demo.*` as CTests, and `consumer.find_package` (M11).
`Stack.*` run in every mode because `stack.cpp` is compiled in every mode since M9.

## 10. clang-tidy scope
The `tidy` preset sets `CMAKE_CXX_CLANG_TIDY`, so it checks C++ only (library, tests, examples;
the bench is only built in `release`). `tests/.clang-tidy` inherits the library rules and turns off
a few checks that GoogleTest macros or planted bugs trip (listed in the file).
Prescribed lines that tidy flags carry `NOLINT(check): reason`, as the rules require.

## 11. Smaller choices
* Arena `reset()` records its own call site as the "freed at" stack of every block it frees.
* A Slab size mismatch is reported against the record's owner (e.g. `pool 'slab/32'`), per the
  rule "fail_free with owner 0 uses the owner stored in the record".
* C API pools/arenas are named `pg_pool` / `pg_arena` in reports.
* Commits: the spec asks for one commit per task (`M<n>.<task>: ...`). The work was built and
  verified in one session, so it landed as a few commits; the per-milestone record is in
  DESIGN_LOG.md.

## 12. Hardened mode (M10) decisions  — added with the 2026 addition
* `ChunkRef::begin` is the chunk base, not the first user pointer, and `slot_of` subtracts
  `redzone_`. Hardened mode runs only in fast builds (redzone 0), but `owns()` uses the same index
  in checked builds, where redzones exist.
* `sorted_chunks_` is kept in every mode (it backs `owns()`); `live_bits_` only when hardened.
* A pool cannot grow past 2^32 - 1 chunks (`ChunkRef::ordinal` is 32 bits); `add_chunk` returns
  false there.
* The trap is `__builtin_trap()`: SIGILL on x86-64, SIGTRAP on ARM64. Other compilers fall back
  to `std::abort()`.
* Added a `hardened` preset (release + `-DPOOLGUARD_HARDENED=ON`) and a CI matrix entry, so the
  whole suite runs with hardening on by default.
* Extra tests beyond the doc's six: `Hardened.ManyChunksNoFalsePositives`,
  `Hardened.RealtimePoolStillWorks`, `Hardened.CheckedBuildsIgnoreTheFlag`,
  `RealtimeNoHeap.LoopHardened`, and the `hardened_demo.off` / `hardened_demo.on` CTests.
* The doc renumbers Valgrind to M11 and Benchmarks to M12; DESIGN_LOG uses the new numbers.
* Measured cost is +3.3 to +4.7 ns per operation (verification run), against the doc's "a few ns". Fastmod
  and a one-chunk fast path were tried and dropped (no measurable gain); see DESIGN_LOG M10.
