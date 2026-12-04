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
