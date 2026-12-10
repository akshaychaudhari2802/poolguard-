#pragma once
// AddressSanitizer support. In an ASan build the pool marks every byte a caller may not touch
// (free blocks, the unused tail of a block) as poisoned, so ASan reports a use after free or an
// overflow. In other builds these functions do nothing.
#include <cstddef>

#if defined(__SANITIZE_ADDRESS__)  // GCC
#define POOLGUARD_ASAN 1
#elif defined(__has_feature)  // Clang
#if __has_feature(address_sanitizer)
#define POOLGUARD_ASAN 1
#endif
#endif
#ifndef POOLGUARD_ASAN
#define POOLGUARD_ASAN 0
#endif

#if POOLGUARD_ASAN
#include <sanitizer/asan_interface.h>
#endif

namespace poolguard::detail {

#if POOLGUARD_ASAN
inline void poison(const void* p, std::size_t n) noexcept { ASAN_POISON_MEMORY_REGION(p, n); }
inline void unpoison(const void* p, std::size_t n) noexcept { ASAN_UNPOISON_MEMORY_REGION(p, n); }
#else
inline void poison(const void* /*p*/, std::size_t /*n*/) noexcept {}
inline void unpoison(const void* /*p*/, std::size_t /*n*/) noexcept {}
#endif

}  // namespace poolguard::detail
