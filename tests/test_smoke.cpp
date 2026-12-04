#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <poolguard/detail/math.hpp>
#include <poolguard/status.hpp>
#include <string>

namespace pg = poolguard;
namespace pd = poolguard::detail;

TEST(Smoke, Builds) { EXPECT_EQ(std::string(pg::to_string(pg::Status::kOk)), "ok"); }

TEST(Smoke, StatusStrings) {
  EXPECT_EQ(std::string(pg::to_string(pg::Status::kOutOfMemory)), "out of memory");
  EXPECT_EQ(std::string(pg::to_string(pg::Status::kInvalidArgument)), "invalid argument");
  EXPECT_EQ(std::string(pg::to_string(pg::Status::kNotOwned)), "not owned");
  EXPECT_EQ(std::string(pg::to_string(pg::Status::kInternal)), "internal error");
}

TEST(Math, IsPow2) {
  EXPECT_FALSE(pd::is_pow2(0));
  EXPECT_TRUE(pd::is_pow2(1));
  EXPECT_TRUE(pd::is_pow2(2));
  EXPECT_FALSE(pd::is_pow2(3));
  EXPECT_TRUE(pd::is_pow2(4096));
  EXPECT_FALSE(pd::is_pow2(4097));
  EXPECT_TRUE(pd::is_pow2(std::size_t{1} << (std::numeric_limits<std::size_t>::digits - 1)));
}

TEST(Math, AlignUp) {
  std::size_t out = 123;
  ASSERT_TRUE(pd::align_up(0, 16, &out));
  EXPECT_EQ(out, 0U);
  ASSERT_TRUE(pd::align_up(1, 16, &out));
  EXPECT_EQ(out, 16U);
  ASSERT_TRUE(pd::align_up(16, 16, &out));
  EXPECT_EQ(out, 16U);
  ASSERT_TRUE(pd::align_up(17, 64, &out));
  EXPECT_EQ(out, 64U);
  ASSERT_TRUE(pd::align_up(5, 1, &out));
  EXPECT_EQ(out, 5U);
}

TEST(Math, AlignUpOverflow) {
  constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
  std::size_t out = 7;
  EXPECT_FALSE(pd::align_up(kMax, 16, &out));
  EXPECT_FALSE(pd::align_up(kMax - 14, 16, &out));
  EXPECT_EQ(out, 7U);  // untouched on failure
  ASSERT_TRUE(pd::align_up(kMax - 15, 16, &out));
  EXPECT_EQ(out % 16, 0U);
}

TEST(Math, AddOverflows) {
  constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
  EXPECT_FALSE(pd::add_overflows(1, 2));
  EXPECT_FALSE(pd::add_overflows(kMax, 0));
  EXPECT_TRUE(pd::add_overflows(kMax, 1));
  EXPECT_TRUE(pd::add_overflows(kMax / 2 + 1, kMax / 2 + 1));
}

TEST(Math, MulOverflows) {
  constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
  EXPECT_FALSE(pd::mul_overflows(kMax, 0));
  EXPECT_FALSE(pd::mul_overflows(0, kMax));
  EXPECT_FALSE(pd::mul_overflows(kMax, 1));
  EXPECT_TRUE(pd::mul_overflows(kMax, 2));
  EXPECT_TRUE(pd::mul_overflows(kMax / 2 + 1, 2));
  EXPECT_FALSE(pd::mul_overflows(kMax / 2, 2));
}
