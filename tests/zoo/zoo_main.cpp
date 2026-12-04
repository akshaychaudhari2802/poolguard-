#include <gtest/gtest.h>

// The zoo runs with ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 (set by CTest).
int main(int argc, char** argv) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // before Init: the command line may override it
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
