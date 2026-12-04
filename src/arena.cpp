#include <algorithm>
#include <cstdint>
#include <new>
#include <poolguard/arena.hpp>
#include <poolguard/detail/math.hpp>
#include <stdexcept>

#include "constants.hpp"
#include "guard/poison.hpp"
#include "guard/registry.hpp"
#include "guard/report.hpp"
#include "guard/stack.hpp"

namespace poolguard {
namespace {

const ArenaOptions& validated(const ArenaOptions& o) {
  if (o.initial_chunk == 0 || o.growth_factor == 0 || o.max_chunk < o.initial_chunk) {
    throw std::invalid_argument(
        "poolguard: arena needs initial_chunk > 0, growth_factor >= 1, max_chunk >= initial_chunk");
  }
  return o;
}

}  // namespace

Arena::Arena(const ArenaOptions& options)
    : opts_(validated(options)),
      upstream_(options.upstream != nullptr ? options.upstream : &heap_upstream()),
      name_(options.name != nullptr ? options.name : "arena"),
      next_chunk_(options.initial_chunk),
      redzone_(detail::effective_redzone(options.redzone))
#if POOLGUARD_CHECKED
      ,
      owner_id_(detail::Registry::instance().register_owner("arena", name_))
#endif
{
  chunks_.reserve(64);
  detail::install_asan_hook();
  detail::vg_create_pool(this);
  if (options.preallocate) {
    const std::size_t bytes = options.max_total != 0 ? options.max_total : options.initial_chunk;
    if (!add_chunk(bytes)) {
      release_all();
      throw std::bad_alloc();
    }
  }
}

Arena::~Arena() { release_all(); }  // no leak report: not freeing arena blocks one by one is normal

bool Arena::add_chunk(std::size_t min_bytes) noexcept {
  if (opts_.preallocate && !chunks_.empty()) {
    return false;  // a preallocated arena never grows
  }
  std::size_t bytes = std::max(next_chunk_, min_bytes);
  if (opts_.max_total != 0) {
    if (reserved_ >= opts_.max_total) {
      return false;
    }
    bytes = std::min(bytes, opts_.max_total - reserved_);
    if (bytes < min_bytes) {
      return false;
    }
  }
  try {
    if (chunks_.size() == chunks_.capacity()) {
      chunks_.reserve(2 * chunks_.capacity());
    }
  } catch (...) {
    return false;
  }
  auto* mem = static_cast<unsigned char*>(upstream_->allocate_chunk(bytes, detail::kChunkAlign));
  if (mem == nullptr) {
    return false;
  }
  detail::poison(mem, bytes);
  detail::vg_noaccess(mem, bytes);
  chunks_.push_back(Chunk{mem, bytes});
  cur_ = mem;
  end_ = mem + bytes;
  reserved_ += bytes;
  next_chunk_ = detail::mul_overflows(next_chunk_, opts_.growth_factor)
                    ? opts_.max_chunk
                    : std::min(next_chunk_ * opts_.growth_factor, opts_.max_chunk);
  return true;
}

void* Arena::bump(std::size_t s, std::size_t a, const void* caller) noexcept {
  if (cur_ == nullptr) {
    return nullptr;
  }
  const auto cur = reinterpret_cast<std::uintptr_t>(cur_);
  const auto end = reinterpret_cast<std::uintptr_t>(end_);
  std::size_t start = 0;
  if (!detail::align_up(cur, a, &start)) {
    return nullptr;
  }
  if (start > end) {
    return nullptr;
  }
  const std::size_t room = end - start;
  if (detail::add_overflows(s, redzone_) || s + redzone_ > room) {
    return nullptr;
  }
  unsigned char* p = cur_ + (start - cur);
  used_ += (start - cur) + s + redzone_;
  cur_ = p + s + redzone_;
#if POOLGUARD_CHECKED
  detail::Registry::instance().on_alloc(owner_id_, p, s, redzone_, caller);
#else
  (void)caller;
#endif
  detail::unpoison(p, s);
  detail::vg_pool_alloc(this, p, s);
  return p;
}

void* Arena::try_allocate(std::size_t size, std::size_t align) noexcept {
  return allocate_from(size, align, POOLGUARD_CALLER());
}

// The algorithm of try_allocate.
void* Arena::allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept {
  if (align == 0 || !detail::is_pow2(align) || align > kMaxArenaAlign) {
    return nullptr;
  }
  const std::size_t s = (size == 0) ? 1 : size;
  const std::size_t a =
      POOLGUARD_CHECKED ? std::max<std::size_t>(align, detail::kRedzoneAlign) : align;
  if (void* p = bump(s, a, caller)) {
    return p;
  }
  if (detail::add_overflows(s, a) || detail::add_overflows(s + a, redzone_)) {
    return nullptr;
  }
  if (!add_chunk(s + a + redzone_)) {
    return nullptr;
  }
  void* p = bump(s, a, caller);
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while): the prescribed POOLGUARD_CHECK macro
  POOLGUARD_CHECK(p != nullptr);
  return p;
}

void* Arena::allocate(std::size_t size, std::size_t align) {
  void* p = allocate_from(size, align, POOLGUARD_CALLER());
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}

void Arena::deallocate(void* p, std::size_t size, std::size_t align) noexcept {
  (void)align;
  if (p == nullptr) {
    return;
  }
  const std::size_t s = (size == 0) ? 1 : size;
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  const detail::FreeVerdict v = reg.check_free(owner_id_, p, s);
  if (v != detail::FreeVerdict::kOk) {
    reg.fail_free(v, owner_id_, p, s, POOLGUARD_CALLER());
  }
  reg.on_free(owner_id_, p, POOLGUARD_CALLER());
#endif
  detail::poison(p, s);
  detail::vg_pool_free(this, p);
  // fast mode: nothing; the bytes come back at reset()
}

const char* Arena::name() const noexcept { return name_.c_str(); }

void Arena::reset() noexcept {
#if POOLGUARD_CHECKED
  detail::Registry::instance().mark_owner_freed(owner_id_, POOLGUARD_CALLER());
#endif
  detail::vg_destroy_pool(this);
  const std::size_t keep =
      opts_.preallocate ? chunks_.size() : std::min<std::size_t>(1, chunks_.size());
  while (chunks_.size() > keep) {
    const Chunk c = chunks_.back();
#if POOLGUARD_CHECKED
    detail::Registry::instance().forget_range(c.base, c.bytes);
#endif
    detail::unpoison(c.base, c.bytes);
    detail::vg_undefined(c.base, c.bytes);
    upstream_->deallocate_chunk(c.base, c.bytes, detail::kChunkAlign);
    reserved_ -= c.bytes;
    chunks_.pop_back();
  }
  detail::vg_create_pool(this);
  for (const Chunk& c : chunks_) {
    detail::poison(c.base, c.bytes);
    detail::vg_noaccess(c.base, c.bytes);
  }
  if (chunks_.empty()) {
    cur_ = end_ = nullptr;
  } else {
    cur_ = chunks_.front().base;
    end_ = cur_ + chunks_.front().bytes;
  }
  used_ = 0;
  next_chunk_ = opts_.initial_chunk;
}

std::size_t Arena::bytes_used() const noexcept { return used_; }
std::size_t Arena::bytes_reserved() const noexcept { return reserved_; }

void Arena::release_all() noexcept {
  detail::vg_destroy_pool(this);
#if POOLGUARD_CHECKED
  detail::Registry::instance().unregister_owner(owner_id_);
#endif
  for (const Chunk& c : chunks_) {
    detail::unpoison(c.base, c.bytes);
    detail::vg_undefined(c.base, c.bytes);
    upstream_->deallocate_chunk(c.base, c.bytes, detail::kChunkAlign);
  }
  chunks_.clear();
  cur_ = end_ = nullptr;
  reserved_ = 0;
  used_ = 0;
}

}  // namespace poolguard
