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
