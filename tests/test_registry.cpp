#include <gtest/gtest.h>

#include <cstdint>
#include <poolguard/config.hpp>
#include <string>

#include "guard/registry.hpp"
#include "test_util.hpp"

namespace pd = poolguard::detail;

#if POOLGUARD_CHECKED
namespace {

// Fake block addresses inside a private buffer (never dereferenced by the registry).
alignas(64) unsigned char g_buf[4096];
void* at(std::size_t off) { return g_buf + off; }

std::string describe(const void* a) {
  char buf[1024];
  pd::StackTrace alloc;
  pd::StackTrace freed;
  bool was_freed = false;
  EXPECT_TRUE(
      pd::Registry::instance().describe_address(a, buf, sizeof buf, &alloc, &freed, &was_freed));
  return buf;
}

}  // namespace
#endif

TEST(Registry, Verdicts) {
  PG_ONLY_CHECKED();
#if POOLGUARD_CHECKED
  pd::Registry& reg = pd::Registry::instance();
  const std::uint32_t a = reg.register_owner("pool", "reg-a");
  const std::uint32_t b = reg.register_owner("pool", "reg-b");
  void* p = at(0);
  reg.on_alloc(a, p, 40, 24);
  EXPECT_EQ(reg.check_free(a, p, 40), pd::FreeVerdict::kOk);
  EXPECT_EQ(reg.check_free(b, p, 40), pd::FreeVerdict::kWrongOwner);
  EXPECT_EQ(reg.check_free(a, p, 41), pd::FreeVerdict::kSizeMismatch);
  EXPECT_EQ(reg.check_free(a, at(64), 40), pd::FreeVerdict::kUnknown);
  EXPECT_EQ(reg.check_size(p, 41), pd::FreeVerdict::kSizeMismatch);
  EXPECT_EQ(reg.check_size(p, 40), pd::FreeVerdict::kOk);
  reg.on_free(a, p);
  EXPECT_EQ(reg.check_free(a, p, 40), pd::FreeVerdict::kAlreadyFree);
  EXPECT_EQ(reg.check_size(p, 41), pd::FreeVerdict::kOk);  // only live records are size-checked
  reg.unregister_owner(a);
  reg.unregister_owner(b);
  EXPECT_EQ(reg.check_free(a, p, 40), pd::FreeVerdict::kUnknown);
#endif
}

TEST(Registry, ForgetRange) {
  PG_ONLY_CHECKED();
#if POOLGUARD_CHECKED
  pd::Registry& reg = pd::Registry::instance();
  const std::uint32_t a = reg.register_owner("arena", "reg-forget");
  reg.on_alloc(a, at(128), 16, 16);
  reg.on_alloc(a, at(128 + 64), 16, 16);
  reg.forget_range(at(128), 64);
  EXPECT_EQ(reg.check_free(a, at(128), 16), pd::FreeVerdict::kUnknown);
  EXPECT_EQ(reg.check_free(a, at(128 + 64), 16), pd::FreeVerdict::kOk);
  reg.unregister_owner(a);
#endif
}

TEST(Registry, MarkOwnerFreed) {
  PG_ONLY_CHECKED();
#if POOLGUARD_CHECKED
  pd::Registry& reg = pd::Registry::instance();
  const std::uint32_t a = reg.register_owner("arena", "reg-mark-a");
  const std::uint32_t b = reg.register_owner("arena", "reg-mark-b");
  reg.on_alloc(a, at(256), 8, 16);
  reg.on_alloc(a, at(256 + 32), 8, 16);
  reg.on_alloc(b, at(256 + 64), 8, 16);
  EXPECT_EQ(reg.live_count(a), 2U);
  reg.mark_owner_freed(a);
  EXPECT_EQ(reg.live_count(a), 0U);
  EXPECT_EQ(reg.live_count(b), 1U);
  EXPECT_EQ(reg.check_free(a, at(256), 8), pd::FreeVerdict::kAlreadyFree);
  reg.unregister_owner(a);
  reg.unregister_owner(b);
#endif
}

TEST(Registry, Describe) {
  PG_ONLY_CHECKED();
#if POOLGUARD_CHECKED
  pd::Registry& reg = pd::Registry::instance();
  const std::uint32_t a = reg.register_owner("pool", "orders");
  unsigned char* p = g_buf + 1024;
  reg.on_alloc(a, p, 48, 16);
  EXPECT_NE(describe(p + 8).find("is inside block"), std::string::npos) << describe(p + 8);
  EXPECT_NE(describe(p + 8).find("of pool 'orders' (state: live)"), std::string::npos);
  EXPECT_NE(describe(p + 48).find("is 0 bytes after block"), std::string::npos) << describe(p + 48);
  EXPECT_NE(describe(p - 8).find("is 8 bytes before block"), std::string::npos) << describe(p - 8);
  EXPECT_NE(describe(g_buf + 3000).find("is not inside any poolguard block"), std::string::npos);
  reg.on_free(a, p);
  EXPECT_NE(describe(p).find("(state: freed)"), std::string::npos);
  reg.unregister_owner(a);
#endif
}

TEST(Registry, LeakText) {
  PG_ONLY_CHECKED();
#if POOLGUARD_CHECKED
  pd::Registry& reg = pd::Registry::instance();
  const std::uint32_t a = reg.register_owner("pool", "leaky-reg");
  reg.on_alloc(a, at(2048), 40, 24);
  reg.on_alloc(a, at(2048 + 64), 40, 24);
  const pgtest::CaptureReports cap;
  reg.report_leaks(a);
  EXPECT_NE(cap.text().find("pool 'leaky-reg' destroyed with 2 live block(s)"), std::string::npos)
      << cap.text();
  EXPECT_NE(cap.text().find("leaked 0x"), std::string::npos);
  reg.unregister_owner(a);
#endif
}
