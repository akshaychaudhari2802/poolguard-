#include <gtest/gtest.h>

#include <string>

#include "guard/stack.hpp"

namespace pd = poolguard::detail;

// stack.cpp is compiled in every build mode (field mode captures stacks in fast builds too), so
// these run everywhere.
TEST(Stack, Captures) {
  pd::StackTrace st;
  pd::capture_stack(&st, 0);
#if defined(__has_include)
#if __has_include(<execinfo.h>)
  EXPECT_GT(st.depth, 0);
#endif
#endif
  EXPECT_LE(st.depth, 16);
}

TEST(Stack, Formats) {
  pd::StackTrace st;
  pd::capture_stack(&st, 0);
  std::string out;
  pd::append_stack(st, &out);
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.rfind("    #0", 0), 0U) << out;
  EXPECT_EQ(out.back(), '\n');
}

TEST(Stack, EmptyStackSaysSo) {
  const pd::StackTrace st{};
  std::string out;
  pd::append_stack(st, &out);
  EXPECT_NE(out.find("(no stack available)"), std::string::npos);
}
