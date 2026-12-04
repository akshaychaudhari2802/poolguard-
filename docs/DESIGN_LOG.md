# Design log

Short notes per milestone: what was built, what was decided, and why.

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
