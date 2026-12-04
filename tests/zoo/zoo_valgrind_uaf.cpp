// Valgrind preset: one pool use-after-free. memcheck must report "Invalid write".
#include <poolguard/pool.hpp>

int main() {
  poolguard::PoolOptions o;
  o.block_size = 64;
  o.name = "zoo";
  poolguard::Pool pool(o);
  volatile char* v = static_cast<char*>(pool.allocate(48));
  pool.deallocate(const_cast<char*>(v),
                  48);  // NOLINT(cppcoreguidelines-pro-type-const-cast): planted bug
  v[0] = 1;             // planted use-after-free
  return 0;
}
