#pragma once
#include <poolguard/config.hpp>
#include <string>

// QUESTION(#3): the return address of the current function: public allocator entry points pass it
// down so the captured stacks start at the user's call site.
#if defined(__GNUC__) || defined(__clang__)
#define POOLGUARD_CALLER() __builtin_return_address(0)
#else
#define POOLGUARD_CALLER() nullptr
#endif

namespace poolguard::detail {

// Only frames [0, depth) are ever read; the array is left uninitialised so capture stays cheap.
struct StackTrace {  // NOLINT(cppcoreguidelines-pro-type-member-init): see above
  void* frames[16];
  int depth = 0;
};

// Captures up to 16 frames, dropping the first `skip` (this function and its callers inside
// poolguard). When `caller` (the return address of the public allocator entry point, see
// POOLGUARD_CALLER) is found among the frames, everything above it is dropped instead, so the
// first frame shown is exactly the caller of allocate/deallocate whatever got inlined.
void capture_stack(StackTrace* out, int skip, const void* caller = nullptr) noexcept;
// Appends one line per frame, each "    #<i> <text>\n", to *out. Uses backtrace_symbols
// (allocates).
void append_stack(const StackTrace& st, std::string* out);
// Writes the frames straight to a file descriptor with backtrace_symbols_fd (no allocation). For
// the ASan hook and the field-mode signal handler.
void write_stack_fd(const StackTrace& st, int fd) noexcept;
// Calls backtrace() once so the first real capture does not allocate (glibc loads libgcc lazily).
void warm_up_stack_capture() noexcept;

}  // namespace poolguard::detail
