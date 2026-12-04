#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <poolguard/slab.hpp>
#include <utility>
#include <vector>

#include "test_util.hpp"

namespace pg = poolguard;

TEST(Slab, ClassIndex) {
  using S = pg::Slab;
  const std::vector<std::pair<std::pair<std::size_t, std::size_t>, std::size_t>> table = {
      {{0, 16}, 0},  {{1, 16}, 0},     {{16, 16}, 0},    {{17, 16}, 1}, {{48, 16}, 2},
      {{49, 16}, 3}, {{1024, 16}, 11}, {{1025, 16}, 12}, {{8, 32}, 12}};
  for (const auto& row : table) {
    EXPECT_EQ(S::class_index(row.first.first, row.first.second), row.second)
        << "size " << row.first.first << " align " << row.first.second;
  }
  EXPECT_EQ(S::kClassCount, 12U);
}

TEST(Slab, RoundTrip) {
  pg::Slab slab;
  for (std::size_t size = 1; size <= 2048; ++size) {
    void* p = slab.allocate(size);
    ASSERT_NE(p, nullptr);
    std::memset(p, 0x5a, size);
    slab.deallocate(p, size);
  }
  EXPECT_EQ(slab.live_large(), 0U);
}

TEST(Slab, LargeAligned) {
  pg::Slab slab;
  void* p = slab.allocate(5000, 256);
  EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p) % 256, 0U);
  EXPECT_EQ(slab.live_large(), 1U);
  std::memset(p, 1, 5000);
  slab.deallocate(p, 5000, 256);
  EXPECT_EQ(slab.live_large(), 0U);
}

TEST(Slab, NamesItsPools) {
  PG_ONLY_CHECKED();
  const pgtest::CaptureReports cap;
  {
    pg::SlabOptions o;
    o.name = "objs";
    pg::Slab slab(o);
    (void)slab.allocate(50);
  }
  EXPECT_NE(cap.text().find("pool 'objs/64' destroyed with 1 live block(s)"), std::string::npos)
      << cap.text();
}

TEST(Slab, SizeMismatchDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg::Slab slab;
        void* p = slab.allocate(24);
        slab.deallocate(p, 200);
      },
      "size mismatch.*allocated 24 bytes, freed with 200");
}
