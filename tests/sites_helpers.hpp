#pragma once
// Named call sites for test_hardened_sites.cpp. They are defined in sites_helpers.cpp, a separate
// translation unit, so the test cannot inline or clone them: each recorded call site lies inside
// one of these functions, and dladdr can name it (test executables link with -rdynamic).
#include <poolguard/pool.hpp>
#include <poolguard/slab.hpp>

namespace sites_helpers {

void* make_order(poolguard::Pool& pool);            // allocate(48)
void* make_quote(poolguard::Pool& pool);            // allocate(48), a second allocation site
void cancel_order(poolguard::Pool& pool, void* p);  // deallocate(p, 48)
void expire_order(poolguard::Pool& pool, void* p);  // deallocate(p, 48), a second free site
void free_inside(poolguard::Pool& pool, void* p);   // deallocate(p + 16, 48): an interior free

void* slab_make(poolguard::Slab& slab);  // allocate(64)
void slab_cancel(poolguard::Slab& slab, void* p);
void slab_expire(poolguard::Slab& slab, void* p);

}  // namespace sites_helpers
