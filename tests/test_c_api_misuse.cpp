#include <gtest/gtest.h>
#include <poolguard/poolguard.h>

#include "test_util.hpp"

TEST(CApi, DoubleFreeDies) {
  PG_ONLY_CHECKED();
  EXPECT_DEATH(
      {
        pg_pool* pool = nullptr;
        if (pg_pool_create(64, 8, 0, &pool) != PG_OK) return;
        void* p = pg_pool_alloc(pool);
        (void)pg_pool_free(pool, p);
        (void)pg_pool_free(pool, p);
      },
      "double free");
}

TEST(CApi, NotOwnedInEveryMode) {
  pg_pool* pool = nullptr;
  ASSERT_EQ(pg_pool_create(64, 8, 0, &pool), PG_OK);
  int local = 0;
  EXPECT_EQ(pg_pool_free(pool, &local), PG_NOT_OWNED);
  pg_pool_destroy(pool);
}
