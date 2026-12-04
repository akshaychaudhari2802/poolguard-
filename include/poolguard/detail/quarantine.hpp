#pragma once
#include <cstddef>
#include <poolguard/config.hpp>
#include <vector>

namespace poolguard::detail {

// Fixed-capacity ring of freed user pointers, oldest out first (checked mode only).
// reserve() is the only call that allocates; push() and pop_oldest() never do.
class Quarantine {
 public:
  void reserve(std::size_t cap) {
    ring_.assign(cap, nullptr);
    cap_ = cap;
    head_ = 0;
    count_ = 0;
  }

  bool enabled() const noexcept { return cap_ != 0; }
  std::size_t size() const noexcept { return count_; }
  std::size_t capacity() const noexcept { return cap_; }

  // Adds p. Returns the pointer that leaves the ring (the oldest when it was full), or nullptr.
  // A disabled ring returns p itself: the caller treats it as "leaves at once".
  void* push(void* p) noexcept {
    if (cap_ == 0) {
      return p;
    }
    if (count_ < cap_) {
      ring_[(head_ + count_) % cap_] = p;
      ++count_;
      return nullptr;
    }
    void* old = ring_[head_];
    ring_[head_] = p;
    head_ = (head_ + 1) % cap_;
    return old;
  }

  // Removes and returns the oldest pointer, or nullptr when empty.
  void* pop_oldest() noexcept {
    if (count_ == 0) {
      return nullptr;
    }
    void* old = ring_[head_];
    head_ = (head_ + 1) % cap_;
    --count_;
    return old;
  }

 private:
  std::vector<void*> ring_;
  std::size_t cap_ = 0;
  std::size_t head_ = 0;
  std::size_t count_ = 0;
};

}  // namespace poolguard::detail
