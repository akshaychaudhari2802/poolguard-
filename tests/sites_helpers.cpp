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

void* slab_make(poolguard::Slab& slab) { return slab.allocate(64); }
void slab_cancel(poolguard::Slab& slab, void* p) { slab.deallocate(p, 64); }
void slab_expire(poolguard::Slab& slab, void* p) { slab.deallocate(p, 64); }

}  // namespace sites_helpers
