# Design log

Short notes per milestone: what was built, what was decided, and why. M0 to M13 describe features
that M14 removed (checked mode, field mode, Arena, Slab, the C API, real-time helpers, Valgrind
support); they stay here as history and in git.

## M0 — Skeleton
CMake 3.21 + `CMakePresets.json` (debug, asan, release, tsan, tidy, valgrind), `poolguard_warnings`
interface target, `.clang-format` / `.clang-tidy` as specified. Build modes are resolved once in
CMake and frozen into the generated `config.hpp`, so every file agrees on `POOLGUARD_CHECKED` and
`POOLGUARD_ASAN` (a disagreement would change class layouts: an ODR violation).
Checked by hand: compiling a file without `-fsanitize=address` against the asan build's
`config.hpp` stops with `#error "poolguard: this file and the library disagree about
-fsanitize=address"`; linking checked-mode headers against the release library fails with
`undefined reference to poolguard_mode_checked1_asan0` (the link-time guard).

## M1 — Guard basics
Poison helpers compile to nothing unless ASan (or Valgrind) is on. Stacks use glibc `backtrace()`,
at most 16 frames; `append_stack` demangles names for readable reports, `write_stack_fd` never
allocates (ASan hook, signal handler). The registry is a mutex-protected `std::map` keyed by user
pointer, created with `new` and never deleted so allocators destroyed at exit still find it.
Locked methods never call each other; `describe_address` uses `try_lock` because it runs while the
process is dying.

## M2 — Pool, fast path
Free slots live in an external `std::vector<void*>` stack, never inside the slot: a link stored in
freed memory would be "use after poison" by the allocator itself, and an external stack keeps
`deallocate` noexcept (capacity is reserved in `add_chunk`). Slots are pushed in reverse so first
allocations ascend, which makes tests predictable.

## M3 — Pool guard features and the zoo
Redzones are rounded to 16 and chunks are 64-aligned, so every user pointer and every poison call
is on an ASan 8-byte granule boundary; only `[p, p + requested)` is unpoisoned, so even a 1-byte
overflow inside the slot is caught. Quarantine (ring of freed slots) trades memory for detection:
a stale pointer hits poisoned memory instead of the next owner's data. Manual zoo run (asan build,
outside gtest):

```
==3895==ERROR: AddressSanitizer: use-after-poison on address 0x52b000000220 ...
WRITE of size 1 at 0x52b000000220 thread T0
    #0 0x558a780b25ea in main uaf.cpp:9
...
poolguard: address 0x52b000000220 is inside block [0x52b000000210, +48) of pool 'orders' (state: freed)
  allocated at:
    #0 ./uaf(_Z10make_orderRN9poolguard4PoolE+0x4e)[0x5644a571f2..]
    #1 ./uaf(main+0x2d8)[0x5644a571f54a]
  freed at:
    #0 ./uaf(_Z12cancel_orderRN9poolguard4PoolEPc+0x56)[0x5644a5..]
    #1 ./uaf(main+0x2f8)[0x5644a571f56a]
```
ASan's own "allocated by" stack points at `Pool::add_chunk`: ASan only knows the chunk. The
poolguard lines are the part ASan cannot give.
Decision: stacks start exactly at the caller of allocate/deallocate (QUESTIONS #3).

## M4 — Arena
Bump allocation with a redzone after every block; `deallocate` only poisons (memory comes back at
`reset()`). `reset()` keeps the first chunk (or all, when preallocated), marks every record freed
with the reset call site as the "freed at" stack, and re-poisons. No leak report: not freeing
arena blocks one by one is normal.

## M5 — Slab
Twelve size-class Pools (16 … 1024), names `slab/<size>`; bigger or over-aligned requests go
straight to upstream with a left pad and a redzone in checked mode. `Registry::check_size` runs
before routing, so a wrong size is reported as a size mismatch rather than as "not allocated by
pool 'slab/256'".

## M6 — Adapters
`StdAllocator` holds a pointer (allocators are not copyable) and compares by resource.
`PmrResource` costs one virtual call per operation — the price of runtime polymorphism in
`std::pmr`. `Synchronized<A>` is one mutex around every call, the same model as
`std::pmr::synchronized_pool_resource`; TSan is clean on 8 threads × 100 000 operations.

## M7 — Real-time mode
Not a class: options that preallocate exactly one chunk from a `BufferUpstream` and never grow.
`RealtimeNoHeap.Loop` replaces all global `operator new` forms and proves zero heap calls in
100 000 cycles in release. The spec's mutation check (remove the constructor reserve) cannot fail
by construction (QUESTIONS #5); a stronger mutation (heap use in `deallocate`) does fail.

## M8 — C API
Opaque `pg_pool` / `pg_arena` wrapping the C++ classes; every body that can throw is wrapped so no
exception crosses into C; `pg_pool_free` checks `owns()` first, so a foreign pointer is
`PG_NOT_OWNED` in every build mode. The header compiles as C11 with `-Wall -Wextra -Wpedantic
-Werror` (gcc and clang) and `nm` shows the `pg_*` symbols unmangled.

## M9 — Field mode
One `mmap` of `(2 * slots + 1)` pages, guard pages between data pages; about 1 in N allocations
takes a slot, freeing makes its page `PROT_NONE`. The fast path costs a countdown per allocation
and two relaxed loads per free. The SIGSEGV handler only uses `write`, `backtrace_symbols_fd` and
fixed buffers, never takes the region lock, and resets to `SIG_DFL` so the process dies exactly as
it would have (core dump kept); faults outside the region go to the previous handler.
Release build, `field_demo 0` then `field_demo 1`:

```
open notional = 119800 cents (expected 169300) -- WRONG: silent corruption      (exit 0)

poolguard field: use-after-free at 0x7fc2dc982008 (8 bytes into a 24-byte block from pool 'orders')
  allocated at:
    #0 ./build/release/examples/field_demo(_Z10make_orderRN9poolguard4PoolElll+0x29)[0x559ebfdf01f9]
    #1 ./build/release/examples/field_demo(main+0xf8)[0x559ebfdefe98]
  freed at:
    #0 ./build/release/examples/field_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x559ebfdf0227]
    #1 ./build/release/examples/field_demo(main+0x106)[0x559ebfdefea6]
poolguard field: the process will now crash with SIGSEGV as usual
Segmentation fault (exit 139)
```
Found while verifying: `-O3` turned `cancel_order`'s final call into a tail call and its frame
vanished; the demo is built with `-fno-optimize-sibling-calls` (QUESTIONS #7).

## M10 — Hardened release mode (the 2026 addition)
A release-build switch (`PoolOptions::hardened`, default from `-DPOOLGUARD_HARDENED=ON`) that
catches double, foreign and interior frees on every call. State lives outside the blocks: a sorted
`ChunkRef` index (binary search, O(log chunks); it also made `owns()` O(log chunks) in every mode)
and one bit per slot. Both grow only inside `add_chunk`'s existing `try` block, so `deallocate`
stays `noexcept` and allocation-free, and real-time pools keep their no-heap guarantee
(`RealtimeNoHeap.LoopHardened`). Enforce/observe follow C++26 contracts wording; the default
handler reuses field mode's async-signal-safe text helpers (moved to `src/guard/sigsafe_text.hpp`)
and traps with `__builtin_trap()`. The whole existing suite passes in the `hardened` preset (111
tests), so there are no false positives; disabling the check makes 5 of the 6 spec tests fail.
Cost in the end-to-end verification run: +3.3 to +4.7 ns per operation over the unhardened pool (2.1–2.6×
`BM_Pool`). Two optimisations were tried and dropped because the benchmark did not move: Lemire's
fastmod instead of `%`/`/` by the stride (division is not the bottleneck), and a one-chunk fast
path skipping the binary search. The likely cost is the read-modify-write chain on the bitmap
word (consecutive slots share a word) plus the extra lookups on both allocate and free.

## M11 — Valgrind (was M10 before the hardened-mode addition)
Memcheck mempool client requests next to every ASan call (`src/guard/poison.hpp`). All unit-test
executables run clean under `valgrind --error-exitcode=99 --leak-check=full`, and
`zoo_valgrind_uaf` reports `Invalid write of size 1`. Found while verifying: the field-mode
alternate signal stack was "definitely lost" (its only reference was in the kernel); it is now
kept in a global.

## M12 — Benchmarks and release (was M11)
Benchmarks, install rules + `find_package(poolguard)` consumer test, README, CI; full matrix in the
README. Found while verifying:
* Clang 18 rejected the sized aligned `operator delete` (no sized deallocation before Clang 19) in
  `HeapUpstream`, `NaivePool` and the bench; all use the unsized form now.
* Clang's UBSan (`-fsanitize=enum`) flagged `test_c_api.c` passing `(pg_status)42`: outside the
  enum's value range in C++, so undefined. The test uses 7 now.
* ARM64 under qemu-user: death tests could not re-exec the binary (`Exec format error`, no
  binfmt_misc). Cross builds pass `--gtest_death_test_style=fast`; the mains set `threadsafe`
  before `InitGoogleTest` so the flag can override it.
* The 5% target is **not** met: `BM_Pool` is 1.9–2.6× `BM_NaivePool` (~1 ns/op more). Controlled
  experiments in one process: the naive pool behind a `noinline` call costs +40–100%; poolguard
  with LTO lands in the same range as that out-of-line naive pool. So most of the gap is the
  library call boundary required by "allocator bodies stay out of headers"; the rest is argument
  validation, field hooks and a stack-protector canary in `deallocate`. VM noise for identical
  code reached 2×, so 5% cannot be validated here; re-measure on bare metal before claiming it.
* Field-mode cost model: one sampled allocate+free ≈ 3.2 µs (2× `mprotect` ≈ 1.0 µs, 2×
  `backtrace` ≈ 1.3 µs) → +0.65 ns/allocation at 1 in 5,000, so the 10% rule needs ~1 in 10,000
  on this machine. Stretch idea if it matters: capture the free stack lazily or cheaper unwinding.

## M13 — Call-site provenance for hardened mode
Design note: [`PROVENANCE.md`](PROVENANCE.md). With opt-in `track_sites`, a hardened pool
remembers where each block was last allocated and last freed: two 32-bit call-site tags per
block (8 bytes), kept outside the blocks like the bitmap. A bad free's report then names those
sites. Two choices:
* **32-bit tags, not two raw pointers:** half the memory (8 instead of 16 bytes per block). A call
  site more than 2 GiB from the base (in another shared object) reads as "unknown".
* **The base is the first call site the pool sees, not an address inside poolguard:** with
  poolguard built as a shared library, every user call site would be more than 2 GiB from the
  library, so all of them would read as unknown.

Baseline on `main` before any code (Cachegrind, instructions per operation): BM_Pool/64 46.5,
BM_PoolHardened/64 114.5, BM_Slab 94.7.

Results. The gate is instructions per operation from Cachegrind (`valgrind --tool=cachegrind
--cache-sim=no` on `bench_alloc`: Ir at 400 iterations minus Ir at 200, divided by 200 × 2000
operations). Every Pool benchmark must stay within 3% of `main`, on GCC 13.3 and on Clang 18.1
(release preset, `-O3`):

| Instructions per operation | GCC `main` | GCC M13 | Clang `main` | Clang M13 |
|---|---:|---:|---:|---:|
| `BM_Pool/64` | 46.5 | 39.0 (−16.1%) | 50.5 | 50.5 (0.0%) |
| `BM_PoolHardened/64` | 114.5 | 91.5 (−20.1%) | 107.0 | 109.5 (+2.3%) |
| `BM_PoolSampled/64` | 53.5 | 46.7 (−12.6%) | 57.2 | 57.5 (+0.5%) |
| `BM_Slab` | 94.7 | 84.2 (−11.1%) | 82.4 | 82.4 (0.0%) |
| `BM_PoolHardenedSites/64` (new) | — | 107.0 | — | 121.5 |

Across all 11 benchmarks in the list: GCC −11% to −20% (0% for `BM_NaivePool`, which does not use
the library), Clang 0% to +2.34%. Turning `track_sites` on costs 15.5 (GCC) and 12.0 (Clang)
instructions per operation. Re-measured on the final code (the `bench_alloc` binaries of the
M13.11 verify run): every count above is unchanged except the sampled one, `BM_PoolSampled/64`,
at 46.6 (−12.9%) on GCC and 58.1 (+1.6%) on Clang.

Wall-clock, from the two last full `scripts/verify.sh` runs (GCC, median of 5, 32 / 64 / 256-byte
blocks; same library and benchmark code): `track_sites` adds +0.75 / +0.82 / +0.30 ns per operation
on M13.11 (2.1 GHz host, [`VERIFICATION_REPORT.md`](VERIFICATION_REPORT.md): 30 of 30 stages pass)
and +0.94 / +1.30 / +0.71 ns on M13.10 (2.3 GHz host).

Found while implementing:
* The first version failed the gate on GCC (+4.3% `BM_Pool`, +9.2% `BM_PoolHardened`). `caller`
  was live across the rare refill and sampling calls, so the compiler kept it in a callee-saved
  register, pushed and popped on every allocation. Separately, Ubuntu's GCC enables
  `-fstack-protector-strong`, which puts a canary in any function that passes the address of a
  local (`slot_of(p, &slot, &why)`) to a call it cannot see into.
* GCC and Clang needed different things. Four layouts that kept GCC below `main` left Clang 5–13%
  over on `BM_PoolHardened`. What worked on both (M13.5): `slot_of` declared `inline` in the class
  (declaring it inline only at the definition is ill-formed, no diagnostic required:
  [dcl.inline]); `allocate_from` handles only the common case and tail-calls a `noinline`
  `allocate_slow` for sampling and refill; the allocation site is recorded before the bitmap
  update, so `caller` is dead before the variable shift that needs `%cl`. On GCC this also removed
  the canary and every saved register from the common path, hence 11–20% fewer instructions than
  `main`.
* Wall-clock time on this shared VM (4 vCPUs, Xeon model 173 @ 2.3 GHz) cannot resolve 3%. In five
  interleaved runs, `BM_NaivePool` (unchanged code) moved by up to 5.7%, and two sizes of one Clang
  code path moved +13% and −17%. With the benchmark source held identical and 11 interleaved
  one-second runs: GCC `BM_Pool/64` −6.5%, `BM_PoolSampled/64` −11.2%, `BM_Slab` +4.8% (fastest
  run +3.0%); Clang `BM_Pool/64` −2.5%, `BM_PoolHardened/64` +1.0%, `BM_Slab` +0.1%. GCC
  `BM_Slab` is not explained: 11% fewer instructions and 5% fewer branches, with the same simulated
  mispredictions and cache misses (Cachegrind `--branch-sim=yes --cache-sim=yes`). TODO: measure it
  on bare metal with hardware counters.
* clang-tidy (`cppcoreguidelines-pro-type-member-init`) flagged `ViolationInfo` once the new fields
  had default initializers; all six fields have one now (M13.10).
* The first full verify run failed two tests in `arm64-hardened` only: the "one line without
  tracking" checks required the output to end after the report, and under the ARM64 emulator
  qemu-user prints its own note after the trap. They now check that the next line is not an
  indented site line (M13.11).
* Mutation testing: five mutants of the moved hot path each fail at least two tests. Earlier, a tag
  range test passed against a widened range check, because base + 2³¹ wraps to the reserved value;
  points at ±2 and 4 GiB were added.
* `sizeof(Pool)` grows from 224 to 256 bytes (site base and `sites_` vector), tracking on or off.
* External check (`scripts/external_check.sh`): the same double free on a `malloc`ed block is
  reported by glibc, Scudo, GWP-ASan, ASan and Valgrind. On a block of a minimal hand-written pool,
  none of them reports it, and the next two allocations return the same block.

## M14 — Simplify to the core

The project had grown past what one person can explain line by line in an interview. M14 keeps
the story the README leads with (a pool whose release build catches a double free and names the
call sites) and removes everything else.

* Kept: `Pool` with `hardened` and `track_sites`, ASan poisoning in ASan builds, `Upstream` and
  `heap_upstream()`, `StdAllocator`, `Synchronized`.
* Removed (M14.1–M14.6): the C API, the real-time helpers, the pmr adapter, `Arena`, `Slab`,
  field mode, Valgrind support, and checked mode with its block registry, quarantine, redzones,
  leak reports and generated `config.hpp`. There is one build now; ASan builds are detected with
  `__SANITIZE_ADDRESS__` / `__has_feature(address_sanitizer)`.
* Rewritten (M14.7–M14.10): one chunk list sorted by address instead of two; call sites stored as
  plain pointers (16 bytes per block instead of 8, no 32-bit tag encoding); size checks in the
  constructor, helpers private to `pool.cpp`; `Status`, `BufferUpstream`, `math.hpp`,
  `constants.hpp`, `sites.hpp` and the hand-written signal-safe text buffer gone (reports use
  `fprintf`); MSVC branches gone; the tests build into one executable.
* Kept from M13: `find_slot` (was `slot_of`) declared `inline` in the class. The first rewrite
  dropped that, GCC stopped inlining it, and every `deallocate` paid for a call, three saved
  registers and a stack canary: +5% instructions on `BM_Pool`, +14% on `BM_PoolHardened`.

Size (`cloc`, code lines; `1e2a692` → `4f0cfb4`): library (`include` + `src`) 2,934 → 501 in
39 → 10 files; tests 2,231 → 751; examples 233 → 137. Complexity (`lizard include src`): 206 →
47 functions, average cyclomatic complexity 3.0 → 2.1, highest 13 → 9, functions above 8: 17 → 2.

Instructions per operation (Cachegrind, `(Ir@400 − Ir@200) / (200 × 2000)`, release):

| Benchmark | GCC 13 before | after | Clang 18 before | after |
|---|---:|---:|---:|---:|
| `BM_NaivePool/64` (unchanged code) | 12.0 | 12.0 | 10.5 | 10.5 |
| `BM_Pool/32` | 39.0 | 33.0 | 50.5 | 44.5 |
| `BM_Pool/64` | 39.0 | 33.0 | 50.5 | 44.5 |
| `BM_Pool/256` | 40.5 | 33.0 | 52.5 | 44.5 |
| `BM_PoolHardened/64` | 91.5 | 77.5 | 109.5 | 99.0 |
| `BM_PoolHardenedSites/64` | 107.0 | 81.0 | 121.5 | 102.0 |
| `BM_ListPool` | 52.5 | 46.5 | 62.0 | 56.0 |

Part of the `BM_Pool` gain is not the rewrite: the old benchmark ran with field mode on, which
added an ownership check to every free. `track_sites` now costs 3.5 instructions per operation
with GCC and 3.0 with Clang (15.5 and 12.0 before): a store of the caller, with no subtraction or
range check.

