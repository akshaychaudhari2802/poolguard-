#pragma once
// Call-site tags for hardened mode (M13, docs/PROVENANCE.md): a return address stored in 32 bits
// as its signed distance from a base address (the first call site a pool sees).
#include <cstdint>
#include <limits>

namespace poolguard::detail {

// INT32_MIN is reserved, so the range is symmetric: a site 2^31 - 1 bytes away either side fits.
inline constexpr std::int32_t kUnknownSite = std::numeric_limits<std::int32_t>::min();
inline constexpr auto kMaxSiteDistance =
    static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max());

// site - base, or kUnknownSite when the two are more than 2^31 - 1 bytes apart.
inline std::int32_t encode_site(std::uintptr_t site, std::uintptr_t base) noexcept {
  if (site >= base) {
    return site - base <= kMaxSiteDistance ? static_cast<std::int32_t>(site - base) : kUnknownSite;
  }
  return base - site <= kMaxSiteDistance ? -static_cast<std::int32_t>(base - site) : kUnknownSite;
}

// The site a tag stands for, or 0 for kUnknownSite.
inline std::uintptr_t decode_site(std::int32_t tag, std::uintptr_t base) noexcept {
  if (tag == kUnknownSite) {
    return 0;
  }
  return tag >= 0 ? base + static_cast<std::uintptr_t>(tag)
                  : base - static_cast<std::uintptr_t>(-tag);  // -tag fits: tag > INT32_MIN
}

}  // namespace poolguard::detail
