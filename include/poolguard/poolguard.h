/* poolguard C API. Valid C11 and C++17. Does not include config.hpp (that file is C++).
 *
 * Errors come back as pg_status codes; no C++ exception ever crosses into C.
 * Misuse: pg_pool_free() returns PG_NOT_OWNED for a pointer that is not inside the pool (in
 * every build mode). A double free of a pool block aborts with a report in checked builds; in
 * hardened builds (CMake -DPOOLGUARD_HARDENED=ON, picked up by pg_pool_create automatically) it
 * prints one line and traps, or is reported and dropped in observe mode; in plain fast (release)
 * builds it is undefined behaviour. */
#ifndef POOLGUARD_H
#define POOLGUARD_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct pg_pool pg_pool;   /* NOLINT(modernize-use-using): C header */
typedef struct pg_arena pg_arena; /* NOLINT(modernize-use-using): C header */

typedef enum pg_status { /* NOLINT(modernize-use-using,performance-enum-size): C header */
                         PG_OK = 0,
                         PG_OUT_OF_MEMORY = 1,
                         PG_INVALID_ARGUMENT = 2,
                         PG_NOT_OWNED = 3,
                         PG_INTERNAL = 4
} pg_status;

pg_status pg_pool_create(size_t block_size, size_t blocks_per_chunk, size_t max_chunks,
                         pg_pool** out_pool);
void pg_pool_destroy(pg_pool* pool);            /* NULL is allowed */
void* pg_pool_alloc(pg_pool* pool);             /* one block; NULL on failure */
pg_status pg_pool_free(pg_pool* pool, void* p); /* p == NULL -> PG_OK */
size_t pg_pool_block_size(const pg_pool* pool);

pg_status pg_arena_create(size_t initial_chunk, size_t max_total, pg_arena** out_arena);
void pg_arena_destroy(pg_arena* arena);
void* pg_arena_alloc(pg_arena* arena, size_t size, size_t align); /* align 0 = default */
void pg_arena_reset(pg_arena* arena);

int pg_enable_field_mode(size_t slots);                 /* M9: 1 = enabled, 0 = not */
void pg_pool_set_sample_every(pg_pool* pool, size_t n); /* M9: 0 = never */

const char* pg_status_string(pg_status status);

#ifdef __cplusplus
}
#endif
#endif
