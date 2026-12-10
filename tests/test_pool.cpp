#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <new>
#include <poolguard/pool.hpp>
#include <set>
#include <stdexcept>
#include <vector>

#include "poison.hpp"

namespace pg = poolguard;

namespace {
std::uintptr_t addr(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }

// Forwards to the heap and counts chunks, so a test can check that the pool returns every one.
class CountingUpstream final : public pg::Upstream {
 public:
  void* allocate_chunk(std::size_t size, std::size_t align) noexcept override {
    void* p = pg::heap_upstream().allocate_chunk(size, align);
    if (p != nullptr) {
      ++allocations;
      live_bytes += size;
    }
    return p;
  }
  void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept override {
    ++deallocations;
    live_bytes -= size;
    pg::heap_upstream().deallocate_chunk(p, size, align);
  }
  std::size_t allocations = 0;
  std::size_t deallocations = 0;
  std::size_t live_bytes = 0;
};

pg::PoolOptions opts64(const char* name = "test") {
  pg::PoolOptions o;
  o.block_size = 64;
  o.name = name;
  return o;
}
}  // namespace

TEST(Pool, RejectsBadOptions) {
  constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
  pg::PoolOptions o;
  o.block_size = 0;
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
  o.block_size = kMax;  // cannot be rounded up to a multiple of kMaxAlign
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
  o.block_size = 64;
  o.blocks_per_chunk = 0;
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
  o.blocks_per_chunk = kMax / 2;  // 64 * kMax / 2 bytes per chunk overflows
  EXPECT_THROW(pg::Pool{o}, std::invalid_argument);
}

TEST(Upstream, HeapIsAligned) {
  for (const std::size_t align : {std::size_t{16}, std::size_t{64}, std::size_t{4096}}) {
    void* p = pg::heap_upstream().allocate_chunk(1000, align);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(addr(p) % align, 0U) << "align " << align;
    pg::heap_upstream().deallocate_chunk(p, 1000, align);
  }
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
  pg::Pool pool(opts64());
  void* p = pool.allocate(64);
  pool.deallocate(p, 64);
  void* q = pool.allocate(64);
  EXPECT_EQ(q, p);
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
  CountingUpstream up;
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
    EXPECT_GE(up.allocations, 3U);
  }
  EXPECT_EQ(up.deallocations, up.allocations);
  EXPECT_EQ(up.live_bytes, 0U);
}

TEST(Pool, Preallocate) {
  CountingUpstream up;
  pg::PoolOptions o = opts64();
  o.upstream = &up;
  o.max_chunks = 2;
  o.blocks_per_chunk = 4;
  o.preallocate = true;
  pg::Pool const pool(o);
  EXPECT_EQ(up.allocations, 2U);
  EXPECT_EQ(pool.capacity_blocks(), 8U);
}

TEST(Pool, PreallocateFailureReturnsChunks) {
  class FailSecond final : public pg::Upstream {  // the second chunk fails
   public:
    void* allocate_chunk(std::size_t size, std::size_t align) noexcept override {
      return ++calls == 2 ? nullptr : counting.allocate_chunk(size, align);
    }
    void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept override {
      counting.deallocate_chunk(p, size, align);
    }
    int calls = 0;
    CountingUpstream counting;
  } up;
  pg::PoolOptions o = opts64();
  o.upstream = &up;
  o.max_chunks = 3;
  o.preallocate = true;
  EXPECT_THROW(pg::Pool{o}, std::bad_alloc);
  EXPECT_EQ(up.counting.allocations, 1U);
  EXPECT_EQ(up.counting.live_bytes, 0U);  // the first chunk went back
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
    pool.deallocate(ps[i], 40);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
}

// AddressSanitizer builds (asan preset): free memory and the unused tail of a block are poisoned,
// so ASan reports a use after free or an overflow inside the pool.
#if POOLGUARD_ASAN
namespace {
bool poisoned(const void* p, std::size_t n) {
  return __asan_region_is_poisoned(const_cast<void*>(p), n) != nullptr;
}
}  // namespace

TEST(PoolAsan, PoisonState) {
  pg::Pool pool(opts64());
  void* p = pool.allocate(40);
  EXPECT_FALSE(poisoned(p, 40));                         // live: exactly [p, p + 40) is usable
  EXPECT_TRUE(poisoned(static_cast<char*>(p) + 40, 1));  // the rest of the block is not
  pool.deallocate(p, 40);
  EXPECT_TRUE(poisoned(p, 1));  // freed: poisoned
}

TEST(PoolAsan, UseAfterFree) {
  EXPECT_DEATH(
      {
        pg::Pool pool(opts64());
        volatile char* v = static_cast<char*>(pool.allocate(48));
        pool.deallocate(const_cast<char*>(v), 48);
        v[0] = 1;
      },
      "use-after-poison");
}

TEST(PoolAsan, Overflow) {
  EXPECT_DEATH(
      {
        pg::Pool pool(opts64());
        volatile char* v = static_cast<char*>(pool.allocate(40));
        v[40] = 1;
      },
      "use-after-poison");
}
#endif
