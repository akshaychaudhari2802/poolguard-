#pragma once
#include <cstddef>
#include <poolguard/config.hpp>

namespace poolguard::detail {

constexpr bool is_pow2(std::size_t x) noexcept { return x != 0 && (x & (x - 1)) == 0; }

// Rounds x up to a multiple of a (a is a power of two). Returns false on overflow.
inline bool align_up(std::size_t x, std::size_t a, std::size_t* out) noexcept {
  if (x > static_cast<std::size_t>(-1) - (a - 1)) {
    return false;
  }
  *out = (x + (a - 1)) & ~(a - 1);
  return true;
}

inline bool add_overflows(std::size_t a, std::size_t b) noexcept {
  return a > static_cast<std::size_t>(-1) - b;
}

inline bool mul_overflows(std::size_t a, std::size_t b) noexcept {
  return b != 0 && a > static_cast<std::size_t>(-1) / b;
}

}  // namespace poolguard::detail
