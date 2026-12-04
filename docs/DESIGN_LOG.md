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
