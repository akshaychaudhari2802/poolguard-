#pragma once
// Private constants and size helpers shared by the allocators.
#include <cstddef>
#include <poolguard/config.hpp>
#include <poolguard/detail/math.hpp>
#include <stdexcept>

// Keeps an optional path out of its caller, so the caller's common path keeps its registers.
#if defined(__GNUC__) || defined(__clang__)
#define POOLGUARD_NOINLINE __attribute__((noinline))
#else
#define POOLGUARD_NOINLINE
#endif

namespace poolguard::detail {

// The alignment requested from upstream for every chunk.
inline constexpr std::size_t kChunkAlign = 64;
// Redzones are rounded to this so every poison call starts on an ASan granule boundary.
inline constexpr std::size_t kRedzoneAlign = 16;

// Checked mode: max(16, align_up(requested, 16)). Fast mode: 0. Throws std::invalid_argument on
// overflow.
inline std::size_t effective_redzone(std::size_t requested) {
#if POOLGUARD_CHECKED
  std::size_t rz = 0;
  if (!align_up(requested, kRedzoneAlign, &rz)) {
    throw std::invalid_argument("poolguard: redzone too large");
  }
  return rz < kRedzoneAlign ? kRedzoneAlign : rz;
#else
  (void)requested;
  return 0;
#endif
}

}  // namespace poolguard::detail
