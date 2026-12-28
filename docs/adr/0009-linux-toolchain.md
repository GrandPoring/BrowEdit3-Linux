# 9. Supported Linux toolchain and platforms

Date: 2026-12-27

## Status

Accepted. The compiler choice is narrowed to clang by [ADR 0011](0011-clang-is-the-linux-compiler.md).

## Context

BrowEdit 3 is C++20 and uses `<format>`, which needs GCC 13 or newer, or clang with a
recent standard library. Linux desktops differ in display servers (X11, Wayland) and GPU
drivers (Mesa, NVIDIA), and BrowEdit needs OpenGL: a GL 3.0 compatibility context for
the editor, GLSL 4.30 for the GPU lightmapper.

## Decision

The port targets:

| | Supported |
|---|---|
| Architecture | x86-64 |
| Compilers | GCC 13+ and clang 16+ (with libstdc++ 13+) |
| Build | CMake 3.20+ |
| Reference system | Ubuntu 24.04 (GCC 13 libstdc++, clang 18, GLFW 3.3.10) |
| Display | X11, and Wayland through XWayland |
| OpenGL | Mesa and NVIDIA drivers with OpenGL 4.3 (compatibility profile) |

Other systems and native Wayland may work but aren't tested.

## Consequences

- CI and the docs use Ubuntu 24.04 as the reference.
- Code may use C++20 freely, as upstream does.
- Native Wayland (GLFW 3.4) can be a later decision, in a new ADR.
