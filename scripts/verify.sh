#!/usr/bin/env bash
# poolguard end-to-end verification: one command, every check.
#
#   scripts/verify.sh            full run (every preset x compiler, ARM64, oldest compilers,
#                                demos, ABI/ODR checks, benchmark)
#   scripts/verify.sh --quick    GCC debug/asan/release/hardened + demos + static checks only
#
# Writes build/verify/REPORT.md (summary table + key outputs) and one log per stage under
# build/verify/logs/. Exit status: 0 if every stage passed, 1 if any failed. A stage whose
# toolchain is missing is reported as SKIP with the reason, never as a pass.
#
# Compilers can be overridden: GCC_C/GCC_CXX (default gcc-13/g++-13), CLANG_C/CLANG_CXX
# (clang-18/clang++-18), OLD_GCC_C/OLD_GCC_CXX (gcc-11/g++-11), OLD_CLANG_C/OLD_CLANG_CXX
# (clang-14/clang++-14), CLANG_TIDY (clang-tidy-18), CLANG_FORMAT (clang-format-18).
set -u
cd "$(dirname "$0")/.."
ROOT=$(pwd)
OUT=$ROOT/build/verify
LOGS=$OUT/logs
REPORT=$OUT/REPORT.md
QUICK=0
[ "${1:-}" = "--quick" ] && QUICK=1
JOBS=$(nproc 2>/dev/null || echo 4)

GCC_C=${GCC_C:-gcc-13} GCC_CXX=${GCC_CXX:-g++-13}
CLANG_C=${CLANG_C:-clang-18} CLANG_CXX=${CLANG_CXX:-clang++-18}
OLD_GCC_C=${OLD_GCC_C:-gcc-11} OLD_GCC_CXX=${OLD_GCC_CXX:-g++-11}
OLD_CLANG_C=${OLD_CLANG_C:-clang-14} OLD_CLANG_CXX=${OLD_CLANG_CXX:-clang++-14}
CLANG_TIDY=${CLANG_TIDY:-clang-tidy-18}
CLANG_FORMAT=${CLANG_FORMAT:-clang-format-18}

rm -rf "$OUT"
mkdir -p "$LOGS"
RESULTS=()   # "status|stage|detail"
FAILED=0
START=$(date +%s)

have() { command -v "$1" >/dev/null 2>&1; }
record() {  # status stage detail
  RESULTS+=("$1|$2|$3")
  [ "$1" = "FAIL" ] && FAILED=1
  printf '%-5s %-34s %s\n' "$1" "$2" "$3"
}

# build_and_test <stage> <preset> <cc> <cxx> [extra cmake args...]
build_and_test() {
  local stage=$1 preset=$2 cc=$3 cxx=$4
  shift 4
  local dir=$OUT/$stage log=$LOGS/$stage.log
  if ! have "$cxx"; then record SKIP "$stage" "$cxx not installed"; return; fi
  if ! CC=$cc CXX=$cxx cmake --preset "$preset" -B "$dir" "$@" >"$log" 2>&1; then
    record FAIL "$stage" "configure failed (logs/$stage.log)"; return
  fi
  if ! cmake --build "$dir" -j "$JOBS" >>"$log" 2>&1; then
    record FAIL "$stage" "build failed (logs/$stage.log)"; return
  fi
  local tout
  tout=$(ctest --test-dir "$dir" -j "$JOBS" --output-on-failure ${CTEST_EXCLUDE:+-E "$CTEST_EXCLUDE"} 2>&1)
  echo "$tout" >>"$log"
  local line skipped
  line=$(echo "$tout" | grep -E 'tests passed' | sed 's/^ *//')
  skipped=$(echo "$tout" | grep -c '(Skipped)')
  if echo "$tout" | grep -q '100% tests passed'; then
    record PASS "$stage" "$line; $skipped preset-specific skips"
  else
    record FAIL "$stage" "${line:-no test summary} (logs/$stage.log)"
  fi
}

echo "poolguard end-to-end verification ($( [ $QUICK = 1 ] && echo quick || echo full )), $(date -u +%F' '%TZ)"
echo

# ------------------------------------------------------------------ 1. static source checks
if have "$CLANG_FORMAT"; then
  n=$(find include src tests examples bench -name '*.hpp' -o -name '*.cpp' -o -name '*.h' -o -name '*.c' |
      xargs "$CLANG_FORMAT" --dry-run -Werror --style=file 2>&1 | grep -c 'error:')
  if [ "$n" = 0 ]; then record PASS format "clang-format clean"; else record FAIL format "$n formatting errors"; fi
else
  record SKIP format "$CLANG_FORMAT not installed"
fi
if grep -rnE '\bconcept\b|\brequires\b|std::span|std::bit_cast|has_single_bit|std::popcount|std::endian|<=>|std::format|std::ranges|consteval|constinit|source_location|\.contains\(|starts_with\(|std::ssize|\[\[(un)?likely\]\]|co_await|co_yield|co_return' \
     include src tests examples bench --include='*.hpp' --include='*.cpp' --include='*.h' >"$LOGS/cxx20.log"; then
  record FAIL no-cxx20 "forbidden C++20 features found (logs/cxx20.log)"
else
  record PASS no-cxx20 "no forbidden C++20 feature in the sources"
fi

# --------------------------------------------------------------- 2. presets x compilers
build_and_test gcc-debug debug "$GCC_C" "$GCC_CXX"
build_and_test gcc-asan asan "$GCC_C" "$GCC_CXX"
build_and_test gcc-release release "$GCC_C" "$GCC_CXX"
build_and_test gcc-hardened hardened "$GCC_C" "$GCC_CXX"
if [ $QUICK = 0 ]; then
  build_and_test gcc-tsan tsan "$GCC_C" "$GCC_CXX"
  if have valgrind; then build_and_test gcc-valgrind valgrind "$GCC_C" "$GCC_CXX"
  else record SKIP gcc-valgrind "valgrind not installed"; fi
  build_and_test clang-debug debug "$CLANG_C" "$CLANG_CXX"
  build_and_test clang-asan asan "$CLANG_C" "$CLANG_CXX"
  build_and_test clang-release release "$CLANG_C" "$CLANG_CXX"
  build_and_test clang-hardened hardened "$CLANG_C" "$CLANG_CXX"
  build_and_test clang-tsan tsan "$CLANG_C" "$CLANG_CXX"
  if have "$CLANG_TIDY"; then
    build_and_test clang-tidy tidy "$CLANG_C" "$CLANG_CXX" -DCMAKE_CXX_CLANG_TIDY="$CLANG_TIDY"
  else
    record SKIP clang-tidy "$CLANG_TIDY not installed"
  fi
  build_and_test oldest-gcc-11 debug "$OLD_GCC_C" "$OLD_GCC_CXX"
  build_and_test oldest-clang-14 debug "$OLD_CLANG_C" "$OLD_CLANG_CXX"
  if have aarch64-linux-gnu-g++ && have qemu-aarch64; then
    # The consumer test re-configures without the toolchain file, so it is host-only.
    CTEST_EXCLUDE=consumer.find_package build_and_test arm64-debug debug aarch64-linux-gnu-gcc aarch64-linux-gnu-g++ \
      -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake -DPOOLGUARD_BUILD_BENCH=OFF
    CTEST_EXCLUDE=consumer.find_package build_and_test arm64-hardened hardened aarch64-linux-gnu-gcc aarch64-linux-gnu-g++ \
      -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake -DPOOLGUARD_BUILD_BENCH=OFF
  else
    record SKIP arm64 "aarch64-linux-gnu-g++ or qemu-aarch64 not installed"
  fi
fi

# ------------------------------------------------------------- 3. demos, end to end
REL=$OUT/gcc-release
ASAN=$OUT/gcc-asan
DEMO_MD=$OUT/demos.md
: >"$DEMO_MD"
demo() {  # stage expectation(exit0 | signal | nonzero) output_regex command...
  local stage=$1 sig=$2 rx=$3
  shift 3
  if [ ! -x "$1" ]; then record SKIP "$stage" "binary not built"; return; fi
  local out rc
  out=$("$@" 2>&1); rc=$?
  { echo "### $stage"; echo '```'; echo "\$ ${*#$OUT/}"; echo "$out"; echo "(exit status $rc)"; echo '```'; echo; } >>"$DEMO_MD"
  echo "$out" >"$LOGS/$stage.log"
  local ok=1
  case "$sig" in
    exit0) [ $rc -eq 0 ] || ok=0 ;;
    signal) [ $rc -gt 128 ] || ok=0 ;;   # killed by a signal (SIGSEGV, SIGILL, SIGTRAP)
    nonzero) [ $rc -ne 0 ] || ok=0 ;;    # e.g. ASan, which exits with status 1 by design
  esac
  echo "$out" | tr '\n' ' ' | grep -Eq "$rx" || ok=0   # one line, so patterns can span lines
  if [ $ok = 1 ]; then record PASS "$stage" "exit $rc, output as expected"
  else record FAIL "$stage" "exit $rc or output mismatch (logs/$stage.log)"; fi
}
demo demo-field-off exit0 'WRONG: silent corruption' "$REL/examples/field_demo" 0
demo demo-field-on signal 'use-after-free at 0x[0-9a-f]+.*pool .orders.' "$REL/examples/field_demo" 1
demo demo-hardened-off exit0 'one block, two owners' "$REL/examples/hardened_demo" off
demo demo-hardened-on signal "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'" "$REL/examples/hardened_demo" on
demo demo-provenance-before signal "in pool 'orders' *\$" "$REL/examples/provenance_demo" before
demo demo-provenance-after signal \
  "allocated at: .*make_order.* first freed at: .*cancel_order.* freed again at: .*expire_order" \
  "$REL/examples/provenance_demo" after

# The bug zoo outside gtest: ASan's report followed by poolguard's provenance lines.
if [ -f "$ASAN/libpoolguard.a" ]; then
  cat >"$OUT/zoo_uaf.cpp" <<'EOF'
#include <poolguard/pool.hpp>
__attribute__((noinline)) char* make_order(poolguard::Pool& p) { return static_cast<char*>(p.allocate(48)); }
__attribute__((noinline)) void cancel_order(poolguard::Pool& p, char* o) { p.deallocate(o, 48); }
int main() {
  poolguard::PoolOptions o; o.block_size = 64; o.name = "orders";
  poolguard::Pool pool(o);
  volatile char* v = make_order(pool);
  cancel_order(pool, const_cast<char*>(v));
  v[16] = 1;
}
EOF
  if "$GCC_CXX" -std=c++17 -g -fsanitize=address,undefined -fno-omit-frame-pointer -rdynamic \
       -Iinclude -I"$ASAN/include" "$OUT/zoo_uaf.cpp" "$ASAN/libpoolguard.a" -o "$OUT/zoo_uaf" 2>"$LOGS/demo-asan-zoo.log"; then
    ASAN_OPTIONS=detect_leaks=0 demo demo-asan-zoo nonzero \
      "use-after-poison.*poolguard: address 0x[0-9a-f]+ is inside block .* of pool 'orders' \(state: freed\).*make_order.*cancel_order" \
      "$OUT/zoo_uaf"
  else
    record FAIL demo-asan-zoo "could not build (logs/demo-asan-zoo.log)"
  fi
else
  record SKIP demo-asan-zoo "asan build missing"
fi

# ------------------------------------------------------------ 4. ABI / ODR guard checks
DBG=$OUT/gcc-debug
if [ -f "$DBG/libpoolguard.a" ]; then
  echo '#include <poolguard/poolguard.h>
int main(void) { return pg_pool_block_size(NULL) == 0 ? 0 : 1; }' >"$OUT/c11.c"
  if "$GCC_C" -std=c11 -Wall -Wextra -Wpedantic -Werror -Iinclude -c "$OUT/c11.c" -o "$OUT/c11.o" 2>"$LOGS/c11.log"; then
    record PASS c-header-c11 "poolguard.h compiles as C11 -Wall -Wextra -Wpedantic -Werror"
  else
    record FAIL c-header-c11 "logs/c11.log"
  fi
  n=$(nm --defined-only "$DBG/libpoolguard.a" | grep -cE ' T pg_[a-z_]+$')
  if [ "$n" -ge 12 ]; then record PASS c-symbols "$n unmangled pg_* symbols"; else record FAIL c-symbols "only $n pg_* symbols"; fi
  echo '#include <poolguard/pool.hpp>
int main() {}' >"$OUT/mode.cpp"
  if [ -d "$ASAN/include" ] && ! "$GCC_CXX" -std=c++17 -Iinclude -I"$ASAN/include" -c "$OUT/mode.cpp" -o "$OUT/m.o" 2>"$LOGS/odr-error.log" &&
     grep -q "disagree about -fsanitize=address" "$LOGS/odr-error.log"; then
    record PASS odr-compile-guard "ASan config.hpp without -fsanitize=address stops with #error"
  else
    record FAIL odr-compile-guard "logs/odr-error.log"
  fi
  if [ -f "$REL/libpoolguard.a" ] && ! "$GCC_CXX" -std=c++17 -Iinclude -I"$DBG/include" "$OUT/mode.cpp" "$REL/libpoolguard.a" \
       -o "$OUT/m" 2>"$LOGS/odr-link.log" && grep -q "poolguard_mode_checked1_asan0" "$LOGS/odr-link.log"; then
    record PASS odr-link-guard "checked headers + release library fail to link"
  else
    record FAIL odr-link-guard "logs/odr-link.log"
  fi
else
  record SKIP abi-checks "debug build missing"
fi

# ------------------------------------------------------------------------ 5. benchmark
BENCH_MD=$OUT/bench.md
: >"$BENCH_MD"
if [ $QUICK = 0 ] && [ -x "$REL/bench/bench_alloc" ]; then
  if "$REL/bench/bench_alloc" --benchmark_repetitions=5 --benchmark_report_aggregates_only=true \
       --benchmark_out="$OUT/bench.json" --benchmark_out_format=json >"$LOGS/bench.log" 2>&1; then
    python3 - "$OUT/bench.json" >"$BENCH_MD" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
med = {b['run_name']: b['cpu_time'] / 2000 for b in d['benchmarks'] if b.get('aggregate_name') == 'median'}
print(f"Release, GCC, median of 5, ns per operation; {d['context']['num_cpus']} CPUs @ {d['context']['mhz_per_cpu']} MHz, {d['context']['date']}\n")
print("| Benchmark | 32 B | 64 B | 256 B |\n|---|---:|---:|---:|")
for n in ['BM_Malloc', 'BM_NewDelete', 'BM_NaivePool', 'BM_Pool', 'BM_PoolHardened', 'BM_PoolHardenedSites',
          'BM_PoolSampled', 'BM_PoolViaPmr', 'BM_PmrUnsyncPool', 'BM_Arena', 'BM_PmrMonotonic']:
    print(f"| `{n}` | " + " | ".join(f"{med[f'{n}/{s}']:.2f}" for s in (32, 64, 256)) + " |")
for n in ['BM_Slab', 'BM_PmrUnsyncPoolMixed', 'BM_ListStd', 'BM_ListPool']:
    print(f"| `{n}` | {med[n]:.2f} | | |")
print()
for s in (32, 64, 256):
    p, nv, h, hs, fs = (med[f'{k}/{s}'] for k in ('BM_Pool', 'BM_NaivePool', 'BM_PoolHardened',
                                                   'BM_PoolHardenedSites', 'BM_PoolSampled'))
    print(f"* {s} B: Pool/NaivePool = {p/nv:.2f}x (spec target <= 1.05x); "
          f"PoolHardened - Pool = {h-p:+.2f} ns/op ({h/p:.2f}x); "
          f"PoolHardenedSites - PoolHardened = {hs-h:+.2f} ns/op; PoolSampled/Pool = {fs/p:.2f}x (spec target <= 1.10x)")
EOF
    record PASS benchmark "ran; numbers in REPORT.md (performance targets are reported, not gated)"
  else
    record FAIL benchmark "bench_alloc failed (logs/bench.log)"
  fi
elif [ $QUICK = 1 ]; then
  record SKIP benchmark "--quick"
else
  record SKIP benchmark "release benchmark not built"
fi

# ---------------------------------------------------------------------------- report
END=$(date +%s)
pass=0; fail=0; skip=0
for r in "${RESULTS[@]}"; do
  case "${r%%|*}" in PASS) pass=$((pass + 1)) ;; FAIL) fail=$((fail + 1)) ;; SKIP) skip=$((skip + 1)) ;; esac
done
{
  echo "# poolguard verification report"
  echo
  echo "$(date -u +%F' '%TZ) · $(uname -sm) · $( [ $QUICK = 1 ] && echo quick || echo full ) run · $(( (END - START) / 60 )) min"
  echo
  echo "**$pass passed, $fail failed, $skip skipped.**"
  echo
  echo "| Status | Stage | Detail |"
  echo "|---|---|---|"
  for r in "${RESULTS[@]}"; do
    IFS='|' read -r st sg dt <<<"$r"
    echo "| $st | \`$sg\` | $dt |"
  done
  echo
  if [ -s "$BENCH_MD" ]; then echo "## Benchmark"; echo; cat "$BENCH_MD"; echo; fi
  echo "## Demo outputs"
  echo
  cat "$DEMO_MD"
} >"$REPORT"
echo
echo "$pass passed, $fail failed, $skip skipped in $(( (END - START) / 60 )) min. Report: $REPORT"
exit $FAILED
