#pragma once
#include <cstddef>
#include <poolguard/config.hpp>
#if POOLGUARD_ASAN
#include <sanitizer/asan_interface.h>
#endif
#if POOLGUARD_VALGRIND
#include <valgrind/memcheck.h>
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

// ---- Valgrind client requests (M10). Empty unless POOLGUARD_VALGRIND == 1. ----
// `pool` is the allocator object (its address names the memcheck mempool).
inline void vg_create_pool(const void* pool) noexcept {
#if POOLGUARD_VALGRIND
  VALGRIND_CREATE_MEMPOOL(pool, 0, 0);
#else
  (void)pool;
#endif
}

inline void vg_destroy_pool(const void* pool) noexcept {
#if POOLGUARD_VALGRIND
  VALGRIND_DESTROY_MEMPOOL(pool);
#else
  (void)pool;
#endif
}

inline void vg_pool_alloc(const void* pool, const void* p, std::size_t n) noexcept {
#if POOLGUARD_VALGRIND
  VALGRIND_MEMPOOL_ALLOC(pool, p, n);
#else
  (void)pool;
  (void)p;
  (void)n;
#endif
}

inline void vg_pool_free(const void* pool, const void* p) noexcept {
#if POOLGUARD_VALGRIND
  VALGRIND_MEMPOOL_FREE(pool, p);
#else
  (void)pool;
  (void)p;
#endif
}

inline void vg_noaccess(const void* p, std::size_t n) noexcept {
#if POOLGUARD_VALGRIND
  (void)VALGRIND_MAKE_MEM_NOACCESS(p, n);
#else
  (void)p;
  (void)n;
#endif
}

inline void vg_undefined(const void* p, std::size_t n) noexcept {
#if POOLGUARD_VALGRIND
  (void)VALGRIND_MAKE_MEM_UNDEFINED(p, n);
#else
  (void)p;
  (void)n;
#endif
}

}  // namespace poolguard::detail
