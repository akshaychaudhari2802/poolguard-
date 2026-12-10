#include <gtest/gtest.h>

// Death tests re-run the binary ("threadsafe" style), which is reliable with threads and
// sanitizers.
int main(int argc, char** argv) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // before Init: the command line may override it
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
