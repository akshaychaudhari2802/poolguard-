#pragma once
#include <cstddef>
#include <poolguard/config.hpp>
#if POOLGUARD_ASAN
#include <sanitizer/asan_interface.h>
#endif

namespace poolguard::detail {

inline void poison(const void* p, std::size_t n) noexcept {
#if POOLGUARD_ASAN
  ASAN_POISON_MEMORY_REGION(p, n);
#else
  (void)p;
  (void)n;
#endif
}

inline void unpoison(const void* p, std::size_t n) noexcept {
#if POOLGUARD_ASAN
  ASAN_UNPOISON_MEMORY_REGION(p, n);
#else
  (void)p;
  (void)n;
#endif
}

// Tests only: true if any byte in [p, p+n) is poisoned. Always false without ASan.
inline bool any_poisoned(const void* p, std::size_t n) noexcept {
#if POOLGUARD_ASAN
  return __asan_region_is_poisoned(const_cast<void*>(p), n) !=
         nullptr;  // NOLINT(cppcoreguidelines-pro-type-const-cast): the ASan API takes void*
#else
  (void)p;
  (void)n;
  return false;
#endif
}

}  // namespace poolguard::detail
