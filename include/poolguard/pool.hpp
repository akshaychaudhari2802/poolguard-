#pragma once
#include <cstddef>
#include <cstdint>
#include <poolguard/hardening.hpp>
#include <poolguard/upstream.hpp>
#include <string>
#include <vector>

namespace poolguard {

// Every block is aligned to this (16 on x86-64 and ARM64).
inline constexpr std::size_t kMaxAlign = alignof(std::max_align_t);

struct PoolOptions {
  std::size_t block_size = 64;         // largest object, in bytes; must be > 0
  std::size_t blocks_per_chunk = 256;  // blocks per chunk of memory taken from upstream; > 0
  std::size_t max_chunks = 0;          // 0 = unlimited
  bool preallocate = false;      // take max_chunks chunks (or 1 if unlimited) in the constructor
  Upstream* upstream = nullptr;  // where chunks come from; nullptr = heap_upstream()
  const char* name = "pool";     // copied; shows in reports
  // Hardened mode: catch double, foreign and interior frees on every call.
  bool hardened = false;
  // Hardened pools only: remember where each block was last allocated and freed (16 bytes per
  // block) and print those call sites in reports.
  bool track_sites = false;
};

// A fixed-size block allocator: every allocation gets one block of block_size bytes. Memory comes
// from upstream in chunks and goes back only when the pool is destroyed. Not thread-safe; wrap it
// in Synchronized<Pool> to share it between threads.
class Pool {
 public:
  explicit Pool(
      const PoolOptions& options = PoolOptions{});  // throws std::invalid_argument, std::bad_alloc
  ~Pool();
  Pool(const Pool&) = delete;
  Pool& operator=(const Pool&) = delete;
  Pool(Pool&&) = delete;
  Pool& operator=(Pool&&) = delete;

  // size <= block_size and align a power of two <= kMaxAlign, or the call fails.
  void* allocate(std::size_t size, std::size_t align = kMaxAlign);  // throws std::bad_alloc
  void* try_allocate(std::size_t size, std::size_t align = kMaxAlign) noexcept;  // or nullptr
  // size and align are ignored (every block has the same size); kept for the allocator interface.
  void deallocate(void* p, std::size_t size, std::size_t align = kMaxAlign) noexcept;

  const char* name() const noexcept;
  bool owns(const void* p) const noexcept;  // true if p is the start of one of this pool's blocks
  std::size_t block_size() const noexcept;
  std::size_t live_blocks() const noexcept;
  std::size_t capacity_blocks() const noexcept;

 private:
  struct Chunk {
    unsigned char* begin;    // chunk_bytes_ bytes from upstream
    std::size_t first_slot;  // index of its first block among all the pool's blocks
  };
  struct Sites {  // track_sites: return addresses in the callers of allocate and deallocate
    const void* allocated;
    const void* freed;
  };

  void* allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept;
  void* allocate_slow(std::size_t size, const void* caller) noexcept;
  void* pop_block(std::size_t size, const void* caller) noexcept;
  bool add_chunk() noexcept;
  // Inline (every hardened call uses it); defined in pool.cpp, its only user. It must be declared
  // inline here, in the class, not only at the definition: [dcl.inline].
  inline bool find_slot(const void* p, std::size_t* slot, Violation* why) const noexcept;
  void report(Violation why, const void* p, std::size_t slot, const void* caller) const noexcept;
  void release_chunks() noexcept;

  std::size_t block_size_;
  std::size_t blocks_per_chunk_;
  std::size_t max_chunks_;
  std::size_t slot_size_ = 0;    // block_size_ rounded up to a multiple of kMaxAlign
  std::size_t chunk_bytes_ = 0;  // slot_size_ * blocks_per_chunk_
  Upstream* upstream_;
  std::string name_;
  bool hardened_;
  bool track_sites_;

  std::vector<Chunk> chunks_;  // sorted by address, so find_slot can binary search
  std::vector<void*> free_;    // stack of free blocks; capacity >= capacity_blocks()
  std::size_t live_ = 0;
  std::vector<std::uint64_t> live_bits_;  // hardened: one bit per block, 1 = allocated
  std::vector<Sites> sites_;              // track_sites: one entry per block
};

}  // namespace poolguard
