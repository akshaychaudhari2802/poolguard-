#pragma once
#include <cstddef>
#include <poolguard/config.hpp>

namespace poolguard {

// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions): interface prescribed by the spec
class Upstream {
 public:
  virtual ~Upstream() = default;
  // size > 0, align is a power of two <= 4096. Returns nullptr on failure. Never throws.
  virtual void* allocate_chunk(std::size_t size, std::size_t align) noexcept = 0;
  virtual void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept = 0;
};

// The default: ::operator new(size, std::align_val_t{align}, std::nothrow) and the matching
// delete.
Upstream& heap_upstream() noexcept;

// Hands out pieces of one caller-owned buffer, bump style. Never frees; deallocate_chunk is a
// no-op.
class BufferUpstream final : public Upstream {
 public:
  BufferUpstream(void* buffer, std::size_t size) noexcept;
  void* allocate_chunk(std::size_t size, std::size_t align) noexcept override;
  void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept override;
  std::size_t used() const noexcept;
  std::size_t capacity() const noexcept;

 private:
  unsigned char* begin_;
  std::size_t size_;
  std::size_t used_ = 0;
};

// Test helper: forwards to another upstream and counts calls. After lock(), any
// allocate_chunk call prints "poolguard: upstream used after lock()" and calls std::abort().
class CountingUpstream final : public Upstream {
 public:
  explicit CountingUpstream(Upstream& inner) noexcept;
  void* allocate_chunk(std::size_t size, std::size_t align) noexcept override;
  void deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept override;
  std::size_t allocations() const noexcept;
  std::size_t deallocations() const noexcept;
  std::size_t live_bytes() const noexcept;
  void lock() noexcept;

 private:
  Upstream* inner_;
  std::size_t allocs_ = 0, deallocs_ = 0, live_bytes_ = 0;
  bool locked_ = false;
};

}  // namespace poolguard
