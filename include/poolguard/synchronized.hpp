#pragma once
#include <cstddef>
#include <mutex>
#include <poolguard/pool.hpp>  // kMaxAlign
#include <utility>

namespace poolguard {

// Wraps a Pool (or anything with the same allocate/deallocate interface) in one mutex, so several
// threads can share it.
template <class Alloc>
class Synchronized {
 public:
  template <class... Args>
  explicit Synchronized(Args&&... args) : alloc_(std::forward<Args>(args)...) {}
  void* allocate(std::size_t size, std::size_t align = kMaxAlign) {
    std::lock_guard<std::mutex> const g(m_);
    return alloc_.allocate(size, align);
  }
  void* try_allocate(std::size_t size, std::size_t align = kMaxAlign) noexcept {
    std::lock_guard<std::mutex> const g(m_);
    return alloc_.try_allocate(size, align);
  }
  void deallocate(void* p, std::size_t size, std::size_t align = kMaxAlign) noexcept {
    std::lock_guard<std::mutex> const g(m_);
    alloc_.deallocate(p, size, align);
  }
  const char* name() const noexcept { return alloc_.name(); }
  Alloc& unsafe_inner() noexcept { return alloc_; }  // only when no other thread uses it
 private:
  std::mutex m_;
  Alloc alloc_;
};

}  // namespace poolguard
