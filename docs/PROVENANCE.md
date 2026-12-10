# Call sites in hardened reports (`track_sites`)

**Problem.** A hardened pool stops at a double free with `double free of 0x… in pool 'orders'`.
The core dump shows the *second* free. The *first* free (the other half of the bug) and the
allocation are gone. glibc's own check has the same gap (`free(): double free detected in tcache
2`), and ASan, Valgrind and GWP-ASan either do not run in release builds or do not see inside a
pool. Goal: the release report names where the block was allocated and first freed, with no stack
unwinding.

**API.**
```cpp
struct PoolOptions { /* ... */ bool hardened = false; bool track_sites = false; };
struct ViolationInfo {
  Violation kind; const void* ptr; const char* pool_name;
  const void* alloc_site;       // the block's last allocate (double free, interior free)
  const void* first_free_site;  // the free before this one (double free)
  const void* freed_at;         // this bad free; non-null only when sites are tracked
};
```

**How it works.**
* `allocate`, `try_allocate` and `deallocate` read their own return address with
  `__builtin_return_address(0)`: the address in the user's function right after the call. No
  unwinding, no system call.
* A tracked pool keeps `sites_[slot] = {allocated, freed}`, two plain pointers per block (16
  bytes), in a vector outside the blocks, like the live bitmap. A stray write through a dangling
  pointer cannot erase them.
* Allocate stores the caller in `allocated`; a valid free stores it in `freed`.
* A bad free goes to the out-of-line `report()`, which copies the block's two sites and the
  current caller into a `ViolationInfo`. The built-in handler prints its usual line, then one line
  per site with `backtrace_symbols_fd`, which turns an address into `prog(function+offset)`.
* `allocate_from` handles only the common case; an empty free list goes to the `noinline`
  `allocate_slow`. So the common path makes no call, and `caller` never has to be kept in a saved
  register across one.

**Rules that hold.** (1) With tracking on, `sites_` has one entry per block; it grows only in
`add_chunk`, before the chunk's blocks are handed out. (2) A reported bad free writes nothing, so
in observe mode a later report still names the real first free. (3) With tracking off, `sites_`
is empty and the report is one line.

**Edge cases.** A reused block: the sites describe its latest lifetime. A block that was never
handed out, then freed: a double free with both sites unknown. An interior free: the sites of the
block it points into. A foreign free: no block, so only `freed_at`. A caller that ends with the
call to `deallocate` (a tail call): the site is one frame up. Through `StdAllocator`: the site is
inside the container code that called the allocator.

**Out of scope.** Full stacks in release builds (a `backtrace()` call costs about a microsecond).
Catching a stale free after the block was handed out again (needs delayed reuse). Function names
need `-rdynamic` (or run `addr2line` on the printed address).

**History.** The first version (M13) stored each site as a 32-bit distance from the pool's first
call site, 8 bytes per block instead of 16. M14 replaced that with plain pointers: half the code,
and no "unknown" case for code more than 2 GiB away.
