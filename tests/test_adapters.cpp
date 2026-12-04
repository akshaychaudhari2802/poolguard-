#include <gtest/gtest.h>

#include <list>
#include <memory_resource>
#include <poolguard/arena.hpp>
#include <poolguard/pmr_resource.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/slab.hpp>
#include <poolguard/std_allocator.hpp>
#include <vector>

namespace pg = poolguard;

TEST(Adapters, VectorSlab) {
  pg::Slab slab;
  using Alloc = pg::StdAllocator<int, pg::Slab>;
  std::vector<int, Alloc> v{Alloc(slab)};
  for (int i = 0; i < 10000; ++i) {
    v.push_back(i);
  }
  for (int i = 0; i < 10000; ++i) {
    ASSERT_EQ(v[static_cast<std::size_t>(i)], i);
  }
}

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
  pg::Slab a;
  pg::Slab b;
  const pg::StdAllocator<int, pg::Slab> x(a);
  const pg::StdAllocator<double, pg::Slab> y(x);  // rebind conversion
  EXPECT_TRUE(x == y);
  EXPECT_FALSE(x != y);
  const pg::StdAllocator<int, pg::Slab> z(b);
  EXPECT_FALSE(x == z);
  EXPECT_TRUE(x != z);
  using Rebound = std::allocator_traits<pg::StdAllocator<int, pg::Slab>>::rebind_alloc<double>;
  static_assert(std::is_same_v<Rebound, pg::StdAllocator<double, pg::Slab>>, "rebind");
}

TEST(Adapters, PmrVector) {
  pg::Slab slab;
  pg::PmrResource<pg::Slab> resource(slab);
  std::pmr::vector<int> v(&resource);
  for (int i = 0; i < 10000; ++i) {
    v.push_back(i);
  }
  for (int i = 0; i < 10000; ++i) {
    ASSERT_EQ(v[static_cast<std::size_t>(i)], i);
  }
  EXPECT_EQ(&resource.allocator(), &slab);
}

TEST(Adapters, PmrIsEqual) {
  pg::Slab slab;
  pg::PmrResource<pg::Slab> const r1(slab);
  pg::PmrResource<pg::Slab> const r2(slab);
  EXPECT_TRUE(r1.is_equal(r1));
  EXPECT_FALSE(r1.is_equal(r2));
}

TEST(Adapters, PmrArena) {
  pg::Arena arena;
  pg::PmrResource<pg::Arena> resource(arena);
  std::pmr::vector<int> v(&resource);
  for (int i = 0; i < 10000; ++i) {
    v.push_back(i);
  }
  EXPECT_EQ(v.size(), 10000U);
  EXPECT_EQ(v.back(), 9999);
}
