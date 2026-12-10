#pragma once
#include <cstddef>

namespace poolguard {

// Where a pool gets its chunks of memory. Implement it to use your own memory (a static buffer,
// huge pages, a counting wrapper in tests).
class Upstream {
 public:
  Upstream() = default;
  Upstream(const Upstream&) = delete;
  Upstream& operator=(const Upstream&) = delete;
  Upstream(Upstream&&) = delete;
  Upstream& operator=(Upstream&&) = delete;
  virtual ~Upstream() = default;

  // size > 0, align a power of two. Returns nullptr on failure; never throws.
  virtual void* allocate_chunk(std::size_t size, std::size_t align) noexcept = 0;
  virtual void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept = 0;
};

// The default: aligned ::operator new (nothrow) and the matching delete.
Upstream& heap_upstream() noexcept;

}  // namespace poolguard
