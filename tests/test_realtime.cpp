#include <gtest/gtest.h>

#include <poolguard/arena.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/realtime.hpp>
#include <poolguard/upstream.hpp>
#include <vector>

namespace pg = poolguard;

TEST(Realtime, NoUpstreamAfterInit) {
  alignas(64) static unsigned char buffer[1 << 20];
  pg::BufferUpstream buf(buffer, sizeof buffer);
  pg::CountingUpstream up(buf);
  pg::Pool pool(pg::realtime_pool_options(64, 4096, up));
  EXPECT_EQ(up.allocations(), 1U);
  up.lock();  // any upstream allocation from here on aborts
  for (int i = 0; i < 100000; ++i) {
    void* p = pool.allocate(64);
    static_cast<volatile unsigned char*>(p)[0] = 1;
    pool.deallocate(p, 64);
  }
  std::vector<void*> all;
  all.reserve(4096);
  while (void* p = pool.try_allocate(64)) {
    all.push_back(p);
  }
  EXPECT_EQ(all.size(), 4096U);
  EXPECT_EQ(pool.try_allocate(64), nullptr);
  EXPECT_THROW((void)pool.allocate(64), std::bad_alloc);
  for (void* p : all) {
    pool.deallocate(p, 64);
  }
}

TEST(Realtime, ArenaNoGrowth) {
  alignas(64) static unsigned char buffer[1 << 16];
  pg::BufferUpstream buf(buffer, sizeof buffer);
  pg::CountingUpstream up(buf);
  pg::Arena arena(pg::realtime_arena_options(sizeof buffer - 64, up));
  EXPECT_EQ(up.allocations(), 1U);
  up.lock();
  for (int round = 0; round < 1000; ++round) {
    for (int i = 0; i < 20; ++i) {
      ASSERT_NE(arena.try_allocate(100), nullptr);
    }
    arena.reset();
  }
  while (arena.try_allocate(100) != nullptr) {
  }
  EXPECT_EQ(arena.try_allocate(100), nullptr);
  EXPECT_EQ(up.allocations(), 1U);
}

TEST(Realtime, BytesHelperIsEnough) {
  const std::size_t bytes = pg::realtime_pool_bytes(64, 1000);
  ASSERT_GT(bytes, 0U);
  std::vector<unsigned char> storage(bytes);  // exactly that many bytes, any alignment
  pg::BufferUpstream buf(storage.data(), storage.size());
  pg::Pool pool(pg::realtime_pool_options(64, 1000, buf));
  std::vector<void*> ps;
  ps.reserve(1000);
  for (int i = 0; i < 1000; ++i) {
    ps.push_back(pool.allocate(64));
  }
  EXPECT_EQ(pool.try_allocate(64), nullptr);
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
}

TEST(Realtime, BytesHelperOverflowIsZero) {
  EXPECT_EQ(pg::realtime_pool_bytes(static_cast<std::size_t>(-1), 2), 0U);
  EXPECT_EQ(pg::realtime_pool_bytes(64, static_cast<std::size_t>(-1)), 0U);
}

TEST(Realtime, NeverSamples) {
  alignas(64) static unsigned char buffer[1 << 14];
  pg::BufferUpstream buf(buffer, sizeof buffer);
  EXPECT_EQ(pg::realtime_pool_options(64, 16, buf).sample_every, 0U);
}
