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
