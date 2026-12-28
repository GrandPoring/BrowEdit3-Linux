# 17. The tests link the editor's code

Date: 2026-12-28

## Status

Accepted

## Context

Up to Linux 0.1 the tests covered small helpers, the platform layer and the sources
themselves, but not the editor's own code: `main()` lived in `BrowEdit.cpp` with the
`BrowEdit` class, so linking that code into the test program would give it two `main`s.

Saving maps is what matters most for making maps, and it was only checked by hand
("compare saved files with the Windows build's"). Loading and saving `.gnd` and `.gat`
files needs only the file layer (`FileIO`), no window or OpenGL, so it can be tested.

## Decision

- `main()` and the start-up code around it (crash handler, the GPU-choice exports on
  Windows) move from `BrowEdit.cpp` to `browedit/main.cpp`, listed in the Visual Studio
  project as before.
- CMake builds every other editor file once, as an **object library**
  (`browedit_editor`), linked into both `browedit3` and `browedit_tests`. An object
  library keeps every file, as the executable had them; a static library would drop
  files nothing refers to by name.
- Tests may use the editor's classes, as long as they need no window, OpenGL context or
  user.

## Consequences

- Map loading and saving, and other editor logic, can be tested in CI.
- The test program is as large as the editor and links the same libraries (GLFW,
  OpenGL), though it never opens a window.
- One more file differs from upstream (`main.cpp`); an upstream change to `main()`
  needs moving across by hand when syncing.
