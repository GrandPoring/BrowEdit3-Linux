# 8. RagEffects is optional

Date: 2026-12-27

## Status

Accepted. On Linux, extended by [ADR 0020](0020-rageffects-under-wine.md): without a native
library, the Windows DLL runs under Wine in a host process; still optional.

## Context

Map effect previews come from `data/RagEffects.dll`, added upstream in PR #69 by
Tokeiburu. It's a prebuilt, closed Windows DLL (PE32+, x86-64); its source isn't in
the repository. `components/RagEffects.cpp` loads it with `LoadLibraryA` and
`GetProcAddress`, then calls its functions without checking that they were found.

A Linux build of it is out of our hands ([ADR 0002](0002-independent-fork.md)).

## Decision

- RagEffects becomes optional on every system: if the library or one of its
  functions isn't found, the editor logs it once and runs without effect previews.
- Loading goes through the platform layer ([ADR 0007](0007-platform-layer.md)): a
  `platform::Library` with `LoadLibrary`/`GetProcAddress` on Windows and
  `dlopen`/`dlsym` on Linux.
- On Linux it looks for `libRagEffects.so` next to the executable and in `data/`, so
  a Linux build can be dropped in if one ever exists.

## Consequences

- Linux has no effect previews for now; effects can still be placed and saved.
- Windows behaviour is unchanged when the DLL is present, and stops crashing when it isn't.
- A test checks that a missing library is handled without a crash.
