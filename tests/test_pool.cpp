#include <gtest/gtest.h>

#include <cstdint>
#include <new>
#include <poolguard/pool.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "guard/poison.hpp"
#include "test_util.hpp"

namespace pg = poolguard;

namespace {
std::uintptr_t addr(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }

pg::PoolOptions opts64(const char* name = "test") {
  pg::PoolOptions o;
  o.block_size = 64;
  o.name = name;
  return o;
}
}  // namespace

TEST(Pool, RejectsZero) {
  pg::PoolOptions o;
  o.block_size = 0;
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
  o.block_size = 64;
  o.blocks_per_chunk = 0;
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
}

TEST(Pool, Aligned) {
  pg::Pool pool(opts64());
  std::vector<void*> ps;
  for (int i = 0; i < 1000; ++i) {
    ps.push_back(pool.allocate(48));
  }
  for (void* p : ps) {
    EXPECT_EQ(addr(p) % pg::kMaxAlign, 0U);
  }
  for (void* p : ps) {
    pool.deallocate(p, 48);
  }
}

TEST(Pool, Distinct) {
  pg::Pool pool(opts64());
  std::set<void*> seen;
  std::vector<void*> ps;
  for (int i = 0; i < 1000; ++i) {
    ps.push_back(pool.allocate(64));
    seen.insert(ps.back());
  }
  EXPECT_EQ(seen.size(), 1000U);
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
}

TEST(Pool, FirstAscending) {
  pg::Pool pool(opts64());
  void* a = pool.allocate(8);
  void* b = pool.allocate(8);
  void* c = pool.allocate(8);
  void* d = pool.allocate(8);
  EXPECT_LT(addr(a), addr(b));
  EXPECT_LT(addr(b), addr(c));
  EXPECT_LT(addr(c), addr(d));
  for (void* p : {a, b, c, d}) {
    pool.deallocate(p, 8);
  }
}
