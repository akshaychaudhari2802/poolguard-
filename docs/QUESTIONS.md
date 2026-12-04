# Open questions and decisions for the owner

Each entry is a place where the spec did not settle something, or where following it literally
would have been wrong. The simplest safe option was taken; code is marked `// QUESTION(#n)`.
Nothing in "Public API" was changed except where noted (#3: private members only).

## 1. Where the project lives
(In this standalone copy the workflow is already at `.github/workflows/ci.yml`, without the
subdirectory settings.)

The only repository available was `Stock-research`, so poolguard is in `poolguard/` inside it.
GitHub only runs workflows from the repository root, so CI is
`.github/workflows/poolguard-ci.yml` (with `working-directory: poolguard`) instead of
`poolguard/.github/workflows/ci.yml`. Moving poolguard to its own repo = move the folder, move the
workflow into it, drop `working-directory` and the `paths:` filters.

## 4. Extra private headers
`src/constants.hpp` (`kChunkAlign`, `kRedzoneAlign`, `effective_redzone`) and
`src/guard/report.hpp` (`emit_report`, `check_failed`, `POOLGUARD_CHECK`, `install_asan_hook`).
The spec's tree has no home for these shared internals.
