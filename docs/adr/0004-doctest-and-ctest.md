# 4. doctest for tests, run by CTest

Date: 2026-12-27

## Status

Accepted

## Context

[ADR 0003](0003-test-driven-development.md) needs a C++ test framework. BrowEdit 3
bundles its libraries as source in `lib/` and has no package manager, so the framework
should be easy to bundle the same way, build fast, and work with both GCC/clang and MSVC.

Options considered:

| Option | For | Against |
|---|---|---|
| GoogleTest | Widely known | A compiled library to vendor or fetch; slower builds |
| Catch2 v3 | Expressive | Now a compiled library too |
| doctest | One header, fast to compile, MIT, works everywhere | Smaller community |
| Plain `assert` programs | Nothing to add | No reporting, one failure stops everything |

## Decision

- We bundle **doctest** (v2.4.11, MIT) as `lib/doctest/doctest.h`, like the other
  libraries.
- Tests live in `tests/`, one file per area (`tests/test_<area>.cpp`), built into one
  `browedit_tests` executable by CMake.
- **CTest** runs it: `ctest --test-dir build --output-on-failure`.
- Small fixture files (a tiny GRF, a few map files) go in `tests/data/`.

## Consequences

- Adding a test is adding a `TEST_CASE` to a file in `tests/`.
- The tests are part of the CMake build only; the Visual Studio project doesn't build them.
- Tests must not need a display, a GPU or the network, so they can run in CI.
