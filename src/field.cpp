// Field mode: sampled guard pages that catch use-after-free and overflows in release builds.
// For now only the hook points exist and nothing is ever sampled; the region, the slot table
// and the SIGSEGV reporter come with field mode itself (M9).
//
// One mmap of (2 * slots + 1) pages, PROT_NONE:
//   | guard | data 0 | guard | data 1 | guard | ... | guard | data slots-1 | guard |
// data page of slot i = base + (2 * i + 1) * page
#include <poolguard/detail/field_hooks.hpp>
#include <poolguard/field.hpp>

namespace poolguard::detail {
std::atomic<std::uintptr_t> g_field_begin{0};
std::atomic<std::uintptr_t> g_field_end{0};
}  // namespace poolguard::detail


#include <cstdlib>

namespace poolguard {
namespace detail {
void* field_allocate(std::size_t, const void*, const char*, const void*) noexcept {
  return nullptr;
}
void field_deallocate(void*, std::size_t, const void*, const char*, const void*) noexcept {
  std::abort();
}  // unreachable: field_owns() is false
const void* field_owner(const void*) noexcept { return nullptr; }
void field_forget_owner(const void*) noexcept {}
void field_set_placement_for_tests(FieldPlacement) noexcept {}
}  // namespace detail
bool enable_field_mode(const FieldOptions&) noexcept { return false; }
bool field_mode_enabled() noexcept { return false; }
FieldStats field_stats() noexcept { return FieldStats{}; }
bool field_describe_fault(const void*, int) noexcept { return false; }
}  // namespace poolguard

