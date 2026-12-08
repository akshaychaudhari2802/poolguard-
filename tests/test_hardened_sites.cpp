// Call-site provenance for hardened mode (M13, docs/PROVENANCE.md).
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

#include "guard/sites.hpp"

namespace pg = poolguard;

namespace {

constexpr std::uintptr_t kMax = std::numeric_limits<std::int32_t>::max();  // 2^31 - 1
constexpr std::uintptr_t kTop = std::numeric_limits<std::uintptr_t>::max();
constexpr std::int32_t kUnknown = pg::detail::kUnknownSite;
// A typical 64-bit code address (PIE executables load around 0x55..., 0x7f...).
const auto kBase = static_cast<std::uintptr_t>(0x5555'5555'0000ULL);

std::uintptr_t round_trip(std::uintptr_t site, std::uintptr_t base) {
  return pg::detail::decode_site(pg::detail::encode_site(site, base), base);
}

}  // namespace

// A site up to 2^31 - 1 bytes from the base, on either side, survives the 32-bit round trip.
TEST(SiteTags, RoundTrip) {
  if (sizeof(std::uintptr_t) < 8) GTEST_SKIP() << "64-bit addresses";
  for (const std::uintptr_t site : {kBase, kBase + 1, kBase - 1, kBase + kMax, kBase - kMax}) {
    EXPECT_NE(pg::detail::encode_site(site, kBase), kUnknown);
    EXPECT_EQ(round_trip(site, kBase), site);
  }
}

// One byte farther does not fit (INT32_MIN is reserved for "unknown"); unknown decodes to 0.
TEST(SiteTags, OutOfRangeIsUnknown) {
  if (sizeof(std::uintptr_t) < 8) GTEST_SKIP() << "64-bit addresses";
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
