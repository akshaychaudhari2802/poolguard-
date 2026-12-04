#pragma once
#include <cstdint>
#include <poolguard/config.hpp>
#include <poolguard/status.hpp>
#include <poolguard/upstream.hpp>
#include <string>
#include <vector>

namespace poolguard {

struct ArenaOptions {
  std::size_t initial_chunk =
      64 * 1024;  // > 0; NOLINT(bugprone-implicit-widening-of-multiplication-result): constant fits
  std::size_t growth_factor = 2;  // >= 1; next chunk = previous * growth_factor
  // NOLINTNEXTLINE(bugprone-implicit-widening-of-multiplication-result): constant fits in int
  std::size_t max_chunk = 16 * 1024 * 1024;
  std::size_t max_total = 0;  // 0 = unlimited; limit on bytes taken from upstream
  bool preallocate = false;   // take one chunk of max_total (or initial_chunk) now; never grow
  Upstream* upstream = nullptr;
  std::size_t redzone = 16;  // checked mode only; rounded up to a multiple of 16
  const char* name = "arena";
};

class Arena {
 public:
  explicit Arena(const ArenaOptions& options = ArenaOptions{});
  ~Arena();
  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;
  Arena(Arena&&) = delete;
  Arena& operator=(Arena&&) = delete;

  void* allocate(std::size_t size, std::size_t align = kMaxAlign);
  void* try_allocate(std::size_t size, std::size_t align = kMaxAlign) noexcept;
  // Memory is not reused until reset(). Checked mode poisons it so later use is caught.
  void deallocate(void* p, std::size_t size, std::size_t align = kMaxAlign) noexcept;
  const char* name() const noexcept;

  void reset() noexcept;  // every allocation becomes invalid
  std::size_t bytes_used()
      const noexcept;  // bytes handed out since the last reset, incl. padding and redzones
  std::size_t bytes_reserved() const noexcept;  // bytes currently held from upstream

 private:
  struct Chunk {
    unsigned char* base;
    std::size_t bytes;
  };
  bool add_chunk(std::size_t min_bytes) noexcept;
  // Private helpers. `caller` is the return address of the public entry point.
  void* allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept;
  void* bump(std::size_t s, std::size_t a, const void* caller) noexcept;
  void release_all() noexcept;  // private helper
  ArenaOptions opts_;
  Upstream* upstream_;
  std::string name_;
  std::vector<Chunk> chunks_;  // reserve(64) in the constructor
  unsigned char* cur_ = nullptr;
  unsigned char* end_ = nullptr;
  std::size_t next_chunk_ = 0;
  std::size_t reserved_ = 0;
  std::size_t used_ = 0;
  std::size_t redzone_ = 0;
#if POOLGUARD_CHECKED
  std::uint32_t owner_id_ = 0;
#endif
};

}  // namespace poolguard
