#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <poolguard/config.hpp>

namespace poolguard::detail {

// Published once by enable_field_mode; both 0 while field mode is off.
extern std::atomic<std::uintptr_t> g_field_begin, g_field_end;

// True if p lies inside the field region. Relaxed loads are enough because the bounds are written
// once, before other threads start (the rule on enable_field_mode).
inline bool field_owns(const void* p) noexcept {
  const auto a = reinterpret_cast<std::uintptr_t>(p);
  return a >= g_field_begin.load(std::memory_order_relaxed) &&
         a < g_field_end.load(std::memory_order_relaxed);
}

// Private hooks used by Pool (src/field.cpp). `caller` is the return address of the public
// allocator entry point (nullptr is fine): stacks are trimmed to start at the user's call site.
// Places one block of `size` bytes in a guarded slot; nullptr if field mode is off or full.
void* field_allocate(std::size_t size, const void* owner, const char* owner_name,
                     const void* caller = nullptr) noexcept;
// Frees a guarded block; misuse (double free, wrong pool, wrong size) reports and aborts.
void field_deallocate(void* p, std::size_t size, const void* owner, const char* owner_name,
                      const void* caller = nullptr) noexcept;
// The owner of the live guarded block that starts at p, or nullptr.
const void* field_owner(const void* p) noexcept;
// Called by ~Pool: live guarded blocks of `owner` keep their copied name but lose the owner.
void field_forget_owner(const void* owner) noexcept;

}  // namespace poolguard::detail
