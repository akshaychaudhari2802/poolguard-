#pragma once
// History registry: one record per pooled block (checked mode only).
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <poolguard/config.hpp>
#include <string>
#include <vector>

#include "guard/stack.hpp"

namespace poolguard::detail {

enum class BlockState : std::uint8_t { kLive, kFreed };

struct BlockRecord {
  std::uint32_t owner = 0;
  std::size_t size = 0;     // requested size
  std::size_t redzone = 0;  // bytes of redzone after the block (for "N bytes after" messages)
  BlockState state = BlockState::kLive;
  StackTrace alloc_stack;
  StackTrace free_stack;  // depth 0 while live
};

enum class FreeVerdict : std::uint8_t { kOk, kUnknown, kAlreadyFree, kWrongOwner, kSizeMismatch };

class Registry {
 public:
  static Registry& instance();  // `static Registry* r = new Registry; return *r;` Never deleted.

  std::uint32_t register_owner(const char* kind,
                               const std::string& name);  // kind: "pool", "arena", "slab"
  void unregister_owner(std::uint32_t owner) noexcept;    // erases all of that owner's records
  void on_alloc(std::uint32_t owner, const void* p, std::size_t size, std::size_t redzone,
                const void* caller = nullptr) noexcept;
  FreeVerdict check_free(std::uint32_t owner, const void* p, std::size_t size) const noexcept;
  // kSizeMismatch if a live record exists at p with a different size, else kOk.
  FreeVerdict check_size(const void* p, std::size_t size) const noexcept;
  void on_free(std::uint32_t owner, const void* p,
               const void* caller = nullptr) noexcept;  // only after check_free returned kOk
  void mark_owner_freed(
      std::uint32_t owner,
      const void* caller = nullptr) noexcept;  // arena reset: every live record of owner -> freed
  void forget_range(const void* begin,
                    std::size_t bytes) noexcept;  // a chunk went back to upstream
  std::size_t live_count(std::uint32_t owner) const noexcept;

  // Builds the report for the verdict, sends it to the sink, then calls std::abort(). Owner 0
  // means "use the owner stored in the record".
  [[noreturn]] void fail_free(FreeVerdict v, std::uint32_t owner, const void* p, std::size_t size,
                              const void* caller = nullptr) noexcept;
  void report_leaks(std::uint32_t owner) noexcept;
  // For the ASan hook. Uses try_lock; writes at most len-1 chars plus '\0'. Returns false if busy.
  bool describe_address(const void* addr, char* buf, std::size_t len, StackTrace* alloc_out,
                        StackTrace* free_out, bool* freed_out) const noexcept;

 private:
  struct Owner {
    std::string kind;
    std::string name;
    bool alive = true;
  };
  // Private helpers: every one assumes mu_ is held.
  std::string owner_text_locked(std::uint32_t owner) const;
  const BlockRecord* find_locked(const void* p) const noexcept;
  mutable std::mutex mu_;
  std::map<std::uintptr_t, BlockRecord> blocks_;  // key = user pointer
  std::vector<Owner> owners_;                     // owners_[id - 1]
};

}  // namespace poolguard::detail
