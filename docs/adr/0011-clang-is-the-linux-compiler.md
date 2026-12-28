# 11. Clang is the Linux compiler

Date: 2026-12-28

## Status

Accepted. Narrows the compiler choice of [ADR 0009](0009-linux-toolchain.md).

## Context

[ADR 0009](0009-linux-toolchain.md) planned to support both GCC 13+ and clang 16+.

In Phase 2, the editor compiled with clang, but GCC rejected one construct used across
the code: an anonymous struct inside a union whose members have constructors.
`components/Gnd.h` has

```cpp
union
{
	struct { glm::vec2 v1, v2, v4, v3; };
	glm::vec2 texCoords[4];
};
```

so the same corners can be used by name (`v1`) or by index (`texCoords[i]`). MSVC and
clang accept this as a Microsoft extension; GCC refuses it, with or without
`-fms-extensions`. `Gnd.h` is included almost everywhere, and `v1`–`v4` and
`texCoords` are used in about 140 places.

Supporting GCC would mean changing all those places, or the type of the corners: a
large change spread over many files, which every upstream merge would then conflict with
([ADR 0002](0002-independent-fork.md)). Upstream may also use more MSVC extensions
later, which clang tends to accept and GCC doesn't.

## Decision

- The Linux build of the editor uses **clang** (16+, with libstdc++ 13+). GCC isn't
  supported for the editor.
- CMake stops with a clear message when configured with GCC, saying how to use clang.
- Everything else in [ADR 0009](0009-linux-toolchain.md) stands.

## Consequences

- Linux builds need clang installed (`clang` on Ubuntu), and `CC=clang CXX=clang++`
  (or the CMake equivalent) when configuring.
- The code keeps using MSVC extensions that clang supports, with no extra changes.
- If GCC support is ever wanted, that's a new ADR, and the `Gnd::Tile` corners are the
  first thing to change.
