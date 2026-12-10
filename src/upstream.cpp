#include <new>
#include <poolguard/upstream.hpp>

namespace poolguard {
namespace {

class HeapUpstream final : public Upstream {
 public:
  void* allocate_chunk(std::size_t size, std::size_t align) noexcept override {
    return ::operator new(size, std::align_val_t{align}, std::nothrow);
  }
  void deallocate_chunk(void* p, std::size_t /*size*/, std::size_t align) noexcept override {
    ::operator delete(p, std::align_val_t{align});  // unsized: Clang before 19 lacks sized delete
  }
};

}  // namespace

Upstream& heap_upstream() noexcept {
  // Created on first use. Statics are destroyed in reverse order of construction, so a static
  // Pool (which calls this in its constructor) is destroyed before the upstream it uses.
  static HeapUpstream heap;
  return heap;
}

}  // namespace poolguard
