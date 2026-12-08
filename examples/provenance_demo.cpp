// Call-site provenance demo (M13): one double free in a hardened release build, reported without
// and with track_sites. An order is cancelled, then its expiry timer frees it again.
//
//   provenance_demo before   hardened only: one line names the pool and the address
//   provenance_demo after    hardened + track_sites: the same line, then where the block was
//                            allocated, first freed and freed again
#include <cstdio>
#include <cstring>
#include <new>
#include <poolguard/pool.hpp>

#if defined(__GNUC__)
#define DEMO_NOINLINE __attribute__((noinline))
#else
#define DEMO_NOINLINE
#endif

struct Order {
  long id;
  long qty;
};

// External linkage and -rdynamic, so the report can name these functions.
DEMO_NOINLINE Order* make_order(poolguard::Pool& pool, long id) {
  return new (pool.allocate(sizeof(Order))) Order{id, 100};
}

DEMO_NOINLINE void cancel_order(poolguard::Pool& pool, Order* o) {
  o->~Order();
  pool.deallocate(o, sizeof(Order));
}

DEMO_NOINLINE void expire_order(poolguard::Pool& pool, Order* o) {
  pool.deallocate(o, sizeof(Order));  // BUG: never checks whether o was cancelled already
}

int main(int argc, char** argv) {
  const bool after = argc > 1 && std::strcmp(argv[1], "after") == 0;
  poolguard::PoolOptions opts;
  opts.block_size = 64;
  opts.name = "orders";
  opts.hardened = true;
  opts.track_sites = after;
  poolguard::Pool pool(opts);

  Order* o = make_order(pool, 42);
  std::printf("track_sites: %s\norder 42 at %p\n", after ? "on" : "off", static_cast<void*>(o));
  cancel_order(pool, o);
  std::printf("cancelled order 42\n");
  (void)std::fflush(stdout);  // the next call traps
  expire_order(pool, o);      // the expiry timer fires for the cancelled order
  std::printf("expired order 42\n");
  return 0;
}
