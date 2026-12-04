#pragma once
#include <cstddef>
#include <cstdint>
#include <poolguard/config.hpp>

namespace poolguard {

enum class FieldPlacement : std::uint8_t {
  kAlternate,  // default: right-aligned and left-aligned blocks take turns
  kRight,      // the block ends at the end of its page (catches overflows)
  kLeft        // the block starts at the start of its page (catches underflows)
};

struct FieldOptions {
  std::size_t slots = 64;  // guarded slots for the whole process; memory = (2 * slots + 1) pages
  FieldPlacement placement = FieldPlacement::kAlternate;
  bool install_signal_handler = true;  // false: your own crash handler calls field_describe_fault()
};

struct FieldStats {
  std::uint64_t sampled = 0;       // allocations placed in a guarded slot
  std::uint64_t skipped_full = 0;  // sampling was due, but every slot was live
  std::uint64_t live = 0;          // guarded blocks currently allocated
};

// Call once, early in main, before any other thread uses an allocator. Returns false if already
// enabled, if POOLGUARD_FIELD == 0 or POOLGUARD_ASAN == 1, if slots == 0, or if mmap fails.
bool enable_field_mode(const FieldOptions& options = FieldOptions{}) noexcept;
bool field_mode_enabled() noexcept;
FieldStats field_stats() noexcept;
// For programs that keep their own SIGSEGV handler: if addr is inside the field region, writes the
// report to fd and returns true. Async-signal-safe.
bool field_describe_fault(const void* addr, int fd) noexcept;

namespace detail {
void field_set_placement_for_tests(FieldPlacement p) noexcept;  // tests only
}

}  // namespace poolguard
