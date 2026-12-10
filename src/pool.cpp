#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <limits>
#include <new>
#include <poolguard/detail/math.hpp>
#include <poolguard/pool.hpp>
#include <stdexcept>

#include "constants.hpp"
#include "guard/poison.hpp"
#include "guard/sites.hpp"

namespace poolguard {
namespace {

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

// Checks that one chunk's size does not overflow.
std::size_t checked_chunk(std::size_t slot, std::size_t per_chunk) {
  if (detail::mul_overflows(slot, per_chunk)) {
    throw std::invalid_argument("poolguard: chunk size overflows");
  }
  return slot;
}

}  // namespace

Pool::Pool(const PoolOptions& options)
    : block_size_(validated(options).block_size),
      slot_user_(checked_chunk(slot_size_for(options.block_size), options.blocks_per_chunk)),
      blocks_per_chunk_(options.blocks_per_chunk),
      max_chunks_(options.max_chunks),
      upstream_(options.upstream != nullptr ? options.upstream : &heap_upstream()),
      name_(options.name != nullptr ? options.name : "pool"),
      hardened_(options.hardened),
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

Pool::~Pool() { release_all(); }

bool Pool::add_chunk() noexcept {
  if (max_chunks_ != 0 && chunks_.size() == max_chunks_) {
    return false;
  }
  const std::size_t bytes = slot_user_ * blocks_per_chunk_;  // checked for overflow in the constructor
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
  chunks_.push_back(Chunk{mem, bytes});
  const ChunkRef ref{reinterpret_cast<std::uintptr_t>(mem),
                     reinterpret_cast<std::uintptr_t>(mem) + bytes,
                     static_cast<std::uint32_t>(chunks_.size() - 1)};  // fits: checked above
  const auto pos =
      std::upper_bound(sorted_chunks_.begin(), sorted_chunks_.end(), ref.begin,
                       [](std::uintptr_t a, const ChunkRef& c) { return a < c.begin; });
  sorted_chunks_.insert(pos, ref);  // capacity reserved above: no allocation, cannot throw
  for (std::size_t i = blocks_per_chunk_; i-- > 0;) {  // reverse: first allocations ascend
    free_.push_back(mem + i * slot_user_);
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
  if (free_.empty()) {
    return allocate_slow(s, caller);
  }
  return pop_block(s, caller);
}

POOLGUARD_NOINLINE void* Pool::allocate_slow(std::size_t s, const void* caller) noexcept {
  if (!add_chunk()) {
    return nullptr;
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
  detail::unpoison(p, s);
  return p;
}

// The algorithm of deallocate.
void Pool::deallocate_from(void* p, std::size_t size, const void* caller) noexcept {
  if (p == nullptr) {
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
  (void)size;  // kept for the allocator interface; a pool block has one size
  detail::poison(p, slot_user_);
  --live_;
  assert(free_.size() < free_.capacity());  // reserved in add_chunk: push_back cannot allocate
  free_.push_back(p);
}

const char* Pool::name() const noexcept { return name_.c_str(); }

bool Pool::owns(const void* p) const noexcept {
  std::size_t slot = 0;
  Violation why{};
  return slot_of(p, &slot, &why);
}

// The chunk whose [begin, end) holds p (binary search), then the slot inside it. For an interior
// pointer, *slot is the block p points into.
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
  *slot = std::size_t{c.ordinal} * blocks_per_chunk_ + off / slot_user_;
  if (off % slot_user_ != 0) {  // not at the start of a slot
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

void Pool::release_all() noexcept {
  for (const Chunk& c : chunks_) {
    detail::unpoison(c.base, c.bytes);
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
