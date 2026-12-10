#pragma once
// The "no overhead" baseline: a minimal hand-written pool with a vector free list and no
// poisoning: the speed reference in the benchmarks, and the "plain pool" in
// scripts/external_check.sh.
#include <cstddef>
#include <new>
#include <vector>

class NaivePool {
 public:
  NaivePool(std::size_t block_size, std::size_t blocks)
      : block_((block_size + 15) / 16 * 16),
        mem_(static_cast<unsigned char*>(::operator new(block_ * blocks, std::align_val_t{64}))) {
    free_.reserve(blocks);
    for (std::size_t i = blocks; i-- > 0;) free_.push_back(mem_ + i * block_);
  }
  ~NaivePool() { ::operator delete(mem_, std::align_val_t{64}); }  // unsized: Clang < 19
  NaivePool(const NaivePool&) = delete;
  NaivePool& operator=(const NaivePool&) = delete;
  NaivePool(NaivePool&&) = delete;
  NaivePool& operator=(NaivePool&&) = delete;

  void* allocate() {
    if (free_.empty()) throw std::bad_alloc();
    void* p = free_.back();
    free_.pop_back();
    return p;
  }
  void deallocate(void* p) noexcept { free_.push_back(p); }

 private:
  std::size_t block_;
  unsigned char* mem_;
  std::vector<void*> free_;
};
