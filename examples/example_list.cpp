// A tiny order book: std::list nodes come from a poolguard::Pool instead of the heap.
#include <cstdio>
#include <exception>
#include <list>
#include <poolguard/pool.hpp>
#include <poolguard/std_allocator.hpp>

struct Order {
  long id;
  long qty;
  long price_cents;
};

int main() try {
  poolguard::PoolOptions opts;
  opts.block_size = 64;  // a list node holding an Order fits in 64 bytes
  opts.name = "order-nodes";
  poolguard::Pool pool(opts);

  using Alloc = poolguard::StdAllocator<Order, poolguard::Pool>;
  std::list<Order, Alloc> book{Alloc(pool)};
  for (long i = 1; i <= 10; ++i) {
    book.push_back(Order{i, 10 * i, 1000 + i});
  }
  book.remove_if([](const Order& o) { return o.id % 3 == 0; });  // cancel every third order

  long notional = 0;
  for (const Order& o : book) {
    notional += o.qty * o.price_cents;
  }
  std::printf("orders: %zu, pooled nodes live: %zu, notional: %ld cents\n", book.size(),
              pool.live_blocks(), notional);
  return book.size() == 7 && pool.live_blocks() == 7 ? 0 : 1;
} catch (const std::exception& e) {
  (void)std::fprintf(stderr, "example_list: %s\n", e.what());
  return 1;
}
