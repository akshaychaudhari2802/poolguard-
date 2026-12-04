#pragma once
// Private reporting helpers (the public part is include/poolguard/report.hpp).
#include <poolguard/config.hpp>

namespace poolguard::detail {

// Sends finished report text to the current sink. Thread-safe; never throws.
void emit_report(const char* text) noexcept;

// Prints "poolguard: internal check failed: <expr> at <file>:<line>" and aborts. For impossible
// states only, never for user misuse.
[[noreturn]] void check_failed(const char* expr, const char* file, int line) noexcept;

// Checked + ASan builds: registers the ASan error-report callback once (idempotent).
// Other builds: does nothing.
void install_asan_hook() noexcept;

}  // namespace poolguard::detail

#if POOLGUARD_CHECKED
#define POOLGUARD_CHECK(cond)                                                  \
  do {                                                                         \
    if (!(cond)) ::poolguard::detail::check_failed(#cond, __FILE__, __LINE__); \
  } while (0)
#else
#define POOLGUARD_CHECK(cond) \
  do {                        \
  } while (0)
#endif
