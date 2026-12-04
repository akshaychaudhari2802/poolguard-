// Field mode: sampled guard pages that catch use-after-free and overflows in release builds.
//
// One mmap of (2 * slots + 1) pages, PROT_NONE:
//   | guard | data 0 | guard | data 1 | guard | ... | guard | data slots-1 | guard |
// data page of slot i = base + (2 * i + 1) * page
#include <poolguard/detail/field_hooks.hpp>
#include <poolguard/field.hpp>

namespace poolguard::detail {
std::atomic<std::uintptr_t> g_field_begin{0};
std::atomic<std::uintptr_t> g_field_end{0};
}  // namespace poolguard::detail

#if POOLGUARD_FIELD

#include <signal.h>  // NOLINT(modernize-deprecated-headers): POSIX sigaction/sigaltstack live here
#include <sys/mman.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <poolguard/detail/math.hpp>
#include <poolguard/status.hpp>
#include <string>
#include <system_error>

#include "guard/report.hpp"
#include "guard/stack.hpp"

namespace poolguard {
namespace detail {
namespace {

struct FieldSlot {
  enum class State : std::uint8_t { kNeverUsed, kLive, kFreed };
  std::atomic<State> state{State::kNeverUsed};  // read by the signal handler without a lock
  void* user = nullptr;                         // the pointer that was handed out
  std::size_t size = 0;                         // requested size (at least 1)
  bool right_aligned = false;
  const void* owner = nullptr;  // the Pool; nullptr after that pool is destroyed
  char owner_name[48] = {};     // copied at allocation, so the report works after the pool is gone
  StackTrace alloc_stack;
  StackTrace free_stack;
};

struct FieldRegion {  // one per process; made with new in enable_field_mode, never deleted
  unsigned char* base = nullptr;
  std::size_t bytes = 0, page = 0, slots = 0;
  FieldPlacement placement = FieldPlacement::kAlternate;
  std::uint64_t alternate_counter = 0;
  FieldSlot* slot = nullptr;  // new[] of `slots`
  std::uint32_t* fifo =
      nullptr;  // ring of reusable slot indices: never-used first, then freed, oldest first
  std::size_t fifo_head = 0, fifo_count = 0;
  std::mutex mu;  // guards allocate and deallocate; NEVER taken by the signal handler
  std::atomic<std::uint64_t> sampled{0}, skipped_full{0}, live{0};
};

using State = FieldSlot::State;

std::atomic<FieldRegion*> g_field{nullptr};
struct sigaction g_prev_segv;          // the handler that was installed before ours (plain data)
unsigned char* g_alt_stack = nullptr;  // process-lifetime alternate signal stack (kept reachable)

constexpr int kStderrFd = 2;

unsigned char* data_page(const FieldRegion& r, std::size_t i) noexcept {
  return r.base + (2 * i + 1) * r.page;
}

void fifo_push(FieldRegion* r, std::uint32_t i) noexcept {
  r->fifo[(r->fifo_head + r->fifo_count) % r->slots] = i;
  ++r->fifo_count;
}

// ------------------------------------------------------- async-signal-safe text building
struct Buf {
  char text[1024] = {};
  std::size_t len = 0;
};

void put(Buf* b, char c) noexcept {
  if (b->len + 1 < sizeof b->text) {
    b->text[b->len++] = c;  // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index):
                            // bounds-checked on this line
  }
}

void append_str(Buf* b, const char* s) noexcept {
  for (; *s != '\0'; ++s) {
    put(b, *s);
  }
}

void append_dec(Buf* b, std::uint64_t v) noexcept {
  std::uint64_t div = 1;
  while (v / div >= 10) {
    div *= 10;
  }
  for (; div > 0; div /= 10) {
    put(b, static_cast<char>('0' + (v / div) % 10));
  }
}

void append_hex(Buf* b, std::uintptr_t v) noexcept {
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

void write_raw(int fd, const char* s, std::size_t n) noexcept {
  while (n > 0) {
    const ssize_t w = ::write(fd, s, n);
    if (w <= 0) {
      return;
    }
    s += w;
    n -= static_cast<std::size_t>(w);
  }
}

void write_buf(int fd, const Buf& b) noexcept { write_raw(fd, b.text, b.len); }

// "16 bytes into" / "0 bytes past the end of" / "1 bytes before"
void append_offset(Buf* b, std::uintptr_t a, const FieldSlot& s) noexcept {
  const auto user = reinterpret_cast<std::uintptr_t>(s.user);
  if (a < user) {
    append_dec(b, user - a);
    append_str(b, " bytes before");
  } else if (a < user + s.size) {
    append_dec(b, a - user);
    append_str(b, " bytes into");
  } else {
    append_dec(b, a - (user + s.size));
    append_str(b, " bytes past the end of");
  }
}

// ------------------------------------------------------------------- misuse reports (abort)
std::string hex_text(const void* p) {
  Buf b;
  append_hex(&b, reinterpret_cast<std::uintptr_t>(p));
  return {b.text, b.len};
}

[[noreturn]] void fail(std::string text, const FieldSlot* s, bool double_free,
                       const void* caller) noexcept {
  try {
    StackTrace now;
    capture_stack(&now, 3, caller);
    if (s != nullptr) {
      text += "  allocated at:\n";
      append_stack(s->alloc_stack, &text);
      if (double_free) {
        text += "  first freed at:\n";
        append_stack(s->free_stack, &text);
      }
    }
    text += double_free ? "  freed again at:\n" : "  freed at:\n";
    append_stack(now, &text);
    emit_report(text.c_str());
  } catch (...) {
    emit_report("poolguard field: invalid free of a guarded block\n");
  }
  std::abort();
}

[[noreturn]] void fail_double_free(const void* p, const FieldSlot& s, const void* caller) noexcept {
  try {
    fail("poolguard field: double free of " + hex_text(p) + " (" + std::to_string(s.size) +
             "-byte block from pool '" + s.owner_name + "')\n",
         &s, true, caller);
  } catch (...) {
    fail(std::string(), nullptr, false, nullptr);
  }
}

[[noreturn]] void fail_wrong_pool(const void* p, const FieldSlot& s, const char* freeing_pool,
                                  const void* caller) noexcept {
  try {
    fail("poolguard field: " + hex_text(p) + " freed through pool '" + freeing_pool +
             "' but allocated from pool '" + s.owner_name + "'\n",
         &s, false, caller);
  } catch (...) {
    fail(std::string(), nullptr, false, nullptr);
  }
}

[[noreturn]] void fail_size(const void* p, const FieldSlot& s, std::size_t size,
                            const void* caller) noexcept {
  try {
    fail("poolguard field: size mismatch freeing " + hex_text(p) + ": allocated " +
             std::to_string(s.size) + " bytes, freed with " + std::to_string(size) + "\n",
         &s, false, caller);
  } catch (...) {
    fail(std::string(), nullptr, false, nullptr);
  }
}

[[noreturn]] void fail_not_live(const void* p, const void* caller) noexcept {
  try {
    fail("poolguard field: " + hex_text(p) +
             " is inside the field region but is not a live guarded block\n",
         nullptr, false, caller);
  } catch (...) {
    fail(std::string(), nullptr, false, nullptr);
  }
}

// -------------------------------------------------------------------------- signal handler
void on_segv(int sig, siginfo_t* info, void* uctx) {
  if (field_describe_fault(info->si_addr, kStderrFd)) {
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;  // NOLINT(cppcoreguidelines-pro-type-union-access): POSIX API
    sigemptyset(&dfl.sa_mask);
    sigaction(SIGSEGV, &dfl, nullptr);
    return;  // the faulting instruction runs again, faults again, and the default action kills
  }
  // Not our address: hand over to whatever was installed before (a crash reporter, for example).
  if ((g_prev_segv.sa_flags & SA_SIGINFO) != 0 &&
      g_prev_segv.sa_sigaction !=
          nullptr) {  // NOLINT(cppcoreguidelines-pro-type-union-access): POSIX API
    g_prev_segv.sa_sigaction(sig, info,
                             uctx);  // NOLINT(cppcoreguidelines-pro-type-union-access): POSIX API
    return;
  }
  const auto prev =
      g_prev_segv.sa_handler;  // NOLINT(cppcoreguidelines-pro-type-union-access): POSIX API
  if (prev != SIG_DFL && prev != SIG_IGN) {
    prev(sig);
    return;
  }
  sigaction(SIGSEGV, &g_prev_segv, nullptr);  // SIG_DFL: fault again, default action
}

void install_segv_handler() noexcept {
  stack_t old{};
  if (sigaltstack(nullptr, &old) == 0 && (old.ss_flags & SS_DISABLE) != 0) {
    constexpr std::size_t kAltStack =
        std::size_t{64} * 1024;  // so a stack overflow can still be reported
    g_alt_stack = new (std::nothrow) unsigned char[kAltStack];  // never freed, on purpose
    if (g_alt_stack != nullptr) {
      stack_t ss{};
      ss.ss_sp = g_alt_stack;
      ss.ss_size = kAltStack;
      ss.ss_flags = 0;
      sigaltstack(&ss, nullptr);
    }
  }
  struct sigaction sa {};
  sa.sa_sigaction = &on_segv;  // NOLINT(cppcoreguidelines-pro-type-union-access): POSIX API
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigaction(SIGSEGV, &sa, &g_prev_segv);
}

// ------------------------------------------------------------------------- region set-up
FieldRegion* make_region(const FieldOptions& opts, std::size_t page) noexcept {
  if (opts.slots > std::numeric_limits<std::uint32_t>::max()) {
    return nullptr;
  }
  if (mul_overflows(opts.slots, 2) || add_overflows(2 * opts.slots, 1) ||
      mul_overflows(2 * opts.slots + 1, page)) {
    return nullptr;
  }
  const std::size_t bytes = (2 * opts.slots + 1) * page;
  void* base =
      ::mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (base == MAP_FAILED) {
    return nullptr;  // NOLINT(cppcoreguidelines-pro-type-cstyle-cast,performance-no-int-to-ptr):
                     // POSIX macro
  }
  auto* r = new (std::nothrow) FieldRegion;
  auto* slots = new (std::nothrow) FieldSlot[opts.slots];
  auto* fifo = new (std::nothrow) std::uint32_t[opts.slots];
  if (r == nullptr || slots == nullptr || fifo == nullptr) {
    delete r;
    delete[] slots;
    delete[] fifo;
    ::munmap(base, bytes);
    return nullptr;
  }
  r->base = static_cast<unsigned char*>(base);
  r->bytes = bytes;
  r->page = page;
  r->slots = opts.slots;
  r->slot = slots;
  r->fifo = fifo;
  for (std::size_t i = 0; i < opts.slots; ++i) {
    fifo[i] = static_cast<std::uint32_t>(i);  // fits: checked above
  }
  r->fifo_head = 0;
  r->fifo_count = opts.slots;
  r->placement = opts.placement;
  return r;
}

// The slot whose data page holds p, or nullptr (guard page). Caller holds r.mu.
FieldSlot* slot_for(const FieldRegion& r, const void* p) noexcept {
  const std::size_t k =
      (reinterpret_cast<std::uintptr_t>(p) - reinterpret_cast<std::uintptr_t>(r.base)) / r.page;
  if (k % 2 == 0) {
    return nullptr;
  }
  return &r.slot[(k - 1) / 2];
}

}  // namespace

// ------------------------------------------------------------------- hooks used by Pool
void* field_allocate(std::size_t size, const void* owner, const char* owner_name,
                     const void* caller) noexcept {
  FieldRegion* r = g_field.load(std::memory_order_acquire);
  if (r == nullptr || size > r->page) {
    return nullptr;
  }
  std::unique_lock<std::mutex> lock(r->mu, std::defer_lock);
  try {
    lock.lock();
  } catch (const std::system_error&) {
    return nullptr;
  }
  if (r->fifo_count == 0) {
    r->skipped_full.fetch_add(1, std::memory_order_relaxed);
    return nullptr;
  }
  const std::uint32_t i = r->fifo[r->fifo_head];
  r->fifo_head = (r->fifo_head + 1) % r->slots;
  --r->fifo_count;
  unsigned char* data = data_page(*r, i);
  if (::mprotect(data, r->page, PROT_READ | PROT_WRITE) != 0) {
    fifo_push(r, i);
    return nullptr;
  }
  const bool right =
      r->placement == FieldPlacement::kRight ||
      (r->placement == FieldPlacement::kAlternate && r->alternate_counter++ % 2 == 0);
  FieldSlot& s = r->slot[i];
  s.user = right ? data + ((r->page - size) & ~(kMaxAlign - 1)) : data;
  s.size = size;
  s.right_aligned = right;
  s.owner = owner;
  std::strncpy(s.owner_name, owner_name, sizeof s.owner_name - 1);
  s.owner_name[sizeof s.owner_name - 1] = '\0';
  capture_stack(&s.alloc_stack, 2, caller);
  s.free_stack.depth = 0;
  s.state.store(State::kLive, std::memory_order_release);
  r->sampled.fetch_add(1, std::memory_order_relaxed);
  r->live.fetch_add(1, std::memory_order_relaxed);
  return s.user;
}

// These checks run in EVERY build mode: field mode is a debugging tool, and the cost is paid
// only by sampled blocks.
void field_deallocate(void* p, std::size_t size, const void* owner, const char* owner_name,
                      const void* caller) noexcept {
  FieldRegion* r = g_field.load(std::memory_order_acquire);
  if (r == nullptr) {
    fail_not_live(p, caller);
  }
  std::unique_lock<std::mutex> lock(r->mu, std::defer_lock);
  try {
    lock.lock();
  } catch (const std::system_error&) {
    fail_not_live(p, caller);
  }
  FieldSlot* s = slot_for(*r, p);
  if (s == nullptr) {
    fail_not_live(p, caller);
  }
  const State st = s->state.load(std::memory_order_relaxed);
  if (st == State::kFreed && s->user == p) {
    fail_double_free(p, *s, caller);
  }
  if (st != State::kLive || s->user != p) {
    fail_not_live(p, caller);
  }
  if (s->owner != owner) {
    fail_wrong_pool(p, *s, owner_name, caller);
  }
  if (s->size != size) {
    fail_size(p, *s, size, caller);
  }
  capture_stack(&s->free_stack, 2, caller);
  const auto i = static_cast<std::uint32_t>(s - r->slot);  // < slots, which fits in 32 bits
  ::mprotect(data_page(*r, i), r->page, PROT_NONE);
  s->state.store(State::kFreed, std::memory_order_release);
  fifo_push(r, i);
  r->live.fetch_sub(1, std::memory_order_relaxed);
}

const void* field_owner(const void* p) noexcept {
  FieldRegion* r = g_field.load(std::memory_order_acquire);
  if (r == nullptr || !field_owns(p)) {
    return nullptr;
  }
  try {
    const std::lock_guard<std::mutex> g(r->mu);
    const FieldSlot* s = slot_for(*r, p);
    if (s == nullptr || s->state.load(std::memory_order_relaxed) != State::kLive || s->user != p) {
      return nullptr;
    }
    return s->owner;
  } catch (const std::system_error&) {
    return nullptr;
  }
}

void field_forget_owner(const void* owner) noexcept {
  FieldRegion* r = g_field.load(std::memory_order_acquire);
  if (r == nullptr) {
    return;
  }
  try {
    const std::lock_guard<std::mutex> g(r->mu);
    for (std::size_t i = 0; i < r->slots; ++i) {
      if (r->slot[i].owner == owner) {
        r->slot[i].owner = nullptr;
      }
    }
  } catch (const std::system_error&) {
    return;  // leave the owners in place: a later free through a new pool at the same address is
             // not flagged
  }
}

void field_set_placement_for_tests(FieldPlacement p) noexcept {
  FieldRegion* r = g_field.load(std::memory_order_acquire);
  if (r == nullptr) {
    return;
  }
  try {
    const std::lock_guard<std::mutex> g(r->mu);
    r->placement = p;
    r->alternate_counter = 0;
  } catch (const std::system_error&) {
    return;  // tests only: keep the old placement
  }
}

}  // namespace detail

// ------------------------------------------------------------------------- public API
bool enable_field_mode(const FieldOptions& options) noexcept {
  if (POOLGUARD_ASAN != 0 || options.slots == 0) {
    return false;  // ASan owns SIGSEGV and catches more
  }
  if (detail::g_field.load(std::memory_order_acquire) != nullptr) {
    return false;
  }
  const long page = ::sysconf(_SC_PAGESIZE);  // never assume 4096: ARM64 may use 16 or 64 KiB
  if (page <= 0) {
    return false;
  }
  detail::FieldRegion* r = detail::make_region(options, static_cast<std::size_t>(page));
  if (r == nullptr) {
    return false;
  }
  detail::warm_up_stack_capture();
  if (options.install_signal_handler) {
    detail::install_segv_handler();
  }
  const auto begin = reinterpret_cast<std::uintptr_t>(r->base);
  detail::g_field_begin.store(begin, std::memory_order_relaxed);
  detail::g_field_end.store(begin + r->bytes, std::memory_order_relaxed);
  detail::g_field.store(r, std::memory_order_release);
  return true;
}

bool field_mode_enabled() noexcept {
  return detail::g_field.load(std::memory_order_acquire) != nullptr;
}

FieldStats field_stats() noexcept {
  FieldStats st;
  const detail::FieldRegion* r = detail::g_field.load(std::memory_order_acquire);
  if (r == nullptr) {
    return st;
  }
  st.sampled = r->sampled.load(std::memory_order_relaxed);
  st.skipped_full = r->skipped_full.load(std::memory_order_relaxed);
  st.live = r->live.load(std::memory_order_relaxed);
  return st;
}

namespace {

// Picks the block (if any) and the kind of bad access for an address inside the region.
const detail::FieldSlot* classify(const detail::FieldRegion& r, std::uintptr_t a,
                                  const char** kind) noexcept {
  using detail::State;
  const std::size_t k = (a - reinterpret_cast<std::uintptr_t>(r.base)) / r.page;
  *kind = "wild access";
  if (k % 2 == 1) {  // a data page
    const detail::FieldSlot& s = r.slot[(k - 1) / 2];
    const State st = s.state.load(std::memory_order_acquire);
    if (st == State::kNeverUsed) {
      return nullptr;  // QUESTION(#7): no block to describe, so "wild access"
    }
    *kind = st == State::kFreed ? "use-after-free" : "invalid access";
    return &s;
  }
  // a guard page between slot k/2 - 1 and slot k/2
  if (k >= 2) {
    const detail::FieldSlot& left = r.slot[k / 2 - 1];
    if (left.state.load(std::memory_order_acquire) != State::kNeverUsed && left.right_aligned) {
      *kind = "heap-buffer-overflow";
      return &left;
    }
  }
  if (k / 2 < r.slots) {
    const detail::FieldSlot& right = r.slot[k / 2];
    if (right.state.load(std::memory_order_acquire) != State::kNeverUsed && !right.right_aligned) {
      *kind = "heap-buffer-underflow";
      return &right;
    }
  }
  return nullptr;
}

void append_block_line(detail::Buf* b, std::uintptr_t a, const detail::FieldSlot& s,
                       const char* kind, bool freed) noexcept {
  append_str(b, " (");
  detail::append_offset(b, a, s);
  append_str(b, " a ");
  detail::append_dec(b, s.size);
  append_str(b, "-byte block from pool '");
  append_str(b, s.owner_name);
  append_str(b, "'");
  if (std::strcmp(kind, "use-after-free") != 0) {
    append_str(b, freed ? ", state: freed" : ", state: live");
  }
  append_str(b, ")\n");
}

}  // namespace

// Async-signal-safe: no malloc, no locks, no stdio.
bool field_describe_fault(const void* addr, int fd) noexcept {
  const detail::FieldRegion* r = detail::g_field.load(std::memory_order_acquire);
  const auto a = reinterpret_cast<std::uintptr_t>(addr);
  if (r == nullptr) {
    return false;
  }
  const auto base = reinterpret_cast<std::uintptr_t>(r->base);
  if (a < base || a >= base + r->bytes) {
    return false;
  }
  const char* kind = nullptr;
  const detail::FieldSlot* s = classify(*r, a, &kind);
  detail::Buf b;
  append_str(&b, "poolguard field: ");
  append_str(&b, kind);
  append_str(&b, " at ");
  detail::append_hex(&b, a);
  const bool freed =
      s != nullptr && s->state.load(std::memory_order_acquire) == detail::State::kFreed;
  if (s == nullptr) {
    append_str(&b, " inside the field region (no block nearby)\n");
  } else {
    append_block_line(&b, a, *s, kind, freed);
    append_str(&b, "  allocated at:\n");
  }
  detail::write_buf(fd, b);
  if (s != nullptr) {
    detail::write_stack_fd(s->alloc_stack, fd);
    if (freed) {
      static const char kFreed[] = "  freed at:\n";
      detail::write_raw(fd, kFreed, sizeof kFreed - 1);
      detail::write_stack_fd(s->free_stack, fd);
    }
  }
  static const char kTail[] = "poolguard field: the process will now crash with SIGSEGV as usual\n";
  detail::write_raw(fd, kTail, sizeof kTail - 1);
  return true;
}

}  // namespace poolguard

#else  // POOLGUARD_FIELD == 0: field mode is compiled out; nothing is ever sampled.

#include <cstdlib>

namespace poolguard {
namespace detail {
void* field_allocate(std::size_t, const void*, const char*, const void*) noexcept {
  return nullptr;
}
void field_deallocate(void*, std::size_t, const void*, const char*, const void*) noexcept {
  std::abort();
}  // unreachable: field_owns() is false
const void* field_owner(const void*) noexcept { return nullptr; }
void field_forget_owner(const void*) noexcept {}
void field_set_placement_for_tests(FieldPlacement) noexcept {}
}  // namespace detail
bool enable_field_mode(const FieldOptions&) noexcept { return false; }
bool field_mode_enabled() noexcept { return false; }
FieldStats field_stats() noexcept { return FieldStats{}; }
bool field_describe_fault(const void*, int) noexcept { return false; }
}  // namespace poolguard

#endif  // POOLGUARD_FIELD
