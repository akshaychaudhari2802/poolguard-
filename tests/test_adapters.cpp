#include <gtest/gtest.h>

#include <list>
#include <poolguard/pool.hpp>
#include <poolguard/std_allocator.hpp>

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
