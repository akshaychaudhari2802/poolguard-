# poolguard

Fast C++17 memory pools that AddressSanitizer can still see inside.

Pools hide memory bugs: they take one big chunk from `malloc` and hand out pieces themselves, so
ASan only sees "memory inside a live block" when code keeps using a piece after giving it back.
poolguard's pools tell ASan exactly which bytes are in use and add a report naming **which pool,
which block, where it was allocated and where it was freed**. In release builds the checks are not
compiled at all — except **field mode**, a sampled guard-page detector (the GWP-ASan idea, moved
inside the pool) that catches use-after-free in production binaries.

Every project re-solves this by hand for its own pool:
[Bitcoin Core](https://github.com/bitcoin/bitcoin/pull/31166) (2025, manual poisoning of its pool
resource),
[Apache Qpid Dispatch](https://github.com/apache/qpid-dispatch/blob/main/src/alloc_pool.c)
(ASan poisoning in its C allocation pool),
[Mozilla SpiderMonkey](https://searchfox.org/mozilla-central/source/js/src/ds/LifoAlloc.h)
(`LifoAlloc` poisons with `MOZ_MAKE_MEM_NOACCESS`) and
[WebKit](https://github.com/WebKit/WebKit/blob/main/Source/WTF/wtf/Bag.h) (ASan annotations
across its allocators). poolguard solves it once.

## The bug zoo: what a report looks like

Planted bugs (`tests/zoo/`) — use after free, double free, overflow into the redzone, arena use
after `reset()`, size mismatch, foreign pointer. With poolguard in an ASan build every one stops
with a report. The same use-after-free on a plain 30-line pool (`Zoo.NaiveMisses`) exits 0.

```
==3895==ERROR: AddressSanitizer: use-after-poison on address 0x52b000000220 ...
WRITE of size 1 at 0x52b000000220 thread T0
    #0 0x558a780b25ea in main uaf.cpp:9
    ...
poolguard: address 0x52b000000220 is inside block [0x52b000000210, +48) of pool 'orders' (state: freed)
  allocated at:
    #0 ./uaf(_Z10make_orderRN9poolguard4PoolE+0x4e)[0x5644a571f24e]
    #1 ./uaf(main+0x2d8)[0x5644a571f54a]
  freed at:
    #0 ./uaf(_Z12cancel_orderRN9poolguard4PoolEPc+0x56)[0x5644a571f2b6]
    #1 ./uaf(main+0x2f8)[0x5644a571f56a]
```

Misuse caught without ASan (any checked build), reported through a replaceable sink, then abort:

```
poolguard: double free of 0x561d36982c90 (size 40) in pool 'orders'
  allocated at:
    #0 main+0xc1 [./df]
  first freed at:
    #0 main+0xe8 [./df]
  freed again at:
    #0 main+0x108 [./df]
```

plus `pointer 0x… was not allocated by pool 'b'  it belongs to pool 'a'`,
`size mismatch freeing 0x…: allocated 24 bytes, freed with 200`, and a leak list when a pool is
destroyed with live blocks. Link with `-rdynamic` so stacks show function names.

## Real-time mode

For teams that may not touch the heap after start-up (automotive, industrial, medical):

```cpp
alignas(64) static unsigned char buffer[1 << 20];
poolguard::BufferUpstream up(buffer, sizeof buffer);
poolguard::Pool pool(poolguard::realtime_pool_options(64, 4096, up));
// From here on: no upstream calls, no global heap use (fast mode), O(1) allocate and deallocate.
```

| Guarantee | Why it holds | Test |
|---|---|---|
| No upstream call after the constructor | `preallocate` + `max_chunks = 1` | `Realtime.NoUpstreamAfterInit` (`CountingUpstream::lock()` aborts on any call) |
| No global heap use after the constructor (fast mode) | the free stack is reserved in the constructor | `RealtimeNoHeap.Loop` replaces all 8 `operator new` forms; 100 000 cycles, count unchanged |
| O(1) allocate and deallocate | one `pop_back` / `push_back` on a reserved vector | code review; benchmark is flat |
| Clean failure when full | `try_allocate` returns `nullptr`, `allocate` throws `std::bad_alloc` | exhaust the pool |

**Checked builds still use the heap** for the history registry (stacks, records); the no-heap
guarantee is for fast builds. `realtime_pool_bytes(block, count)` says how big the buffer must be;
`realtime_arena_options` does the same for an Arena. Field mode never samples a real-time pool
(`mprotect` is a system call).

## Allocators

* **Pool** — fixed-size slots; free slots live in an external stack (never inside freed memory).
* **Arena** — bump allocation, everything freed by `reset()`; `deallocate` only poisons.
* **Slab** — 12 Pools (16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024 bytes); larger or
  over-aligned requests go to upstream.
* Upstreams: `heap_upstream()` (aligned `operator new`), `BufferUpstream` (a fixed buffer),
  `CountingUpstream` (test helper). All allocators are single-threaded; wrap in `Synchronized<>`.
