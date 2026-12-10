# poolguard

A small, fast C++17 memory pool that catches double frees in release builds.

**A double free inside a pool, in a release build, stops at the bad free and names the call that
allocated the block and the call that freed it first.** glibc, Scudo, GWP-ASan, ASan and Valgrind
all report this bug for a `malloc`ed block, but none of them reports it for a block from a plain
hand-written pool. Cost: about 3 ns more per allocate or free, plus 16 bytes per block for the
call sites.

The same release binary and the same bug (an order is cancelled, then its expiry timer frees it
again), without and with `track_sites`:

```
$ scripts/demo_provenance.sh
=== provenance_demo before
track_sites: off
order 42 at 0x555ba8030b40
cancelled order 42
poolguard hardened: double free of 0x555ba8030b40 in pool 'orders'
(exit status 132 = 128 + the trap signal: SIGILL on x86-64, SIGTRAP on ARM64)

=== provenance_demo after
track_sites: on
order 42 at 0x55ea01c67b40
cancelled order 42
poolguard hardened: double free of 0x55ea01c67b40 in pool 'orders'
  allocated at:
    build/release/examples/provenance_demo(make_order(poolguard::Pool&, long)+0x17)[0x55e9da15a8a7]
  first freed at:
    build/release/examples/provenance_demo(cancel_order(poolguard::Pool&, Order*)+0x17)[0x55e9da15a8d7]
  freed again at:
    build/release/examples/provenance_demo(expire_order(poolguard::Pool&, Order*)+0x17)[0x55e9da15a8f7]
(exit status 132 = 128 + the trap signal: SIGILL on x86-64, SIGTRAP on ARM64)
```

| The same double free ([`scripts/external_check.sh`](scripts/external_check.sh)) | Block from `malloc` | Block from a plain pool ([`naive_pool.hpp`](bench/naive_pool.hpp)) |
|---|---|---|
| glibc 2.39, Scudo (LLVM 18), GWP-ASan (sample rate 1), ASan (GCC 13), Valgrind 3.22 | each one reports it | none reports it; the next two allocations return the same block |
| poolguard, `hardened = true` | — | stops at the second free, one line |
| poolguard, `hardened = true`, `track_sites = true` | — | stops; names the allocation, first free and second free |

## Why pools hide this bug

A pool takes big chunks from `malloc` and hands out pieces itself, so the system allocator and the
sanitizers only see "a live chunk". Free the same piece twice and it goes onto the pool's free list
twice: the next two allocations return the same memory, one block with two owners, and the crash
shows up much later in unrelated code.

poolguard keeps one bit per block **outside** the blocks (so a stray write through a dangling
pointer cannot erase it) and checks it on every free:

```
 allocate()    pop a free block; find its slot (binary search over chunks)
               set the slot's live bit; [track_sites] sites[slot].allocated = caller
 deallocate(p) find p's slot: not in any chunk -> "does not own"
                               inside a block  -> "points inside a block"
               live bit clear?  -> "double free": report, then trap (or ignore, in observe mode)
               otherwise clear the bit; [track_sites] sites[slot].freed = caller

 caller = the return address of allocate/deallocate (__builtin_return_address(0)): one frame,
          no stack unwinding
```

In ASan builds the pool also marks free blocks and the unused tail of each block as poisoned, so
ASan reports a use after free or an overflow inside the pool. Projects otherwise add this by hand
to their own pools: [Bitcoin Core](https://github.com/bitcoin/bitcoin/pull/32581),
[Apache Qpid Dispatch](https://github.com/apache/qpid-dispatch/blob/main/src/alloc_pool.c),
[Mozilla SpiderMonkey](https://searchfox.org/mozilla-central/source/js/src/ds/LifoAlloc.h)
(`MOZ_MAKE_MEM_NOACCESS`).

## Quick start

```cpp
#include <poolguard/pool.hpp>

poolguard::PoolOptions opts;
opts.block_size = 64;        // largest object
opts.name = "orders";        // shows up in reports
opts.hardened = true;        // check every free
opts.track_sites = true;     // and remember where each block was allocated and freed
poolguard::Pool pool(opts);

void* p = pool.allocate(48);  // up to 64 bytes; throws std::bad_alloc (try_allocate returns nullptr)
pool.deallocate(p, 48);
```

With standard containers, and shared between threads:

```cpp
using Alloc = poolguard::StdAllocator<int, poolguard::Pool>;
std::list<int, Alloc> orders{Alloc(pool)};                // the pool must outlive the list

poolguard::Synchronized<poolguard::Pool> shared(opts);    // one mutex around each call
```

What a failed check does (the names follow C++26 contracts, P2900):

```cpp
poolguard::set_hardening_mode(poolguard::HardeningMode::kObserve);  // default: kEnforce
poolguard::set_violation_handler(&my_handler);  // nullptr = the built-in report
std::uint64_t n = poolguard::hardening_violations();
```

* **enforce** (default): print the report, then `__builtin_trap()`. The process stops at the bad
  free, with a core dump.
* **observe**: report, count, and ignore the bad free. Safe to keep running: an ignored double free
  changes nothing, an ignored foreign free never touches the pool, an ignored interior free leaves
  that block allocated (a leak, not corruption). Turn hardening on in production in observe mode,
  watch the counter, then switch to enforce.

The three reports:

```
poolguard hardened: double free of 0x… in pool 'orders'
poolguard hardened: free of 0x…, which points inside a block of pool 'orders'
poolguard hardened: free of 0x…, which pool 'orders' does not own (wrong pool or wrong size?)
```

## Cost

Release build, GCC 13.3 `-O3`, Intel Xeon @ 2.10 GHz (a shared 4-vCPU cloud VM), Ubuntu 24.04.
Nanoseconds: median of 5 repetitions of `bench_alloc` in `scripts/verify.sh`
([`docs/VERIFICATION_REPORT.md`](docs/VERIFICATION_REPORT.md)); each iteration allocates 1,000
blocks, then frees them in a shuffled order. Instructions: Cachegrind, deterministic
([`docs/DESIGN_LOG.md`](docs/DESIGN_LOG.md), M14).

| ns per allocate or free | 32 B | 64 B | 256 B | instructions per op (64 B) |
|---|---:|---:|---:|---:|
| `BM_Malloc` (`malloc` / `free`) | 6.53 | 7.53 | 15.03 | |
| `BM_PmrUnsyncPool` (`std::pmr::unsynchronized_pool_resource`) | 10.04 | 8.93 | 10.44 | |
| `BM_NaivePool` ([a minimal header-only pool](bench/naive_pool.hpp), fully inlined) | 0.86 | 0.84 | 0.97 | 12.0 |
| **`BM_Pool`** | **1.85** | **2.30** | **2.52** | **33.0** |
| **`BM_PoolHardened`** (`hardened = true`) | **4.79** | **4.97** | **4.88** | **77.5** |
| **`BM_PoolHardenedSites`** (plus `track_sites = true`) | **4.65** | **6.12** | **4.89** | **81.0** |
| `BM_ListStd` (`std::list<int>`, push_back + pop_front) | 10.23 | | | |
| `BM_ListPool` (the same list on a `Pool`) | 3.58 | | | |

* The pool is 3.3–6.0× faster than `malloc` and 3.9–5.4× faster than the standard pool resource.
* Hardened mode adds about 2.4 to 2.9 ns per operation (a binary search over chunks and a bitmap
  update on every allocate and free). It is still faster than `malloc` at every size.
* `track_sites` adds 3.5 instructions per operation (3.0 with Clang 18): one store of the caller.
  Wall-clock time on this VM cannot resolve that: `BM_NaivePool`, whose code did not change,
  moves by ±6% between runs, and the 64-byte `BM_PoolHardenedSites` result above is one such
  outlier.
* `BM_Pool` is 2.2–2.7× `BM_NaivePool`: the baseline is fully inlined into the benchmark loop,
  while poolguard's code lives in the library.

## Limits

* One bit per block cannot tell owners apart: a free through a stale pointer *after* the block was
  handed out again looks valid and is accepted.
* A call site is one frame (the direct caller), not a stack. A function whose last action is the
  call to `deallocate` (a tail call) is reported as its caller; build with
  `-fno-optimize-sibling-calls` to avoid that. Function names need `-rdynamic` (or `addr2line`).
* Not thread-safe by itself: wrap it in `Synchronized<Pool>`. Not a `malloc` replacement.
* GCC or Clang only; tested on Linux x86-64 and ARM64.

## The code

| File | What it does |
|---|---|
| [`include/poolguard/pool.hpp`](include/poolguard/pool.hpp), [`src/pool.cpp`](src/pool.cpp) | the pool: chunks, the free stack, the live bitmap, the call sites |
| [`include/poolguard/hardening.hpp`](include/poolguard/hardening.hpp), [`src/hardening.cpp`](src/hardening.cpp) | enforce / observe, the handler, the built-in report |
| [`include/poolguard/upstream.hpp`](include/poolguard/upstream.hpp), [`src/upstream.cpp`](src/upstream.cpp) | where chunks come from (default: aligned `operator new`) |
| [`include/poolguard/std_allocator.hpp`](include/poolguard/std_allocator.hpp) | adapter for standard containers |
| [`include/poolguard/synchronized.hpp`](include/poolguard/synchronized.hpp) | one mutex around a pool |
| [`src/poison.hpp`](src/poison.hpp) | ASan poisoning (does nothing in other builds) |

About 500 lines of library code (`cloc include src`). Design notes:
[`docs/DESIGN_LOG.md`](docs/DESIGN_LOG.md), [`docs/PROVENANCE.md`](docs/PROVENANCE.md),
[`docs/QUESTIONS.md`](docs/QUESTIONS.md).

## Build and test

CMake ≥ 3.21, Ninja, GCC ≥ 11 or Clang ≥ 14. Presets: `debug`, `asan` (ASan + UBSan), `release`
(with the benchmark), `tsan`, `tidy`.

```bash
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

From another project, after `cmake --install build/release --prefix <dir>`:

```cmake
find_package(poolguard 0.3 REQUIRED)
target_link_libraries(app PRIVATE poolguard::poolguard)
```

`scripts/verify.sh` runs every check and writes a report: GCC 13 and Clang 18 in debug, asan,
release and tsan, clang-tidy, GCC 11 and Clang 14, ARM64 under qemu-user (debug and release), the
four demos and the benchmark. A missing compiler is reported as SKIP, never as a pass. Last run
(2026-12-10): **19 passed, 0 failed, 0 skipped** in 4 minutes
([`docs/VERIFICATION_REPORT.md`](docs/VERIFICATION_REPORT.md)). Licence: MIT.
