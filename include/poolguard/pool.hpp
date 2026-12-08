#pragma once
#include <cstdint>
#include <poolguard/config.hpp>
#include <poolguard/detail/quarantine.hpp>
#include <poolguard/hardening.hpp>
#include <poolguard/status.hpp>
#include <poolguard/upstream.hpp>
#include <string>
#include <vector>

namespace poolguard {

struct PoolOptions {
  std::size_t block_size = 64;         // largest object, in bytes; must be > 0
  std::size_t blocks_per_chunk = 256;  // must be > 0
  std::size_t max_chunks = 0;          // 0 = unlimited
  bool preallocate = false;      // carve max_chunks chunks (or 1 if unlimited) in the constructor
  Upstream* upstream = nullptr;  // nullptr = heap_upstream()
  std::size_t quarantine_bytes =
      64 * 1024;  // checked mode only; NOLINT(bugprone-implicit-widening-of-multiplication-result):
                  // constant fits; 0 disables quarantine
  std::size_t redzone = 16;      // checked mode only; rounded up to a multiple of 16
  const char* name = "pool";     // copied; shows in reports
  std::size_t sample_every = 0;  // field mode (M9): about 1 in N allocations is guarded; 0 = never
  // Hardened mode (M10): catch double, foreign and interior frees on every call. Fast builds only
  // (checked builds already check everything). Default from CMake -DPOOLGUARD_HARDENED=ON.
  bool hardened = POOLGUARD_HARDENED_DEFAULT != 0;
  // Call-site provenance (M13), hardened pools only: remember where each block was last allocated
  // and freed (8 bytes per block) and name those sites in violation reports.
  bool track_sites = false;
};

class Pool {
 public:
  explicit Pool(
      const PoolOptions& options = PoolOptions{});  // throws std::invalid_argument, std::bad_alloc
  ~Pool();
  Pool(const Pool&) = delete;
  Pool& operator=(const Pool&) = delete;
  Pool(Pool&&) = delete;  // the registry identifies blocks by owner
  Pool& operator=(Pool&&) = delete;

  void* allocate(std::size_t size, std::size_t align = kMaxAlign);
  void* try_allocate(std::size_t size, std::size_t align = kMaxAlign) noexcept;
  void deallocate(void* p, std::size_t size, std::size_t align = kMaxAlign) noexcept;
  const char* name() const noexcept;

  bool owns(const void* p) const noexcept;  // O(log number of chunks)
  std::size_t block_size() const noexcept;
  std::size_t live_blocks() const noexcept;
  std::size_t capacity_blocks() const noexcept;  // chunks_.size() * blocks_per_chunk
  void release_quarantine() noexcept;  // checked mode: quarantined slots become free; fast: no-op
  void set_sample_every(std::size_t n) noexcept;  // field mode (M9); 0 turns sampling off

 private:
  struct Chunk {
    unsigned char* base;
    std::size_t bytes;
  };
  friend class Slab;  // Slab forwards its own caller's address to the size-class pools
  // Private helpers. `caller` is the return address of the public entry point, so reports start
  // at the user's call site.
  void* allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept;
  void deallocate_from(void* p, std::size_t size, const void* caller) noexcept;
  bool add_chunk() noexcept;
  // Private helper: the slot index of user pointer p, or false with *why = kNotOwned /
  // kInteriorPointer. Binary search over sorted_chunks_. Inline (hardened hot path); defined in
  // pool.cpp, its only caller.
  inline bool slot_of(const void* p, std::size_t* slot, Violation* why) const noexcept;
  // Private helpers (M13): allocate_from's rare cases (a sampled block, an empty free list), out
  // of line so its common case makes no call, and the tail both share: pop a block, record it.
  void* allocate_slow(std::size_t s, const void* caller, bool sample) noexcept;
  inline void* pop_block(std::size_t s, const void* caller) noexcept;
  // Private helpers (M13): the 32-bit tag of a call site, and the report of a bad free.
  std::int32_t site_tag(const void* caller) noexcept;
  void report_violation(Violation why, const void* p, std::size_t slot,
                        const void* caller) const noexcept;
  void release_all() noexcept;      // private helper: returns every chunk to upstream
  std::size_t next_gap() noexcept;  // private helper: field-mode sampling gap
  std::size_t block_size_;
  std::size_t slot_user_;  // align_up(block_size_, kMaxAlign)
  std::size_t redzone_;    // 0 in fast mode
  std::size_t stride_;     // redzone_ + slot_user_ + redzone_
  std::size_t blocks_per_chunk_;
  std::size_t max_chunks_;
  Upstream* upstream_;
  std::string name_;
  std::vector<Chunk> chunks_;
  std::vector<void*> free_;  // stack of free user pointers; capacity >= capacity_blocks()
  std::size_t live_ = 0;
  std::size_t sample_every_ = 0;  // field mode (M9): these three exist in every build mode
  std::size_t sample_countdown_ = 0;
  std::uint64_t sample_rng_ = 0;
  // Hardened mode (M10) and the O(log chunks) owns(): these exist in every build mode.
  struct ChunkRef {
    std::uintptr_t begin, end;
    std::uint32_t ordinal;
  };
  bool hardened_ = false;                 // forced to false in checked builds
  bool track_sites_ = false;              // M13: hardened_ && PoolOptions::track_sites
  std::vector<ChunkRef> sorted_chunks_;   // sorted by begin; grown inside add_chunk's try block
  std::vector<std::uint64_t> live_bits_;  // hardened only: 1 bit per slot, 1 = handed out
  // Call-site provenance (M13), track_sites_ only: where each slot was last allocated and freed.
  struct SiteTags {
    std::int32_t alloc_site, free_site;  // detail::encode_site tags; kUnknownSite until recorded
  };
  static_assert(sizeof(SiteTags) == 8, "track_sites costs 8 bytes per block");
  std::uintptr_t site_base_ = 0;  // the first call site the pool saw; tags are relative to it
  std::vector<SiteTags> sites_;   // one per slot; grown inside add_chunk's try block
#if POOLGUARD_CHECKED
  std::uint32_t owner_id_ = 0;
  detail::Quarantine quarantine_;
#endif
};

}  // namespace poolguard
