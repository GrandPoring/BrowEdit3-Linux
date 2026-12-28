# 16. Release branches and feature branches after 0.1

Date: 2026-12-28

## Status

Accepted. Replaces the phase branches of [ADR 0005](0005-phase-branches-merged-into-dev.md)
for work after Linux 0.1; its `master` and upstream-sync rules still hold.

## Context

The phases got the editor running on Linux for the first time, and Linux 0.1 was
released from them. What comes next is bug fixes and new features, which don't follow
one plan in order: a release is a set of them, some small and some large.

## Decision

| Branch | Role |
|---|---|
| `master` | Mirrors upstream, as in ADR 0005 |
| `dev` | The released state: each merge into it is a finished release |
| `v<x.y>` | The next release in progress, branched from `dev`, e.g. `v0.2` |
| `feature/<name>` | One fix or feature (or a few small related ones), branched from the release branch |

1. Start a release: `git switch -c v0.2 dev`.
2. Each change on `feature/<name>` from the release branch, test-first
   ([ADR 0003](0003-test-driven-development.md)), with an ADR when it makes a decision
   worth recording.
3. When it's done and CI passes, merge it into the release branch with `--no-ff`.
4. When the release is done: merge the release branch into `dev` with `--no-ff`, add
   `docs/releases/linux-v<x.y>.md`, tag `linux-v<x.y>` on `dev` and push the tag
   (that publishes the GitHub release). Delete the merged branches.

CI builds Windows and Linux on `dev`, `v*`, `feature/**` and `phase/**`.

## Consequences

- `dev` only moves by whole releases (and upstream syncs), so it's always what was last
  released, and GitHub's default branch shows it.
- Features can be reviewed and merged one at a time; a release collects them.
