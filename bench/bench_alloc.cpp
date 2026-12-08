// Every benchmark does the same work per iteration: allocate a batch of 1000 blocks, then free
// them in a fixed shuffled order (shuffled once, before timing, with std::mt19937 seeded with 42).
#include <benchmark/benchmark.h>

#include <algorithm>
#include <cstdlib>
#include <list>
#include <memory_resource>
#include <new>
#include <numeric>
#include <poolguard/arena.hpp>
#include <poolguard/field.hpp>
#include <poolguard/pmr_resource.hpp>
#include <poolguard/pool.hpp>
#include <poolguard/slab.hpp>
#include <poolguard/std_allocator.hpp>
#include <random>
#include <vector>

#include "zoo/naive_pool.hpp"

namespace pg = poolguard;

namespace {

constexpr std::size_t kBatch = 1000;
constexpr std::int64_t kItemsPerIteration = 2000;

const std::vector<std::size_t>& free_order() {
  static const std::vector<std::size_t> order = [] {
    std::vector<std::size_t> v(kBatch);
    std::iota(v.begin(), v.end(), std::size_t{0});
    std::mt19937 rng(42);
    std::shuffle(v.begin(), v.end(), rng);
    return v;
  }();
  return order;
}

const std::vector<std::size_t>& mixed_sizes() {  // random sizes 16..512, fixed seed
  static const std::vector<std::size_t> sizes = [] {
    std::vector<std::size_t> v(kBatch);
    std::mt19937 rng(42);
    std::uniform_int_distribution<std::size_t> dist(16, 512);
    for (std::size_t& s : v) s = dist(rng);
    return v;
  }();
  return sizes;
}

// The shared harness: alloc(i) returns block i; release(p, i) frees it.
template <class AllocFn, class FreeFn>
void batch(benchmark::State& state, AllocFn alloc, FreeFn release) {
  std::vector<void*> ptrs(kBatch);
  const std::vector<std::size_t>& order = free_order();
  for (auto _ : state) {
    for (std::size_t i = 0; i < kBatch; ++i) {
      ptrs[i] = alloc(i);
      benchmark::DoNotOptimize(ptrs[i]);
    }
    for (const std::size_t i : order) release(ptrs[i], i);
  }
  state.SetItemsProcessed(state.iterations() * kItemsPerIteration);
}

std::size_t arg_size(const benchmark::State& state) {
  return static_cast<std::size_t>(state.range(0));
}

pg::PoolOptions pool_opts(std::size_t size, std::size_t sample_every = 0) {
  pg::PoolOptions o;
  o.block_size = size;
  o.blocks_per_chunk = kBatch;
  o.sample_every = sample_every;
  o.hardened = false;  // BM_Pool stays unhardened even when built with -DPOOLGUARD_HARDENED=ON
  return o;
}

void BM_Malloc(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  batch(
      state, [n](std::size_t) { return std::malloc(n); },
      [](void* p, std::size_t) { std::free(p); });
}

void BM_NewDelete(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  batch(
      state, [n](std::size_t) { return ::operator new(n); },
      [](void* p, std::size_t) { ::operator delete(p); });  // unsized: Clang < 19
}

void BM_NaivePool(benchmark::State& state) {
  NaivePool pool(arg_size(state), kBatch);
  batch(
      state, [&pool](std::size_t) { return pool.allocate(); },
      [&pool](void* p, std::size_t) { pool.deallocate(p); });
}

void BM_Pool(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  pg::Pool pool(pool_opts(n));
  batch(
      state, [&](std::size_t) { return pool.allocate(n); },
      [&](void* p, std::size_t) { pool.deallocate(p, n); });
}

void BM_PoolHardened(benchmark::State& state) {  // same work as BM_Pool, hardened = true
  const std::size_t n = arg_size(state);
  pg::PoolOptions o = pool_opts(n);
  o.hardened = true;
  pg::Pool pool(o);
  batch(
      state, [&](std::size_t) { return pool.allocate(n); },
      [&](void* p, std::size_t) { pool.deallocate(p, n); });
}

void BM_PoolHardenedSites(benchmark::State& state) {  // BM_PoolHardened plus track_sites (M13)
  const std::size_t n = arg_size(state);
  pg::PoolOptions o = pool_opts(n);
  o.hardened = true;
  o.track_sites = true;
  pg::Pool pool(o);
  batch(
      state, [&](std::size_t) { return pool.allocate(n); },
      [&](void* p, std::size_t) { pool.deallocate(p, n); });
}

void BM_PoolSampled(benchmark::State& state) {  // field mode on, about 1 in 5000 guarded
  const std::size_t n = arg_size(state);
  pg::Pool pool(pool_opts(n, 5000));
  batch(
      state, [&](std::size_t) { return pool.allocate(n); },
      [&](void* p, std::size_t) { pool.deallocate(p, n); });
}

void BM_PoolViaPmr(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  pg::Pool pool(pool_opts(n));
  pg::PmrResource<pg::Pool> resource(pool);
  std::pmr::memory_resource& mr = resource;
  batch(
      state, [&](std::size_t) { return mr.allocate(n, alignof(std::max_align_t)); },
      [&](void* p, std::size_t) { mr.deallocate(p, n, alignof(std::max_align_t)); });
}

void BM_PmrUnsyncPool(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  std::pmr::unsynchronized_pool_resource mr;
  batch(
      state, [&](std::size_t) { return mr.allocate(n, alignof(std::max_align_t)); },
      [&](void* p, std::size_t) { mr.deallocate(p, n, alignof(std::max_align_t)); });
}

void BM_Slab(benchmark::State& state) {
  const std::vector<std::size_t>& sizes = mixed_sizes();
  pg::Slab slab;
  batch(
      state, [&](std::size_t i) { return slab.allocate(sizes[i]); },
      [&](void* p, std::size_t i) { slab.deallocate(p, sizes[i]); });
}

void BM_PmrUnsyncPoolMixed(benchmark::State& state) {
  const std::vector<std::size_t>& sizes = mixed_sizes();
  std::pmr::unsynchronized_pool_resource mr;
  batch(
      state, [&](std::size_t i) { return mr.allocate(sizes[i], alignof(std::max_align_t)); },
      [&](void* p, std::size_t i) { mr.deallocate(p, sizes[i], alignof(std::max_align_t)); });
}

void BM_Arena(benchmark::State& state) {  // allocate 1000, then reset() (no individual frees)
  const std::size_t n = arg_size(state);
  pg::Arena arena;
  for (auto _ : state) {
    for (std::size_t i = 0; i < kBatch; ++i) benchmark::DoNotOptimize(arena.allocate(n));
    arena.reset();
  }
  state.SetItemsProcessed(state.iterations() * kItemsPerIteration);
}

void BM_PmrMonotonic(benchmark::State& state) {
  const std::size_t n = arg_size(state);
  std::pmr::monotonic_buffer_resource mr;
  for (auto _ : state) {
    for (std::size_t i = 0; i < kBatch; ++i)
      benchmark::DoNotOptimize(mr.allocate(n, alignof(std::max_align_t)));
    mr.release();
  }
  state.SetItemsProcessed(state.iterations() * kItemsPerIteration);
}

template <class List>
void list_work(benchmark::State& state, List& l) {
  for (auto _ : state) {
    for (int i = 0; i < static_cast<int>(kBatch); ++i) l.push_back(i);
    for (std::size_t i = 0; i < kBatch; ++i) l.pop_front();
    benchmark::ClobberMemory();
  }
  state.SetItemsProcessed(state.iterations() * kItemsPerIteration);
}

void BM_ListStd(benchmark::State& state) {
  std::list<int> l;
  list_work(state, l);
}

void BM_ListPool(benchmark::State& state) {
  pg::Pool pool(pool_opts(64));
  using Alloc = pg::StdAllocator<int, pg::Pool>;
  std::list<int, Alloc> l{Alloc(pool)};
  list_work(state, l);
}

}  // namespace

BENCHMARK(BM_Malloc)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_NewDelete)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_NaivePool)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_Pool)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PoolHardened)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PoolHardenedSites)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PoolSampled)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PoolViaPmr)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PmrUnsyncPool)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_Slab);
BENCHMARK(BM_PmrUnsyncPoolMixed);
BENCHMARK(BM_Arena)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_PmrMonotonic)->Arg(32)->Arg(64)->Arg(256);
BENCHMARK(BM_ListStd);
BENCHMARK(BM_ListPool);

// Field mode is enabled for the whole run, so BM_Pool also pays the field_owns() check on every
// free (the "compiled in, sample_every = 0" case the 5% rule is about).
int main(int argc, char** argv) {
  (void)pg::enable_field_mode();
  benchmark::Initialize(&argc, argv);
  if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 1;
  benchmark::RunSpecifiedBenchmarks();
  benchmark::Shutdown();
  return 0;
}
