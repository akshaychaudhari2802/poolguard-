#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <poolguard/detail/math.hpp>
#include <poolguard/status.hpp>
#include <string>

namespace pg = poolguard;
namespace pd = poolguard::detail;

TEST(Smoke, Builds) { EXPECT_EQ(std::string(pg::to_string(pg::Status::kOk)), "ok"); }
