// Hardened mode: double, foreign and interior frees are caught on every call, and with
// track_sites the report names where the block was allocated and freed.
#include <dlfcn.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <poolguard/hardening.hpp>
#include <poolguard/pool.hpp>
#include <set>
#include <string>
#include <vector>

#include "sites_helpers.hpp"

namespace pg = poolguard;
namespace h = sites_helpers;

namespace {

pg::PoolOptions orders(bool hardened = true, bool track_sites = false,
                       const char* name = "orders") {
  pg::PoolOptions o;
  o.block_size = 64;
  o.blocks_per_chunk = 32;
  o.name = name;
  o.hardened = hardened;
  o.track_sites = track_sites;
  return o;
}

pg::PoolOptions tracked_orders() { return orders(true, true); }

// Observe mode for one test, with a handler that counts reports and keeps the last one.
pg::ViolationInfo g_last{};
int g_reports = 0;
void keep_last(const pg::ViolationInfo& v) noexcept {
  g_last = v;
  ++g_reports;
}
class Observe {
 public:
  Observe() {
    g_last = {};
    g_reports = 0;
    pg::set_hardening_mode(pg::HardeningMode::kObserve);
    pg::set_violation_handler(&keep_last);
  }
  ~Observe() {
    pg::set_hardening_mode(pg::HardeningMode::kEnforce);
    pg::set_violation_handler(nullptr);
  }
  Observe(const Observe&) = delete;
  Observe& operator=(const Observe&) = delete;
  Observe(Observe&&) = delete;
  Observe& operator=(Observe&&) = delete;
};

// Passes when the code address `site` lies in a function whose mangled name contains `function`.
::testing::AssertionResult IsIn(const void* site, const char* function) {
  Dl_info info{};
  if (site != nullptr && dladdr(site, &info) != 0 && info.dli_sname != nullptr &&
      std::string(info.dli_sname).find(function) != std::string::npos) {
    return ::testing::AssertionSuccess();
  }
  return ::testing::AssertionFailure() << site << " is not in " << function << " but in "
                                       << (info.dli_sname != nullptr ? info.dli_sname : "?");
}

}  // namespace

// ------------------------------------------------------------------ the checks (enforce mode)

TEST(Hardened, DoubleFreeTraps) {
  EXPECT_DEATH(
      {
        pg::Pool pool(orders());
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        pool.deallocate(p, 48);
      },
      "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'");
}

TEST(Hardened, InteriorPointerTraps) {
  EXPECT_DEATH(
      {
        pg::Pool pool(orders());
        auto* p = static_cast<char*>(pool.allocate(48));
        pool.deallocate(p + 16, 48);
      },
      "poolguard hardened: free of 0x[0-9a-f]+, which points inside a block of pool 'orders'");
}

TEST(Hardened, NotOwnedTraps) {
  EXPECT_DEATH(
      {
        pg::Pool pool(orders());
        int local = 0;
        pool.deallocate(&local, sizeof local);
      },
      "poolguard hardened: free of 0x[0-9a-f]+, which pool 'orders' does not own \\(wrong pool or "
      "wrong size\\?\\)");
  EXPECT_DEATH(
      {
        pg::Pool a(orders(true, false, "a"));
        pg::Pool b(orders());
        void* p = a.allocate(48);
        b.deallocate(p, 48);
      },
      "which pool 'orders' does not own");
}

// ------------------------------------------------------------------ observe mode

TEST(Hardened, ObserveDropsBadFree) {
  const Observe observe;
  pg::Pool pool(orders());
  const std::uint64_t before = pg::hardening_violations();
  void* p = pool.allocate(48);
  void* keep = pool.allocate(48);
  pool.deallocate(p, 48);
  pool.deallocate(p, 48);  // dropped: without hardening, p would sit on the free stack twice
  EXPECT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(pg::hardening_violations() - before, 1U);
  void* x = pool.allocate(48);
  void* y = pool.allocate(48);
  EXPECT_NE(x, y) << "one block, two owners";
  EXPECT_EQ(pool.live_blocks(), 3U);
  int local = 0;
  pool.deallocate(&local, sizeof local);            // foreign: dropped, pool untouched
  pool.deallocate(static_cast<char*>(x) + 16, 48);  // interior: dropped (x stays allocated)
  EXPECT_EQ(g_reports, 3);
  EXPECT_EQ(g_last.kind, pg::Violation::kInteriorPointer);
  EXPECT_EQ(pool.live_blocks(), 3U);
  for (void* q : {keep, x, y}) {
    pool.deallocate(q, 48);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
  EXPECT_EQ(g_reports, 3);  // valid frees never count
}

TEST(Hardened, OffIsUnchanged) {
  const std::uint64_t before = pg::hardening_violations();
  pg::Pool pool(orders(false));
  void* first = pool.allocate(48);
  pool.deallocate(first, 48);
  for (int i = 0; i < 10000; ++i) {
    void* p = pool.allocate(48);
    ASSERT_EQ(p, first);  // LIFO reuse, exactly as without hardening
    pool.deallocate(p, 48);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
  EXPECT_EQ(pg::hardening_violations(), before);
}

// No false positives across many chunks, and owns() agrees with the pool's contents.
TEST(Hardened, ManyChunksNoFalsePositives) {
  const Observe observe;  // a false positive would be counted, not fatal
  pg::Pool pool(orders());
  std::vector<void*> ps;
  for (int i = 0; i < 2000; ++i) {
    ps.push_back(pool.allocate(64));  // 63 chunks of 32 blocks
  }
  EXPECT_GE(pool.capacity_blocks(), 2000U);
  for (std::size_t i = 0; i < ps.size(); i += 3) {
    pool.deallocate(ps[i], 64);
  }
  for (std::size_t i = 0; i < ps.size(); i += 3) {
    ps[i] = pool.allocate(64);
  }
  const std::set<void*> distinct(ps.begin(), ps.end());
  EXPECT_EQ(distinct.size(), ps.size());
  for (void* p : ps) {
    EXPECT_TRUE(pool.owns(p));
    EXPECT_FALSE(pool.owns(static_cast<char*>(p) + 1));
  }
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
  EXPECT_EQ(g_reports, 0);
  EXPECT_EQ(pool.live_blocks(), 0U);
}

// ------------------------------------------------------------------ call sites (track_sites)

// The demo's bug: allocated in make_order, freed by cancel_order, freed again by expire_order.
TEST(HardenedSites, HandlerReceivesAllThreeSites) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* p = h::make_order(pool);
  h::cancel_order(pool, p);
  h::expire_order(pool, p);  // the bug
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(g_last.ptr, p);
  EXPECT_TRUE(IsIn(g_last.alloc_site, "make_order"));
  EXPECT_TRUE(IsIn(g_last.first_free_site, "cancel_order"));
  EXPECT_TRUE(IsIn(g_last.freed_at, "expire_order"));
}

// The block was reused in between: the report describes its latest lifetime.
TEST(HardenedSites, LatestLifetimeWins) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* p = h::make_order(pool);
  h::cancel_order(pool, p);
  void* q = h::make_quote(pool);
  ASSERT_EQ(q, p);  // LIFO reuse: the same block, second lifetime
  h::expire_order(pool, q);
  h::cancel_order(pool, q);  // the bug
  ASSERT_EQ(g_reports, 1);
  EXPECT_TRUE(IsIn(g_last.alloc_site, "make_quote"));
  EXPECT_TRUE(IsIn(g_last.first_free_site, "expire_order"));
  EXPECT_TRUE(IsIn(g_last.freed_at, "cancel_order"));
}

// A dropped bad free records nothing, so a later report still names the real first free.
TEST(HardenedSites, ObserveKeepsTheFirstFree) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* p = h::make_order(pool);
  h::cancel_order(pool, p);
  h::expire_order(pool, p);  // reported and dropped
  h::cancel_order(pool, p);  // reported again
  ASSERT_EQ(g_reports, 2);
  EXPECT_TRUE(IsIn(g_last.first_free_site, "cancel_order"));  // not expire_order
  EXPECT_TRUE(IsIn(g_last.freed_at, "cancel_order"));
}

TEST(HardenedSites, InteriorFreeNamesTheBlock) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* other = h::make_quote(pool);  // block 0, from another allocation site
  void* p = h::make_order(pool);      // block 1
  h::free_inside(pool, p);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kInteriorPointer);
  EXPECT_TRUE(IsIn(g_last.alloc_site, "make_order"));
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_TRUE(IsIn(g_last.freed_at, "free_inside"));
  h::cancel_order(pool, p);  // the block itself is still allocated and frees normally
  h::cancel_order(pool, other);
  EXPECT_EQ(g_reports, 1);
}

TEST(HardenedSites, ForeignFreeHasOnlyFreedAt) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  int local = 0;
  h::cancel_order(pool, &local);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kNotOwned);
  EXPECT_EQ(g_last.alloc_site, nullptr);
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_TRUE(IsIn(g_last.freed_at, "cancel_order"));
}

// A block never handed out reads as free, so freeing it is a double free with no earlier sites.
TEST(HardenedSites, NeverAllocatedBlockHasNoSites) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* p = h::make_order(pool);             // block 0 of the first chunk
  void* never = static_cast<char*>(p) + 64;  // block 1 (blocks are 64 bytes here)
  h::cancel_order(pool, never);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(g_last.alloc_site, nullptr);
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_TRUE(IsIn(g_last.freed_at, "cancel_order"));
  h::cancel_order(pool, p);
}

TEST(HardenedSites, OffMeansNoSites) {
  const Observe observe;
  pg::Pool pool(orders());
  void* p = h::make_order(pool);
  h::cancel_order(pool, p);
  h::expire_order(pool, p);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(g_last.alloc_site, nullptr);
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_EQ(g_last.freed_at, nullptr);
}

// Sites stay right as the pool grows: the site table grows with every chunk.
TEST(HardenedSites, ManyChunks) {
  const Observe observe;
  pg::Pool pool(tracked_orders());
  std::vector<void*> ps;
  for (int i = 0; i < 2000; ++i) {
    ps.push_back(h::make_order(pool));  // 63 chunks of 32 blocks
  }
  for (void* p : ps) {
    h::cancel_order(pool, p);
  }
  EXPECT_EQ(g_reports, 0);
  for (void* p : {ps.front(), ps.back()}) {  // first chunk, last chunk
    h::expire_order(pool, p);
    EXPECT_TRUE(IsIn(g_last.alloc_site, "make_order"));
    EXPECT_TRUE(IsIn(g_last.first_free_site, "cancel_order"));
    EXPECT_TRUE(IsIn(g_last.freed_at, "expire_order"));
  }
  EXPECT_EQ(g_reports, 2);
}

// The built-in report (enforce mode): the usual line, then one line per site.
TEST(HardenedSites, DefaultReportNamesTheSites) {
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        void* p = h::make_order(pool);
        h::cancel_order(pool, p);
        h::expire_order(pool, p);
      },
      "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'\n"
      "  allocated at:\n    [^\n]*make_order[^\n]*\n"
      "  first freed at:\n    [^\n]*cancel_order[^\n]*\n"
      "  freed again at:\n    [^\n]*expire_order");
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        h::free_inside(pool, h::make_order(pool));
      },
      "points inside a block of pool 'orders'\n"
      "  allocated at:\n    [^\n]*make_order[^\n]*\n"
      "  freed at:\n    [^\n]*free_inside");
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        int local = 0;
        h::cancel_order(pool, &local);
      },
      "does not own \\(wrong pool or wrong size\\?\\)\n  freed at:\n    [^\n]*cancel_order");
}

// Without track_sites the report stays one line: what follows it is not an indented site line
// (nothing natively; qemu-user's own note about the trap under the ARM64 emulator).
TEST(HardenedSites, DefaultReportWithoutTrackingIsOneLine) {
  EXPECT_DEATH(
      {
        pg::Pool pool(orders());
        void* p = h::make_order(pool);
        h::cancel_order(pool, p);
        h::expire_order(pool, p);
      },
      "double free of 0x[0-9a-f]+ in pool 'orders'\n([^ ]|$)");
}
