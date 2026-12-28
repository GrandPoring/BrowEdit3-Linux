# 2. An independent fork that keeps the Windows build working

Date: 2026-12-27

## Status

Accepted

## Context

BrowEdit 3 is maintained by Borf at [Borf/BrowEdit3](https://github.com/Borf/BrowEdit3),
for Windows only. The Ragnarok Online tools space is small and hard to navigate: we
assume we can't reach the maintainer to coordinate a port, agree on a structure, or get
changes merged. We also can't get a Linux build of the closed `RagEffects.dll`
(see [ADR 0008](0008-rageffects-optional.md)).

Upstream is still active (several releases in November 2026), so the fork will need to
take in upstream changes for as long as it lives.

## Decision

- We port BrowEdit 3 in our own fork, without depending on upstream for anything.
- The fork **keeps building and working on Windows**. Linux support is added; nothing
  Windows has is taken away.
- We keep changes **small and isolated** (a platform layer, standard C++ fixes, a
  separate build file), so upstream updates merge with few conflicts, and so the work
  can still be offered upstream if that ever becomes possible.
- `master` mirrors upstream (`upstream/master`); our work lives on `dev`
  (see [ADR 0005](0005-phase-branches-merged-into-dev.md)).

## Consequences

- We own the port's maintenance, including merging upstream releases into `dev`.
- Every change has to compile on Windows too. Without a Windows machine, the GitHub
  Actions Windows build is the check.
- We don't reorganize or restyle upstream code beyond what the port needs: that would
  turn every upstream merge into a conflict.
