#include <gtest/gtest.h>

#include <poolguard/slab.hpp>

namespace pg = poolguard;

TEST(Zoo, SlabUseAfterFree) {
  EXPECT_DEATH(
      {
        pg::Slab slab;
        volatile char* v = static_cast<char*>(slab.allocate(100));
        slab.deallocate(const_cast<char*>(v), 100);
        v[0] = 1;
      },
      "use-after-poison.*inside block");
}

TEST(Zoo, SlabLargeUseAfterFree) {
  EXPECT_DEATH(
      {
        pg::Slab slab;
        volatile char* v = static_cast<char*>(slab.allocate(5000));
        slab.deallocate(const_cast<char*>(v), 5000);
        v[0] = 1;  // the memory went back to the heap, so ASan itself catches it
      },
      "heap-use-after-free");
}
