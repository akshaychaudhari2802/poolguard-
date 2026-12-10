// Built with -fno-optimize-sibling-calls (tests/CMakeLists.txt): each pool call stays a real call,
// so its return address lies inside the function below that made it.
#include "sites_helpers.hpp"

namespace sites_helpers {

void* make_order(poolguard::Pool& pool) { return pool.allocate(48); }
void* make_quote(poolguard::Pool& pool) { return pool.allocate(48); }
void cancel_order(poolguard::Pool& pool, void* p) { pool.deallocate(p, 48); }
void expire_order(poolguard::Pool& pool, void* p) { pool.deallocate(p, 48); }
void free_inside(poolguard::Pool& pool, void* p) {
  pool.deallocate(static_cast<char*>(p) + 16, 48);
}
}  // namespace sites_helpers
