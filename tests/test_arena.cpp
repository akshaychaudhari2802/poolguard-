#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <new>
#include <poolguard/arena.hpp>
#include <stdexcept>

#include "test_util.hpp"

namespace pg = poolguard;

namespace {
std::uintptr_t addr(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }
}  // namespace

TEST(Arena, RejectsBadOptions) {
  pg::ArenaOptions o;
  o.initial_chunk = 0;
  EXPECT_THROW(pg::Arena{o}, std::invalid_argument);
  o.initial_chunk = 1024;
  o.growth_factor = 0;
  EXPECT_THROW(pg::Arena{o}, std::invalid_argument);
  o.growth_factor = 2;
  o.max_chunk = 512;
  EXPECT_THROW(pg::Arena{o}, std::invalid_argument);
}

TEST(Arena, Alignment) {
  pg::Arena arena;
  for (std::size_t a = 1; a <= 4096; a *= 2) {
    void* p = arena.allocate(24, a);
    EXPECT_EQ(addr(p) % a, 0U) << "align " << a;
    std::memset(p, 0xab, 24);
  }
}

TEST(Arena, BadAlign) {
  pg::Arena arena;
  EXPECT_EQ(arena.try_allocate(8, 3), nullptr);
  EXPECT_EQ(arena.try_allocate(8, 8192), nullptr);
  EXPECT_EQ(arena.try_allocate(8, 0), nullptr);
}

TEST(Arena, Grows) {
  pg::CountingUpstream up(pg::heap_upstream());
  pg::ArenaOptions o;
  o.initial_chunk = 1024;
  o.upstream = &up;
  pg::Arena arena(o);
  for (int i = 0; i < 30; ++i) {
    std::memset(arena.allocate(100), 1, 100);
  }
  EXPECT_GE(up.allocations(), 2U);
}

TEST(Arena, BigRequest) {
  pg::ArenaOptions o;
  o.initial_chunk = 1024;
  pg::Arena arena(o);
  void* p = arena.allocate(10000);
  ASSERT_NE(p, nullptr);
  std::memset(p, 0, 10000);
}

TEST(Arena, MaxTotal) {
  pg::ArenaOptions o;
  o.max_total = 4096;
  pg::Arena arena(o);
  void* last = &arena;
  for (int i = 0; i < 5 && last != nullptr; ++i) {
    last = arena.try_allocate(1000);
  }
  EXPECT_EQ(last, nullptr);
  EXPECT_LE(arena.bytes_reserved(), 4096U);
}

TEST(Arena, ResetKeepsFirst) {
  pg::ArenaOptions o;
  o.initial_chunk = 1024;
  pg::Arena arena(o);
  for (int i = 0; i < 50; ++i) {
    (void)arena.allocate(100);
  }
  EXPECT_GT(arena.bytes_reserved(), 1024U);
  arena.reset();
  EXPECT_EQ(arena.bytes_reserved(), 1024U);
  EXPECT_EQ(arena.bytes_used(), 0U);
}

TEST(Arena, ResetReuses) {
  pg::Arena arena;
  void* first = arena.allocate(64);
  (void)arena.allocate(128);
  arena.reset();
  EXPECT_EQ(arena.allocate(64), first);
}

TEST(Arena, PreallocateNoGrowth) {
  pg::CountingUpstream up(pg::heap_upstream());
  pg::ArenaOptions o;
  o.initial_chunk = 4096;
  o.max_total = 4096;
  o.preallocate = true;
  o.upstream = &up;
  pg::Arena arena(o);
  EXPECT_EQ(up.allocations(), 1U);
  while (arena.try_allocate(100) != nullptr) {
  }
  EXPECT_EQ(arena.try_allocate(100), nullptr);
  EXPECT_EQ(up.allocations(), 1U);
}

TEST(Arena, UsedCountsPaddingAndRedzones) {
  pg::Arena arena;
  (void)arena.allocate(10);
  EXPECT_GE(arena.bytes_used(), POOLGUARD_CHECKED ? 26U : 10U);
}

TEST(Arena, DeallocateThenResetIsFine) {
  pg::Arena arena;
  void* p = arena.allocate(32);
  arena.deallocate(p, 32);
  arena.reset();
  void* q = arena.allocate(32);
  std::memset(q, 0, 32);
  arena.deallocate(q, 32);
}

TEST(Arena, DoubleDeallocateDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Arena arena;
        void* p = arena.allocate(32);
        arena.deallocate(p, 32);
        arena.deallocate(p, 32);
      },
      "double free");
}
