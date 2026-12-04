// Hardened mode demo: what a double free does to a pool, in a normal release build.
//
//   hardened_demo off   the block lands on the free stack twice, so the next two allocations
//                       return the same address: one block, two owners (silent corruption)
//   hardened_demo on    stops at the second free with one line, before any damage
#include <cstdio>
#include <cstring>
#include <poolguard/pool.hpp>

int main(int argc, char** argv) {
  const bool on = argc > 1 && std::strcmp(argv[1], "on") == 0;
  poolguard::PoolOptions opts;
  opts.block_size = 64;
  opts.name = "orders";
  opts.hardened = on;
  poolguard::Pool pool(opts);

  void* a = pool.allocate(48);
  void* b = pool.allocate(48);
  std::printf("hardened: %s\nallocated a = %p, b = %p\n", on ? "on" : "off", a, b);
  pool.deallocate(a, 48);
  std::printf("freed a\n");
  (void)std::fflush(stdout);  // the next line may trap
  pool.deallocate(a, 48);     // BUG: a second free of the same block
  std::printf("freed a again (the bug)\n");
  void* x = pool.allocate(48);
  void* y = pool.allocate(48);
  std::printf("next two allocations: %p and %p%s\n", x, y,
              x == y ? "  -> the same block: one block, two owners" : "");
  pool.deallocate(b, 48);
  return 0;
}
