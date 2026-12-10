#pragma once
// Private constants and size helpers shared by the allocators.
#include <cstddef>
#include <poolguard/detail/math.hpp>

// Keeps an optional path out of its caller, so the caller's common path keeps its registers.
#if defined(__GNUC__) || defined(__clang__)
#define POOLGUARD_NOINLINE __attribute__((noinline))
#else
#define POOLGUARD_NOINLINE
#endif

// The return address of the current function. The public entry points pass it down, so a report
// names the user's call site (track_sites), not a poolguard function.
#if defined(__GNUC__) || defined(__clang__)
#define POOLGUARD_CALLER() __builtin_return_address(0)
#else
#define POOLGUARD_CALLER() nullptr
#endif

namespace poolguard::detail {

// The alignment requested from upstream for every chunk.
inline constexpr std::size_t kChunkAlign = 64;

}  // namespace poolguard::detail
