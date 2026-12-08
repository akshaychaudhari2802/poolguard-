// Release preset only: replaces every replaceable global operator new/delete with counting
// versions, then proves a real-time pool never touches the global heap after construction.
#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <new>
#include <poolguard/pool.hpp>
#include <poolguard/realtime.hpp>
#include <poolguard/upstream.hpp>

namespace {
std::atomic<std::size_t> g_news{0};

void* counted(std::size_t n) {
  g_news.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(n == 0 ? 1 : n);
}
void* counted_aligned(std::size_t n, std::align_val_t a) {
  g_news.fetch_add(1, std::memory_order_relaxed);
  const auto al = static_cast<std::size_t>(a);
  return std::aligned_alloc(al, ((n == 0 ? 1 : n) + al - 1) / al * al);
}
}  // namespace

// NOLINTBEGIN(cppcoreguidelines-no-malloc,misc-new-delete-overloads)
void* operator new(std::size_t n) {
  if (void* p = counted(n)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (void* p = counted(n)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return counted(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return counted(n); }
void* operator new(std::size_t n, std::align_val_t a) {
  if (void* p = counted_aligned(n, a)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n, std::align_val_t a) {
  if (void* p = counted_aligned(n, a)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept {
  return counted_aligned(n, a);
}
void* operator new[](std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept {
  return counted_aligned(n, a);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
// NOLINTEND(cppcoreguidelines-no-malloc,misc-new-delete-overloads)

namespace pg = poolguard;

TEST(RealtimeNoHeap, Loop) {
  alignas(64) static unsigned char buffer[1 << 20];
  pg::BufferUpstream up(buffer, sizeof buffer);
  const std::size_t before_pool = g_news.load();
  pg::Pool pool(pg::realtime_pool_options(64, 4096, up));
  EXPECT_GT(g_news.load(), before_pool);  // the counter works: construction did allocate
  const std::size_t after_construction = g_news.load();
  for (int i = 0; i < 100000; ++i) {
    void* p = pool.allocate(64);
    static_cast<volatile unsigned char*>(p)[0] = 1;
    pool.deallocate(p, 64);
  }
  EXPECT_EQ(g_news.load(), after_construction);
}

// Hardened mode keeps the guarantee: the bitmap and chunk index are sized in the constructor.
TEST(RealtimeNoHeap, LoopHardened) {
  alignas(64) static unsigned char buffer[1 << 20];
  pg::BufferUpstream up(buffer, sizeof buffer);
  pg::PoolOptions o = pg::realtime_pool_options(64, 4096, up);
  o.hardened = true;
  pg::Pool pool(o);
  const std::size_t after_construction = g_news.load();
  for (int i = 0; i < 100000; ++i) {
    void* p = pool.allocate(64);
    static_cast<volatile unsigned char*>(p)[0] = 1;
    pool.deallocate(p, 64);
  }
  EXPECT_EQ(g_news.load(), after_construction);
}

// So does call-site tracking: its tag table is sized in the constructor too.
TEST(RealtimeNoHeap, LoopHardenedSites) {
  alignas(64) static unsigned char buffer[1 << 20];
  pg::BufferUpstream up(buffer, sizeof buffer);
  pg::PoolOptions o = pg::realtime_pool_options(64, 4096, up);
  o.hardened = true;
  o.track_sites = true;
  pg::Pool pool(o);
  const std::size_t after_construction = g_news.load();
  for (int i = 0; i < 100000; ++i) {
    void* p = pool.allocate(64);
    static_cast<volatile unsigned char*>(p)[0] = 1;
    pool.deallocate(p, 64);
  }
  EXPECT_EQ(g_news.load(), after_construction);
}
