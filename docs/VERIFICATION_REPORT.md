# poolguard verification report

2026-12-10 15:24:37Z · Linux x86_64 · full run · 4 min

**19 passed, 0 failed, 0 skipped.**

| Result | Stage | Detail |
|---|---|---|
| PASS | `format` | clang-format clean |
| PASS | `gcc-debug` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `gcc-asan` | 100% tests passed, 0 tests failed out of 45 |
| PASS | `gcc-release` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `gcc-tsan` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `clang-debug` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `clang-asan` | 100% tests passed, 0 tests failed out of 45 |
| PASS | `clang-release` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `clang-tsan` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `clang-tidy` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `oldest-gcc` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `oldest-clang` | 100% tests passed, 0 tests failed out of 42 |
| PASS | `arm64-debug` | 100% tests passed, 0 tests failed out of 41 |
| PASS | `arm64-release` | 100% tests passed, 0 tests failed out of 41 |
| PASS | `demo-hardened-off` | exit 0, output as expected |
| PASS | `demo-hardened-on` | exit 132, output as expected |
| PASS | `demo-provenance-before` | exit 132, output as expected |
| PASS | `demo-provenance-after` | exit 132, output as expected |
| PASS | `benchmark` | ran; numbers in REPORT.md (reported, not gated) |

## Benchmark

Release, GCC, median of 5, ns per operation; 4 CPUs, 2026-12-10T15:23:05+00:00

| Benchmark | 32 B | 64 B | 256 B |
|---|---:|---:|---:|
| `BM_Malloc` | 6.53 | 7.53 | 15.03 |
| `BM_NewDelete` | 7.58 | 7.72 | 14.11 |
| `BM_PmrUnsyncPool` | 10.04 | 8.93 | 10.44 |
| `BM_NaivePool` | 0.86 | 0.84 | 0.97 |
| `BM_Pool` | 1.85 | 2.30 | 2.52 |
| `BM_PoolHardened` | 4.79 | 4.97 | 4.88 |
| `BM_PoolHardenedSites` | 4.65 | 6.12 | 4.89 |
| `BM_ListStd` | 10.23 | | |
| `BM_ListPool` | 3.58 | | |

## Demo outputs

### demo-hardened-off
```
$ gcc-release/examples/hardened_demo off
hardened: off
allocated a = 0x5614736e1b00, b = 0x5614736e1b40
freed a
freed a again (the bug)
next two allocations: 0x5614736e1b00 and 0x5614736e1b00  -> the same block: one block, two owners
(exit status 0)
```

### demo-hardened-on
```
$ gcc-release/examples/hardened_demo on
hardened: on
allocated a = 0x55cb32a31b40, b = 0x55cb32a31b80
freed a
poolguard hardened: double free of 0x55cb32a31b40 in pool 'orders'
(exit status 132)
```

### demo-provenance-before
```
$ gcc-release/examples/provenance_demo before
track_sites: off
order 42 at 0x562fe10c0b40
cancelled order 42
poolguard hardened: double free of 0x562fe10c0b40 in pool 'orders'
(exit status 132)
```

### demo-provenance-after
```
$ gcc-release/examples/provenance_demo after
track_sites: on
order 42 at 0x558f0b083b40
cancelled order 42
poolguard hardened: double free of 0x558f0b083b40 in pool 'orders'
  allocated at:
    build/verify/gcc-release/examples/provenance_demo(_Z10make_orderRN9poolguard4PoolEl+0x17)[0x558ef14178a7]
  first freed at:
    build/verify/gcc-release/examples/provenance_demo(_Z12cancel_orderRN9poolguard4PoolEP5Order+0x17)[0x558ef14178d7]
  freed again at:
    build/verify/gcc-release/examples/provenance_demo(_Z12expire_orderRN9poolguard4PoolEP5Order+0x17)[0x558ef14178f7]
(exit status 132)
```

