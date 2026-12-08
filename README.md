# poolguard

Fast C++17 memory pools that AddressSanitizer can still see inside.

**A double free inside a pool, in a release build, now names the call that allocated the block and
the call that freed it first.** glibc, Scudo, GWP-ASan, ASan and Valgrind report this bug for a
`malloc`ed block, but none of them reports it for a block from a minimal hand-written pool. Cost:
0.3 to 1.3 ns more per allocate or free, and 8 bytes per block.

The same release binary and the same bug (an order is cancelled, then its expiry timer frees it
again), without and with `track_sites`:

```
$ scripts/demo_provenance.sh
=== provenance_demo before
track_sites: off
order 42 at 0x565337fd9c80
cancelled order 42
poolguard hardened: double free of 0x565337fd9c80 in pool 'orders'
(exit status 132 = 128 + the trap signal: SIGILL on x86-64, SIGTRAP on ARM64)

=== provenance_demo after
track_sites: on
order 42 at 0x56066f51a480
cancelled order 42
poolguard hardened: double free of 0x56066f51a480 in pool 'orders'
  allocated at:
    #0 build/release/examples/provenance_demo(make_order(poolguard::Pool&, long)+0x17)[0x56064d986197]
  first freed at:
    #0 build/release/examples/provenance_demo(cancel_order(poolguard::Pool&, Order*)+0x17)[0x56064d9861c7]
  freed again at:
    #0 build/release/examples/provenance_demo(expire_order(poolguard::Pool&, Order*)+0x17)[0x56064d9861e7]
(exit status 132 = 128 + the trap signal: SIGILL on x86-64, SIGTRAP on ARM64)
```

| The same double free ([`scripts/external_check.sh`](scripts/external_check.sh)) | Block from `malloc` | Block from a minimal pool ([`naive_pool.hpp`](tests/zoo/naive_pool.hpp)) |
|---|---|---|
| glibc 2.39, Scudo (LLVM 18) | reported, no call sites | not reported; the next two allocations return the same block |
| GWP-ASan (sample rate 1), ASan, Valgrind 3.22 | reported with allocation and free stacks | not reported; same |
| poolguard, `hardened = true` | — | stops at the second free, one line |
| poolguard, `hardened = true`, `track_sites = true` | — | stops; names the allocation, first free and second free |

| Release, GCC 13.3 `-O3`, 64-byte blocks | ns per allocate or free | instructions per op | Memory |
|---|---:|---:|---|
| `BM_PoolHardened` | 4.93 | 91.5 | 1 bit per block |
| `BM_PoolHardenedSites` (`track_sites = true`) | 5.75 | 107.0 | + 8 bytes per block |

ns: median of 5 repetitions of `bench_alloc` in `scripts/verify.sh`
([`docs/VERIFICATION_REPORT.md`](docs/VERIFICATION_REPORT.md)), on a shared 4-vCPU cloud VM
(Intel Xeon @ 2.1 GHz). Across 32, 64 and 256-byte blocks, `track_sites` added +0.30 to +0.82 ns
in that run and +0.71 to +1.30 ns in the previous full run of the same code (2.3 GHz): wall-clock
time on a shared VM is noisy. Instructions: Cachegrind, deterministic. Method and the before/after
comparison with `main`: [`docs/DESIGN_LOG.md`](docs/DESIGN_LOG.md) (M13).

```
 allocate()    pop a free block; slot = binary search over chunks
               sites[slot].alloc = tag(caller); set the slot's live bit
 deallocate(p) slot = binary search over chunks; is the live bit set?
               yes: clear it; sites[slot].free = tag(caller)
               no:  double free -> report the pool and address, then
                      sites[slot].alloc  "allocated at"
                      sites[slot].free   "first freed at"
                      caller             "freed again at"
                    and trap (enforce) or drop the free (observe)

 caller = the return address of allocate/deallocate (no stack unwinding)
 tag    = its signed 32-bit distance from the pool's first call site:
          two tags = 8 bytes per block, kept outside the blocks, so a stray
          write into a freed block cannot erase them
```

Limits: one frame per site (the direct caller), not a stack; a function whose last action is the
call to `deallocate` (a tail call) is reported as the function that called it. The sites describe
the block's latest lifetime: a stale free *after* the block was handed out again is still accepted.
A call site more than 2 GiB from the pool's first one (in another shared library) prints as
`(no stack available)`. Function names need `-rdynamic` (or `addr2line` on the printed address).
Hardened pools only; every `Pool` object grows by 32 bytes even with tracking off. Design:
[`docs/PROVENANCE.md`](docs/PROVENANCE.md).

Pools hide memory bugs: they take one big chunk from `malloc` and hand out pieces themselves, so
ASan only sees "memory inside a live block" when code keeps using a piece after giving it back.
poolguard's pools tell ASan exactly which bytes are in use and add a report naming **which pool,
which block, where it was allocated and where it was freed**. In release builds the checks are not
compiled at all — except two release-build modes: **hardened mode**, which checks every free for
a double, foreign or interior free and stops with one line and a trap, and **field mode**, a
sampled guard-page detector (the GWP-ASan idea, moved inside the pool) that catches use-after-free
in production binaries.

| Mode | Where it runs | What it catches | Cost |
|---|---|---|---|
| Checked (+ ASan) | tests and CI | everything, with call stacks | big (testing only) |
| Hardened | release builds | double free, foreign free, interior free — checked on every free; with `track_sites`, the report names the allocation and first-free call sites | a few ns per allocate/free |
| Field | production, sampled | use-after-free and overflow on about 1 in N blocks | ~0 when nothing is sampled |

Every project re-solves this by hand for its own pool:
[Bitcoin Core](https://github.com/bitcoin/bitcoin/pull/32581) (a 2025 pull request adding manual
ASan poisoning to its pool resource),
[Apache Qpid Dispatch](https://github.com/apache/qpid-dispatch/blob/main/src/alloc_pool.c)
(ASan poisoning in its C allocation pool) and
[Mozilla SpiderMonkey](https://searchfox.org/mozilla-central/source/js/src/ds/LifoAlloc.h)
(`LifoAlloc` poisons with `MOZ_MAKE_MEM_NOACCESS`). poolguard solves it once.

## Quick start

```cpp
#include <poolguard/pool.hpp>

poolguard::PoolOptions opts;
opts.block_size = 64;
opts.name = "orders";                 // shows up in bug reports
poolguard::Pool pool(opts);

void* p = pool.allocate(48);          // up to 64 bytes
pool.deallocate(p, 48);               // give back the same size you asked for
```

STL and `std::pmr` containers, and plain C:

```cpp
poolguard::Slab slab;                                      // any size: 16 … 1024 pooled, bigger from upstream
using Alloc = poolguard::StdAllocator<int, poolguard::Slab>;
std::vector<int, Alloc> numbers{Alloc(slab)};

poolguard::PmrResource<poolguard::Slab> resource(slab);
std::pmr::vector<int> more(&resource);

poolguard::Synchronized<poolguard::Pool> shared(opts);     // one mutex around each call
```

```c
#include <poolguard/poolguard.h>
pg_pool* pool = NULL;
if (pg_pool_create(64, 1024, 0, &pool) != PG_OK) { /* handle error */ }
void* p = pg_pool_alloc(pool);
pg_pool_free(pool, p);      /* PG_NOT_OWNED for a pointer that is not from this pool */
pg_pool_destroy(pool);
```

Build and test (CMake ≥ 3.21, Ninja, GCC ≥ 11 or Clang ≥ 14):

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

Use it from another project after `cmake --install build/release --prefix <dir>`:

```cmake
find_package(poolguard 0.1 REQUIRED)
target_link_libraries(app PRIVATE poolguard::poolguard)
```

## The bug zoo: what a report looks like

Planted bugs (`tests/zoo/`) — use after free, double free, overflow into the redzone, arena use
after `reset()`, size mismatch, foreign pointer. With poolguard in an ASan build every one stops
with a report. The same use-after-free on a plain 30-line pool (`Zoo.NaiveMisses`) exits 0.

```
==3895==ERROR: AddressSanitizer: use-after-poison on address 0x52b000000220 ...
WRITE of size 1 at 0x52b000000220 thread T0
    #0 0x558a780b25ea in main uaf.cpp:9
    ...
poolguard: address 0x52b000000220 is inside block [0x52b000000210, +48) of pool 'orders' (state: freed)
  allocated at:
    #0 ./uaf(_Z10make_orderRN9poolguard4PoolE+0x4e)[0x5644a571f24e]
    #1 ./uaf(main+0x2d8)[0x5644a571f54a]
  freed at:
    #0 ./uaf(_Z12cancel_orderRN9poolguard4PoolEPc+0x56)[0x5644a571f2b6]
    #1 ./uaf(main+0x2f8)[0x5644a571f56a]
```

Misuse caught without ASan (any checked build), reported through a replaceable sink, then abort:

```
poolguard: double free of 0x561d36982c90 (size 40) in pool 'orders'
  allocated at:
    #0 main+0xc1 [./df]
  first freed at:
    #0 main+0xe8 [./df]
  freed again at:
    #0 main+0x108 [./df]
```

plus `pointer 0x… was not allocated by pool 'b'  it belongs to pool 'a'`,
`size mismatch freeing 0x…: allocated 24 bytes, freed with 200`, and a leak list when a pool is
destroyed with live blocks. Link with `-rdynamic` so stacks show function names.

## Field mode: catching bugs in release builds

ASan is for testing. Field mode is for the bugs that only show up in production. About 1 in N
allocations is placed on its own page between two inaccessible guard pages; when it is freed its
page becomes inaccessible too. A stale pointer or an overflow hits a locked page, the kernel raises
SIGSEGV, poolguard prints the pool and both stacks, then the process crashes exactly as it would
have (same signal, core dump kept; faults elsewhere go to any previously installed handler).

```cpp
#include <poolguard/field.hpp>
poolguard::enable_field_mode();       // once, at start-up, before other threads
opts.sample_every = 5000;             // about 1 in 5,000 allocations is guarded
```

`examples/field_demo.cpp`: an order book with one planted use-after-free, **release build**:

```
$ ./field_demo 0          # sampling off
open notional = 119800 cents (expected 169300) -- WRONG: silent corruption      # exit 0

$ ./field_demo 1          # sampling on
poolguard field: use-after-free at 0x7fc2dc982008 (8 bytes into a 24-byte block from pool 'orders')
  allocated at:
    #0 ./field_demo(_Z10make_orderRN9poolguard4PoolElll+0x29)[0x559ebfdf01f9]
    #1 ./field_demo(main+0xf8)[0x559ebfdefe98]
  freed at:
    #0 ./field_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x559ebfdf0227]
    #1 ./field_demo(main+0x106)[0x559ebfdefea6]
poolguard field: the process will now crash with SIGSEGV as usual
Segmentation fault (core dumped)
```

ASan finds the bug in testing; field mode finds it in a release binary. Cost when nothing is
sampled: one countdown per allocation, one address-range check per free. Memory: `(2·slots + 1)`
pages (64 slots ≈ 0.5 MiB with 4 KiB pages).

Limits: Linux only. A bug is caught only when it hits a sampled block, so it pays off across many
machines or long runs. An overflow of fewer than 16 bytes can slip through when the block size is
not a multiple of 16 (the block is 16-aligned at the page end; GWP-ASan has the same limit).
Pools and Slab size classes only (not Arena, not Slab large blocks). Never in real-time pools.
Build with `-fno-optimize-sibling-calls -fno-omit-frame-pointer` for complete stacks: tail calls
remove the caller's frame from a backtrace.

## Hardened release mode: every free is checked

A double free in a pool is quietly catastrophic: the block goes onto the free stack twice, so the
next two allocations return the same memory — one block, two owners — and the crash shows up days
later in unrelated code. Hardened mode keeps one bit per block and a sorted index of chunks
**outside** the blocks (so a stray write through a dangling pointer cannot erase them, unlike an
in-block marker such as glibc tcache's), and checks every free in O(log chunks):

```cpp
poolguard::PoolOptions opts;
opts.hardened = true;     // or build with -DPOOLGUARD_HARDENED=ON to make it the default
opts.track_sites = true;  // optional: name the allocation and first-free sites (8 bytes per block)
```

`examples/hardened_demo.cpp`, **release build**:

```
$ ./hardened_demo off
hardened: off
allocated a = 0x55a6619e1c40, b = 0x55a6619e1c80
freed a
freed a again (the bug)
next two allocations: 0x55a6619e1c40 and 0x55a6619e1c40  -> the same block: one block, two owners

$ ./hardened_demo on
hardened: on
allocated a = 0x564ddac2cc80, b = 0x564ddac2ccc0
freed a
poolguard hardened: double free of 0x564ddac2cc80 in pool 'orders'
Illegal instruction (core dumped)
```

The three messages:

```
poolguard hardened: double free of 0x7f3a2c001040 in pool 'orders'
poolguard hardened: free of 0x7f3a2c001050, which points inside a block of pool 'orders'
poolguard hardened: free of 0x7ffd5e3c8a10, which pool 'orders' does not own (wrong pool or wrong size?)
```

What a failed check does follows C++26 contracts (P2900) vocabulary:

```cpp
poolguard::set_hardening_mode(poolguard::HardeningMode::kObserve);  // default: kEnforce
poolguard::set_violation_handler(&my_handler);  // nullptr = the built-in one-line message
std::uint64_t n = poolguard::hardening_violations();
```

* **enforce** (default): print one line (built with `write(2)`, no `malloc`/`printf`), then
  `__builtin_trap()` — the process stops at the bad free, core dump kept.
* **observe**: report, count, and drop the bad free. Safe to keep running: a dropped double free
  changes nothing, a dropped foreign free never touches the pool, a dropped interior free leaves
  that block allocated (a leak, not corruption). Turn hardening on in production in observe mode,
  watch the counter, then switch to enforce.

Scope: `Pool` and every `Slab` size class (a Slab block freed with the wrong size lands in another
class's pool and is reported as "does not own"). Not `Arena` (it never frees single blocks) and
not Slab large blocks (they go straight to upstream). Real-time pools stay real-time: the bitmap
and index are sized in the constructor (`RealtimeNoHeap.LoopHardened` proves zero heap calls), and
a one-chunk pool's lookup is O(1). Checked builds ignore the flag: they already catch all three,
with call stacks. Same idea as libc++'s production `fast` hardening mode (`valid-deallocation`)
and C++26 standard library hardening (P3471), applied to a custom pool.

Limits: one bit per block cannot tell owners apart, so a free through a stale pointer *after the
block has been handed out again* looks like a valid free and is accepted. A `Slab` free whose size
is above 1,024 bytes takes the large path straight to upstream without a check, so a pooled block
freed with such a size is not caught.

## Benchmarks

Nanoseconds per operation (median CPU time of 5 repetitions ÷ 2000: each iteration allocates
1000 blocks, then frees them in a fixed shuffled order). Release preset, GCC 13.3 `-O3`, field
mode enabled for the whole run. Intel Xeon, 4 vCPUs @ 2.1 GHz (a Firecracker cloud VM), Ubuntu
24.04, 2026-12-08 — produced by the end-to-end run of `scripts/verify.sh`
([`docs/VERIFICATION_REPORT.md`](docs/VERIFICATION_REPORT.md)).

| Benchmark | 32 B | 64 B | 256 B |
|---|---:|---:|---:|
| `BM_Malloc` (`std::malloc`/`free`) | 6.42 | 6.07 | 11.71 |
| `BM_NewDelete` | 7.24 | 7.04 | 14.23 |
| `BM_NaivePool` (30-line header-only pool, fully inlined) | 0.73 | 0.70 | 0.79 |
| **`BM_Pool`** (poolguard, release) | **1.90** | **2.15** | **1.85** |
| **`BM_PoolHardened`** (same, `hardened = true`) | **4.93** | **4.93** | **5.09** |
| **`BM_PoolHardenedSites`** (same, plus `track_sites = true`) | **5.67** | **5.75** | **5.38** |
| `BM_PoolSampled` (field mode, 1 in 5,000) | 2.62 | 2.69 | 2.73 |
| `BM_PoolViaPmr` (one virtual call more) | 2.10 | 1.90 | 2.10 |
| `BM_PmrUnsyncPool` (`std::pmr::unsynchronized_pool_resource`) | 9.39 | 8.07 | 8.04 |
| `BM_Arena` (1000 allocations, then `reset()`) | 1.34 | 1.32 | 1.34 |
| `BM_PmrMonotonic` (`monotonic_buffer_resource`, then `release()`) | 0.68 | 0.79 | 0.87 |

| Mixed sizes 16–512 B / lists | ns/op |
|---|---:|
| `BM_Slab` | 6.01 |
| `BM_PmrUnsyncPoolMixed` | 14.89 |
| `BM_ListStd` (`std::list<int>`, push_back + pop_front) | 9.06 |
| `BM_ListPool` (same list on a `Pool`) | 3.48 |

**What this shows, said plainly:**

* poolguard's release `Pool` is 2.8–6.3× faster than `malloc` and 3.8–4.9× faster than
  `std::pmr::unsynchronized_pool_resource`; `Slab` is 2.5× faster than the standard pool resource
  on mixed sizes; a `std::list` on a `Pool` is 2.6× faster than on the heap.
* **Hardened mode costs +2.8 to +3.2 ns per operation** (2.3–2.7× `BM_Pool`): a binary search
  and a bitmap read-modify-write on every allocate and free. That is the price of checking every
  free for a double, foreign or interior free; it is still faster than `malloc` at all three sizes
  and 1.6–1.9× faster than `std::pmr::unsynchronized_pool_resource`. `BM_Pool` keeps
  `hardened = false`. Two optimisations (Lemire fastmod for the stride division, a one-chunk fast
  path) were measured and did not help, so they were not kept (`docs/DESIGN_LOG.md`, M10).
* **`track_sites` adds +0.30 to +0.82 ns per operation** on top of hardened mode (1.06–1.17×
  `BM_PoolHardened`; +0.71 to +1.30 ns in the previous full run of the same code), or 15.5
  instructions with GCC and 12.0 with Clang (Cachegrind): computing the caller's 32-bit offset and
  storing it, on every allocate and free.
* **The spec's "within 5% of a minimal hand-written pool" target is not met:** `BM_Pool` is
  2.3–3.1× `BM_NaivePool`, 1.1–1.4 ns more per operation. The baseline is header-only and fully
  inlined into the loop, while poolguard's allocator bodies live in the library (a fixed design
  decision); the same naive pool behind a non-inlined call, or poolguard built with LTO, lands in
  the same range. Run-to-run noise on this VM reached 2× for identical code, so a 5% comparison
  needs a quiet bare-metal machine.
* **The "field mode within 10%" target is not met at 1 in 5,000 on this machine** (1.25–1.47×):
  one sampled allocate+free costs about 3.2 µs (two `mprotect` + two `backtrace()` calls,
  measured in M12), large next to a ~2 ns pool operation, so the rate has to be rarer than
  1 in 5,000 here.

## Build modes

| | Fast (release) | Hardened (release) | Checked (debug) | Checked + ASan |
|---|---|---|---|---|
| Redzones, quarantine | – | – | yes | yes |
| Double-free / foreign-pointer / size checks, stacks, leak list | – | – | yes | yes |
| Double / foreign / interior free: one line, then trap (or observe) | – | yes | (full reports) | (full reports) |
| Poisoning, ASan report hook | – | – | – | yes |
| Field mode (sampled guard pages) | yes | yes | yes | – (ASan owns SIGSEGV) |

Modes are fixed at configure time (`POOLGUARD_CHECKS=AUTO|ON|OFF`, `POOLGUARD_SANITIZER=none|address`,
`POOLGUARD_VALGRIND`, `POOLGUARD_FIELD`, `POOLGUARD_HARDENED`) in a generated `config.hpp`. A file compiled with a
different ASan setting stops with an `#error`; a program built against the wrong library mode
fails to link. Presets: `debug`, `asan` (ASan + UBSan), `release`, `hardened` (release with
`-DPOOLGUARD_HARDENED=ON`), `tsan`, `tidy`, `valgrind`. `POOLGUARD_HARDENED` only sets the default
of `PoolOptions::hardened` / `SlabOptions::hardened`; it changes no class layout.

## Real-time mode

For teams that may not touch the heap after start-up (automotive, industrial, medical):

```cpp
alignas(64) static unsigned char buffer[1 << 20];
poolguard::BufferUpstream up(buffer, sizeof buffer);
poolguard::Pool pool(poolguard::realtime_pool_options(64, 4096, up));
// From here on: no upstream calls, no global heap use (fast mode), O(1) allocate and deallocate.
```

| Guarantee | Why it holds | Test |
|---|---|---|
| No upstream call after the constructor | `preallocate` + `max_chunks = 1` | `Realtime.NoUpstreamAfterInit` (`CountingUpstream::lock()` aborts on any call) |
| No global heap use after the constructor (fast mode) | the free stack is reserved in the constructor | `RealtimeNoHeap.Loop` replaces all 8 `operator new` forms; 100 000 cycles, count unchanged |
| O(1) allocate and deallocate | one `pop_back` / `push_back` on a reserved vector | code review; benchmark is flat |
| Clean failure when full | `try_allocate` returns `nullptr`, `allocate` throws `std::bad_alloc` | exhaust the pool |

**Checked builds still use the heap** for the history registry (stacks, records); the no-heap
guarantee is for fast builds. `realtime_pool_bytes(block, count)` says how big the buffer must be;
`realtime_arena_options` does the same for an Arena. Field mode never samples a real-time pool
(`mprotect` is a system call).

## Allocators

* **Pool** — fixed-size slots; free slots live in an external stack (never inside freed memory).
* **Arena** — bump allocation, everything freed by `reset()`; `deallocate` only poisons.
* **Slab** — 12 Pools (16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024 bytes); larger or
  over-aligned requests go to upstream.
* Upstreams: `heap_upstream()` (aligned `operator new`), `BufferUpstream` (a fixed buffer),
  `CountingUpstream` (test helper). All allocators are single-threaded; wrap in `Synchronized<>`.

## Limitations

* Not a `malloc` replacement; no lock-free or thread-local caches (v1).
* Release builds give no memory-safety guarantee; field mode is sampling.
* ASan and Valgrind cannot be used together. Under Valgrind, memcheck reports pool use-after-free
  as `Invalid read/write` but describes the address as inside the enclosing chunk.
* Call stacks use glibc `backtrace()`; elsewhere reports print `(no stack available)`.

## Verification

One command runs every check end to end and writes a report:

```bash
scripts/verify.sh            # full: about 17 minutes on 4 vCPUs
scripts/verify.sh --quick    # GCC debug/asan/release/hardened + demos + static checks: about 2 minutes
```

It builds and tests every preset with GCC 13 and Clang 18 (debug, asan + UBSan, release, hardened,
tsan, valgrind, clang-tidy), the oldest supported compilers (GCC 11, Clang 14), ARM64
(cross-compiled, run under qemu-user), runs every demo (field, hardened and provenance, each without
and with the feature) and the bug zoo outside GoogleTest and checks their output, checks the C
header as strict C11, the unmangled `pg_*` symbols, both ODR guards, clang-format and the C++20 ban
list, and runs the benchmark. It exits non-zero if any stage fails; a missing toolchain is reported
as SKIP, never as a pass.

Last run (2026-12-08, x86-64 Ubuntu 24.04): **30 passed, 0 failed, 0 skipped** — full report in
[`docs/VERIFICATION_REPORT.md`](docs/VERIFICATION_REPORT.md).

| Stage | Result |
|---|---|
| GCC 13 `debug` / `asan` (incl. bug zoo) / `release` / `hardened` | 120 / 129 / 128 / 128 passed |
| GCC 13 `tsan` / `valgrind` | 120 / 136 passed |
| Clang 18 `debug` / `asan` / `release` / `hardened` / `tsan` | 120 / 129 / 128 / 128 / 120 passed |
| `tidy` (clang-tidy 18, warnings as errors) | clean, 120 passed |
| Oldest compilers: GCC 11 / Clang 14 | 120 / 120 passed |
| ARM64 under qemu: `debug` / `hardened` | 119 / 127 passed |
| Demos: field off/on, hardened off/on, provenance before/after, ASan zoo | all as expected |
| C11 header, `pg_*` symbols, ODR compile and link guards, format, no C++20 | all pass |

Skips inside a preset are the spec's mode-specific tests (checked-only tests in release builds,
field-mode tests under ASan, hardened tests in checked builds, `Pool.LifoReuse` fast-only,
`Pool.PoisonState` ASan-only). Mutation checks: the stack-trimming tests fail when trimming is
disabled; `RealtimeNoHeap.Loop` fails when `deallocate` is made to touch the heap; 5 of the 6
hardened tests fail when the hardened check is disabled; each of five mutants of the M13 hot path
(site recording, the slow path's caller, sampling routing) fails at least two tests. The GitHub
Actions workflow runs the same configurations; its results cannot be read from the development
environment.

Design notes: [`docs/DESIGN_LOG.md`](docs/DESIGN_LOG.md). Decisions the spec left open:
[`docs/QUESTIONS.md`](docs/QUESTIONS.md). Licence: MIT.
