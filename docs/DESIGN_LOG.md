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
