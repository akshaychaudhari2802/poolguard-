#include <atomic>
#include <cstdlib>
#include <poolguard/hardening.hpp>

#include "guard/sigsafe_text.hpp"

namespace poolguard {
namespace {

constexpr int kStderrFd = 2;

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

void hardening_violate(Violation kind, const void* ptr, const char* pool_name) noexcept {
  g_violations.fetch_add(1, std::memory_order_relaxed);
  const ViolationInfo info{kind, ptr, pool_name};
  g_handler.load(std::memory_order_acquire)(info);
  if (g_mode.load(std::memory_order_relaxed) == HardeningMode::kEnforce) {
    trap();
  }
}

}  // namespace detail
}  // namespace poolguard
