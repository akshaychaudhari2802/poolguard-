// Bug zoo: one planted bug per test. With poolguard in an ASan build every one stops with a
// report naming the allocation and free sites. NaiveMisses shows a plain pool does not.
#include <gtest/gtest.h>

#include <cstdlib>
#include <poolguard/pool.hpp>

#include "zoo/naive_pool.hpp"

namespace pg = poolguard;

namespace {
pg::PoolOptions zoo_opts() {
  pg::PoolOptions o;
  o.block_size = 64;
  o.name = "zoo";
  return o;
}
}  // namespace

TEST(Zoo, PoolUseAfterFree) {
  EXPECT_DEATH(
      {
        pg::Pool pool(zoo_opts());
        volatile char* v = static_cast<char*>(pool.allocate(48));
        pool.deallocate(const_cast<char*>(v), 48);
        v[0] = 1;
      },
      "use-after-poison.*poolguard: address 0x[0-9a-f]* is inside block.*state: freed.*freed at");
}

TEST(Zoo, PoolOverflow) {
  EXPECT_DEATH(
      {
        pg::Pool pool(zoo_opts());
        volatile char* v = static_cast<char*>(pool.allocate(40));
        v[40] = 1;
      },
      "use-after-poison.*is 0 bytes after block");
}

TEST(Zoo, PoolIntoRedzone) {
  EXPECT_DEATH(
      {
        pg::Pool pool(zoo_opts());
        volatile char* v = static_cast<char*>(pool.allocate(64));
        v[64] = 1;
      },
      "use-after-poison.*poolguard: address");
}

TEST(Zoo, PoolDoubleFree) {
  EXPECT_DEATH(
      {
        pg::Pool pool(zoo_opts());
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        pool.deallocate(p, 48);
      },
      "poolguard: double free");
}

TEST(Zoo, NaiveMisses) {
  EXPECT_EXIT(
      {
        NaivePool pool(64, 16);
        volatile char* v = static_cast<char*>(pool.allocate());
        pool.deallocate(const_cast<char*>(v));
        v[0] = 1;  // use after free: nobody notices
        std::exit(0);
      },
      ::testing::ExitedWithCode(0), "");
}
