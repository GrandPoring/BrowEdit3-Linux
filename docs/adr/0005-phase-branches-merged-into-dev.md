# 5. One branch per phase, merged into `dev` when done

Date: 2026-12-27

## Status

Accepted. For work after Linux 0.1, the phase branches are replaced by release and
feature branches ([ADR 0016](0016-release-and-feature-branches.md)).

## Context

The port is planned in phases ([LinuxPort.md](../LinuxPort.md)), each with its own
"done when" check. We want `dev` to always be in a known state, each phase's changes to
be easy to review as a whole, and upstream updates to flow in without mixing with the
port's work ([ADR 0002](0002-independent-fork.md)).

## Decision

Branches:

| Branch | Role |
|---|---|
| `master` | Mirrors `upstream/master` (Borf/BrowEdit3). Never has our commits |
| `dev` | Integration: the port so far. Every commit on it builds on Linux and Windows, and its tests pass |
| `phase/<n>-<name>` | One phase's work, branched from `dev`, e.g. `phase/1-cmake` |

The flow for each phase:

1. Branch from the latest `dev`: `git switch -c phase/1-cmake dev`.
2. Work test-first ([ADR 0003](0003-test-driven-development.md)), committing small steps.
3. When the phase's "done when" is met (tests green on Linux, Windows build still
   working, manual checklist done), merge it into `dev` with a merge commit:
   `git switch dev && git merge --no-ff phase/1-cmake`.
4. Mark the phase done in `LinuxPort.md`, and delete the phase branch (the merge commit
   keeps its history).

Upstream updates:

1. `git fetch upstream && git switch master && git merge --ff-only upstream/master`.
2. Merge `master` into `dev` on its own branch (`sync/<date>`), fix conflicts, run the
   tests, then merge that into `dev`.

## Consequences

- `dev` only moves forward by whole, finished phases or upstream syncs.
- A phase in progress can be messy without affecting `dev`.
- Phases are mostly sequential. If two run at once, the second rebases on `dev` after
  the first is merged.
- Merge commits on `dev` make each phase easy to find (`git log --first-parent dev`).
