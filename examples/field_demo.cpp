// Field mode demo: an order book with one planted use-after-free, in a normal release build.
//
//   field_demo 0   no sampling: the stale write silently corrupts another order; exits 0
//   field_demo 1   every allocation guarded: SIGSEGV at the bad access, with a report naming
//                  make_order (allocation) and cancel_order (free)
#include <cstdio>
#include <cstdlib>
#include <new>
#include <poolguard/field.hpp>
#include <poolguard/pool.hpp>

#if defined(__GNUC__)
#define DEMO_NOINLINE __attribute__((noinline))
#else
#define DEMO_NOINLINE
#endif

struct Order {
  long id;
  long qty;
  long price_cents;
};

// External linkage and -rdynamic, so the crash report can name these functions.
DEMO_NOINLINE Order* make_order(poolguard::Pool& pool, long id, long qty, long price_cents) {
  return new (pool.allocate(sizeof(Order))) Order{id, qty, price_cents};
}

DEMO_NOINLINE void cancel_order(poolguard::Pool& pool, Order* o) {
  o->~Order();
  pool.deallocate(o, sizeof(Order));
}

// A late fill arrives for an order: reduces its open quantity.
DEMO_NOINLINE void apply_fill(Order* o, long filled) {
  volatile long* qty = &o->qty;
  *qty = *qty - filled;
}

int main(int argc, char** argv) {
  const unsigned long sample = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 0;
  poolguard::enable_field_mode();  // once, at start-up, before other threads

  poolguard::PoolOptions opts;
  opts.block_size = 64;
  opts.name = "orders";
  opts.sample_every = sample;  // 0 = never; 1 = every allocation (demo); ~5000 in production
  poolguard::Pool pool(opts);

  Order* a = make_order(pool, 1, 100, 1000);
  Order* b = make_order(pool, 2, 50, 1010);
  Order* stale = b;                         // some other component still holds a pointer to order 2
  cancel_order(pool, b);                    // order 2 is cancelled ...
  Order* c = make_order(pool, 3, 70, 990);  // ... and its slot is reused by order 3
  apply_fill(stale, 50);  // BUG: the late fill for order 2 goes through the stale pointer

  const long total = a->qty * a->price_cents + c->qty * c->price_cents;
  const long expected = 100 * 1000 + 70 * 990;
  std::printf("open notional = %ld cents (expected %ld)%s\n", total, expected,
              total == expected ? "" : " -- WRONG: silent corruption");
  cancel_order(pool, a);
  cancel_order(pool, c);
  return 0;
}
