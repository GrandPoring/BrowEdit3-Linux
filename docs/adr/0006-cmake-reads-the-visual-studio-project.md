# 6. A CMake build that reads its source list from `BrowEdit3.vcxproj`

Date: 2026-12-27

## Status

Accepted

## Context

BrowEdit 3 builds only with Visual Studio (`BrowEdit3.vcxproj`). Linux needs another
build system, and the obvious choice is CMake: it's the standard for C++ on Linux and
also works on Windows.

A second build file brings a risk: upstream adds and removes source files in the
`.vcxproj`, and a separate CMake source list would silently fall behind. The folders
can't be globbed instead: `browedit/` has files the Windows build doesn't compile
(`util/MapSkyDataParser.cpp`, `actions/WaterZoneSelectAction.cpp`,
`windows/ObjectSelectWindow.Objects.cpp`), and they don't compile.

## Decision

- A root `CMakeLists.txt` builds BrowEdit 3 on Linux. The `.vcxproj` stays the Windows
  build, unchanged ([ADR 0002](0002-independent-fork.md)).
- CMake **reads the `<ClCompile Include="...">` entries from `BrowEdit3.vcxproj`**, so
  both builds compile the same files. A short, commented list in `CMakeLists.txt`
  removes files that are Windows-only (for example `lib/glad/src/wgl.c`).
- The bundled libraries in `lib/` become static library targets. GLFW, bundled only as
  Windows binaries, comes from the system on Linux (`find_package(glfw3)`).
- The test executable ([ADR 0004](0004-doctest-and-ctest.md)) links the same library
  targets.

## Consequences

- When upstream adds a file to the project, the Linux build picks it up at the next
  configure.
- A new Windows-only file needs adding to the exclusion list. The build fails loudly
  if one is missing, which is the signal.
- CMake re-runs when the `.vcxproj` changes (it's a configure dependency).
- If the `.vcxproj` format changes a lot, the parser needs updating.
