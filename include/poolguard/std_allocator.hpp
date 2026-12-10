#pragma once
#include <cstddef>
#include <limits>
#include <new>
#include <type_traits>

namespace poolguard {

// Makes a Pool (or Synchronized<Pool>) usable by standard containers. The container keeps a
// pointer to the pool, so the pool must outlive the container.
template <class T, class Alloc>
class StdAllocator {
 public:
  using value_type = T;
  using propagate_on_container_copy_assignment = std::true_type;
  using propagate_on_container_move_assignment = std::true_type;
  using propagate_on_container_swap = std::true_type;
  using is_always_equal = std::false_type;
  template <class U>
  struct rebind {
    using other = StdAllocator<U, Alloc>;
  };

  explicit StdAllocator(Alloc& a) noexcept : a_(&a) {}
  // Not explicit: containers convert StdAllocator<T> to StdAllocator<Node> implicitly (rebind).
  template <class U>
  StdAllocator(const StdAllocator<U, Alloc>& other) noexcept : a_(other.resource()) {}

  T* allocate(std::size_t n) {
    if (n > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
      throw std::bad_array_new_length();
    }
    return static_cast<T*>(a_->allocate(n * sizeof(T), alignof(T)));
  }
  void deallocate(T* p, std::size_t n) noexcept { a_->deallocate(p, n * sizeof(T), alignof(T)); }
  Alloc* resource() const noexcept { return a_; }

 private:
  Alloc* a_;
};

template <class T, class U, class A>
bool operator==(const StdAllocator<T, A>& x, const StdAllocator<U, A>& y) noexcept {
  return x.resource() == y.resource();
}
template <class T, class U, class A>
bool operator!=(const StdAllocator<T, A>& x, const StdAllocator<U, A>& y) noexcept {
  return !(x == y);
}

}  // namespace poolguard
