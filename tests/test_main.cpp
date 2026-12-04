#include <gtest/gtest.h>

// Every test executable with death tests uses this main: re-executing the binary for each death
// test ("threadsafe") is reliable with threads, sanitizers and field mode.
int main(int argc, char** argv) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // before Init: the command line may override it
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
