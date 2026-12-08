#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <new>
#include <poolguard/detail/field_hooks.hpp>
#include <poolguard/detail/math.hpp>
#include <poolguard/pool.hpp>
#include <stdexcept>

#include "constants.hpp"
#include "guard/poison.hpp"
#include "guard/registry.hpp"
#include "guard/report.hpp"
#include "guard/sites.hpp"
#include "guard/stack.hpp"

namespace poolguard {
namespace {

// The splitmix64 finalizer: spreads the bits of a seed.
std::uint64_t mix64(std::uint64_t x) noexcept {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return x;
}

const PoolOptions& validated(const PoolOptions& o) {
  if (o.block_size == 0 || o.blocks_per_chunk == 0) {
    throw std::invalid_argument("poolguard: block_size and blocks_per_chunk must be > 0");
  }
  return o;
}

std::size_t slot_size_for(std::size_t block_size) {
  std::size_t s = 0;
  if (!detail::align_up(block_size, kMaxAlign, &s)) {
    throw std::invalid_argument("poolguard: block_size too large");
  }
  return s;
}

// 64-bit words needed for a bitmap of n slots.
std::size_t bit_words(std::size_t n) noexcept { return n / 64 + (n % 64 != 0 ? 1 : 0); }

// The call site a tag stands for, or nullptr when it is not known.
const void* site_address(std::int32_t tag, std::uintptr_t base) noexcept {
  // NOLINTNEXTLINE(performance-no-int-to-ptr): a code address, only printed or compared
  return reinterpret_cast<const void*>(detail::decode_site(tag, base));
}

std::size_t stride_for(std::size_t slot_user, std::size_t redzone, std::size_t per_chunk) {
  if (detail::mul_overflows(redzone, 2) || detail::add_overflows(slot_user, 2 * redzone)) {
    throw std::invalid_argument("poolguard: slot size overflows");
  }
  const std::size_t stride = slot_user + 2 * redzone;
  if (detail::mul_overflows(stride, per_chunk)) {
    throw std::invalid_argument("poolguard: chunk size overflows");
  }
  return stride;
}

}  // namespace

Pool::Pool(const PoolOptions& options)
    : block_size_(validated(options).block_size),
      slot_user_(slot_size_for(options.block_size)),
      redzone_(detail::effective_redzone(options.redzone)),
      stride_(stride_for(slot_user_, redzone_, options.blocks_per_chunk)),
      blocks_per_chunk_(options.blocks_per_chunk),
      max_chunks_(options.max_chunks),
      upstream_(options.upstream != nullptr ? options.upstream : &heap_upstream()),
      name_(options.name != nullptr ? options.name : "pool"),
      hardened_(POOLGUARD_CHECKED == 0 && options.hardened),  // checked mode already checks
      track_sites_(hardened_ && options.track_sites) {
  chunks_.reserve(max_chunks_ != 0 ? max_chunks_ : 8);
  sorted_chunks_.reserve(max_chunks_ != 0 ? max_chunks_ : 8);
  if (max_chunks_ > 0) {
    if (detail::mul_overflows(max_chunks_, blocks_per_chunk_)) {
      throw std::invalid_argument("poolguard: max_chunks * blocks_per_chunk overflows");
    }
    free_.reserve(max_chunks_ * blocks_per_chunk_);
    if (hardened_) {
      live_bits_.reserve(bit_words(max_chunks_ * blocks_per_chunk_));
    }
    if (track_sites_) {
      sites_.reserve(max_chunks_ * blocks_per_chunk_);
    }
  }
#if POOLGUARD_CHECKED
  owner_id_ = detail::Registry::instance().register_owner("pool", name_);
  const std::size_t cap = options.quarantine_bytes == 0
                              ? 0
                              : std::max<std::size_t>(1, options.quarantine_bytes / slot_user_);
  quarantine_.reserve(cap);
#endif
  detail::install_asan_hook();
  detail::vg_create_pool(this);
  sample_rng_ = mix64(reinterpret_cast<std::uintptr_t>(this) ^ 0x9E3779B97F4A7C15ULL) | 1U;
  set_sample_every(options.sample_every);
  if (options.preallocate) {
    const std::size_t n = max_chunks_ != 0 ? max_chunks_ : 1;
    for (std::size_t i = 0; i < n; ++i) {
      if (!add_chunk()) {
        release_all();
        throw std::bad_alloc();
      }
    }
  }
}

Pool::~Pool() {
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  if (reg.live_count(owner_id_) > 0) {
    reg.report_leaks(owner_id_);  // report, do not abort
  }
#endif
  detail::field_forget_owner(this);
  release_all();
}

bool Pool::add_chunk() noexcept {
  if (max_chunks_ != 0 && chunks_.size() == max_chunks_) {
    return false;
  }
  const std::size_t bytes = stride_ * blocks_per_chunk_;  // checked for overflow in the constructor
  if (detail::mul_overflows(chunks_.size() + 1, blocks_per_chunk_)) {
    return false;
  }
  const std::size_t need = (chunks_.size() + 1) * blocks_per_chunk_;
  if (chunks_.size() >= std::numeric_limits<std::uint32_t>::max()) {
    return false;  // ChunkRef::ordinal is 32 bits
  }
  try {
    if (free_.capacity() < need) {
      free_.reserve(std::max(need, 2 * free_.capacity()));
    }
    if (chunks_.size() == chunks_.capacity()) {
      chunks_.reserve(2 * chunks_.capacity() + 1);
    }
    if (sorted_chunks_.size() == sorted_chunks_.capacity()) {
      sorted_chunks_.reserve(2 * sorted_chunks_.capacity() + 1);
    }
    if (hardened_) {
      live_bits_.resize(bit_words(need), 0);  // new words: every slot free
    }
    if (track_sites_) {
      sites_.resize(need, SiteTags{detail::kUnknownSite, detail::kUnknownSite});
    }
  } catch (...) {
    return false;
  }
  auto* mem = static_cast<unsigned char*>(upstream_->allocate_chunk(bytes, detail::kChunkAlign));
  if (mem == nullptr) {
    return false;
  }
  detail::poison(mem, bytes);
  detail::vg_noaccess(mem, bytes);
  chunks_.push_back(Chunk{mem, bytes});
  const ChunkRef ref{reinterpret_cast<std::uintptr_t>(mem),
                     reinterpret_cast<std::uintptr_t>(mem) + bytes,
                     static_cast<std::uint32_t>(chunks_.size() - 1)};  // fits: checked above
  const auto pos =
      std::upper_bound(sorted_chunks_.begin(), sorted_chunks_.end(), ref.begin,
                       [](std::uintptr_t a, const ChunkRef& c) { return a < c.begin; });
  sorted_chunks_.insert(pos, ref);  // capacity reserved above: no allocation, cannot throw
  for (std::size_t i = blocks_per_chunk_; i-- > 0;) {  // reverse: first allocations ascend
    free_.push_back(mem + i * stride_ + redzone_);
  }
  return true;
}

void* Pool::try_allocate(std::size_t size, std::size_t align) noexcept {
  return allocate_from(size, align, POOLGUARD_CALLER());
}

void* Pool::allocate(std::size_t size, std::size_t align) {
  void* p = allocate_from(size, align, POOLGUARD_CALLER());
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}

void Pool::deallocate(void* p, std::size_t size, std::size_t align) noexcept {
  (void)align;
  deallocate_from(p, size, POOLGUARD_CALLER());
}

// The algorithm of try_allocate. The common case calls nothing, so `caller` needs no saved
// register; the rare cases continue in allocate_slow (a tail call).
void* Pool::allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept {
  if (align == 0 || !detail::is_pow2(align) || align > kMaxAlign) {
    return nullptr;
  }
  const std::size_t s = (size == 0) ? 1 : size;
  if (s > block_size_) {
    return nullptr;
  }
  const bool sample = sample_every_ != 0 && --sample_countdown_ == 0;
  if (sample || free_.empty()) {
    return allocate_slow(s, caller, sample);
  }
  return pop_block(s, caller);
}

POOLGUARD_NOINLINE void* Pool::allocate_slow(std::size_t s, const void* caller,
                                             bool sample) noexcept {
  if (sample) {
    sample_countdown_ = next_gap();
    if (void* g = detail::field_allocate(s, this, name_.c_str(), caller)) {
      ++live_;
      return g;
    }
    // field mode off or every slot live: fall through to the normal path
  }
  if (free_.empty() && !add_chunk()) {
#if POOLGUARD_CHECKED
    if (void* q = quarantine_.pop_oldest()) {
      free_.push_back(q);  // reuse the oldest before failing
    }
#endif
    if (free_.empty()) {
      return nullptr;
    }
  }
  return pop_block(s, caller);
}

void* Pool::pop_block(std::size_t s, const void* caller) noexcept {
  void* p = free_.back();
  free_.pop_back();
  ++live_;
  if (hardened_) {
    std::size_t slot = 0;
    Violation why{};
    if (slot_of(p, &slot, &why)) {
      if (track_sites_) {
        sites_[slot].alloc_site = site_tag(caller);
      }
      live_bits_[slot / 64] |= std::uint64_t{1} << (slot % 64);
    }
  }
#if POOLGUARD_CHECKED
  detail::Registry::instance().on_alloc(owner_id_, p, s, (slot_user_ - s) + redzone_, caller);
#else
  (void)caller;
#endif
  detail::unpoison(p, s);
  detail::vg_pool_alloc(this, p, s);
  return p;
}

// The algorithm of deallocate.
void Pool::deallocate_from(void* p, std::size_t size, const void* caller) noexcept {
  if (p == nullptr) {
    return;
  }
  const std::size_t s = (size == 0) ? 1 : size;
  if (detail::field_owns(p)) {  // BEFORE any registry check: sampled blocks are not registered
    detail::field_deallocate(p, s, this, name_.c_str(), caller);
    --live_;
    return;
  }
  if (hardened_) {  // observe mode: a bad free is reported and dropped, the pool is untouched
    std::size_t slot = 0;
    Violation why{};
    if (!slot_of(p, &slot, &why)) {
      report_violation(why, p, slot, caller);
      return;
    }
    std::uint64_t& word = live_bits_[slot / 64];
    const std::uint64_t bit = std::uint64_t{1} << (slot % 64);
    if ((word & bit) == 0) {
      report_violation(Violation::kDoubleFree, p, slot, caller);
      return;
    }
    word &= ~bit;
    if (track_sites_) {
      sites_[slot].free_site = site_tag(caller);
    }
  }
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  const detail::FreeVerdict v = reg.check_free(owner_id_, p, s);
  if (v != detail::FreeVerdict::kOk) {
    reg.fail_free(v, owner_id_, p, s, caller);  // never returns
  }
  reg.on_free(owner_id_, p, caller);
#else
  (void)caller;
#endif
  detail::poison(p, slot_user_);
  detail::vg_pool_free(this, p);
  --live_;
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while): the prescribed POOLGUARD_CHECK macro
  POOLGUARD_CHECK(free_.size() < free_.capacity());
#if POOLGUARD_CHECKED
  if (quarantine_.enabled()) {
    if (void* old = quarantine_.push(p)) {
      free_.push_back(old);
    }
    return;
  }
#endif
  free_.push_back(p);
}

const char* Pool::name() const noexcept { return name_.c_str(); }

bool Pool::owns(const void* p) const noexcept {
  if (detail::field_owns(p)) {
    return detail::field_owner(p) == this;
  }
  std::size_t slot = 0;
  Violation why{};
  return slot_of(p, &slot, &why);
}

// The chunk whose [begin, end) holds p (binary search), then the slot inside it. For an interior
// pointer past the chunk's leading redzone (always, in fast builds) *slot is the block p is in.
bool Pool::slot_of(const void* p, std::size_t* slot, Violation* why) const noexcept {
  const auto a = reinterpret_cast<std::uintptr_t>(p);
  const auto it = std::upper_bound(sorted_chunks_.begin(), sorted_chunks_.end(), a,
                                   [](std::uintptr_t v, const ChunkRef& c) { return v < c.begin; });
  if (it == sorted_chunks_.begin() || a >= std::prev(it)->end) {
    *why = Violation::kNotOwned;
    return false;
  }
  const ChunkRef& c = *std::prev(it);
  const std::size_t off = a - c.begin;
  if (off < redzone_) {
    *why = Violation::kInteriorPointer;
    return false;
  }
  *slot = std::size_t{c.ordinal} * blocks_per_chunk_ + (off - redzone_) / stride_;
  if ((off - redzone_) % stride_ != 0) {  // not at the start of a slot
    *why = Violation::kInteriorPointer;
    return false;
  }
  return true;
}

// The first call site the pool sees becomes the base of all its tags.
std::int32_t Pool::site_tag(const void* caller) noexcept {
  const auto site = reinterpret_cast<std::uintptr_t>(caller);
  if (site_base_ == 0) {
    site_base_ = site;
  }
  return detail::encode_site(site, site_base_);
}

// The cold path of deallocate: reports a bad free, with the block's call sites when tracked.
POOLGUARD_NOINLINE void Pool::report_violation(Violation why, const void* p, std::size_t slot,
                                               const void* caller) const noexcept {
  ViolationInfo info{why, p, name_.c_str()};
  if (track_sites_) {
    info.freed_at = caller;
    if (why != Violation::kNotOwned) {  // slot: the block freed twice, or the one p points into
      info.alloc_site = site_address(sites_[slot].alloc_site, site_base_);
      if (why == Violation::kDoubleFree) {
        info.first_free_site = site_address(sites_[slot].free_site, site_base_);
      }
    }
  }
  detail::hardening_violate(info);
}

std::size_t Pool::block_size() const noexcept { return block_size_; }
std::size_t Pool::live_blocks() const noexcept { return live_; }
std::size_t Pool::capacity_blocks() const noexcept { return chunks_.size() * blocks_per_chunk_; }

void Pool::release_quarantine() noexcept {
#if POOLGUARD_CHECKED
  while (void* q = quarantine_.pop_oldest()) {
    free_.push_back(q);
  }
#endif
}

void Pool::set_sample_every(std::size_t n) noexcept {
  sample_every_ = n;
  sample_countdown_ = (n == 0) ? 0 : next_gap();
}

// Uniform in [1, 2N - 1], so the average gap is N.
std::size_t Pool::next_gap() noexcept {
  if (sample_every_ == 1) {
    return 1;
  }
  sample_rng_ ^= sample_rng_ << 13;  // xorshift64
  sample_rng_ ^= sample_rng_ >> 7;
  sample_rng_ ^= sample_rng_ << 17;
  const std::size_t span = detail::mul_overflows(sample_every_, 2)
                               ? std::numeric_limits<std::size_t>::max()
                               : 2 * sample_every_ - 1;
  return 1 + static_cast<std::size_t>(sample_rng_ % span);  // the remainder is < span, so it fits
}

void Pool::release_all() noexcept {
  detail::vg_destroy_pool(this);
#if POOLGUARD_CHECKED
  detail::Registry::instance().unregister_owner(owner_id_);
#endif
  for (const Chunk& c : chunks_) {
    detail::unpoison(c.base, c.bytes);
    detail::vg_undefined(c.base, c.bytes);
    upstream_->deallocate_chunk(c.base, c.bytes, detail::kChunkAlign);
  }
  chunks_.clear();
  sorted_chunks_.clear();
  free_.clear();
  live_bits_.clear();
  sites_.clear();
  live_ = 0;
}

}  // namespace poolguard
