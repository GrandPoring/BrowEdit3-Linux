# 7. OS-specific code behind a small platform layer

Date: 2026-12-27

## Status

Accepted

## Context

About 20 files call Windows APIs directly: file dialogs, running programs, playing
sounds, opening files, console colours, CPU and memory use, the window icon, loading
DLLs. About 13 more include `Windows.h` without using it. Porting each call in place
with `#ifdef _WIN32` would scatter platform code across the editor and make every
upstream merge harder ([ADR 0002](0002-independent-fork.md)).

## Decision

- OS-specific code moves into `browedit/platform/`: one header per feature
  (`platform/Dialogs.h`, `platform/Process.h`, `platform/Sound.h`, ...) with a small,
  plain-C++ interface, and one implementation per system (`*_win32.cpp`,
  `*_linux.cpp`). CMake and the `.vcxproj` each compile the right one.
- Where a small, header-only cross-platform library does the job well, both systems
  use it instead of two hand-written versions (for example a file-dialog library, and
  miniaudio for sound). Each such choice gets its own ADR.
- Editor code calls only the platform interface. `Windows.h` is included only inside
  `platform/*_win32.cpp` (and the few places that genuinely need it, such as the
  BugTrap crash handler in `BrowEdit.cpp`).
- Each platform function is introduced test-first ([ADR 0003](0003-test-driven-development.md)).

## Consequences

- The editor code stops depending on Windows headers, which also speeds up compiling.
- Upstream changes that add new Windows calls show up as Linux build errors; each one
  is moved into the platform layer at the next sync.
- The Windows implementations are thin wrappers around the existing code, so Windows
  behaviour doesn't change.
