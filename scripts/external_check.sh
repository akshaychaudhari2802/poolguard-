#!/usr/bin/env bash
# External check: the same double free, on a malloc'd block and on a block of a minimal
# hand-written pool (tests/zoo/naive_pool.hpp), under glibc, Scudo, GWP-ASan, ASan and Valgrind.
# Prints, per run, the exit status and the first line a tool wrote about the bug (if any).
# A tool that is not installed is reported as SKIP.
set -u
cd "$(dirname "$0")/.."
OUT=build/external_check
SCUDO=${SCUDO:-/usr/lib/llvm-18/lib/clang/18/lib/linux/libclang_rt.scudo_standalone-x86_64.so}
mkdir -p "$OUT"
cat >"$OUT/probe.cpp" <<'EOF'
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "zoo/naive_pool.hpp"
static NaivePool pool(64, 16);
static bool pooled = false;
__attribute__((noinline)) void* make_order() { return pooled ? pool.allocate() : std::malloc(48); }
__attribute__((noinline)) void cancel_order(void* p) { pooled ? pool.deallocate(p) : std::free(p); }
__attribute__((noinline)) void expire_order(void* p) { pooled ? pool.deallocate(p) : std::free(p); }
int main(int argc, char** argv) {
  pooled = argc > 1 && std::strcmp(argv[1], "pool") == 0;
  void* o = make_order();
  cancel_order(o);
  expire_order(o);  // the double free
  void* x = make_order();
  void* y = make_order();
  std::printf("next two allocations: %s\n", x == y ? "the same block (two owners)" : "different blocks");
}
EOF
g++ -std=c++17 -O2 -g -Itests "$OUT/probe.cpp" -o "$OUT/probe" || exit 1
g++ -std=c++17 -O1 -g -fsanitize=address -Itests "$OUT/probe.cpp" -o "$OUT/probe_asan" || exit 1
echo "g++ $(g++ -dumpfullversion); $(ldd --version | head -1); Scudo: $SCUDO; $(valgrind --version 2>/dev/null)"

run() {  # label command...
  local label=$1; shift
  local out rc
  out=$("$@" 2>&1); rc=$?
  local said
  said=$(echo "$out" | grep -m1 -E "double free|Invalid free|ERROR:|detected a memory error" | cut -c1-90)
  printf '%-22s exit %-3s %s\n' "$label" "$rc" "${said:-(no report) $(echo "$out" | grep -m1 'next two')}"
}
for mode in malloc pool; do
  echo "=== the double free on a ${mode} block"
  run "glibc" "$OUT/probe" "$mode"
  if [ -f "$SCUDO" ]; then
    run "Scudo" env LD_PRELOAD="$SCUDO" "$OUT/probe" "$mode"
    run "GWP-ASan (rate 1)" env LD_PRELOAD="$SCUDO" \
      SCUDO_OPTIONS=GWP_ASAN_Enabled=true:GWP_ASAN_SampleRate=1:GWP_ASAN_InstallSignalHandlers=true \
      "$OUT/probe" "$mode"
  else
    echo "SKIP Scudo and GWP-ASan: $SCUDO not found (set SCUDO=...)"
  fi
  run "ASan" "$OUT/probe_asan" "$mode"
  if command -v valgrind >/dev/null 2>&1; then
    run "Valgrind memcheck" valgrind --error-exitcode=99 "$OUT/probe" "$mode"
  else
    echo "SKIP Valgrind: not installed"
  fi
done
