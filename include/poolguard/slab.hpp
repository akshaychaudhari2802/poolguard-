#pragma once
#include <cstdint>
#include <memory>
#include <poolguard/config.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/status.hpp>
#include <poolguard/upstream.hpp>
#include <string>
#include <vector>

namespace poolguard {

struct SlabOptions {
  std::size_t blocks_per_chunk = 128;
  Upstream* upstream = nullptr;
  std::size_t quarantine_bytes =
      256 * 1024;  // NOLINT(bugprone-implicit-widening-of-multiplication-result): constant fits;
                   // shared budget, split evenly across size classes
  std::size_t redzone = 16;
  const char* name = "slab";
  std::size_t sample_every = 0;  // field mode (M9), passed to every size-class pool
  bool hardened = POOLGUARD_HARDENED_DEFAULT != 0;  // hardened mode (M10), passed to every pool
  bool track_sites = false;  // call-site provenance (M13), passed to every pool
};

class Slab {
 public:
  static constexpr std::size_t kClassCount = 12;
  static constexpr std::size_t kClassSizes[kClassCount] = {16,  32,  48,  64,  96,  128,
                                                           192, 256, 384, 512, 768, 1024};
  static constexpr std::size_t kMaxSmall = 1024;

  explicit Slab(const SlabOptions& options = SlabOptions{});
  ~Slab();
  Slab(const Slab&) = delete;
  Slab& operator=(const Slab&) = delete;
  Slab(Slab&&) = delete;
  Slab& operator=(Slab&&) = delete;

  void* allocate(std::size_t size, std::size_t align = kMaxAlign);
  void* try_allocate(std::size_t size, std::size_t align = kMaxAlign) noexcept;
  void deallocate(void* p, std::size_t size, std::size_t align = kMaxAlign) noexcept;
  const char* name() const noexcept;

  // Index into kClassSizes for a request, or kClassCount for the large path.
  static std::size_t class_index(std::size_t size, std::size_t align) noexcept;
  std::size_t live_large() const noexcept;

 private:
  // Private helpers. `caller` is the return address of the public entry point.
  void* allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept;
  void* large_allocate(std::size_t size, std::size_t align, const void* caller) noexcept;
  void large_deallocate(void* p, std::size_t size, std::size_t align, const void* caller) noexcept;
  Upstream* upstream_;
  std::string name_;
  std::vector<std::unique_ptr<Pool>> pools_;  // kClassCount entries, built in the constructor
  std::size_t live_large_ = 0;
  std::size_t redzone_ = 0;  // added per the Slab algorithm ("add a private member")
#if POOLGUARD_CHECKED
  std::uint32_t owner_id_ = 0;  // used for large blocks only
#endif
};

}  // namespace poolguard
