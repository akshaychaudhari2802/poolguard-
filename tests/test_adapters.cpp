#include <gtest/gtest.h>

#include <list>
#include <poolguard/pool.hpp>
#include <poolguard/std_allocator.hpp>
#include <poolguard/synchronized.hpp>
#include <thread>
#include <vector>

namespace pg = poolguard;

TEST(Adapters, ListPool) {
  pg::PoolOptions o;
  o.block_size = 64;
  pg::Pool pool(o);
  using Alloc = pg::StdAllocator<int, pg::Pool>;
  std::list<int, Alloc> l{Alloc(pool)};
  for (int i = 0; i < 1000; ++i) {
    l.push_back(i);
  }
  EXPECT_EQ(pool.live_blocks(), 1000U);
  for (int i = 0; i < 1000; ++i) {
    ASSERT_EQ(l.front(), i);
    l.pop_front();
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Adapters, RebindEqual) {
  pg::Pool a;
  pg::Pool b;
  const pg::StdAllocator<int, pg::Pool> x(a);
  const pg::StdAllocator<double, pg::Pool> y(x);  // rebind conversion
  EXPECT_TRUE(x == y);
  EXPECT_FALSE(x != y);
  const pg::StdAllocator<int, pg::Pool> z(b);
  EXPECT_FALSE(x == z);
  EXPECT_TRUE(x != z);
  using Rebound = std::allocator_traits<pg::StdAllocator<int, pg::Pool>>::rebind_alloc<double>;
  static_assert(std::is_same_v<Rebound, pg::StdAllocator<double, pg::Pool>>, "rebind");
}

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
