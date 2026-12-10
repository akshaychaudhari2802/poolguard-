#!/usr/bin/env bash
# poolguard end-to-end verification: every preset with GCC and Clang, the oldest compilers, ARM64
# under qemu, clang-tidy, the demos and the benchmark.
#
#   scripts/verify.sh           full run
#   scripts/verify.sh --quick   GCC debug, asan and release, plus the demos
#
# Writes build/verify/REPORT.md and one log per stage in build/verify/logs/. Exits 1 if any stage
# failed. A stage whose compiler is not installed is reported as SKIP, never as a pass.
# Compilers can be overridden: GCC (default g++-13), CLANG (clang++-18), OLD_GCC (g++-11),
# OLD_CLANG (clang++-14), CLANG_TIDY (clang-tidy-18), CLANG_FORMAT (clang-format-18).
set -u
cd "$(dirname "$0")/.."
OUT=$PWD/build/verify
LOGS=$OUT/logs
QUICK=0
[ "${1:-}" = "--quick" ] && QUICK=1
JOBS=$(nproc 2>/dev/null || echo 4)

GCC=${GCC:-g++-13}
CLANG=${CLANG:-clang++-18}
OLD_GCC=${OLD_GCC:-g++-11}
OLD_CLANG=${OLD_CLANG:-clang++-14}
CLANG_TIDY=${CLANG_TIDY:-clang-tidy-18}
CLANG_FORMAT=${CLANG_FORMAT:-clang-format-18}

rm -rf "$OUT"
mkdir -p "$LOGS"
RESULTS=()  # "status|stage|detail"
FAILED=0
START=$(date +%s)

have() { command -v "$1" >/dev/null 2>&1; }
record() {  # status stage detail
  RESULTS+=("$1|$2|$3")
  [ "$1" = "FAIL" ] && FAILED=1
  printf '%-5s %-24s %s\n' "$1" "$2" "$3"
}

# build_and_test <stage> <preset> <c++ compiler> [extra cmake args...]
# Set EXCLUDE to a ctest regex to leave tests out.
build_and_test() {
  local stage=$1 preset=$2 cxx=$3
  shift 3
  local dir=$OUT/$stage log=$LOGS/$stage.log
  if ! have "$cxx"; then record SKIP "$stage" "$cxx not installed"; return; fi
  if ! CXX=$cxx cmake --preset "$preset" -B "$dir" "$@" >"$log" 2>&1; then
    record FAIL "$stage" "configure failed (logs/$stage.log)"; return
  fi
  if ! cmake --build "$dir" -j "$JOBS" >>"$log" 2>&1; then
    record FAIL "$stage" "build failed (logs/$stage.log)"; return
  fi
  local out line
  out=$(ctest --test-dir "$dir" -j "$JOBS" --output-on-failure ${EXCLUDE:+-E "$EXCLUDE"} 2>&1)
  echo "$out" >>"$log"
  line=$(echo "$out" | grep -E 'tests passed' | sed 's/^ *//')
  if echo "$out" | grep -q '100% tests passed'; then
    record PASS "$stage" "$line"
  else
    record FAIL "$stage" "${line:-no test summary} (logs/$stage.log)"
  fi
}

echo "poolguard verification ($([ $QUICK = 1 ] && echo quick || echo full)), $(date -u +%F' '%TZ)"
echo

# ------------------------------------------------------------------------------- 1. format
if have "$CLANG_FORMAT"; then
  n=$(find include src tests examples bench -name '*.hpp' -o -name '*.cpp' |
      xargs "$CLANG_FORMAT" --dry-run -Werror --style=file 2>&1 | grep -c 'error:')
  if [ "$n" = 0 ]; then record PASS format "clang-format clean"; else record FAIL format "$n formatting errors"; fi
else
  record SKIP format "$CLANG_FORMAT not installed"
fi

# ------------------------------------------------------------------ 2. presets x compilers
build_and_test gcc-debug debug "$GCC"
build_and_test gcc-asan asan "$GCC"
build_and_test gcc-release release "$GCC"
if [ $QUICK = 0 ]; then
  build_and_test gcc-tsan tsan "$GCC"
  build_and_test clang-debug debug "$CLANG"
  build_and_test clang-asan asan "$CLANG"
  build_and_test clang-release release "$CLANG"
  build_and_test clang-tsan tsan "$CLANG"
  if have "$CLANG_TIDY"; then
    build_and_test clang-tidy tidy "$CLANG" -DCMAKE_CXX_CLANG_TIDY="$CLANG_TIDY"
  else
    record SKIP clang-tidy "$CLANG_TIDY not installed"
  fi
  build_and_test oldest-gcc debug "$OLD_GCC"
  build_and_test oldest-clang debug "$OLD_CLANG"
  if have aarch64-linux-gnu-g++ && have qemu-aarch64; then
    # The consumer test configures a new project without the toolchain file: host only.
    for preset in debug release; do
      EXCLUDE=consumer.find_package build_and_test "arm64-$preset" "$preset" aarch64-linux-gnu-g++ \
        -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake -DPOOLGUARD_BUILD_BENCH=OFF
    done
  else
    record SKIP arm64 "aarch64-linux-gnu-g++ or qemu-aarch64 not installed"
  fi
fi

# ---------------------------------------------------------------------------- 3. the demos
REL=$OUT/gcc-release
DEMO_MD=$OUT/demos.md
: >"$DEMO_MD"
demo() {  # stage expectation(exit0 | signal) output_regex command...
  local stage=$1 expect=$2 rx=$3
  shift 3
  if [ ! -x "$1" ]; then record SKIP "$stage" "binary not built"; return; fi
  local out rc ok=1
  out=$("$@" 2>&1); rc=$?
  { echo "### $stage"; echo '```'; echo "\$ ${*#$OUT/}"; echo "$out"; echo "(exit status $rc)"; echo '```'; echo; } >>"$DEMO_MD"
  echo "$out" >"$LOGS/$stage.log"
  case "$expect" in
    exit0) [ $rc -eq 0 ] || ok=0 ;;
    signal) [ $rc -gt 128 ] || ok=0 ;;  # killed by SIGILL (x86-64) or SIGTRAP (ARM64)
  esac
  echo "$out" | tr '\n' ' ' | grep -Eq "$rx" || ok=0  # one line, so a pattern can span lines
  if [ $ok = 1 ]; then record PASS "$stage" "exit $rc, output as expected"
  else record FAIL "$stage" "exit $rc or output mismatch (logs/$stage.log)"; fi
}
demo demo-hardened-off exit0 'one block, two owners' "$REL/examples/hardened_demo" off
demo demo-hardened-on signal "poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'" "$REL/examples/hardened_demo" on
demo demo-provenance-before signal "in pool 'orders' *\$" "$REL/examples/provenance_demo" before
demo demo-provenance-after signal \
  "allocated at: .*make_order.* first freed at: .*cancel_order.* freed again at: .*expire_order" \
  "$REL/examples/provenance_demo" after

# ---------------------------------------------------------------------------- 4. benchmark
BENCH_MD=$OUT/bench.md
: >"$BENCH_MD"
if [ $QUICK = 1 ]; then
  record SKIP benchmark "--quick"
elif [ -x "$REL/bench/bench_alloc" ]; then
  if "$REL/bench/bench_alloc" --benchmark_repetitions=5 --benchmark_report_aggregates_only=true \
       --benchmark_out="$OUT/bench.json" --benchmark_out_format=json >"$LOGS/bench.log" 2>&1; then
    python3 - "$OUT/bench.json" >"$BENCH_MD" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
med = {b['run_name']: b['cpu_time'] / 2000 for b in d['benchmarks'] if b.get('aggregate_name') == 'median'}
print(f"Release, GCC, median of 5, ns per operation; {d['context']['num_cpus']} CPUs, {d['context']['date']}\n")
print("| Benchmark | 32 B | 64 B | 256 B |\n|---|---:|---:|---:|")
for n in ['BM_Malloc', 'BM_NewDelete', 'BM_PmrUnsyncPool', 'BM_NaivePool', 'BM_Pool', 'BM_PoolHardened',
          'BM_PoolHardenedSites']:
    print(f"| `{n}` | " + " | ".join(f"{med[f'{n}/{s}']:.2f}" for s in (32, 64, 256)) + " |")
for n in ['BM_ListStd', 'BM_ListPool']:
    print(f"| `{n}` | {med[n]:.2f} | | |")
EOF
    record PASS benchmark "ran; numbers in REPORT.md (reported, not gated)"
  else
    record FAIL benchmark "bench_alloc failed (logs/bench.log)"
  fi
else
  record SKIP benchmark "release benchmark not built"
fi

# ------------------------------------------------------------------------------- report
END=$(date +%s)
pass=0; fail=0; skip=0
for r in "${RESULTS[@]}"; do
  case "${r%%|*}" in PASS) pass=$((pass + 1)) ;; FAIL) fail=$((fail + 1)) ;; SKIP) skip=$((skip + 1)) ;; esac
done
{
  echo "# poolguard verification report"
  echo
  echo "$(date -u +%F' '%TZ) · $(uname -sm) · $([ $QUICK = 1 ] && echo quick || echo full) run · $(((END - START) / 60)) min"
  echo
  echo "**$pass passed, $fail failed, $skip skipped.**"
  echo
  echo "| Result | Stage | Detail |"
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
} >"$OUT/REPORT.md"
echo
echo "$pass passed, $fail failed, $skip skipped in $(((END - START) / 60)) min. Report: $OUT/REPORT.md"
exit $FAILED
