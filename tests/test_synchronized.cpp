#include <gtest/gtest.h>

#include <poolguard/pool.hpp>
#include <poolguard/synchronized.hpp>
#include <thread>
#include <vector>

namespace pg = poolguard;

// Runs in every preset; the tsan preset is where it proves the absence of data races.
TEST(Sync, ManyThreads) {
  pg::PoolOptions o;
  o.block_size = 32;
  o.name = "shared";
  pg::Synchronized<pg::Pool> pool(o);
  EXPECT_STREQ(pool.name(), "shared");
  constexpr int kThreads = 8;
  constexpr int kIters = 100000;
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&pool] {
      for (int i = 0; i < kIters; ++i) {
        void* p = pool.allocate(32);
        static_cast<volatile unsigned char*>(p)[0] = 1;
        pool.deallocate(p, 32);
      }
    });
  }
  for (std::thread& th : threads) {
    th.join();
  }
  EXPECT_EQ(pool.unsafe_inner().live_blocks(), 0U);
}

TEST(Sync, TryAllocate) {
  pg::PoolOptions o;
  o.block_size = 32;
  o.max_chunks = 1;
  o.blocks_per_chunk = 1;
  pg::Synchronized<pg::Pool> pool(o);
  void* p = pool.try_allocate(32);
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(pool.try_allocate(32), nullptr);
  pool.deallocate(p, 32);
}
