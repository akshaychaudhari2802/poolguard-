#include "guard/registry.hpp"

#include <poolguard/config.hpp>

#if POOLGUARD_CHECKED

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "guard/report.hpp"

namespace poolguard::detail {
namespace {

std::uintptr_t key_of(const void* p) noexcept { return reinterpret_cast<std::uintptr_t>(p); }

std::string hex(const void* p) {
  char buf[32];
  (void)std::snprintf(buf, sizeof buf, "0x%" PRIxPTR, key_of(p));
  return buf;
}

// Last-resort text when building a report itself fails (out of memory).
[[noreturn]] void fail_plain(const char* what) noexcept {
  emit_report(what);
  std::abort();
}

constexpr std::size_t kMaxLeaksListed = 20;
constexpr std::uintptr_t kNearBefore = 64;  // "N bytes before block" only within this distance

}  // namespace

Registry& Registry::instance() {
  static auto* r = new Registry;  // never deleted, on purpose: allocators may die at exit
  return *r;
}

std::uint32_t Registry::register_owner(const char* kind, const std::string& name) {
  const std::lock_guard<std::mutex> g(mu_);
  owners_.emplace_back(Owner{kind, name, true});
  return static_cast<std::uint32_t>(owners_.size());  // ids start at 1; 0 means "none"
}

void Registry::unregister_owner(std::uint32_t owner) noexcept {
  const std::lock_guard<std::mutex> g(mu_);
  for (auto it = blocks_.begin(); it != blocks_.end();) {
    it = (it->second.owner == owner) ? blocks_.erase(it) : std::next(it);
  }
  if (owner != 0 && owner <= owners_.size()) {
    owners_[owner - 1].alive = false;
  }
}

void Registry::on_alloc(std::uint32_t owner, const void* p, std::size_t size, std::size_t redzone,
                        const void* caller) noexcept {
  BlockRecord r;
  r.owner = owner;
  r.size = size;
  r.redzone = redzone;
  capture_stack(&r.alloc_stack, 3, caller);
  const std::lock_guard<std::mutex> g(mu_);
  try {
    blocks_.insert_or_assign(key_of(p), r);  // overwrites a record for a reused slot
  } catch (...) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      emit_report("poolguard: history registry out of memory; some reports will be incomplete\n");
    }
  }
}

const BlockRecord* Registry::find_locked(const void* p) const noexcept {
  const auto it = blocks_.find(key_of(p));
  return it == blocks_.end() ? nullptr : &it->second;
}

FreeVerdict Registry::check_free(std::uint32_t owner, const void* p,
                                 std::size_t size) const noexcept {
  const std::lock_guard<std::mutex> g(mu_);
  const BlockRecord* r = find_locked(p);
  if (r == nullptr) {
    return FreeVerdict::kUnknown;
  }
  if (r->owner != owner) {
    return FreeVerdict::kWrongOwner;
  }
  if (r->state == BlockState::kFreed) {
    return FreeVerdict::kAlreadyFree;
  }
  if (r->size != size) {
    return FreeVerdict::kSizeMismatch;
  }
  return FreeVerdict::kOk;
}

FreeVerdict Registry::check_size(const void* p, std::size_t size) const noexcept {
  const std::lock_guard<std::mutex> g(mu_);
  const BlockRecord* r = find_locked(p);
  if (r != nullptr && r->state == BlockState::kLive && r->size != size) {
    return FreeVerdict::kSizeMismatch;
  }
  return FreeVerdict::kOk;
}

void Registry::on_free(std::uint32_t owner, const void* p, const void* caller) noexcept {
  StackTrace st;
  capture_stack(&st, 3, caller);
  const std::lock_guard<std::mutex> g(mu_);
  const auto it = blocks_.find(key_of(p));
  if (it == blocks_.end() || it->second.owner != owner) {
    return;
  }
  it->second.state = BlockState::kFreed;
  it->second.free_stack = st;
}

void Registry::mark_owner_freed(std::uint32_t owner, const void* caller) noexcept {
  StackTrace st;  // the reset() call site becomes the "freed at" stack
  capture_stack(&st, 3, caller);
  const std::lock_guard<std::mutex> g(mu_);
  for (auto& kv : blocks_) {
    if (kv.second.owner == owner && kv.second.state == BlockState::kLive) {
      kv.second.state = BlockState::kFreed;
      kv.second.free_stack = st;
    }
  }
}

void Registry::forget_range(const void* begin, std::size_t bytes) noexcept {
  const std::lock_guard<std::mutex> g(mu_);
  const auto first = blocks_.lower_bound(key_of(begin));
  const auto last = blocks_.lower_bound(key_of(begin) + bytes);
  blocks_.erase(first, last);
}

std::size_t Registry::live_count(std::uint32_t owner) const noexcept {
  const std::lock_guard<std::mutex> g(mu_);
  std::size_t n = 0;
  for (const auto& kv : blocks_) {
    if (kv.second.owner == owner && kv.second.state == BlockState::kLive) {
      ++n;
    }
  }
  return n;
}

std::string Registry::owner_text_locked(std::uint32_t owner) const {
  if (owner == 0 || owner > owners_.size()) {
    return "unknown allocator";
  }
  const Owner& o = owners_[owner - 1];
  return o.kind + " '" + o.name + "'";
}

// ------------------------------------------------------------------------------- reports

void Registry::fail_free(FreeVerdict v, std::uint32_t owner, const void* p, std::size_t size,
                         const void* caller) noexcept {
  StackTrace now;
  capture_stack(&now, 3, caller);
  try {
    BlockRecord rec;
    bool have = false;
    std::string who;
    std::string other;
    {
      const std::lock_guard<std::mutex> g(mu_);
      if (const BlockRecord* r = find_locked(p)) {
        rec = *r;
        have = true;
      }
      if (owner == 0 && have) {
        owner = rec.owner;
      }
      who = owner_text_locked(owner);
      if (have && rec.owner != owner) {
        other = owner_text_locked(rec.owner);
      }
    }
    std::string t = "poolguard: ";
    if (v == FreeVerdict::kAlreadyFree && have) {
      t += "double free of " + hex(p) + " (size " + std::to_string(rec.size) + ") in " + who + "\n";
      t += "  allocated at:\n";
      append_stack(rec.alloc_stack, &t);
      t += "  first freed at:\n";
      append_stack(rec.free_stack, &t);
      t += "  freed again at:\n";
    } else if (v == FreeVerdict::kSizeMismatch && have) {
      t += "size mismatch freeing " + hex(p) + " in " + who + ": allocated " +
           std::to_string(rec.size) + " bytes, freed with " + std::to_string(size) + "\n";
      t += "  allocated at:\n";
      append_stack(rec.alloc_stack, &t);
      t += "  freed at:\n";
    } else {
      t += "pointer " + hex(p) + " was not allocated by " + who + "\n";
      if (!other.empty()) {
        t += "  it belongs to " + other + "\n";
      }
      t += "  freed at:\n";
    }
    append_stack(now, &t);
    emit_report(t.c_str());
  } catch (...) {
    fail_plain("poolguard: invalid free detected (out of memory while building the report)\n");
  }
  std::abort();
}

void Registry::report_leaks(std::uint32_t owner) noexcept {
  try {
    std::vector<std::pair<std::uintptr_t, BlockRecord>> live;
    std::string who;
    {
      const std::lock_guard<std::mutex> g(mu_);
      for (const auto& kv : blocks_) {
        if (kv.second.owner == owner && kv.second.state == BlockState::kLive) {
          live.emplace_back(kv);
        }
      }
      who = owner_text_locked(owner);
    }
    if (live.empty()) {
      return;
    }
    std::string t =
        "poolguard: " + who + " destroyed with " + std::to_string(live.size()) + " live block(s)\n";
    for (std::size_t i = 0; i < live.size() && i < kMaxLeaksListed; ++i) {
      // NOLINTNEXTLINE(performance-no-int-to-ptr): the map key is a user pointer, only printed
      const auto* where = reinterpret_cast<const void*>(live[i].first);
      t += "  leaked " + hex(where) + " (size " + std::to_string(live[i].second.size) +
           "), allocated at:\n";
      append_stack(live[i].second.alloc_stack, &t);
    }
    if (live.size() > kMaxLeaksListed) {
      t += "  ... and " + std::to_string(live.size() - kMaxLeaksListed) + " more\n";
    }
    emit_report(t.c_str());
  } catch (...) {
    emit_report("poolguard: allocator destroyed with live blocks (out of memory while listing)\n");
  }
}

bool Registry::describe_address(const void* addr, char* buf, std::size_t len, StackTrace* alloc_out,
                                StackTrace* free_out, bool* freed_out) const noexcept {
  if (!mu_.try_lock()) {
    return false;
  }
  const std::lock_guard<std::mutex> g(mu_, std::adopt_lock);
  const std::uintptr_t a = key_of(addr);
  const BlockRecord* r = nullptr;
  std::uintptr_t s = 0;
  char where[64] = "is inside block";
  auto it = blocks_.upper_bound(a);  // first block that starts after a
  if (it != blocks_.begin()) {
    const auto prev = std::prev(it);
    const std::uintptr_t ps = prev->first;
    const BlockRecord& pr = prev->second;
    if (a < ps + pr.size) {
      r = &pr;
      s = ps;
    } else if (a < ps + pr.size + pr.redzone) {
      (void)std::snprintf(where, sizeof where, "is %" PRIuPTR " bytes after block",
                          a - (ps + pr.size));
      r = &pr;
      s = ps;
    }
  }
  if (r == nullptr && it != blocks_.end() && it->first - a <= kNearBefore) {
    (void)std::snprintf(where, sizeof where, "is %" PRIuPTR " bytes before block", it->first - a);
    r = &it->second;
    s = it->first;
  }
  alloc_out->depth = 0;
  free_out->depth = 0;
  *freed_out = false;
  if (r == nullptr) {
    (void)std::snprintf(buf, len,
                        "poolguard: address 0x%" PRIxPTR " is not inside any poolguard block\n", a);
    return true;
  }
  const bool freed = r->state == BlockState::kFreed;
  const bool known = r->owner != 0 && r->owner <= owners_.size();
  const char* kind = known ? owners_[r->owner - 1].kind.c_str() : "unknown";
  const char* name = known ? owners_[r->owner - 1].name.c_str() : "?";
  (void)std::snprintf(buf, len,
                      "poolguard: address 0x%" PRIxPTR " %s [0x%" PRIxPTR
                      ", +%zu) of %s '%s' (state: %s)\n",
                      a, where, s, r->size, kind, name, freed ? "freed" : "live");
  *alloc_out = r->alloc_stack;
  *free_out = r->free_stack;
  *freed_out = freed;
  return true;
}

}  // namespace poolguard::detail

#endif  // POOLGUARD_CHECKED
