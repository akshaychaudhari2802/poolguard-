#pragma once
// Hardened mode (PoolOptions::hardened): every deallocate checks the pointer first, so a double
// free, a free of memory the pool does not own, or a free of a pointer into the middle of a block
// is caught at the bad call, even in release builds.
#include <cstdint>

namespace poolguard {

// kEnforce: print a report, then trap (the default). kObserve: report, count, ignore the bad free.
enum class HardeningMode : std::uint8_t { kEnforce, kObserve };
enum class Violation : std::uint8_t { kDoubleFree, kNotOwned, kInteriorPointer };

struct ViolationInfo {
  Violation kind{};
  const void* ptr = nullptr;
  const char* pool_name = nullptr;
  // Call sites: return addresses in the code that called allocate/deallocate. Set only when the
  // pool has track_sites = true; nullptr otherwise or when not known.
  const void* alloc_site = nullptr;       // the block's last allocate (double and interior frees)
  const void* first_free_site = nullptr;  // the free before this one (double frees)
  const void* freed_at = nullptr;         // this bad free
};

// Must not throw. It may log, count or stop the program.
using ViolationHandler = void (*)(const ViolationInfo&) noexcept;

// Process-wide settings, safe to call from any thread.
void set_hardening_mode(HardeningMode mode) noexcept;           // default kEnforce
void set_violation_handler(ViolationHandler handler) noexcept;  // nullptr = the built-in report
std::uint64_t hardening_violations() noexcept;                  // how many so far

namespace detail {
// Called by Pool: counts the violation, calls the handler, and traps in kEnforce mode.
void hardening_violate(const ViolationInfo& info) noexcept;
}  // namespace detail

}  // namespace poolguard
