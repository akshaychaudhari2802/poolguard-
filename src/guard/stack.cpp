#include "guard/stack.hpp"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#if defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<unistd.h>)
#include <execinfo.h>
#include <unistd.h>
#define POOLGUARD_HAVE_EXECINFO 1
#endif
#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define POOLGUARD_HAVE_CXXABI 1
#endif
#endif
#ifndef POOLGUARD_HAVE_EXECINFO
#define POOLGUARD_HAVE_EXECINFO 0
#endif
#ifndef POOLGUARD_HAVE_CXXABI
#define POOLGUARD_HAVE_CXXABI 0
#endif

namespace poolguard::detail {
namespace {

constexpr int kMaxFrames = 16;
constexpr int kMaxInternal = 8;  // poolguard frames that may sit above the user's call site
constexpr char kNoStack[] = "    (no stack available)\n";

// "./prog(_Z10make_orderi+0x1f) [0x55d...]" -> "make_order(int)+0x1f [./prog]". Falls back to the
// raw text when the line does not have that shape or the name does not demangle.
std::string pretty_frame(const char* raw) {
  std::string line(raw);
#if POOLGUARD_HAVE_CXXABI
  const std::size_t open = line.find('(');
  const std::size_t plus = line.find('+', open == std::string::npos ? 0 : open);
  const std::size_t close = line.find(')', plus == std::string::npos ? 0 : plus);
  if (open == std::string::npos || plus == std::string::npos || close == std::string::npos ||
      plus == open + 1) {
    return line;
  }
  const std::string mangled = line.substr(open + 1, plus - open - 1);
  int status = 0;
  const std::unique_ptr<char, decltype(&std::free)> name(
      abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status), &std::free);
  const std::string func = (status == 0 && name) ? std::string(name.get()) : mangled;
  return func + line.substr(plus, close - plus) + " [" + line.substr(0, open) + "]";
#else
  return line;
#endif
}

#if POOLGUARD_HAVE_EXECINFO
void write_all(int fd, const char* s, std::size_t n) noexcept {
  while (n > 0) {
    const ssize_t w = ::write(fd, s, n);
    if (w <= 0) {
      return;
    }
    s += w;
    n -= static_cast<std::size_t>(w);
  }
}
#endif

}  // namespace

void capture_stack(StackTrace* out, int skip, const void* caller) noexcept {
  out->depth = 0;
#if POOLGUARD_HAVE_EXECINFO
  void* tmp[kMaxFrames + kMaxInternal];
  const int n = ::backtrace(tmp, kMaxFrames + kMaxInternal);
  int first = skip < 0 ? 0 : skip;
  // NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index): indices bounded by n and depth
  // checks
  for (int i = 1; caller != nullptr && i < n && i <= kMaxInternal; ++i) {
    if (tmp[i] == caller) {  // frame i returns into the user's code: it is the call site
      first = i;
      break;
    }
  }
  for (int i = first; i < n && out->depth < kMaxFrames; ++i) {
    out->frames[out->depth++] = tmp[i];
  }
  // NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)
#else
  (void)skip;
  (void)caller;
#endif
}

void append_stack(const StackTrace& st, std::string* out) {
#if POOLGUARD_HAVE_EXECINFO
  if (st.depth <= 0) {
    out->append(kNoStack);
    return;
  }
  const std::unique_ptr<char*, decltype(&std::free)> syms(::backtrace_symbols(st.frames, st.depth),
                                                          &std::free);
  for (int i = 0; i < st.depth;
       ++i) {  // NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index): i < depth <= 16
    out->append("    #").append(std::to_string(i)).append(" ");
    if (syms) {
      out->append(pretty_frame(syms.get()[i]));
    } else {
      out->append("(unknown)");
    }
    out->append("\n");
  }  // NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)
#else
  (void)st;
  out->append(kNoStack);
#endif
}

void write_stack_fd(const StackTrace& st, int fd) noexcept {
#if POOLGUARD_HAVE_EXECINFO
  if (st.depth <= 0) {
    write_all(fd, kNoStack, sizeof kNoStack - 1);
    return;
  }
  // NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index): i < depth <= 16; prefix has
  // room
  for (int i = 0; i < st.depth; ++i) {
    char prefix[16] = "    #";
    std::size_t len = std::strlen(prefix);
    if (i >= 10) {
      prefix[len++] = static_cast<char>('0' + i / 10);
    }
    prefix[len++] = static_cast<char>('0' + i % 10);
    prefix[len++] = ' ';
    write_all(fd, prefix, len);
    ::backtrace_symbols_fd(&st.frames[i], 1, fd);  // writes the frame text and '\n'
  }
  // NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)
#else
  (void)st;
  (void)fd;
#endif
}

void warm_up_stack_capture() noexcept {
#if POOLGUARD_HAVE_EXECINFO
  void* tmp[2];
  (void)::backtrace(tmp, 2);
#endif
}

}  // namespace poolguard::detail
