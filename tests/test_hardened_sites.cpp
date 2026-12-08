// Call-site provenance for hardened mode (M13, docs/PROVENANCE.md).
#include <dlfcn.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <poolguard/hardening.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/slab.hpp>
#include <string>
#include <vector>

#include "guard/sites.hpp"
#include "sites_helpers.hpp"
#include "test_util.hpp"

namespace pg = poolguard;
namespace h = sites_helpers;

namespace {

constexpr std::uintptr_t kMax = std::numeric_limits<std::int32_t>::max();  // 2^31 - 1
constexpr std::uintptr_t kTop = std::numeric_limits<std::uintptr_t>::max();
constexpr std::int32_t kUnknown = pg::detail::kUnknownSite;
// A typical 64-bit code address (PIE executables load around 0x55..., 0x7f...).
const auto kBase = static_cast<std::uintptr_t>(0x5555'5555'0000ULL);

std::uintptr_t round_trip(std::uintptr_t site, std::uintptr_t base) {
  return pg::detail::decode_site(pg::detail::encode_site(site, base), base);
}

pg::PoolOptions tracked_orders(bool track_sites = true) {
  pg::PoolOptions o;
  o.block_size = 64;
  o.blocks_per_chunk = 32;
  o.name = "orders";
  o.hardened = true;
  o.track_sites = track_sites;
  return o;
}

// Observe mode, with a handler that keeps a copy of the last report.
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

// A site up to 2^31 - 1 bytes from the base, on either side, survives the 32-bit round trip.
TEST(SiteTags, RoundTrip) {
  if (sizeof(std::uintptr_t) < 8) {
    GTEST_SKIP() << "64-bit addresses";
  }
  for (const std::uintptr_t site : {kBase, kBase + 1, kBase - 1, kBase + kMax, kBase - kMax}) {
    EXPECT_NE(pg::detail::encode_site(site, kBase), kUnknown);
    EXPECT_EQ(round_trip(site, kBase), site);
  }
}

// One byte farther does not fit (INT32_MIN is reserved for "unknown"); unknown decodes to 0.
TEST(SiteTags, OutOfRangeIsUnknown) {
  if (sizeof(std::uintptr_t) < 8) {
    GTEST_SKIP() << "64-bit addresses";
  }
  const auto shared_library = static_cast<std::uintptr_t>(0x7f12'3456'0000ULL);
  for (const std::uintptr_t site :
       {kBase + kMax + 1, kBase + kMax + 2, kBase - kMax - 1, kBase - kMax - 2, kBase + 2 * kMax,
        shared_library, std::uintptr_t{0}, kTop}) {
    EXPECT_EQ(pg::detail::encode_site(site, kBase), kUnknown) << std::hex << site;
  }
  EXPECT_EQ(pg::detail::decode_site(kUnknown, kBase), 0U);
}

// No wrap-around at either end of the address space.
TEST(SiteTags, BasesAtTheEnds) {
  EXPECT_EQ(round_trip(kTop, kTop - 5), kTop);
  EXPECT_EQ(round_trip(0, 5), 0U);
  EXPECT_EQ(pg::detail::encode_site(0, kTop), kUnknown);  // 0 is "after" kTop only by wrapping
  EXPECT_EQ(pg::detail::encode_site(kTop, 0), kUnknown);
}

// The demo's bug: allocated in make_order, freed by cancel_order, freed again by expire_order.
TEST(HardenedSites, HandlerReceivesAllThreeSites) {
  PG_ONLY_FAST();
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
  PG_ONLY_FAST();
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
  PG_ONLY_FAST();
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
  PG_ONLY_FAST();
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* other = h::make_quote(pool);  // slot 0, from another allocation site
  void* p = h::make_order(pool);      // slot 1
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
  PG_ONLY_FAST();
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

// A slot never handed out reads as free, so freeing it is a double free with no earlier sites.
TEST(HardenedSites, NeverAllocatedSlotHasNoSites) {
  PG_ONLY_FAST();
  const Observe observe;
  pg::Pool pool(tracked_orders());
  void* p = h::make_order(pool);             // slot 0 of the first chunk
  void* never = static_cast<char*>(p) + 64;  // slot 1: fast builds have 64-byte slots here
  h::cancel_order(pool, never);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(g_last.alloc_site, nullptr);
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_TRUE(IsIn(g_last.freed_at, "cancel_order"));
  h::cancel_order(pool, p);
}

TEST(HardenedSites, OffMeansNoSites) {
  PG_ONLY_FAST();
  const Observe observe;
  pg::Pool pool(tracked_orders(false));
  void* p = h::make_order(pool);
  h::cancel_order(pool, p);
  h::expire_order(pool, p);
  ASSERT_EQ(g_reports, 1);
  EXPECT_EQ(g_last.kind, pg::Violation::kDoubleFree);
  EXPECT_EQ(g_last.alloc_site, nullptr);
  EXPECT_EQ(g_last.first_free_site, nullptr);
  EXPECT_EQ(g_last.freed_at, nullptr);
}

TEST(HardenedSites, SlabPassesItOn) {
  PG_ONLY_FAST();
  const Observe observe;
  pg::SlabOptions o;
  o.hardened = true;
  o.track_sites = true;
  pg::Slab slab(o);
  void* p = h::slab_make(slab);
  h::slab_cancel(slab, p);
  h::slab_expire(slab, p);
  ASSERT_EQ(g_reports, 1);
  EXPECT_STREQ(g_last.pool_name, "slab/64");
  EXPECT_TRUE(IsIn(g_last.alloc_site, "slab_make"));
  EXPECT_TRUE(IsIn(g_last.first_free_site, "slab_cancel"));
  EXPECT_TRUE(IsIn(g_last.freed_at, "slab_expire"));
}

// Sites stay right as the pool grows: the tag table grows with every chunk.
TEST(HardenedSites, ManyChunks) {
  PG_ONLY_FAST();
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

// The built-in message (enforce mode): the usual line, then one frame per site.
TEST(HardenedSites, DefaultReportNamesTheSites) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        void* p = h::make_order(pool);
        h::cancel_order(pool, p);
        h::expire_order(pool, p);
      },
      "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'\n"
      "  allocated at:\n    #0 [^\n]*make_order[^\n]*\n"
      "  first freed at:\n    #0 [^\n]*cancel_order[^\n]*\n"
      "  freed again at:\n    #0 [^\n]*expire_order");
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        h::free_inside(pool, h::make_order(pool));
      },
      "points inside a block of pool 'orders'\n"
      "  allocated at:\n    #0 [^\n]*make_order[^\n]*\n"
      "  freed at:\n    #0 [^\n]*free_inside");
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders());
        int local = 0;
        h::cancel_order(pool, &local);
      },
      "does not own \\(wrong pool or wrong size\\?\\)\n  freed at:\n    #0 [^\n]*cancel_order");
}

// Without track_sites the message stays one line: what follows it is not an indented site line
// (nothing natively; qemu-user's own note about the trap under the ARM64 emulator).
TEST(HardenedSites, DefaultReportWithoutTrackingIsOneLine) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::Pool pool(tracked_orders(false));
        void* p = h::make_order(pool);
        h::cancel_order(pool, p);
        h::expire_order(pool, p);
      },
      "double free of 0x[0-9a-f]+ in pool 'orders'\n([^ ]|$)");
}
