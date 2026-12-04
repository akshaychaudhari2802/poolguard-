#pragma once
// Async-signal-safe text building: fixed buffer, no malloc, no locks, no stdio (on POSIX).
// Shared by the field-mode SIGSEGV reporter and the hardened-mode violation message.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <poolguard/config.hpp>

#if defined(__has_include)
#if __has_include(<unistd.h>)
#include <unistd.h>
#define POOLGUARD_HAVE_UNISTD 1
#endif
#endif
#ifndef POOLGUARD_HAVE_UNISTD
#define POOLGUARD_HAVE_UNISTD 0
#endif

namespace poolguard::detail {

struct Buf {
  char text[1024] = {};
  std::size_t len = 0;
};

inline void put(Buf* b, char c) noexcept {
  if (b->len + 1 < sizeof b->text) {
    b->text[b->len++] = c;  // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index):
                            // bounds-checked on this line
  }
}

inline void append_str(Buf* b, const char* s) noexcept {
  for (; *s != '\0'; ++s) {
    put(b, *s);
  }
}

inline void append_dec(Buf* b, std::uint64_t v) noexcept {
  std::uint64_t div = 1;
  while (v / div >= 10) {
    div *= 10;
  }
  for (; div > 0; div /= 10) {
    put(b, static_cast<char>('0' + (v / div) % 10));
  }
}

inline void append_hex(Buf* b, std::uintptr_t v) noexcept {
  append_str(b, "0x");
  int shift = 0;
  while (shift + 4 < static_cast<int>(8 * sizeof v) && (v >> (shift + 4)) != 0) {
    shift += 4;
  }
  for (; shift >= 0; shift -= 4) {
    const auto d = static_cast<unsigned>((v >> shift) & 0xfU);
    put(b, static_cast<char>(d < 10 ? '0' + d : 'a' + (d - 10)));
  }
}

inline void write_raw(int fd, const char* s, std::size_t n) noexcept {
#if POOLGUARD_HAVE_UNISTD
  while (n > 0) {
    const ssize_t w = ::write(fd, s, n);
    if (w <= 0) {
      return;
    }
    s += w;
    n -= static_cast<std::size_t>(w);
  }
#else
  (void)fd;
  (void)std::fwrite(s, 1, n, stderr);
  (void)std::fflush(stderr);
#endif
}

inline void write_buf(int fd, const Buf& b) noexcept { write_raw(fd, b.text, b.len); }

}  // namespace poolguard::detail
