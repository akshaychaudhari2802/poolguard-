# poolguard

Fast C++17 memory pools that AddressSanitizer can still see inside.

Pools hide memory bugs: they take one big chunk from `malloc` and hand out pieces themselves, so
ASan only sees "memory inside a live block" when code keeps using a piece after giving it back.
poolguard's pools tell ASan exactly which bytes are in use and add a report naming **which pool,
which block, where it was allocated and where it was freed**. In release builds the checks are not
compiled at all — except two release-build modes: **hardened mode**, which catches every double
free, foreign free and interior free with one line and a trap, and **field mode**, a sampled
guard-page detector (the GWP-ASan idea, moved inside the pool) that catches use-after-free in
production binaries.

| Mode | Where it runs | What it catches | Cost |
|---|---|---|---|
| Checked (+ ASan) | tests and CI | everything, with call stacks | big (testing only) |
| Hardened | release builds | double free, foreign free, interior free — every time | a few ns per allocate/free |
| Field | production, sampled | use-after-free and overflow on about 1 in N blocks | ~0 when nothing is sampled |

Every project re-solves this by hand for its own pool:
[Bitcoin Core](https://github.com/bitcoin/bitcoin/pull/31166) (2025, manual poisoning of its pool
resource),
[Apache Qpid Dispatch](https://github.com/apache/qpid-dispatch/blob/main/src/alloc_pool.c)
(ASan poisoning in its C allocation pool),
[Mozilla SpiderMonkey](https://searchfox.org/mozilla-central/source/js/src/ds/LifoAlloc.h)
(`LifoAlloc` poisons with `MOZ_MAKE_MEM_NOACCESS`) and
[WebKit](https://github.com/WebKit/WebKit/blob/main/Source/WTF/wtf/Bag.h) (ASan annotations
across its allocators). poolguard solves it once.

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

## Hardened release mode: bad frees stop the program, every time

A double free in a pool is quietly catastrophic: the block goes onto the free stack twice, so the
next two allocations return the same memory — one block, two owners — and the crash shows up days
later in unrelated code. Hardened mode keeps one bit per block and a sorted index of chunks
**outside** the blocks (so a stray write through a dangling pointer cannot erase them, unlike an
in-block marker such as glibc tcache's), and checks every free in O(log chunks):

```cpp
poolguard::PoolOptions opts;
opts.hardened = true;     // or build with -DPOOLGUARD_HARDENED=ON to make it the default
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

## Benchmarks

Nanoseconds per operation (median CPU time of 5 repetitions ÷ 2000: each iteration allocates
1000 blocks, then frees them in a fixed shuffled order). Release preset, GCC 13.3 `-O3`, field
mode enabled for the whole run. Intel Xeon @ 2.30 GHz, 4 vCPUs (a Firecracker cloud VM),
Ubuntu 24.04, 2026-12-02. Raw data: `build/release/bench/bench.json` from
`./bench_alloc --benchmark_repetitions=5 --benchmark_report_aggregates_only=true`.

| Benchmark | 32 B | 64 B | 256 B |
|---|---:|---:|---:|
| `BM_Malloc` (`std::malloc`/`free`) | 4.63 | 5.05 | 13.23 |
| `BM_NewDelete` | 6.33 | 6.42 | 12.34 |
| `BM_NaivePool` (30-line header-only pool, fully inlined) | 0.70 | 0.82 | 0.82 |
| **`BM_Pool`** (poolguard, release) | **1.76** | **1.53** | **2.14** |
| `BM_PoolSampled` (field mode, 1 in 5,000) | 2.45 | 3.01 | 2.40 |
| `BM_PoolViaPmr` (one virtual call more) | 1.95 | 1.85 | 2.20 |
| `BM_PmrUnsyncPool` (`std::pmr::unsynchronized_pool_resource`) | 8.39 | 7.43 | 9.43 |
| `BM_Arena` (1000 allocations, then `reset()`) | 1.39 | 1.19 | 1.22 |
| `BM_PmrMonotonic` (`monotonic_buffer_resource`, then `release()`) | 0.70 | 0.75 | 1.06 |

| Mixed sizes 16–512 B / lists | ns/op |
|---|---:|
| `BM_Slab` | 4.51 |
| `BM_PmrUnsyncPoolMixed` | 13.95 |
| `BM_ListStd` (`std::list<int>`, push_back + pop_front) | 8.23 |
| `BM_ListPool` (same list on a `Pool`) | 2.80 |

**What this shows, said plainly:**

* poolguard's release `Pool` is 3–6× faster than `malloc` and 4–5× faster than
  `std::pmr::unsynchronized_pool_resource`; `Slab` is 3× faster than the standard pool resource on
  mixed sizes; a `std::list` on a `Pool` is 3× faster than on the heap.
* **The spec's "within 5% of a minimal hand-written pool" target is not met:** `BM_Pool` is
  1.9–2.6× `BM_NaivePool`, about 1 ns more per operation. Investigation (`docs/DESIGN_LOG.md`, M11):
  the baseline is header-only and fully inlined into the loop, while poolguard's allocator bodies
  live in the library (a fixed design decision). The same naive pool behind a non-inlined call, or
  poolguard built with LTO, lands in the same range. The rest is argument validation, the field-mode
  hooks and a stack-protector canary. On this VM, run-to-run noise for identical code reached 2×,
  so a 5% comparison cannot be validated here either way; it needs a quiet bare-metal machine.
* **The "field mode within 10%" target is not met at 1 in 5,000 on this machine:** one sampled
  allocate+free costs about 3.2 µs (two `mprotect` calls ≈ 1.0 µs, two `backtrace()` calls ≈ 1.3 µs),
  which is +0.65 ns per allocation at 1 in 5,000 — large next to a ~1.7 ns pool operation. About
  1 in 10,000 or rarer keeps it under 10% here. (GWP-ASan samples `malloc`, which costs 5–13 ns, so
  the same sampling cost is relatively smaller there.)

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

Everything below was run for v0.1 in the development container (x86-64, Ubuntu 24.04). The
GitHub Actions workflow (`.github/workflows/poolguard-ci.yml` at the repository root) runs the same
jobs; its results could not be read from the development environment.

| Configuration | Result |
|---|---|
| GCC 13 `debug` | 97/97 passed (2 preset-specific skips) |
| GCC 13 `asan` (ASan + UBSan), incl. 10 bug-zoo tests | 106/106 passed |
| GCC 13 `release`, incl. `RealtimeNoHeap.Loop` and the field demo | 99/99 passed |
| GCC 13 `tsan` | 97/97 passed, no reports |
| GCC 13 `valgrind` (every test binary under memcheck + `zoo_valgrind_uaf`) | 111/111 passed |
| Clang 18 `debug` / `asan` / `release` / `tsan` | 97 / 106 / 99 / 97 passed |
| `tidy` preset (clang-tidy 18, warnings as errors) | clean |
| Oldest compilers: GCC 11 / Clang 14 `debug` | 97/97 passed each |
| ARM64 (cross GCC 13 + qemu-user) `debug` / `release` | 96/96, 98/98 passed |
| `find_package(poolguard)` from the install tree | passed (CTest `consumer.find_package`) |
| C API header as C11 `-Wall -Wextra -Wpedantic -Werror`; `nm` shows `pg_*` unmangled | yes |
| Mode mismatch: ASan `config.hpp` without `-fsanitize=address` / wrong library mode | `#error` / link error, as designed |

Skips are the spec's preset-specific tests: checked-only tests in `release`, field-mode tests under
ASan (ASan owns SIGSEGV), `Pool.LifoReuse` (fast only), `Pool.PoisonState` (ASan only).
Mutation checks: the stack-trimming tests fail when trimming is disabled; `RealtimeNoHeap.Loop`
fails when `deallocate` is made to touch the heap.

Design notes: [`docs/DESIGN_LOG.md`](docs/DESIGN_LOG.md). Decisions the spec left open:
[`docs/QUESTIONS.md`](docs/QUESTIONS.md). Licence: MIT.
