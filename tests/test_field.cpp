// Field mode: sampled guard pages. Runs in debug and release; skips in asan (ASan owns SIGSEGV)
// and when built with POOLGUARD_FIELD=OFF.
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <unistd.h>

#include <csignal>
#include <cstring>
#include <poolguard/detail/field_hooks.hpp>
#include <poolguard/field.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/slab.hpp>
#include <poolguard/synchronized.hpp>
#include <thread>
#include <vector>

namespace pg = poolguard;

namespace {

pg::PoolOptions orders(std::size_t sample_every, const char* name = "orders") {
  pg::PoolOptions o;
  o.block_size = 64;
  o.name = name;
  o.sample_every = sample_every;
  return o;
}

#define FIELD_ONLY()             \
  if (!pg::field_mode_enabled()) \
  GTEST_SKIP() << "field mode is off (asan preset or POOLGUARD_FIELD=OFF)"

}  // namespace

TEST(Field, EnableOnce) {
  FIELD_ONLY();
  EXPECT_FALSE(pg::enable_field_mode());
  EXPECT_TRUE(pg::field_mode_enabled());
}

TEST(Field, SampledBlocksWork) {
  FIELD_ONLY();
  pg::Pool pool(orders(1));
  const pg::FieldStats before = pg::field_stats();
  std::vector<void*> ps;
  for (int i = 0; i < 5; ++i) {
    void* p = pool.allocate(48);
    EXPECT_TRUE(pg::detail::field_owns(p));
    std::memset(p, 0x77, 48);
    ps.push_back(p);
  }
  EXPECT_EQ(pool.live_blocks(), 5U);
  for (void* p : ps) {
    pool.deallocate(p, 48);
  }
  const pg::FieldStats after = pg::field_stats();
  EXPECT_EQ(after.sampled - before.sampled, 5U);
  EXPECT_EQ(after.live, before.live);
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Field, NotSampledWhenZero) {
  FIELD_ONLY();
  pg::Pool pool(orders(0));
  std::vector<void*> ps;
  for (int i = 0; i < 1000; ++i) {
    ps.push_back(pool.allocate(48));
    EXPECT_FALSE(pg::detail::field_owns(ps.back()));
  }
  for (void* p : ps) {
    pool.deallocate(p, 48);
  }
}

TEST(Field, RateIsRoughlyRight) {
  FIELD_ONLY();
  pg::Pool pool(orders(100));
  const std::uint64_t before = pg::field_stats().sampled;
  for (int i = 0; i < 100000; ++i) {
    pool.deallocate(pool.allocate(48), 48);
  }
  const std::uint64_t n = pg::field_stats().sampled - before;
  EXPECT_GE(n, 800U);
  EXPECT_LE(n, 1200U);
}

TEST(Field, UseAfterFreeKills) {
  FIELD_ONLY();
  EXPECT_EXIT(
      {
        pg::detail::field_set_placement_for_tests(pg::FieldPlacement::kLeft);
        pg::Pool pool(orders(1));
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        volatile char* v = static_cast<char*>(p);
        v[0] = 1;
      },
      ::testing::KilledBySignal(SIGSEGV),
      "poolguard field: use-after-free at 0x[0-9a-f]+ \\(0 bytes into a 48-byte block from pool "
      "'orders'\\).*allocated at:.    #0 [^\n]*UseAfterFreeKills.*freed at:.    #0 "
      "[^\n]*UseAfterFreeKills");
}

TEST(Field, OverflowKills) {
  FIELD_ONLY();
  EXPECT_EXIT(
      {
        pg::detail::field_set_placement_for_tests(pg::FieldPlacement::kRight);
        pg::Pool pool(orders(1));
        void* p = pool.allocate(48);
        volatile char* v = static_cast<char*>(p);
        v[48] = 1;
      },
      ::testing::KilledBySignal(SIGSEGV),
      "heap-buffer-overflow.*0 bytes past the end of a 48-byte block");
}

TEST(Field, UnderflowKills) {
  FIELD_ONLY();
  EXPECT_EXIT(
      {
        pg::detail::field_set_placement_for_tests(pg::FieldPlacement::kLeft);
        pg::Pool pool(orders(1));
        void* p = pool.allocate(48);
        volatile char* v = static_cast<char*>(p);
        v[-1] = 1;
      },
      ::testing::KilledBySignal(SIGSEGV), "heap-buffer-underflow.*1 bytes before a 48-byte block");
}

TEST(Field, DoubleFreeDies) {
  FIELD_ONLY();
  EXPECT_DEATH(
      {
        pg::Pool pool(orders(1));
        void* p = pool.allocate(48);
        pool.deallocate(p, 48);
        pool.deallocate(p, 48);
      },
      "poolguard field: double free");
}

TEST(Field, SizeMismatchDies) {
  FIELD_ONLY();
  EXPECT_DEATH(
      {
        pg::Pool pool(orders(1));
        void* p = pool.allocate(48);
        pool.deallocate(p, 40);
      },
      "poolguard field: size mismatch");
}

TEST(Field, WrongPoolDies) {
  FIELD_ONLY();
  EXPECT_DEATH(
      {
        pg::Pool a(orders(1, "a"));
        pg::Pool b(orders(1, "b"));
        void* p = a.allocate(48);
        b.deallocate(p, 48);
      },
      "freed through pool 'b' but allocated from pool 'a'");
}

TEST(Field, FullFallsBack) {
  FIELD_ONLY();
  pg::Pool pool(orders(1));
  const pg::FieldStats before = pg::field_stats();
  std::vector<void*> ps;
  int in_region = 0;
  for (int i = 0; i < 20; ++i) {
    ps.push_back(pool.allocate(48));
    if (pg::detail::field_owns(ps.back())) {
      ++in_region;
    }
  }
  EXPECT_EQ(in_region, 8);
  EXPECT_EQ(pg::field_stats().skipped_full - before.skipped_full, 12U);
  for (void* p : ps) {
    pool.deallocate(p, 48);
  }
  EXPECT_EQ(pool.live_blocks(), 0U);
}

TEST(Field, ReusesOldestFreed) {
  FIELD_ONLY();
  pg::detail::field_set_placement_for_tests(pg::FieldPlacement::kLeft);
  pg::Pool pool(orders(1));
  std::vector<void*> ps;
  for (int i = 0; i < 8; ++i) {
    ps.push_back(pool.allocate(48));
  }
  pool.deallocate(ps[0], 48);
  pool.deallocate(ps[1], 48);
  void* next = pool.allocate(48);
  EXPECT_EQ(next, ps[0]);  // left-aligned: same data page means the same pointer
  pool.deallocate(next, 48);
  for (std::size_t i = 2; i < ps.size(); ++i) {
    pool.deallocate(ps[i], 48);
  }
  pg::detail::field_set_placement_for_tests(pg::FieldPlacement::kAlternate);
}

TEST(Field, OwnsGuarded) {
  FIELD_ONLY();
  pg::Pool pool(orders(1));
  pg::Pool const other(orders(1, "other"));
  void* g = pool.allocate(48);
  ASSERT_TRUE(pg::detail::field_owns(g));
  EXPECT_TRUE(pool.owns(g));
  EXPECT_FALSE(other.owns(g));
  pool.deallocate(g, 48);
}

TEST(Field, SlabPassesRate) {
  FIELD_ONLY();
  pg::SlabOptions o;
  o.sample_every = 1;
  pg::Slab slab(o);
  void* small = slab.allocate(100);
  void* large = slab.allocate(5000);
  EXPECT_TRUE(pg::detail::field_owns(small));
  EXPECT_FALSE(pg::detail::field_owns(large));
  slab.deallocate(small, 100);
  slab.deallocate(large, 5000);
}

TEST(Field, OtherSegvStillCrashes) {
  FIELD_ONLY();
  EXPECT_EXIT(
      {
        const long page = sysconf(_SC_PAGESIZE);
        void* m = mmap(nullptr, static_cast<std::size_t>(page), PROT_NONE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        volatile char* v = static_cast<char*>(m);
        v[0] = 1;
      },
      ::testing::KilledBySignal(SIGSEGV), "");
}

TEST(Field, DescribeOutsideRegionIsFalse) {
  FIELD_ONLY();
  int local = 0;
  EXPECT_FALSE(pg::field_describe_fault(&local, 2));
}

// The spec lists this for the tsan preset; it is cheap enough to run everywhere field mode is on.
TEST(Field, Threads) {
  FIELD_ONLY();
  pg::Synchronized<pg::Pool> pool(orders(50));
  std::vector<std::thread> threads;
  for (int t = 0; t < 8; ++t) {
    threads.emplace_back([&pool] {
      for (int i = 0; i < 100000; ++i) {
        void* p = pool.allocate(48);
        static_cast<volatile char*>(p)[47] = 1;
        pool.deallocate(p, 48);
      }
    });
  }
  for (std::thread& th : threads) {
    th.join();
  }
  EXPECT_EQ(pool.unsafe_inner().live_blocks(), 0U);
}

int main(int argc, char** argv) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // before Init: the command line may override it
  ::testing::InitGoogleTest(&argc, argv);
  pg::FieldOptions o;
  o.slots = 8;
  (void)pg::enable_field_mode(o);
  return RUN_ALL_TESTS();
}
