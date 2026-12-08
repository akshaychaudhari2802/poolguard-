#!/usr/bin/env bash
# One command: build the release preset's provenance_demo, then run the same double free twice.
#   before: hardened mode only (one line: the pool and the address)
#   after:  hardened mode + track_sites (the same line, then the three call sites)
# Symbol names are demangled with c++filt when it is installed.
set -u
cd "$(dirname "$0")/.."
{ cmake --preset release && cmake --build --preset release --target provenance_demo; } >/dev/null ||
  { echo "build failed: run 'cmake --preset release' to see why" >&2; exit 1; }
demangle() { if command -v c++filt >/dev/null 2>&1; then c++filt; else cat; fi; }
for mode in before after; do
  echo "=== provenance_demo $mode"
  build/release/examples/provenance_demo "$mode" 2>&1 | demangle
  echo "(exit status ${PIPESTATUS[0]} = 128 + the trap signal: SIGILL on x86-64, SIGTRAP on ARM64)"
  echo
done
