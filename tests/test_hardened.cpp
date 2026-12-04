// Hardened release mode (M10). Runs in fast (release) builds; checked builds force the option off
// (they already catch these bugs with full reports), so every test skips there.
#include <gtest/gtest.h>

#include <atomic>
#include <poolguard/hardening.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/realtime.hpp>
#include <poolguard/slab.hpp>
#include <set>
#include <vector>

#include "test_util.hpp"

namespace pg = poolguard;

namespace {

pg::PoolOptions hardened_orders(bool hardened = true, const char* name = "orders") {
  pg::PoolOptions o;
  o.block_size = 64;
  o.blocks_per_chunk = 32;
  o.name = name;
  o.hardened = hardened;
  return o;
}

// Counting handler for observe-mode tests.
std::atomic<int> g_seen{0};
std::atomic<pg::Violation> g_last_kind{pg::Violation::kNotOwned};
void counting_handler(const pg::ViolationInfo& v) noexcept {
  g_seen.fetch_add(1);
  g_last_kind.store(v.kind);
}

// Restores enforce mode and the default handler however the test ends.
class ObserveScope {
 public:
  ObserveScope() {
    g_seen = 0;
    pg::set_hardening_mode(pg::HardeningMode::kObserve);
    pg::set_violation_handler(&counting_handler);
  }
  ~ObserveScope() {
    pg::set_hardening_mode(pg::HardeningMode::kEnforce);
    pg::set_violation_handler(nullptr);
  }
  ObserveScope(const ObserveScope&) = delete;
  ObserveScope& operator=(const ObserveScope&) = delete;
  ObserveScope(ObserveScope&&) = delete;
  ObserveScope& operator=(ObserveScope&&) = delete;
};

}  // namespace

TEST(Hardened, DoubleFreeTraps) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::Pool pool(hardened_orders());
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        pool.deallocate(p, 48);
      },
      "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'");
}

TEST(Hardened, InteriorPointerTraps) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::Pool pool(hardened_orders());
        auto* p = static_cast<char*>(pool.allocate(48));
        pool.deallocate(p + 16, 48);
      },
      "poolguard hardened: free of 0x[0-9a-f]+, which points inside a block of pool 'orders'");
}

TEST(Hardened, NotOwnedTraps) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::Pool pool(hardened_orders());
        int local = 0;
        pool.deallocate(&local, sizeof local);
      },
      "poolguard hardened: free of 0x[0-9a-f]+, which pool 'orders' does not own \\(wrong pool or "
      "wrong size\\?\\)");
  EXPECT_DEATH(
      {
        pg::Pool a(hardened_orders(true, "a"));
        pg::Pool orders(hardened_orders());
        void* p = a.allocate(48);
        orders.deallocate(p, 48);
      },
      "which pool 'orders' does not own");
}

TEST(Hardened, ObserveDropsBadFree) {
  PG_ONLY_FAST();
  const ObserveScope observe;
  pg::Pool pool(hardened_orders());
  const std::uint64_t before = pg::hardening_violations();
  void* p = pool.allocate(48);
  void* keep = pool.allocate(48);
  pool.deallocate(p, 48);
  pool.deallocate(p, 48);  // dropped: without hardening, p would sit on the free stack twice
  EXPECT_EQ(g_seen.load(), 1);
  EXPECT_EQ(g_last_kind.load(), pg::Violation::kDoubleFree);
  EXPECT_EQ(pg::hardening_violations() - before, 1U);
  void* x = pool.allocate(48);
  void* y = pool.allocate(48);
  EXPECT_NE(x, y) << "one block, two owners";
  EXPECT_EQ(pool.live_blocks(), 3U);
  int local = 0;
  pool.deallocate(&local, sizeof local);            // foreign: dropped, pool untouched
  pool.deallocate(static_cast<char*>(x) + 16, 48);  // interior: dropped (x stays allocated)
  EXPECT_EQ(g_seen.load(), 3);
  EXPECT_EQ(g_last_kind.load(), pg::Violation::kInteriorPointer);
  EXPECT_EQ(pool.live_blocks(), 3U);
  for (void* q : {keep, x, y}) {
    pool.deallocate(q, 48);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
  EXPECT_EQ(g_seen.load(), 3);  // valid frees never count
}

TEST(Hardened, SlabWrongSize) {
  PG_ONLY_FAST();
  EXPECT_DEATH(
      {
        pg::SlabOptions o;
        o.hardened = true;
        pg::Slab slab(o);
        void* p = slab.allocate(64);
        slab.deallocate(p, 200);  // routed to the 256-byte pool, which does not own it
      },
      "which pool 'slab/256' does not own \\(wrong pool or wrong size\\?\\)");
}

TEST(Hardened, OffIsUnchanged) {
  PG_ONLY_FAST();
  const std::uint64_t before = pg::hardening_violations();
  pg::Pool pool(hardened_orders(false));
  void* first = pool.allocate(48);
  pool.deallocate(first, 48);
  for (int i = 0; i < 10000; ++i) {
    void* p = pool.allocate(48);
    ASSERT_EQ(p, first);  // LIFO reuse, exactly as before
    pool.deallocate(p, 48);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
  EXPECT_EQ(pg::hardening_violations(), before);
}

// Extras: no false positives across many chunks (sorted index, ordinals, bit words), and the
// O(log chunks) owns() agrees with the pool's contents.
TEST(Hardened, ManyChunksNoFalsePositives) {
  PG_ONLY_FAST();
  const ObserveScope observe;  // a false positive would be counted, not fatal
  pg::Pool pool(hardened_orders());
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
  EXPECT_EQ(g_seen.load(), 0);
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Hardened, RealtimePoolStillWorks) {
  PG_ONLY_FAST();
  alignas(64) static unsigned char buffer[1 << 16];
  pg::BufferUpstream up(buffer, sizeof buffer);
  pg::PoolOptions o = pg::realtime_pool_options(64, 512, up);
  o.hardened = true;
  pg::Pool pool(o);
  std::vector<void*> ps;
  while (void* p = pool.try_allocate(64)) {
    ps.push_back(p);
  }
  EXPECT_EQ(ps.size(), 512U);
  for (void* p : ps) {
    pool.deallocate(p, 64);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Hardened, CheckedBuildsIgnoreTheFlag) {
  PG_ONLY_CHECKED();
  // Checked mode already reports a double free (with stacks) through the registry.
  EXPECT_DEATH(
      {
        pg::Pool pool(hardened_orders());
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        pool.deallocate(p, 48);
      },
      "poolguard: double free of");
}
