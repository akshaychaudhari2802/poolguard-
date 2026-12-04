#include <poolguard/detail/math.hpp>
#include <poolguard/realtime.hpp>

#include "constants.hpp"

namespace poolguard {

std::size_t realtime_pool_bytes(std::size_t block_size, std::size_t block_count) noexcept {
  const std::size_t rz = POOLGUARD_CHECKED ? detail::kRedzoneAlign : 0;
  std::size_t slot = 0;
  if (!detail::align_up(block_size, kMaxAlign, &slot)) {
    return 0;
  }
  if (detail::add_overflows(slot, 2 * rz)) {
    return 0;
  }
  const std::size_t stride = slot + 2 * rz;
  if (detail::mul_overflows(stride, block_count)) {
    return 0;
  }
  const std::size_t bytes = stride * block_count;
  if (detail::add_overflows(bytes, detail::kChunkAlign)) {
    return 0;
  }
  return bytes + detail::kChunkAlign;  // + alignment slack
}

PoolOptions realtime_pool_options(std::size_t block_size, std::size_t block_count,
                                  Upstream& upstream) noexcept {
  PoolOptions o;
  o.block_size = block_size;
  o.blocks_per_chunk = block_count;
  o.max_chunks = 1;
  o.preallocate = true;
  o.upstream = &upstream;
  o.redzone = detail::kRedzoneAlign;
  o.sample_every = 0;  // never sample here (M9): mprotect is a system call
  return o;  // quarantine keeps its default; a full pool reuses the oldest quarantined slot
}

ArenaOptions realtime_arena_options(std::size_t bytes, Upstream& upstream) noexcept {
  ArenaOptions o;
  o.initial_chunk = bytes;
  o.max_chunk = bytes;
  o.max_total = bytes;
  o.preallocate = true;
  o.upstream = &upstream;
  return o;  // the BufferUpstream must hold at least bytes + 64
}

}  // namespace poolguard
