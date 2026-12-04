#pragma once
#include <cstddef>
#include <poolguard/config.hpp>

namespace poolguard {

enum class Status : int {  // NOLINT(performance-enum-size): prescribed; matches pg_status (int)
  kOk = 0,
  kOutOfMemory = 1,
  kInvalidArgument = 2,
  kNotOwned = 3,
  kInternal = 4
};

// "ok", "out of memory", "invalid argument", "not owned", "internal error"
const char* to_string(Status s) noexcept;

inline constexpr std::size_t kMaxAlign = alignof(std::max_align_t);
inline constexpr std::size_t kMaxArenaAlign = 4096;

}  // namespace poolguard
