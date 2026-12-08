#pragma once
// Hardened release mode: catches double free, foreign free and interior free on every call, in
// fast (release) builds, with C++26-contracts-style enforce/observe behaviour.
#include <cstdint>
#include <poolguard/config.hpp>

namespace poolguard {

// kEnforce: report one line, then trap (the default). kObserve: report, count, drop the bad free.
enum class HardeningMode : std::uint8_t { kEnforce, kObserve };
enum class Violation : std::uint8_t { kDoubleFree, kNotOwned, kInteriorPointer };

struct ViolationInfo {
  Violation kind{};
  const void* ptr = nullptr;
  const char* pool_name = nullptr;
  // Call sites (M13): return addresses into the callers of allocate/deallocate. Set only when the
  // pool was built with track_sites = true; nullptr otherwise or when a site is not known.
  const void* alloc_site = nullptr;       // the block's last allocate (double and interior frees)
  const void* first_free_site = nullptr;  // the free before this one (double frees)
  const void* freed_at = nullptr;         // this bad free
};

// Must not throw. Called while the pool is in a consistent state; it may log, count or trap.
using ViolationHandler = void (*)(const ViolationInfo&) noexcept;

void set_hardening_mode(HardeningMode mode) noexcept;  // process-wide; default kEnforce
void set_violation_handler(
    ViolationHandler handler) noexcept;         // nullptr = built-in one-line message
std::uint64_t hardening_violations() noexcept;  // how many so far (useful in observe)

namespace detail {
// Counts the violation, calls the handler, and traps when the mode is kEnforce.
void hardening_violate(const ViolationInfo& info) noexcept;
}  // namespace detail

}  // namespace poolguard
