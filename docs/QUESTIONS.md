# Decisions worth knowing

Places where the obvious option was not taken, or where a reviewer is likely to ask.

1. **ARM64 CI cross-compiles and runs under qemu-user.** The repository is private, and GitHub's
   free `ubuntu-24.04-arm` runners are only guaranteed for public repositories. The `arm64` job
   uses `cmake/aarch64-linux-gnu.cmake` and runs every test under qemu-user, except
   `consumer.find_package` (it configures a new project without the toolchain file). Switch to a
   native runner when one is available.

2. **`heap_upstream()` frees with the unsized `::operator delete(p, std::align_val_t)`.** Clang
   before 19 does not enable sized deallocation by default, so the sized form did not compile
   with clang-18.

3. **The free list is a `std::vector<void*>`, not a list threaded through the free blocks.** It
   costs 8 bytes per block, but freed memory is never written by the pool. So a use-after-free
   write cannot corrupt the allocator, and ASan can keep every free byte poisoned.

4. **`deallocate` never allocates.** `add_chunk` reserves room in the free stack for every block
   before handing any out, so the `push_back` in `deallocate` cannot reallocate, and
   `deallocate` can be `noexcept`. (A double free *without* hardened mode can break this: the
   same block goes on the stack twice. That is the bug hardened mode exists to stop.)

5. **Hardened reports use `fprintf`.** The report runs at the bad free, before the pool changes
   anything, and `stderr` is unbuffered, so the line is written before the trap.

6. **GCC and Clang only.** The library uses `__builtin_trap`, `__builtin_return_address` and
   `[[gnu::noinline]]`; CI builds on Linux with GCC 11 and 13 and Clang 14 and 18.

7. **clang-tidy scope.** The `tidy` preset checks the library, tests and examples, not the
   benchmark (it is built only in `release`). `tests/.clang-tidy` turns off a few checks that
   GoogleTest macros and deliberate bugs trip; every remaining `NOLINT` gives its reason.
