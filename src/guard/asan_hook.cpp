// ASan report hook: after ASan prints its own report, add which allocator and which block the
// bad address belongs to, and where that block was allocated and freed.
#include <poolguard/config.hpp>

#include "guard/report.hpp"

#if POOLGUARD_ASAN

#include <sanitizer/asan_interface.h>

#include <cstdio>

#include "guard/registry.hpp"
#include "guard/stack.hpp"

namespace poolguard::detail {
namespace {

constexpr int kStderrFd = 2;

// Must not allocate, throw, or take a blocking lock: the process is dying.
void on_asan_report(const char* /*report*/) {
  void* addr = __asan_get_report_address();
  if (addr == nullptr) return;
  char buf[1024];
  StackTrace alloc;
  StackTrace freed_at;
  bool freed = false;
  if (!Registry::instance().describe_address(addr, buf, sizeof buf, &alloc, &freed_at, &freed)) {
    (void)std::fputs("poolguard: provenance unavailable (registry busy)\n", stderr);
    (void)std::fflush(stderr);
    return;
  }
  (void)std::fputs(buf, stderr);
  if (alloc.depth > 0) {
    (void)std::fputs("  allocated at:\n", stderr);
    (void)std::fflush(stderr);
    write_stack_fd(alloc, kStderrFd);
  }
  if (freed) {
    (void)std::fputs("  freed at:\n", stderr);
    (void)std::fflush(stderr);
    write_stack_fd(freed_at, kStderrFd);
  }
  (void)std::fflush(stderr);
}

}  // namespace

void install_asan_hook() noexcept {
  // Thread-safe one-time initialisation; cannot throw (unlike std::call_once).
  static const bool installed = [] {
    warm_up_stack_capture();
    __asan_set_error_report_callback(&on_asan_report);
    return true;
  }();
  (void)installed;
}

}  // namespace poolguard::detail

#else

namespace poolguard::detail {
void install_asan_hook() noexcept {}
}  // namespace poolguard::detail

#endif  // POOLGUARD_ASAN
