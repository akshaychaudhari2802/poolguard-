#include <gtest/gtest.h>

#include <poolguard/arena.hpp>

namespace pg = poolguard;

namespace {
pg::ArenaOptions zoo_opts() {
  pg::ArenaOptions o;
  o.name = "zoo-arena";
  return o;
}
}  // namespace

TEST(Zoo, ArenaUseAfterReset) {
  EXPECT_DEATH(
      {
        pg::Arena arena(zoo_opts());
        volatile char* v = static_cast<char*>(arena.allocate(32));
        arena.reset();
        char c = v[0];
        (void)c;
      },
      "use-after-poison.*state: freed");
}

TEST(Zoo, ArenaUseAfterFree) {
  EXPECT_DEATH(
      {
        pg::Arena arena(zoo_opts());
        volatile char* v = static_cast<char*>(arena.allocate(32));
        arena.deallocate(const_cast<char*>(v), 32);
        v[0] = 1;
      },
      "use-after-poison.*state: freed");
}

TEST(Zoo, ArenaOverflow) {
  EXPECT_DEATH(
      {
        pg::Arena arena(zoo_opts());
        volatile char* v = static_cast<char*>(arena.allocate(10));
        v[10] = 1;
      },
      "use-after-poison.*bytes after block");
}
