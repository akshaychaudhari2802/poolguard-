# Call-site provenance for hardened mode (M13)

**Problem.** A hardened release build stops at a double free with `double free of 0x… in pool
'orders'`. The core dump shows the *second* free; the *first* free (the other half of the bug) and
the allocation are gone. glibc's own check has the same gap (`free(): double free detected in
tcache 2`), and ASan, Valgrind and GWP-ASan either do not run in release or do not see inside a
pool. Goal: the release report names where the block was allocated and first freed, for 8 bytes
per block and no stack unwinding.

**API (additive).**
```cpp
struct PoolOptions { /* … */ bool track_sites = false; };  // hardened pools; 8 bytes per block
struct SlabOptions { /* … */ bool track_sites = false; };  // passed to every size-class pool
struct ViolationInfo {
  Violation kind; const void* ptr; const char* pool_name;  // unchanged
  const void* alloc_site = nullptr;       // the block's last allocate (double, interior free)
  const void* first_free_site = nullptr;  // the free before this one (double free)
  const void* freed_at = nullptr;         // this bad free; non-null only when sites are tracked
};
```
Internal: `detail::hardening_violate(const ViolationInfo&)` replaces the three-argument form.

**Algorithm.** Every public allocate/free already passes its return address (`POOLGUARD_CALLER()`)
down as `caller`. A tracked pool keeps `sites_[slot] = {alloc, free}`: two `int32_t` tags, outside
the blocks like the live bitmap. A tag is the signed distance of a call site from `site_base_`,
the first call site the pool saw; `INT32_MIN` means unknown. If |site − base| > 2³¹ − 1 (code in
another shared object far away), the tag is unknown. x86-64's default code model already assumes
one binary spans less than 2 GiB.
* allocate, before the live bit is set: `sites_[slot].alloc = tag(caller)`.
* valid free, after the bit is cleared: `sites_[slot].free = tag(caller)`.
* bad free: a cold helper fills the three fields from `sites_[slot]` and `caller`, then the handler
  runs and the pool traps (enforce) or drops the free (observe). After the existing line, the
  default handler prints one frame per site with `backtrace_symbols_fd` (no `malloc`), in the same
  format as field mode.
* Hot path (found while measuring, M13.5): `caller` must never live across a call, or the
  compiler keeps it in a callee-saved register and saves it on every allocation. So
  `allocate_from` handles only the common case and tail-calls a `noinline` `allocate_slow` for a
  sampled block or an empty free list. Recording the site before the bitmap update ends `caller`'s
  life before the variable shift, which needs `%cl` on x86-64.

**Invariants.** (1) Tracking on: `sites_.size() >= capacity_blocks()`; `sites_` grows only inside
`add_chunk`'s `try` block, next to the bitmap. (2) A free slot's `free` tag is the free that
cleared its bit, and `alloc` is the allocate before it. (3) A reported bad free never writes
`sites_`, so observe mode keeps the real first free. (4) Tracking off: `sites_` is never read or
written, memory is unchanged, and so is the one-line report.

**Thread safety.** No new shared state. `sites_` and `site_base_` belong to the pool and follow
its rule (one thread at a time, or `Synchronized<>`). The handler gets a `ViolationInfo` on the
stack. The global mode, handler and counter are the existing atomics.

**Failure behaviour.** If `sites_` cannot grow, `add_chunk` fails and allocation returns `nullptr`
or throws `std::bad_alloc`, as with the bitmap. `deallocate` stays `noexcept` and allocation-free.
Real-time pools reserve `sites_` in the constructor, so they make no heap calls afterwards. An
unknown site becomes `nullptr` and is printed as `(no stack available)`.

**Edge cases.** Reused slot: the tags show the latest lifetime. Never-allocated slot freed:
reported as a double free (as today), both tags unknown. Interior free: the containing block's
`alloc_site`. Foreign free: no slot, only `freed_at`. Tail call in the caller: the site is one
frame up, as with field mode's stacks. Through `StdAllocator`/`PmrResource`/the C API: the site is
the adapter's caller (one frame only). Field-sampled blocks, Slab large blocks, checked builds and
`hardened = false`: not tracked.

**Test plan** (fast builds; deterministic, no clocks or sleeps). Tag round trip at 0, ±1, ±(2³¹−1);
±2³¹ is unknown; bases near 0 and near `UINTPTR_MAX`. Default report names all three sites (death
test). The handler receives the right sites, named via `dladdr` (helper functions live in their own
translation unit, so nothing inlines or clones them). Latest lifetime wins. Observe keeps the
first free. Interior, foreign and never-allocated cases. Off means no sites. Slab passes the option
on. Many chunks. `RealtimeNoHeap.LoopHardenedSites`. New `BM_PoolHardenedSites`. Gate: Cachegrind
instructions per operation of every existing Pool benchmark within 3% of `main`.

**Size budget** (library lines, cloc; limit 281). `hardening.hpp` 5 · `pool.hpp` 10 ·
`slab.hpp`+`slab.cpp` 2 · `src/guard/sites.hpp` (new) 25 · `pool.cpp` 35 · `hardening.cpp` 25 →
about 100. Actual: +116 (`cloc include src`: 2,818 code lines on `main`, 2,934 after M13).

**Out of scope.** Full stacks in release (two `backtrace()` calls cost about 1.3 µs, DESIGN_LOG
M12). Catching a stale free after the block was reused (needs delayed reuse). Symbolising beyond
`backtrace_symbols_fd` (link with `-rdynamic`, or run `addr2line` on the address). Arena.
