# poolguard verification report

2026-12-04 09:50:54Z · Linux x86_64 · full run · 17 min

**28 passed, 0 failed, 0 skipped.**

| Status | Stage | Detail |
|---|---|---|
| PASS | `format` | clang-format clean |
| PASS | `no-cxx20` | no forbidden C++20 feature in the sources |
| PASS | `gcc-debug` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `gcc-asan` | 100% tests passed, 0 tests failed out of 115; 26 preset-specific skips |
| PASS | `gcc-release` | 100% tests passed, 0 tests failed out of 111; 19 preset-specific skips |
| PASS | `gcc-hardened` | 100% tests passed, 0 tests failed out of 111; 19 preset-specific skips |
| PASS | `gcc-tsan` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `gcc-valgrind` | 100% tests passed, 0 tests failed out of 121; 10 preset-specific skips |
| PASS | `clang-debug` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `clang-asan` | 100% tests passed, 0 tests failed out of 115; 26 preset-specific skips |
| PASS | `clang-release` | 100% tests passed, 0 tests failed out of 111; 19 preset-specific skips |
| PASS | `clang-hardened` | 100% tests passed, 0 tests failed out of 111; 19 preset-specific skips |
| PASS | `clang-tsan` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `clang-tidy` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `oldest-gcc-11` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `oldest-clang-14` | 100% tests passed, 0 tests failed out of 106; 10 preset-specific skips |
| PASS | `arm64-debug` | 100% tests passed, 0 tests failed out of 105; 10 preset-specific skips |
| PASS | `arm64-hardened` | 100% tests passed, 0 tests failed out of 110; 19 preset-specific skips |
| PASS | `demo-field-off` | exit 0, output as expected |
| PASS | `demo-field-on` | exit 139, output as expected |
| PASS | `demo-hardened-off` | exit 0, output as expected |
| PASS | `demo-hardened-on` | exit 132, output as expected |
| PASS | `demo-asan-zoo` | exit 1, output as expected |
| PASS | `c-header-c11` | poolguard.h compiles as C11 -Wall -Wextra -Wpedantic -Werror |
| PASS | `c-symbols` | 12 unmangled pg_* symbols |
| PASS | `odr-compile-guard` | ASan config.hpp without -fsanitize=address stops with #error |
| PASS | `odr-link-guard` | checked headers + release library fail to link |
| PASS | `benchmark` | ran; numbers in REPORT.md (performance targets are reported, not gated) |

## Benchmark

Release, GCC, median of 5, ns per operation; 4 CPUs @ 2100 MHz, 2026-12-04T09:48:43+00:00

| Benchmark | 32 B | 64 B | 256 B |
|---|---:|---:|---:|
| `BM_Malloc` | 6.31 | 6.95 | 14.20 |
| `BM_NewDelete` | 7.62 | 7.97 | 16.26 |
| `BM_NaivePool` | 1.00 | 1.02 | 1.02 |
| `BM_Pool` | 2.89 | 2.94 | 3.26 |
| `BM_PoolHardened` | 6.21 | 7.62 | 7.22 |
| `BM_PoolSampled` | 4.40 | 4.11 | 4.00 |
| `BM_PoolViaPmr` | 3.16 | 3.42 | 3.12 |
| `BM_PmrUnsyncPool` | 12.59 | 11.40 | 10.77 |
| `BM_Arena` | 1.40 | 1.66 | 1.57 |
| `BM_PmrMonotonic` | 0.87 | 0.97 | 1.01 |
| `BM_Slab` | 6.44 | | |
| `BM_PmrUnsyncPoolMixed` | 18.56 | | |
| `BM_ListStd` | 11.01 | | |
| `BM_ListPool` | 5.91 | | |

* 32 B: Pool/NaivePool = 2.89x (spec target <= 1.05x); PoolHardened - Pool = +3.32 ns/op (2.15x); PoolSampled/Pool = 1.52x (spec target <= 1.10x)
* 64 B: Pool/NaivePool = 2.88x (spec target <= 1.05x); PoolHardened - Pool = +4.67 ns/op (2.59x); PoolSampled/Pool = 1.39x (spec target <= 1.10x)
* 256 B: Pool/NaivePool = 3.20x (spec target <= 1.05x); PoolHardened - Pool = +3.96 ns/op (2.22x); PoolSampled/Pool = 1.23x (spec target <= 1.10x)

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
poolguard field: use-after-free at 0x7f080e299008 (8 bytes into a 24-byte block from pool 'orders')
  allocated at:
    #0 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(_Z10make_orderRN9poolguard4PoolElll+0x29)[0x55d4ae9a3299]
    #1 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(main+0xff)[0x55d4ae9a2f0f]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f080e02a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f080e02a28b]
    #4 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(_start+0x25)[0x55d4ae9a31a5]
  freed at:
    #0 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x55d4ae9a32c7]
    #1 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(main+0x10d)[0x55d4ae9a2f1d]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f080e02a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f080e02a28b]
    #4 /home/user/Stock-research/poolguard/build/verify/gcc-release/examples/field_demo(_start+0x25)[0x55d4ae9a31a5]
poolguard field: the process will now crash with SIGSEGV as usual
(exit status 139)
```

### demo-hardened-off
```
$ gcc-release/examples/hardened_demo off
hardened: off
allocated a = 0x55ad28744c40, b = 0x55ad28744c80
freed a
freed a again (the bug)
next two allocations: 0x55ad28744c40 and 0x55ad28744c40  -> the same block: one block, two owners
(exit status 0)
```

### demo-hardened-on
```
$ gcc-release/examples/hardened_demo on
hardened: on
allocated a = 0x55cd3e7b9c80, b = 0x55cd3e7b9cc0
freed a
poolguard hardened: double free of 0x55cd3e7b9c80 in pool 'orders'
(exit status 132)
```

### demo-asan-zoo
```
$ zoo_uaf
=================================================================
==32728==ERROR: AddressSanitizer: use-after-poison on address 0x52b000000220 at pc 0x55e54ac45628 bp 0x7fffab7dfd20 sp 0x7fffab7dfd10
WRITE of size 1 at 0x52b000000220 thread T0
    #0 0x55e54ac45627 in main /home/user/Stock-research/poolguard/build/verify/zoo_uaf.cpp:9
    #1 0x7f88a162a1c9 in __libc_start_call_main ../sysdeps/nptl/libc_start_call_main.h:58
    #2 0x7f88a162a28a in __libc_start_main_impl ../csu/libc-start.c:360
    #3 0x55e54ac45104 in _start (/home/user/Stock-research/poolguard/build/verify/zoo_uaf+0xa1104) (BuildId: 5331be3c3d0831ab818d2857ea59d9e5817c99bb)

0x52b000000220 is located 32 bytes inside of 24576-byte region [0x52b000000200,0x52b000006200)
allocated by thread T0 here:
    #0 0x7f88a26fee08 in operator new(unsigned long, std::align_val_t, std::nothrow_t const&) ../../../../src/libsanitizer/asan/asan_new_delete.cpp:113
    #1 0x55e54ac9abd3 in allocate_chunk /home/user/Stock-research/poolguard/src/upstream.cpp:14
    #2 0x55e54ac4a00a in poolguard::Pool::add_chunk() /home/user/Stock-research/poolguard/src/pool.cpp:143
    #3 0x55e54ac4b22b in poolguard::Pool::allocate_from(unsigned long, unsigned long, void const*) /home/user/Stock-research/poolguard/src/pool.cpp:197
    #4 0x55e54ac4aa3b in poolguard::Pool::allocate(unsigned long, unsigned long) /home/user/Stock-research/poolguard/src/pool.cpp:168
    #5 0x55e54ac45216 in make_order(poolguard::Pool&) /home/user/Stock-research/poolguard/build/verify/zoo_uaf.cpp:2
    #6 0x55e54ac45586 in main /home/user/Stock-research/poolguard/build/verify/zoo_uaf.cpp:7
    #7 0x7f88a162a1c9 in __libc_start_call_main ../sysdeps/nptl/libc_start_call_main.h:58
    #8 0x7f88a162a28a in __libc_start_main_impl ../csu/libc-start.c:360
    #9 0x55e54ac45104 in _start (/home/user/Stock-research/poolguard/build/verify/zoo_uaf+0xa1104) (BuildId: 5331be3c3d0831ab818d2857ea59d9e5817c99bb)

SUMMARY: AddressSanitizer: use-after-poison /home/user/Stock-research/poolguard/build/verify/zoo_uaf.cpp:9 in main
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
    #0 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(_Z10make_orderRN9poolguard4PoolE+0x4e)[0x55e54ac45217]
    #1 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(main+0x315)[0x55e54ac45587]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f88a162a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f88a162a28b]
    #4 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(_start+0x25)[0x55e54ac45105]
  freed at:
    #0 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(_Z12cancel_orderRN9poolguard4PoolEPc+0x56)[0x55e54ac4526f]
    #1 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(main+0x335)[0x55e54ac455a7]
    #2 /lib/x86_64-linux-gnu/libc.so.6(+0x2a1ca)[0x7f88a162a1ca]
    #3 /lib/x86_64-linux-gnu/libc.so.6(__libc_start_main+0x8b)[0x7f88a162a28b]
    #4 /home/user/Stock-research/poolguard/build/verify/zoo_uaf(_start+0x25)[0x55e54ac45105]
==32728==ABORTING
(exit status 1)
```

