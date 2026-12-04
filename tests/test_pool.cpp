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

TEST(Pool, TooBig) {
  pg::Pool pool(opts64());
  EXPECT_THROW((void)pool.allocate(65), std::bad_alloc);
  EXPECT_EQ(pool.try_allocate(65), nullptr);
}

TEST(Pool, AlignTooBig) {
  if (pg::kMaxAlign != 16) {
    GTEST_SKIP() << "assumes kMaxAlign == 16";
  }
  pg::Pool pool(opts64());
  EXPECT_EQ(pool.try_allocate(8, 64), nullptr);
  EXPECT_EQ(pool.try_allocate(8, 0), nullptr);
  EXPECT_EQ(pool.try_allocate(8, 3), nullptr);
}

TEST(Pool, ZeroSize) {
  pg::Pool pool(opts64());
  void* p = pool.allocate(0);
  EXPECT_NE(p, nullptr);
  pool.deallocate(p, 0);
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Pool, LiveCount) {
  pg::Pool pool(opts64());
  std::vector<void*> ps;
  for (int i = 0; i < 5; ++i) {
    ps.push_back(pool.allocate(32));
  }
  pool.deallocate(ps[0], 32);
  pool.deallocate(ps[1], 32);
  EXPECT_EQ(pool.live_blocks(), 3U);
  for (std::size_t i = 2; i < ps.size(); ++i) {
    pool.deallocate(ps[i], 32);
  }
}

TEST(Pool, LifoReuse) {
  PG_ONLY_FAST();
  pg::Pool pool(opts64());
  void* p = pool.allocate(64);
  pool.deallocate(p, 64);
  void* q = pool.allocate(64);
  EXPECT_EQ(q, p);
  pool.deallocate(q, 64);
}

TEST(Pool, QuarantineDelays) {
  PG_ONLY_CHECKED();
  pg::PoolOptions o = opts64();
  o.quarantine_bytes = std::size_t{4} * 64;
  pg::Pool pool(o);
  void* p = pool.allocate(64);
  pool.deallocate(p, 64);
  void* q = pool.allocate(64);
  EXPECT_NE(q, p);
  void* a = pool.allocate(64);
  void* b = pool.allocate(64);
  void* c = pool.allocate(64);
  void* d = pool.allocate(64);
  for (void* x : {a, b, c, d}) {
    pool.deallocate(x, 64);
  }
  void* next = pool.allocate(64);
  EXPECT_EQ(next, p);
  pool.deallocate(next, 64);
  pool.deallocate(q, 64);
}

TEST(Pool, MaxChunks) {
  pg::PoolOptions o = opts64();
  o.max_chunks = 1;
  o.blocks_per_chunk = 4;
  pg::Pool pool(o);
  std::vector<void*> ps;
  for (int i = 0; i < 4; ++i) {
    ps.push_back(pool.try_allocate(64));
    ASSERT_NE(ps.back(), nullptr);
  }
  EXPECT_EQ(pool.try_allocate(64), nullptr);
  EXPECT_THROW((void)pool.allocate(64), std::bad_alloc);
  EXPECT_EQ(pool.capacity_blocks(), 4U);
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
}

TEST(Pool, FullReusesQuarantine) {
  PG_ONLY_CHECKED();
  pg::PoolOptions o = opts64();
  o.max_chunks = 1;
  o.blocks_per_chunk = 4;
  pg::Pool pool(o);
  std::vector<void*> ps;
  for (int i = 0; i < 4; ++i) {
    ps.push_back(pool.allocate(64));
  }
  pool.deallocate(ps[1], 64);
  void* again = pool.try_allocate(64);
  EXPECT_EQ(again, ps[1]);
  ps[1] = again;
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
}

TEST(Pool, Owns) {
  pg::Pool pool(opts64());
  int local = 0;
  void* p = pool.allocate(64);
  EXPECT_TRUE(pool.owns(p));
  EXPECT_FALSE(pool.owns(static_cast<char*>(p) + 1));
  EXPECT_FALSE(pool.owns(&local));
  pool.deallocate(p, 64);
}

TEST(Pool, ReturnsChunks) {
  pg::CountingUpstream up(pg::heap_upstream());
  {
    pg::PoolOptions o = opts64();
    o.upstream = &up;
    o.blocks_per_chunk = 8;
    pg::Pool pool(o);
    std::vector<void*> ps;
    for (int i = 0; i < 20; ++i) {
      ps.push_back(pool.allocate(64));  // 3 chunks
    }
    for (void* p : ps) {
      pool.deallocate(p, 64);
    }
    EXPECT_GE(up.allocations(), 3U);
  }
  EXPECT_EQ(up.deallocations(), up.allocations());
  EXPECT_EQ(up.live_bytes(), 0U);
}

TEST(Pool, Preallocate) {
  pg::CountingUpstream up(pg::heap_upstream());
  pg::PoolOptions o = opts64();
  o.upstream = &up;
  o.max_chunks = 2;
  o.blocks_per_chunk = 4;
  o.preallocate = true;
  pg::Pool const pool(o);
  EXPECT_EQ(up.allocations(), 2U);
  EXPECT_EQ(pool.capacity_blocks(), 8U);
}

TEST(Pool, Invariants) {
  pg::Pool pool(opts64());
  std::vector<void*> ps;
  for (int i = 0; i < 300; ++i) {
    ps.push_back(pool.allocate(40));
  }
  for (std::size_t i = 0; i < ps.size(); i += 2) {
    pool.deallocate(ps[i], 40);
  }
  EXPECT_EQ(pool.live_blocks(), 150U);
  EXPECT_GE(pool.capacity_blocks(), 300U);
  for (std::size_t i = 1; i < ps.size(); i += 2) {
    EXPECT_FALSE(pg::detail::any_poisoned(ps[i], 40));  // live: exactly [p, p + 40) is usable
    if (POOLGUARD_ASAN) {
      EXPECT_TRUE(pg::detail::any_poisoned(static_cast<char*>(ps[i]) + 40, 1));
    }
  }
  for (std::size_t i = 0; i < ps.size(); i += 2) {
    if (POOLGUARD_ASAN) {
      EXPECT_TRUE(pg::detail::any_poisoned(ps[i], 1));  // freed: poisoned
    }
  }
  for (std::size_t i = 1; i < ps.size(); i += 2) {
    pool.deallocate(ps[i], 40);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
  pool.release_quarantine();
}

TEST(Pool, PoisonState) {
  PG_ONLY_ASAN();
  pg::Pool pool(opts64());
  void* p = pool.allocate(40);
  EXPECT_FALSE(pg::detail::any_poisoned(p, 40));
  EXPECT_TRUE(pg::detail::any_poisoned(static_cast<char*>(p) + 40, 1));
  pool.deallocate(p, 40);
  EXPECT_TRUE(pg::detail::any_poisoned(p, 1));
}

TEST(Pool, LeakReport) {
  PG_ONLY_CHECKED();
  const pgtest::CaptureReports cap;
  {
    pg::Pool pool(opts64("leaky"));
    (void)pool.allocate(40);
    (void)pool.allocate(40);
  }
  EXPECT_NE(cap.text().find("pool 'leaky' destroyed with 2 live block(s)"), std::string::npos)
      << cap.text();
}

// The first frame of a recorded stack is the caller of allocate (not poolguard internals), even
// when allocate is reached through an adapter-free direct call.
__attribute__((noinline)) void* pg_leak_here(pg::Pool& pool) { return pool.allocate(40); }

TEST(Pool, StackStartsAtCaller) {
  PG_ONLY_CHECKED();
  const pgtest::CaptureReports cap;
  {
    pg::Pool pool(opts64("frames"));
    (void)pg_leak_here(pool);
  }
  const std::string& t = cap.text();
  const std::size_t at = t.find("allocated at:\n    #0 ");
  ASSERT_NE(at, std::string::npos) << t;
  const std::string first = t.substr(at, t.find('\n', at + 20) - at);
  EXPECT_NE(first.find("pg_leak_here"), std::string::npos) << t;
}

TEST(Pool, DoubleFreeDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Pool pool(opts64("orders"));
        void* p = pool.allocate(40);
        pool.deallocate(p, 40);
        pool.deallocate(p, 40);
      },
      "poolguard: double free of 0x[0-9a-f]+ \\(size 40\\) in pool 'orders'.*first freed at.*freed "
      "again at");
}

TEST(Pool, ForeignDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Pool pool(opts64("orders"));
        int local = 0;
        pool.deallocate(&local, sizeof local);
      },
      "was not allocated by pool");
}

TEST(Pool, WrongPoolSaysWhichOwner) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Pool a(opts64("a"));
        pg::Pool b(opts64("b"));
        void* p = a.allocate(40);
        b.deallocate(p, 40);
      },
      "was not allocated by pool 'b'.*it belongs to pool 'a'");
}

TEST(Pool, SizeMismatchDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Pool pool(opts64("orders"));
        void* p = pool.allocate(40);
        pool.deallocate(p, 48);
      },
      "size mismatch");
}
