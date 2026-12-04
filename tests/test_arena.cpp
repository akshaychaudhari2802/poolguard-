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
