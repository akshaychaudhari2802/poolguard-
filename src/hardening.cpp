#include <atomic>
#include <cstdio>
#include <poolguard/hardening.hpp>

#if __has_include(<execinfo.h>)
#include <execinfo.h>  // backtrace_symbols_fd (glibc, macOS)
#define POOLGUARD_HAVE_EXECINFO 1
#else
#define POOLGUARD_HAVE_EXECINFO 0
#endif

namespace poolguard {
namespace {

// Prints a label line, then the function that holds the code address `site`, for example
// "    ./prog(make_order+0x1f) [0x55d...]".
void print_site(const char* label, const void* site) {
  (void)std::fputs(label, stderr);
#if POOLGUARD_HAVE_EXECINFO
  if (site != nullptr) {
    (void)std::fputs("    ", stderr);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): backtrace_symbols_fd only reads it
    void* frame = const_cast<void*>(site);
    backtrace_symbols_fd(&frame, 1, fileno(stderr));
    return;
  }
#endif
  (void)std::fputs("    (unknown)\n", stderr);
}

// The built-in handler: one line on stderr, then the call sites when the pool tracks them.
// stderr is unbuffered, so the text is out before a trap.
void default_handler(const ViolationInfo& v) noexcept {
  const char* pool = v.pool_name != nullptr ? v.pool_name : "?";
  switch (v.kind) {
    case Violation::kDoubleFree:
      (void)std::fprintf(stderr, "poolguard hardened: double free of %p in pool '%s'\n", v.ptr,
                         pool);
      break;
    case Violation::kInteriorPointer:
      (void)std::fprintf(
          stderr, "poolguard hardened: free of %p, which points inside a block of pool '%s'\n",
          v.ptr, pool);
      break;
    case Violation::kNotOwned:
      (void)std::fprintf(
          stderr,
          "poolguard hardened: free of %p, which pool '%s' does not own (wrong pool or "
          "wrong size?)\n",
          v.ptr, pool);
      break;
  }
  if (v.freed_at == nullptr) {  // the pool does not track call sites
    return;
  }
  if (v.kind != Violation::kNotOwned) {
    print_site("  allocated at:\n", v.alloc_site);
  }
  if (v.kind == Violation::kDoubleFree) {
    print_site("  first freed at:\n", v.first_free_site);
  }
  print_site(v.kind == Violation::kDoubleFree ? "  freed again at:\n" : "  freed at:\n",
             v.freed_at);
}

// Process-wide settings. Atomics, so any thread may change them while pools are in use.
std::atomic<HardeningMode> g_mode{HardeningMode::kEnforce};
std::atomic<ViolationHandler> g_handler{&default_handler};
std::atomic<std::uint64_t> g_violations{0};

}  // namespace

void set_hardening_mode(HardeningMode mode) noexcept { g_mode.store(mode); }

void set_violation_handler(ViolationHandler handler) noexcept {
  g_handler.store(handler != nullptr ? handler : &default_handler);
}

std::uint64_t hardening_violations() noexcept { return g_violations.load(); }

void detail::hardening_violate(const ViolationInfo& info) noexcept {
  ++g_violations;
  g_handler.load()(info);
  if (g_mode.load() == HardeningMode::kEnforce) {
    __builtin_trap();  // SIGILL on x86-64, SIGTRAP on ARM64: stops at the bad free, with a core
                       // dump
  }
}

}  // namespace poolguard
