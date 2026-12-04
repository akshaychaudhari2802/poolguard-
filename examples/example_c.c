/* Using poolguard from plain C. */
#include <poolguard/poolguard.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  pg_pool* pool = NULL;
  pg_status st = pg_pool_create(64, 1024, 0, &pool);
  void* p;
  int local = 0;
  if (st != PG_OK) {
    fprintf(stderr, "pg_pool_create: %s\n", pg_status_string(st));
    return 1;
  }
  p = pg_pool_alloc(pool);
  if (p == NULL) {
    return 1;
  }
  memset(p, 0, pg_pool_block_size(pool));
  st = pg_pool_free(pool, p);
  printf("free: %s\n", pg_status_string(st));
  st = pg_pool_free(pool, &local); /* not from the pool: reported, not undefined */
  printf("free of a stack address: %s\n", pg_status_string(st));
  pg_pool_destroy(pool);
  return st == PG_NOT_OWNED ? 0 : 1;
}
