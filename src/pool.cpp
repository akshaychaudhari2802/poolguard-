#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <limits>
#include <new>
#include <poolguard/pool.hpp>
#include <stdexcept>

#include "poison.hpp"

namespace poolguard {
namespace {

// Chunks start on a cache-line boundary.
constexpr std::size_t kChunkAlign = 64;

bool is_pow2(std::size_t x) { return x != 0 && (x & (x - 1)) == 0; }

std::uintptr_t address(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }

std::uint64_t bit(std::size_t slot) { return std::uint64_t{1} << (slot % 64); }

// Makes room for n elements, doubling the capacity so that repeated calls stay cheap.
template <class T>
void reserve_for(std::vector<T>& v, std::size_t n) {
  if (v.capacity() < n) {
    v.reserve(std::max(n, 2 * v.capacity()));
  }
}

}  // namespace

Pool::Pool(const PoolOptions& options)
    : block_size_(options.block_size),
      blocks_per_chunk_(options.blocks_per_chunk),
      max_chunks_(options.max_chunks),
      upstream_(options.upstream != nullptr ? options.upstream : &heap_upstream()),
      name_(options.name != nullptr ? options.name : "pool"),
      hardened_(options.hardened),
      track_sites_(options.hardened && options.track_sites) {
  if (block_size_ == 0 || blocks_per_chunk_ == 0) {
    throw std::invalid_argument("poolguard: block_size and blocks_per_chunk must be > 0");
  }
  constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
  if (block_size_ > kMax - (kMaxAlign - 1)) {
    throw std::invalid_argument("poolguard: block_size is too large");
  }
  slot_size_ = (block_size_ + kMaxAlign - 1) / kMaxAlign * kMaxAlign;
  if (blocks_per_chunk_ > kMax / slot_size_) {
    throw std::invalid_argument("poolguard: block_size * blocks_per_chunk overflows");
  }
  chunk_bytes_ = slot_size_ * blocks_per_chunk_;

  if (options.preallocate) {
    const std::size_t n = max_chunks_ != 0 ? max_chunks_ : 1;
    for (std::size_t i = 0; i < n; ++i) {
      if (!add_chunk()) {
        release_chunks();  // the destructor does not run when a constructor throws
        throw std::bad_alloc();
      }
    }
  }
}

Pool::~Pool() { release_chunks(); }

void Pool::release_chunks() noexcept {
  for (const Chunk& c : chunks_) {
    detail::unpoison(c.begin, chunk_bytes_);
    upstream_->deallocate_chunk(c.begin, chunk_bytes_, kChunkAlign);
  }
}

// Takes one chunk from upstream and pushes its blocks on the free stack. Returns false at
// max_chunks or when memory runs out.
bool Pool::add_chunk() noexcept {
  if (max_chunks_ != 0 && chunks_.size() == max_chunks_) {
    return false;
  }
  const std::size_t first_slot = chunks_.size() * blocks_per_chunk_;
  const std::size_t slots = first_slot + blocks_per_chunk_;
  // Grow the vectors first: then nothing below can fail, and deallocate's push_back onto free_
  // never allocates.
  try {
    reserve_for(chunks_, chunks_.size() + 1);
    reserve_for(free_, slots);
    if (hardened_) {
      live_bits_.resize((slots + 63) / 64, 0);  // new blocks start free
    }
    if (track_sites_) {
      sites_.resize(slots, Sites{nullptr, nullptr});
    }
  } catch (const std::bad_alloc&) {
    return false;
  }
  auto* mem = static_cast<unsigned char*>(upstream_->allocate_chunk(chunk_bytes_, kChunkAlign));
  if (mem == nullptr) {
    return false;
  }
  detail::poison(mem, chunk_bytes_);
  const auto pos =
      std::upper_bound(chunks_.begin(), chunks_.end(), address(mem),
                       [](std::uintptr_t a, const Chunk& c) { return a < address(c.begin); });
  chunks_.insert(pos, Chunk{mem, first_slot});
  for (std::size_t i = blocks_per_chunk_; i-- > 0;) {  // in reverse, so the first blocks go first
    free_.push_back(mem + i * slot_size_);
  }
  return true;
}

// Binary search for the chunk that holds p, then the block inside it. On false, *why says why:
// p is in no chunk, or p points inside a block (then *slot is that block). Inline, because every
// hardened allocate and deallocate calls it.
inline bool Pool::find_slot(const void* p, std::size_t* slot, Violation* why) const noexcept {
  const std::uintptr_t a = address(p);
  // The first chunk that starts after p. Only the chunk before it can hold p.
  const auto next =
      std::upper_bound(chunks_.begin(), chunks_.end(), a,
                       [](std::uintptr_t x, const Chunk& c) { return x < address(c.begin); });
  if (next == chunks_.begin()) {
    *why = Violation::kNotOwned;
    return false;
  }
  const Chunk& c = *std::prev(next);
  const std::uintptr_t offset = a - address(c.begin);
  if (offset >= chunk_bytes_) {
    *why = Violation::kNotOwned;
    return false;
  }
  *slot = c.first_slot + offset / slot_size_;
  if (offset % slot_size_ != 0) {
    *why = Violation::kInteriorPointer;
    return false;
  }
  return true;
}

// The public functions pass down their return address (`caller`): the user's call site.
void* Pool::allocate(std::size_t size, std::size_t align) {
  void* p = allocate_from(size, align, __builtin_return_address(0));
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}

void* Pool::try_allocate(std::size_t size, std::size_t align) noexcept {
  return allocate_from(size, align, __builtin_return_address(0));
}

void* Pool::allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept {
  if (!is_pow2(align) || align > kMaxAlign || size > block_size_) {
    return nullptr;
  }
  if (free_.empty()) {
    return allocate_slow(size, caller);
  }
  return pop_block(size, caller);
}

// Out of line, so the common path above makes no call and stays short.
[[gnu::noinline]] void* Pool::allocate_slow(std::size_t size, const void* caller) noexcept {
  if (!add_chunk()) {
    return nullptr;
  }
  return pop_block(size, caller);
}

void* Pool::pop_block(std::size_t size, const void* caller) noexcept {
  void* p = free_.back();
  free_.pop_back();
  ++live_;
  if (hardened_) {
    std::size_t slot = 0;
    Violation why{};
    (void)find_slot(p, &slot, &why);  // cannot fail: p came from this pool's free stack
    live_bits_[slot / 64] |= bit(slot);
    if (track_sites_) {
      sites_[slot].allocated = caller;
    }
  }
  detail::unpoison(p, size);  // the rest of the block stays poisoned
  return p;
}

void Pool::deallocate(void* p, std::size_t /*size*/, std::size_t /*align*/) noexcept {
  if (p == nullptr) {
    return;
  }
  if (hardened_) {  // a bad free is reported; in observe mode it is then dropped
    const void* caller = __builtin_return_address(0);
    std::size_t slot = 0;
    Violation why{};
    if (!find_slot(p, &slot, &why)) {
      report(why, p, slot, caller);
      return;
    }
    if ((live_bits_[slot / 64] & bit(slot)) == 0) {
      report(Violation::kDoubleFree, p, slot, caller);
      return;
    }
    live_bits_[slot / 64] &= ~bit(slot);
    if (track_sites_) {
      sites_[slot].freed = caller;
    }
  }
  detail::poison(p, slot_size_);
  --live_;
  assert(free_.size() < free_.capacity());  // reserved in add_chunk
  free_.push_back(p);
}

// The rare path of deallocate, out of line: fills in the report and hands it to the handler.
[[gnu::noinline]] void Pool::report(Violation why, const void* p, std::size_t slot,
                                    const void* caller) const noexcept {
  ViolationInfo info{why, p, name_.c_str()};
  if (track_sites_) {
    info.freed_at = caller;
    if (why != Violation::kNotOwned) {  // slot is the block freed twice, or the one p points into
      info.alloc_site = sites_[slot].allocated;
      if (why == Violation::kDoubleFree) {
        info.first_free_site = sites_[slot].freed;
      }
    }
  }
  detail::hardening_violate(info);
}

const char* Pool::name() const noexcept { return name_.c_str(); }

bool Pool::owns(const void* p) const noexcept {
  std::size_t slot = 0;
  Violation why{};
  return find_slot(p, &slot, &why);
}

std::size_t Pool::block_size() const noexcept { return block_size_; }
std::size_t Pool::live_blocks() const noexcept { return live_; }
std::size_t Pool::capacity_blocks() const noexcept { return chunks_.size() * blocks_per_chunk_; }

}  // namespace poolguard
