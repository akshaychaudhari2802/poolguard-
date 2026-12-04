#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <poolguard/detail/math.hpp>
#include <poolguard/upstream.hpp>

namespace poolguard {
namespace {

class HeapUpstream final : public Upstream {
 public:
  void* allocate_chunk(std::size_t size, std::size_t align) noexcept override {
    return ::operator new(size, std::align_val_t{align}, std::nothrow);
  }
  void deallocate_chunk(void* p, std::size_t /*size*/, std::size_t align) noexcept override {
    // QUESTION(#6): unsized form: Clang before 19 does not enable sized deallocation by default.
    ::operator delete(p, std::align_val_t{align});
  }
};

}  // namespace

Upstream& heap_upstream() noexcept {
  // QUESTION(#6): constructed once in static storage and never destroyed, on purpose (no global
  // destructor). Placement new into that storage cannot throw, so this stays noexcept.
  alignas(HeapUpstream) static unsigned char storage[sizeof(HeapUpstream)];
  static auto* h = new (storage) HeapUpstream;
  return *h;
}

// ---------------------------------------------------------------------------- BufferUpstream
BufferUpstream::BufferUpstream(void* buffer, std::size_t size) noexcept
    : begin_(static_cast<unsigned char*>(buffer)), size_(size) {}

void* BufferUpstream::allocate_chunk(std::size_t size, std::size_t align) noexcept {
  const auto begin = reinterpret_cast<std::uintptr_t>(begin_);
  std::size_t start = 0;
  if (!detail::align_up(begin + used_, align, &start)) {
    return nullptr;
  }
  if (start - begin > size_ || size > size_ - (start - begin)) {
    return nullptr;
  }
  used_ = (start - begin) + size;
  return begin_ + (start - begin);
}

void BufferUpstream::deallocate_chunk(void* /*p*/, std::size_t /*size*/,
                                      std::size_t /*align*/) noexcept {}

std::size_t BufferUpstream::used() const noexcept { return used_; }
std::size_t BufferUpstream::capacity() const noexcept { return size_; }

// --------------------------------------------------------------------------- CountingUpstream
CountingUpstream::CountingUpstream(Upstream& inner) noexcept : inner_(&inner) {}

void* CountingUpstream::allocate_chunk(std::size_t size, std::size_t align) noexcept {
  if (locked_) {
    (void)std::fputs("poolguard: upstream used after lock()\n", stderr);
    std::abort();
  }
  void* p = inner_->allocate_chunk(size, align);
  if (p != nullptr) {
    ++allocs_;
    live_bytes_ += size;
  }
  return p;
}

void CountingUpstream::deallocate_chunk(void* p, std::size_t size, std::size_t align) noexcept {
  ++deallocs_;
  live_bytes_ -= size;
  inner_->deallocate_chunk(p, size, align);
}

std::size_t CountingUpstream::allocations() const noexcept { return allocs_; }
std::size_t CountingUpstream::deallocations() const noexcept { return deallocs_; }
std::size_t CountingUpstream::live_bytes() const noexcept { return live_bytes_; }
void CountingUpstream::lock() noexcept { locked_ = true; }

}  // namespace poolguard
