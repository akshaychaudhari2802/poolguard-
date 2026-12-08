# poolguard verification report

2026-12-08 19:20:57Z · Linux x86_64 · full run · 17 min

**30 passed, 0 failed, 0 skipped.**

| Status | Stage | Detail |
|---|---|---|
| PASS | `format` | clang-format clean |
| PASS | `no-cxx20` | no forbidden C++20 feature in the sources |
| PASS | `gcc-debug` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `gcc-asan` | 100% tests passed, 0 tests failed out of 129; 37 preset-specific skips |
| PASS | `gcc-release` | 100% tests passed, 0 tests failed out of 128; 19 preset-specific skips |
| PASS | `gcc-hardened` | 100% tests passed, 0 tests failed out of 128; 19 preset-specific skips |
| PASS | `gcc-tsan` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `gcc-valgrind` | 100% tests passed, 0 tests failed out of 136; 21 preset-specific skips |
| PASS | `clang-debug` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `clang-asan` | 100% tests passed, 0 tests failed out of 129; 37 preset-specific skips |
| PASS | `clang-release` | 100% tests passed, 0 tests failed out of 128; 19 preset-specific skips |
| PASS | `clang-hardened` | 100% tests passed, 0 tests failed out of 128; 19 preset-specific skips |
| PASS | `clang-tsan` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `clang-tidy` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `oldest-gcc-11` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `oldest-clang-14` | 100% tests passed, 0 tests failed out of 120; 21 preset-specific skips |
| PASS | `arm64-debug` | 100% tests passed, 0 tests failed out of 119; 21 preset-specific skips |
| PASS | `arm64-hardened` | 100% tests passed, 0 tests failed out of 127; 19 preset-specific skips |
| PASS | `demo-field-off` | exit 0, output as expected |
| PASS | `demo-field-on` | exit 139, output as expected |
| PASS | `demo-hardened-off` | exit 0, output as expected |
| PASS | `demo-hardened-on` | exit 132, output as expected |
| PASS | `demo-provenance-before` | exit 132, output as expected |
| PASS | `demo-provenance-after` | exit 132, output as expected |
| PASS | `demo-asan-zoo` | exit 1, output as expected |
| PASS | `c-header-c11` | poolguard.h compiles as C11 -Wall -Wextra -Wpedantic -Werror |
| PASS | `c-symbols` | 12 unmangled pg_* symbols |
| PASS | `odr-compile-guard` | ASan config.hpp without -fsanitize=address stops with #error |
| PASS | `odr-link-guard` | checked headers + release library fail to link |
| PASS | `benchmark` | ran; numbers in REPORT.md (performance targets are reported, not gated) |

## Benchmark

Release, GCC, median of 5, ns per operation; 4 CPUs @ 2100 MHz, 2026-12-08T19:18:38+00:00

| Benchmark | 32 B | 64 B | 256 B |
|---|---:|---:|---:|
| `BM_Malloc` | 6.42 | 6.07 | 11.71 |
| `BM_NewDelete` | 7.24 | 7.04 | 14.23 |
| `BM_NaivePool` | 0.73 | 0.70 | 0.79 |
| `BM_Pool` | 1.90 | 2.15 | 1.85 |
| `BM_PoolHardened` | 4.93 | 4.93 | 5.09 |
| `BM_PoolHardenedSites` | 5.67 | 5.75 | 5.38 |
| `BM_PoolSampled` | 2.62 | 2.69 | 2.73 |
| `BM_PoolViaPmr` | 2.10 | 1.90 | 2.10 |
| `BM_PmrUnsyncPool` | 9.39 | 8.07 | 8.04 |
| `BM_Arena` | 1.34 | 1.32 | 1.34 |
| `BM_PmrMonotonic` | 0.68 | 0.79 | 0.87 |
| `BM_Slab` | 6.01 | | |
| `BM_PmrUnsyncPoolMixed` | 14.89 | | |
| `BM_ListStd` | 9.06 | | |
| `BM_ListPool` | 3.48 | | |

* 32 B: Pool/NaivePool = 2.59x (spec target <= 1.05x); PoolHardened - Pool = +3.03 ns/op (2.59x); PoolHardenedSites - PoolHardened = +0.75 ns/op; PoolSampled/Pool = 1.38x (spec target <= 1.10x)
* 64 B: Pool/NaivePool = 3.05x (spec target <= 1.05x); PoolHardened - Pool = +2.78 ns/op (2.29x); PoolHardenedSites - PoolHardened = +0.82 ns/op; PoolSampled/Pool = 1.25x (spec target <= 1.10x)
* 256 B: Pool/NaivePool = 2.33x (spec target <= 1.05x); PoolHardened - Pool = +3.24 ns/op (2.75x); PoolHardenedSites - PoolHardened = +0.30 ns/op; PoolSampled/Pool = 1.47x (spec target <= 1.10x)

## Demo outputs

### demo-field-off
```
$ gcc-release/examples/field_demo 0
open notional = 119800 cents (expected 169300) -- WRONG: silent corruption
(exit status 0)
```

### demo-field-on
```
$ gcc-release/examples/field_demo 1
poolguard field: use-after-free at 0x7fc235b7f008 (8 bytes into a 24-byte block from pool 'orders')
  allocated at:
    #0 build/verify/gcc-release/examples/field_demo(_Z10make_orderRN9poolguard4PoolElll+0x29)[0x560ae0a4a209]
    #1 build/verify/gcc-release/examples/field_demo(main+0x101)[0x560ae0a49e81]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7fc23582a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7fc23582a28b]
    #4 build/verify/gcc-release/examples/field_demo(_start+0x25)[0x560ae0a4a115]
  freed at:
    #0 build/verify/gcc-release/examples/field_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x560ae0a4a237]
    #1 build/verify/gcc-release/examples/field_demo(main+0x10f)[0x560ae0a49e8f]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7fc23582a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7fc23582a28b]
    #4 build/verify/gcc-release/examples/field_demo(_start+0x25)[0x560ae0a4a115]
poolguard field: the process will now crash with SIGSEGV as usual
(exit status 139)
```

### demo-hardened-off
```
$ gcc-release/examples/hardened_demo off
hardened: off
allocated a = 0x55a669597c40, b = 0x55a669597c80
freed a
freed a again (the bug)
next two allocations: 0x55a669597c40 and 0x55a669597c40  -> the same block: one block, two owners
(exit status 0)
```

### demo-hardened-on
```
$ gcc-release/examples/hardened_demo on
hardened: on
allocated a = 0x55c96bd52c80, b = 0x55c96bd52cc0
freed a
poolguard hardened: double free of 0x55c96bd52c80 in pool 'orders'
(exit status 132)
```

### demo-provenance-before
```
$ gcc-release/examples/provenance_demo before
track_sites: off
order 42 at 0x55774cc29c80
cancelled order 42
poolguard hardened: double free of 0x55774cc29c80 in pool 'orders'
(exit status 132)
```

### demo-provenance-after
```
$ gcc-release/examples/provenance_demo after
track_sites: on
order 42 at 0x5559f5f9d480
cancelled order 42
poolguard hardened: double free of 0x5559f5f9d480 in pool 'orders'
  allocated at:
    #0 build/verify/gcc-release/examples/provenance_demo(_Z10make_orderRN9poolguard4PoolEl+0x17)[0x5559c4c04197]
  first freed at:
    #0 build/verify/gcc-release/examples/provenance_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x5559c4c041c7]
  freed again at:
    #0 build/verify/gcc-release/examples/provenance_demo(_Z12expire_orderRN9poolguard4PoolEP5Order+0x17)[0x5559c4c041e7]
(exit status 132)
```

### demo-asan-zoo
```
$ zoo_uaf
=================================================================
==14332==ERROR: AddressSanitizer: use-after-poison on address 0x52b000000220 at pc 0x5624648dc66a bp 0x7ffc2cfc2f60 sp 0x7ffc2cfc2f50
WRITE of size 1 at 0x52b000000220 thread T0
    #0 0x5624648dc669 in main build/verify/zoo_uaf.cpp:9
    #1 0x7f8f9622a1c9 in __libc_start_call_main ../sysdeps/nptl/libc_start_call_main.h:58
    #2 0x7f8f9622a28a in __libc_start_main_impl ../csu/libc-start.c:360
    #3 0x5624648dc104 in _start (build/verify/zoo_uaf+0xaf104) (BuildId: fe9347f355abf1b0716062f903e574d485d2af8f)

0x52b000000220 is located 32 bytes inside of 24576-byte region [0x52b000000200,0x52b000006200)
allocated by thread T0 here:
    #0 0x7f8f972fee08 in operator new(unsigned long, std::align_val_t, std::nothrow_t const&) ../../../../src/libsanitizer/asan/asan_new_delete.cpp:113
    #1 0x5624649394d1 in allocate_chunk src/upstream.cpp:14
    #2 0x5624648e1953 in poolguard::Pool::add_chunk() src/pool.cpp:157
    #3 0x5624648e2c51 in poolguard::Pool::allocate_slow(unsigned long, void const*, bool) src/pool.cpp:221
    #4 0x5624648e27d6 in poolguard::Pool::allocate_from(unsigned long, unsigned long, void const*) src/pool.cpp:206
    #5 0x5624648e239d in poolguard::Pool::allocate(unsigned long, unsigned long) src/pool.cpp:182
    #6 0x5624648dc216 in make_order(poolguard::Pool&) build/verify/zoo_uaf.cpp:2
    #7 0x5624648dc5c8 in main build/verify/zoo_uaf.cpp:7
    #8 0x7f8f9622a1c9 in __libc_start_call_main ../sysdeps/nptl/libc_start_call_main.h:58
    #9 0x7f8f9622a28a in __libc_start_main_impl ../csu/libc-start.c:360
    #10 0x5624648dc104 in _start (build/verify/zoo_uaf+0xaf104) (BuildId: fe9347f355abf1b0716062f903e574d485d2af8f)

SUMMARY: AddressSanitizer: use-after-poison build/verify/zoo_uaf.cpp:9 in main
Shadow bytes around the buggy address:
  0x52afffffff80: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  0x52b000000000: fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa
  0x52b000000080: fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa
  0x52b000000100: fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa
  0x52b000000180: fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa fa
=>0x52b000000200: f7 f7 f7 f7[f7]f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
  0x52b000000280: f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
  0x52b000000300: f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
  0x52b000000380: f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
  0x52b000000400: f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
  0x52b000000480: f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7 f7
Shadow byte legend (one shadow byte represents 8 application bytes):
  Addressable:           00
  Partially addressable: 01 02 03 04 05 06 07 
  Heap left redzone:       fa
  Freed heap region:       fd
  Stack left redzone:      f1
  Stack mid redzone:       f2
  Stack right redzone:     f3
  Stack after return:      f5
  Stack use after scope:   f8
  Global redzone:          f9
  Global init order:       f6
  Poisoned by user:        f7
  Container overflow:      fc
  Array cookie:            ac
  Intra object redzone:    bb
  ASan internal:           fe
  Left alloca redzone:     ca
  Right alloca redzone:    cb
poolguard: address 0x52b000000220 is inside block [0x52b000000210, +48) of pool 'orders' (state: freed)
  allocated at:
    #0 build/verify/zoo_uaf(_Z10make_orderRN9poolguard4PoolE+0x4e)[0x5624648dc217]
    #1 build/verify/zoo_uaf(main+0x357)[0x5624648dc5c9]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f8f9622a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f8f9622a28b]
    #4 build/verify/zoo_uaf(_start+0x25)[0x5624648dc105]
  freed at:
    #0 build/verify/zoo_uaf(_Z12cancel_orderRN9poolguard4PoolEPc+0x56)[0x5624648dc26f]
    #1 build/verify/zoo_uaf(main+0x377)[0x5624648dc5e9]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f8f9622a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f8f9622a28b]
    #4 build/verify/zoo_uaf(_start+0x25)[0x5624648dc105]
==14332==ABORTING
(exit status 1)
```

