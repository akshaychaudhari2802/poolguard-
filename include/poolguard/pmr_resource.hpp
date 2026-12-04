#pragma once
#include <cstddef>
#include <memory_resource>
#include <poolguard/config.hpp>

namespace poolguard {

// Plugs any poolguard allocator into std::pmr containers. Costs one virtual call per operation.
template <class Alloc>
class PmrResource final : public std::pmr::memory_resource {
 public:
  explicit PmrResource(Alloc& a) noexcept : a_(&a) {}
  Alloc& allocator() const noexcept { return *a_; }

 private:
  void* do_allocate(std::size_t bytes, std::size_t align) override {
    return a_->allocate(bytes, align);
  }
  void do_deallocate(void* p, std::size_t bytes, std::size_t align) override {
    a_->deallocate(p, bytes, align);
  }
  bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
    return this == &other;
  }
  Alloc* a_;
};

}  // namespace poolguard
