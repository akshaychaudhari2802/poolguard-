#include <atomic>
#include <cstdlib>
#include <cstring>
#include <poolguard/hardening.hpp>

#include "guard/sigsafe_text.hpp"
#include "guard/stack.hpp"

namespace poolguard {
namespace {

constexpr int kStderrFd = 2;

// A label line, then one frame (M13), without malloc: "(no stack available)" for an unknown site.
void write_site(const char* label, const void* site) noexcept {
  detail::write_raw(kStderrFd, label, std::strlen(label));
  detail::StackTrace st;
  st.depth = site != nullptr ? 1 : 0;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): backtrace_symbols_fd only reads it
  st.frames[0] = const_cast<void*>(site);
  detail::write_stack_fd(st, kStderrFd);
}

// The built-in handler: one line on stderr, built without malloc or stdio (it may run on a
// corrupted heap, just before a trap).
void default_handler(const ViolationInfo& v) noexcept {
  detail::Buf b;
  detail::append_str(&b, "poolguard hardened: ");
  const auto at = reinterpret_cast<std::uintptr_t>(v.ptr);
  const char* pool = v.pool_name != nullptr ? v.pool_name : "?";
  switch (v.kind) {
    case Violation::kDoubleFree:
      detail::append_str(&b, "double free of ");
      detail::append_hex(&b, at);
      detail::append_str(&b, " in pool '");
      detail::append_str(&b, pool);
      detail::append_str(&b, "'\n");
      break;
    case Violation::kInteriorPointer:
      detail::append_str(&b, "free of ");
      detail::append_hex(&b, at);
      detail::append_str(&b, ", which points inside a block of pool '");
      detail::append_str(&b, pool);
      detail::append_str(&b, "'\n");
      break;
    case Violation::kNotOwned:
      detail::append_str(&b, "free of ");
      detail::append_hex(&b, at);
      detail::append_str(&b, ", which pool '");
      detail::append_str(&b, pool);
      detail::append_str(&b, "' does not own (wrong pool or wrong size?)\n");
      break;
  }
  detail::write_buf(kStderrFd, b);
  if (v.freed_at != nullptr) {  // the pool tracks call sites (PoolOptions::track_sites)
    if (v.kind != Violation::kNotOwned) {
      write_site("  allocated at:\n", v.alloc_site);
    }
    if (v.kind == Violation::kDoubleFree) {
      write_site("  first freed at:\n", v.first_free_site);
    }
    write_site(v.kind == Violation::kDoubleFree ? "  freed again at:\n" : "  freed at:\n",
               v.freed_at);
  }
}

// Globals with trivial destructors only (atomics of scalars).
std::atomic<HardeningMode> g_mode{HardeningMode::kEnforce};
std::atomic<ViolationHandler> g_handler{&default_handler};
std::atomic<std::uint64_t> g_violations{0};

[[noreturn]] void trap() noexcept {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_trap();  // SIGILL on x86-64, SIGTRAP on ARM64: stops at the bad free, core dump kept
#else
  std::abort();
#endif
}

}  // namespace

void set_hardening_mode(HardeningMode mode) noexcept {
  g_mode.store(mode, std::memory_order_relaxed);
}

void set_violation_handler(ViolationHandler handler) noexcept {
  g_handler.store(handler != nullptr ? handler : &default_handler, std::memory_order_release);
}

std::uint64_t hardening_violations() noexcept {
  return g_violations.load(std::memory_order_relaxed);
}

namespace detail {

void hardening_violate(const ViolationInfo& info) noexcept {
  g_violations.fetch_add(1, std::memory_order_relaxed);
  g_handler.load(std::memory_order_acquire)(info);
  if (g_mode.load(std::memory_order_relaxed) == HardeningMode::kEnforce) {
    trap();
  }
}

}  // namespace detail
}  // namespace poolguard
