#pragma once
#include <cstddef>
#include <poolguard/arena.hpp>
#include <poolguard/config.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/upstream.hpp>

namespace poolguard {

// Bytes a BufferUpstream needs to back such a pool, including redzones (checked mode) and
// alignment slack.
std::size_t realtime_pool_bytes(std::size_t block_size, std::size_t block_count) noexcept;
PoolOptions realtime_pool_options(std::size_t block_size, std::size_t block_count,
                                  Upstream& upstream) noexcept;
ArenaOptions realtime_arena_options(std::size_t bytes, Upstream& upstream) noexcept;

}  // namespace poolguard
