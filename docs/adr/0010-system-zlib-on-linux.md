# 10. The system zlib on Linux

Date: 2026-12-27

## Status

Accepted

## Context

BrowEdit 3 bundles zlib 1.2.8 in `lib/zlib/`. That copy was edited for Visual Studio:
`gzlib.c` and `gzread.c` call `_open`, `_read` and `_close` directly, which exist only
on Windows. It doesn't compile on Linux.

Every Linux system has zlib, with the same API, including the `gz*` file functions
that grflib's RGZ code uses.

## Decision

- On Linux, the CMake build uses the system zlib (`find_package(ZLIB)`), as it does
  for GLFW ([ADR 0006](0006-cmake-reads-the-visual-studio-project.md)).
- The bundled `lib/zlib/` stays as it is, for the Windows build.

## Consequences

- No edits to third-party code ([ADR 0002](0002-independent-fork.md)).
- Linux builds need the zlib development package (`zlib1g-dev` on Ubuntu).
- Linux uses a newer zlib (1.3 on Ubuntu 24.04) than Windows (1.2.8). The compressed
  bytes may differ, but both read each other's data; the tests check round trips, not
  exact bytes.
