# 3. Test-driven development, doing only what a test asks for

Date: 2026-12-27

## Status

Accepted

## Context

A port invites overwork: once the code compiles, it's tempting to clean up, generalize
and refactor everything nearby. BrowEdit 3 is ~40,000 lines with no tests, and we
can't ask its author what a piece of code is meant to do
([ADR 0002](0002-independent-fork.md)). We need a way to know when a step is done, and
to know we didn't break Windows-era behaviour on the way.

## Decision

We work test-first, in small red–green–refactor steps:

1. **Red:** write a test for the next thing the port needs, and watch it fail (or fail
   to compile: on Linux that's often the first "red").
2. **Green:** make the smallest change that passes it.
3. **Refactor:** tidy only the code just touched, with the tests passing.

And we **stop when the tests pass**. A change that no test asks for waits until one
does.

What a test looks like depends on the layer:

| Layer | Test |
|---|---|
| Build (CMake, libraries) | A test executable that links the library and uses it once |
| Standard C++ fixes | A unit test of the fixed function, or the file compiling in the build |
| Platform layer | Unit tests of each function's Linux behaviour (temporary files, child processes) |
| File formats and paths | Round trips and lookups on small fixture files in `tests/data/` |
| Rendering and the UI | Manual checklists in the phase's notes; automate later only where cheap |

A test that would need the GUI, a GPU or a real game client isn't written up front;
it goes on the phase's manual checklist instead.

## Consequences

- Each phase has a clear "done": its tests pass on Linux and the Windows build still works.
- The test suite grows with the port, and guards the behaviour Windows users rely on
  when we merge upstream changes.
- Some steps feel slower at first. That's the point: less code written that nobody
  needed.
- GUI and rendering stay manually tested.
