# Changelog

All notable changes to Festina are tracked here. Dates are in
`YYYY-MM-DD`.

## [Unreleased]

### Changed

- **Festina restarts as an English-readable language** (decisions.md
  #288). Every statement starts with a verb, programs are type-checked
  before they run, and they compile through LLVM to native code. The
  language is defined in [specification.md](specification.md), and the
  decisions behind it are entries 289 onward of
  [decisions.md](decisions.md). Source files are `.fest`, literal
  source `.festl`, and compiled FNB files `.fnb`.

### Removed

- The previous language: its Python compiler, C runtime, test suite,
  examples, benchmarks, bootstrap sources, editor support, packaging,
  installer, CI workflow and documentation site pages. They remain in
  the history of main up to commit 67885a1 (version 0.44), and
  decisions.md entries 1 to 287 describe them.
