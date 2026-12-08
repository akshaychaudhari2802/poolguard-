#include <algorithm>
#include <iterator>
#include <new>
#include <poolguard/detail/math.hpp>
#include <poolguard/slab.hpp>
#include <string>

#include "constants.hpp"
#include "guard/poison.hpp"
#include "guard/registry.hpp"
#include "guard/report.hpp"
#include "guard/stack.hpp"

namespace poolguard {

Slab::Slab(const SlabOptions& options)
    : upstream_(options.upstream != nullptr ? options.upstream : &heap_upstream()),
      name_(options.name != nullptr ? options.name : "slab"),
      redzone_(detail::effective_redzone(options.redzone))
#if POOLGUARD_CHECKED
      ,
      owner_id_(
          detail::Registry::instance().register_owner("slab", name_))  // owner of large blocks only
#endif
{
  pools_.reserve(kClassCount);
  for (const std::size_t size : kClassSizes) {
    PoolOptions po;
    po.block_size = size;
    po.blocks_per_chunk = options.blocks_per_chunk;
    po.upstream = upstream_;
    po.quarantine_bytes = options.quarantine_bytes / kClassCount;
    po.redzone = options.redzone;
    po.sample_every = options.sample_every;
    po.hardened = options.hardened;
    po.track_sites = options.track_sites;
    const std::string n = name_ + "/" + std::to_string(size);
    po.name = n.c_str();  // Pool copies it
    pools_.push_back(std::make_unique<Pool>(po));
  }
  detail::install_asan_hook();
  detail::vg_create_pool(this);
}

Slab::~Slab() {
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  if (live_large_ > 0) {
    reg.report_leaks(owner_id_);
  }
  reg.unregister_owner(owner_id_);
#endif
  detail::vg_destroy_pool(this);
  // pools_ are destroyed afterwards by unique_ptr and report their own leaks
}

std::size_t Slab::class_index(std::size_t size, std::size_t align) noexcept {
  if (align > kMaxAlign) {
    return kClassCount;
  }
  const std::size_t s = std::max<std::size_t>(size, 1);
  if (s > kMaxSmall) {
    return kClassCount;
  }
  const auto* it = std::find_if(std::begin(kClassSizes), std::end(kClassSizes),
                                [s](std::size_t c) { return c >= s; });
  return static_cast<std::size_t>(it - std::begin(kClassSizes));  // kClassCount if none fits
}

void* Slab::try_allocate(std::size_t size, std::size_t align) noexcept {
  return allocate_from(size, align, POOLGUARD_CALLER());
}

// The algorithm of try_allocate.
void* Slab::allocate_from(std::size_t size, std::size_t align, const void* caller) noexcept {
  const std::size_t i = class_index(size, align);
  if (i < kClassCount) {
    return pools_[i]->allocate_from(size, align, caller);
  }
  return large_allocate(size, align, caller);
}

void* Slab::allocate(std::size_t size, std::size_t align) {
  void* p = allocate_from(size, align, POOLGUARD_CALLER());
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}

void* Slab::large_allocate(std::size_t size, std::size_t align, const void* caller) noexcept {
  if (align == 0 || !detail::is_pow2(align) || align > kMaxArenaAlign) {
    return nullptr;
  }
  const std::size_t s = std::max<std::size_t>(size, 1);
  const std::size_t a = std::max(align, kMaxAlign);
#if POOLGUARD_CHECKED
  std::size_t lead = 0;
  std::size_t body = 0;
  if (!detail::align_up(redzone_, a, &lead) || !detail::align_up(s, detail::kRedzoneAlign, &body) ||
      detail::add_overflows(lead, body) || detail::add_overflows(lead + body, redzone_)) {
    return nullptr;
  }
  const std::size_t total = lead + body + redzone_;
  auto* mem = static_cast<unsigned char*>(upstream_->allocate_chunk(total, a));
  if (mem == nullptr) {
    return nullptr;
  }
  detail::poison(mem, total);
  detail::vg_noaccess(mem, total);
  unsigned char* p = mem + lead;
  detail::unpoison(p, s);
  detail::vg_pool_alloc(this, p, s);
  detail::Registry::instance().on_alloc(owner_id_, p, s, total - lead - s, caller);
  ++live_large_;
  return p;
#else
  (void)caller;
  void* mem = upstream_->allocate_chunk(s, a);
  if (mem != nullptr) ++live_large_;
  return mem;
#endif
}

void Slab::deallocate(void* p, std::size_t size, std::size_t align) noexcept {
  const void* caller = POOLGUARD_CALLER();
  if (p == nullptr) {
    return;
  }
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  const std::size_t s = std::max<std::size_t>(size, 1);
  if (reg.check_size(p, s) == detail::FreeVerdict::kSizeMismatch) {
    reg.fail_free(detail::FreeVerdict::kSizeMismatch, 0, p, s, caller);
  }
#endif
  const std::size_t i = class_index(size, align);
  if (i < kClassCount) {
    pools_[i]->deallocate_from(p, size, caller);
    return;
  }
  large_deallocate(p, size, align, caller);
}

void Slab::large_deallocate(void* p, std::size_t size, std::size_t align,
                            const void* caller) noexcept {
  const std::size_t s = std::max<std::size_t>(size, 1);
  const std::size_t a = std::max(align, kMaxAlign);
#if POOLGUARD_CHECKED
  detail::Registry& reg = detail::Registry::instance();
  const detail::FreeVerdict v = reg.check_free(owner_id_, p, s);
  if (v != detail::FreeVerdict::kOk) {
    reg.fail_free(v, owner_id_, p, s, caller);
  }
  std::size_t lead = 0;
  std::size_t body = 0;
  (void)detail::align_up(redzone_, a,
                         &lead);  // cannot overflow: the same sums succeeded at allocation
  (void)detail::align_up(s, detail::kRedzoneAlign, &body);
  const std::size_t total = lead + body + redzone_;
  unsigned char* mem = static_cast<unsigned char*>(p) - lead;
  reg.forget_range(p, s);  // memory goes back to the heap; ASan itself guards it from now on
  detail::vg_pool_free(this, p);
  detail::unpoison(mem, total);
  detail::vg_undefined(mem, total);
  upstream_->deallocate_chunk(mem, total, a);
#else
  (void)caller;
  upstream_->deallocate_chunk(p, s, a);
#endif
  --live_large_;
}

const char* Slab::name() const noexcept { return name_.c_str(); }
std::size_t Slab::live_large() const noexcept { return live_large_; }

}  // namespace poolguard
