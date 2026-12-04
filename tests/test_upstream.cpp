#include <gtest/gtest.h>

#include <cstdint>
#include <poolguard/upstream.hpp>

namespace pg = poolguard;

namespace {
std::uintptr_t addr(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }
}  // namespace

TEST(Heap, Aligned) {
  for (const std::size_t align : {std::size_t{16}, std::size_t{64}, std::size_t{4096}}) {
    void* p = pg::heap_upstream().allocate_chunk(1000, align);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(addr(p) % align, 0U) << "align " << align;
    pg::heap_upstream().deallocate_chunk(p, 1000, align);
  }
}

TEST(Buffer, BumpAndAlign) {
  alignas(64) static unsigned char buf[1024];
  pg::BufferUpstream up(buf, sizeof buf);
  EXPECT_EQ(up.capacity(), 1024U);
  void* a = up.allocate_chunk(100, 64);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(addr(a) % 64, 0U);
  const std::size_t used = up.used();
  EXPECT_GE(used, 100U);
  void* b = up.allocate_chunk(100, 64);
  ASSERT_NE(b, nullptr);
  EXPECT_GT(addr(b), addr(a));
  EXPECT_GT(up.used(), used);
  up.deallocate_chunk(a, 100, 64);  // no-op
}

TEST(Buffer, FullReturnsNull) {
  alignas(64) static unsigned char buf[256];
  pg::BufferUpstream up(buf, sizeof buf);
  EXPECT_EQ(up.allocate_chunk(300, 16), nullptr);
  EXPECT_EQ(up.used(), 0U);
}

TEST(Counting, Counts) {
  pg::CountingUpstream c(pg::heap_upstream());
  void* a = c.allocate_chunk(100, 64);
  void* b = c.allocate_chunk(200, 64);
  void* d = c.allocate_chunk(300, 64);
  c.deallocate_chunk(a, 100, 64);
  c.deallocate_chunk(b, 200, 64);
  EXPECT_EQ(c.allocations(), 3U);
  EXPECT_EQ(c.deallocations(), 2U);
  EXPECT_EQ(c.live_bytes(), 300U);
  c.deallocate_chunk(d, 300, 64);
  EXPECT_EQ(c.live_bytes(), 0U);
}

TEST(Counting, LockAborts) {
  EXPECT_DEATH(
      {
        pg::CountingUpstream c(pg::heap_upstream());
        c.lock();
        (void)c.allocate_chunk(64, 64);
      },
      "poolguard: upstream used after lock");
}
