/* Plain C11 test of the poolguard C API. Returns 0 on success; prints FAIL: <line> otherwise. */
#include <poolguard/poolguard.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(cond)                   \
  do {                                \
    if (!(cond)) {                    \
      printf("FAIL: %d\n", __LINE__); \
      return 1;                       \
    }                                 \
  } while (0)

static int test_pool(void) {
  pg_pool* p = NULL;
  void* blocks[100];
  int local = 0;
  int i;
  CHECK(pg_pool_create(0, 8, 0, &p) == PG_INVALID_ARGUMENT);
  CHECK(p == NULL);
  CHECK(pg_pool_create(64, 0, 0, &p) == PG_INVALID_ARGUMENT);
  CHECK(pg_pool_create(64, 8, 0, NULL) == PG_INVALID_ARGUMENT);
  CHECK(pg_pool_create(64, 8, 0, &p) == PG_OK);
  CHECK(p != NULL);
  CHECK(pg_pool_block_size(p) == 64);
  for (i = 0; i < 100; ++i) {
    blocks[i] = pg_pool_alloc(p);
    CHECK(blocks[i] != NULL);
    memset(blocks[i], i, 64);
  }
  for (i = 0; i < 100; ++i) {
    CHECK(pg_pool_free(p, blocks[i]) == PG_OK);
  }
  CHECK(pg_pool_free(p, NULL) == PG_OK);
  CHECK(pg_pool_free(p, &local) == PG_NOT_OWNED);
  pg_pool_set_sample_every(p, 0);
  pg_pool_destroy(p);
  pg_pool_destroy(NULL);
  return 0;
}

static int test_pool_limit(void) {
  pg_pool* p = NULL;
  void* a;
  void* b;
  CHECK(pg_pool_create(32, 1, 1, &p) == PG_OK);
  a = pg_pool_alloc(p);
  CHECK(a != NULL);
  b = pg_pool_alloc(p);
  CHECK(b == NULL);
  CHECK(pg_pool_free(p, a) == PG_OK);
  pg_pool_destroy(p);
  return 0;
}

static int test_arena(void) {
  pg_arena* a = NULL;
  int i;
  CHECK(pg_arena_create(0, 0, &a) == PG_INVALID_ARGUMENT);
  CHECK(pg_arena_create(4096, 0, NULL) == PG_INVALID_ARGUMENT);
  CHECK(pg_arena_create(4096, 0, &a) == PG_OK);
  for (i = 0; i < 100; ++i) {
    void* q = pg_arena_alloc(a, 24, 64);
    CHECK(q != NULL);
    CHECK(((uintptr_t)q % 64) == 0);
    memset(q, 1, 24);
  }
  CHECK(pg_arena_alloc(a, 8, 0) != NULL);
  CHECK(pg_arena_alloc(a, 8, 3) == NULL);
  pg_arena_reset(a);
  CHECK(pg_arena_alloc(a, 8, 0) != NULL);
  pg_arena_destroy(a);
  pg_arena_destroy(NULL);
  return 0;
}

static int test_strings(void) {
  CHECK(strcmp(pg_status_string(PG_OK), "ok") == 0);
  CHECK(strcmp(pg_status_string(PG_OUT_OF_MEMORY), "out of memory") == 0);
  CHECK(strcmp(pg_status_string(PG_INVALID_ARGUMENT), "invalid argument") == 0);
  CHECK(strcmp(pg_status_string(PG_NOT_OWNED), "not owned") == 0);
  CHECK(strcmp(pg_status_string(PG_INTERNAL), "internal error") == 0);
  /* 7: the largest value pg_status can hold that is not an enumerator (C++ enum range 0..7). */
  CHECK(strcmp(pg_status_string((pg_status)7), "unknown status") == 0);
  return 0;
}

int main(void) {
  if (test_pool() != 0) {
    return 1;
  }
  if (test_pool_limit() != 0) {
    return 1;
  }
  if (test_arena() != 0) {
    return 1;
  }
  if (test_strings() != 0) {
    return 1;
  }
  printf("test_c_api: all checks passed\n");
  return 0;
}
