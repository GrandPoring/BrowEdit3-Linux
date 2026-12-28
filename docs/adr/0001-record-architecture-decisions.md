# 1. Record architecture decisions

Date: 2026-12-27

## Status

Accepted

## Context

The Linux port touches the build, the code structure and the way we work. Months from
now, neither we nor anyone else will remember why a choice was made, and the Ragnarok
Online tools community is small: there may be nobody to ask.

## Decision

We record each significant decision as an architecture decision record (ADR) in
`docs/adr/`, numbered, in Michael Nygard's format: title, date, status, context,
decision, consequences.

A decision is significant if it's hard to undo, affects how we work, or would make a
newcomer ask "why is it like this?".

## Consequences

- New contributors can read why things are the way they are.
- Changing a decision means writing a new ADR that supersedes the old one, so the
  history stays visible.
- A little writing for every big decision.
