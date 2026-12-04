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
