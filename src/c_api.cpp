// The C API. No C++ exception may ever leave one of these functions.
#include <poolguard/poolguard.h>

#include <algorithm>
#include <new>
#include <poolguard/arena.hpp>
#include <poolguard/field.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/status.hpp>
#include <stdexcept>

struct pg_pool {
  explicit pg_pool(const poolguard::PoolOptions& o) : pool(o) {}
  poolguard::Pool pool;
};

struct pg_arena {
  explicit pg_arena(const poolguard::ArenaOptions& o) : arena(o) {}
  poolguard::Arena arena;
};

static_assert(static_cast<int>(PG_OK) == static_cast<int>(poolguard::Status::kOk), "status");
static_assert(static_cast<int>(PG_OUT_OF_MEMORY) ==
                  static_cast<int>(poolguard::Status::kOutOfMemory),
              "status");
static_assert(static_cast<int>(PG_INVALID_ARGUMENT) ==
                  static_cast<int>(poolguard::Status::kInvalidArgument),
              "status");
static_assert(static_cast<int>(PG_NOT_OWNED) == static_cast<int>(poolguard::Status::kNotOwned),
              "status");
static_assert(static_cast<int>(PG_INTERNAL) == static_cast<int>(poolguard::Status::kInternal),
              "status");

extern "C" {

pg_status pg_pool_create(size_t block_size, size_t blocks_per_chunk, size_t max_chunks,
                         pg_pool** out_pool) {
  if (out_pool == nullptr) {
    return PG_INVALID_ARGUMENT;
  }
  *out_pool = nullptr;
  if (block_size == 0 || blocks_per_chunk == 0) {
    return PG_INVALID_ARGUMENT;
  }
  try {
    poolguard::PoolOptions o;
    o.block_size = block_size;
    o.blocks_per_chunk = blocks_per_chunk;
    o.max_chunks = max_chunks;
    o.name = "pg_pool";
    *out_pool = new pg_pool(o);
    return PG_OK;
  } catch (const std::bad_alloc&) {
    return PG_OUT_OF_MEMORY;
  } catch (const std::invalid_argument&) {
    return PG_INVALID_ARGUMENT;
  } catch (...) {
    return PG_INTERNAL;
  }
}

void pg_pool_destroy(pg_pool* pool) { delete pool; }

void* pg_pool_alloc(pg_pool* pool) {
  if (pool == nullptr) {
    return nullptr;
  }
  return pool->pool.try_allocate(pool->pool.block_size());
}

pg_status pg_pool_free(pg_pool* pool, void* p) {
  if (p == nullptr) {
    return PG_OK;
  }
  if (pool == nullptr) {
    return PG_INVALID_ARGUMENT;
  }
  if (!pool->pool.owns(p)) {
    return PG_NOT_OWNED;
  }
  pool->pool.deallocate(p, pool->pool.block_size());  // checked: a double free aborts with a report
  return PG_OK;
}

size_t pg_pool_block_size(const pg_pool* pool) {
  return pool == nullptr ? 0 : pool->pool.block_size();
}

pg_status pg_arena_create(size_t initial_chunk, size_t max_total, pg_arena** out_arena) {
  if (out_arena == nullptr) {
    return PG_INVALID_ARGUMENT;
  }
  *out_arena = nullptr;
  if (initial_chunk == 0) {
    return PG_INVALID_ARGUMENT;
  }
  try {
    poolguard::ArenaOptions o;
    o.initial_chunk = initial_chunk;
    o.max_chunk = std::max(o.max_chunk, initial_chunk);
    o.max_total = max_total;
    o.name = "pg_arena";
    *out_arena = new pg_arena(o);
    return PG_OK;
  } catch (const std::bad_alloc&) {
    return PG_OUT_OF_MEMORY;
  } catch (const std::invalid_argument&) {
    return PG_INVALID_ARGUMENT;
  } catch (...) {
    return PG_INTERNAL;
  }
}

void pg_arena_destroy(pg_arena* arena) { delete arena; }

void* pg_arena_alloc(pg_arena* arena, size_t size, size_t align) {
  if (arena == nullptr) {
    return nullptr;
  }
  return arena->arena.try_allocate(size, align == 0 ? poolguard::kMaxAlign : align);
}

void pg_arena_reset(pg_arena* arena) {
  if (arena != nullptr) {
    arena->arena.reset();
  }
}

int pg_enable_field_mode(size_t slots) {
  poolguard::FieldOptions o;
  o.slots = slots;
  return poolguard::enable_field_mode(o) ? 1 : 0;
}

void pg_pool_set_sample_every(pg_pool* pool, size_t n) {
  if (pool != nullptr) {
    pool->pool.set_sample_every(n);
  }
}

const char* pg_status_string(pg_status status) {
  switch (status) {
    case PG_OK:
      return "ok";
    case PG_OUT_OF_MEMORY:
      return "out of memory";
    case PG_INVALID_ARGUMENT:
      return "invalid argument";
    case PG_NOT_OWNED:
      return "not owned";
    case PG_INTERNAL:
      return "internal error";
  }
  return "unknown status";
}

}  // extern "C"
