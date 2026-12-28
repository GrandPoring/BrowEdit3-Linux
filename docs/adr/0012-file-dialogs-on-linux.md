# 12. portable-file-dialogs for dialogs on Linux

Date: 2026-12-28

## Status

Accepted

## Context

BrowEdit 3 uses Win32 dialogs (`GetOpenFileName`, `GetSaveFileName`,
`SHBrowseForFolder`, `MessageBox`) in `util/Util.cpp`, `Config.cpp` and `Map.cpp`.
Linux has no single native dialog API: GTK, Qt and the XDG desktop portal all work
differently.

Options considered:

| Option | For | Against |
|---|---|---|
| nativefiledialog-extended | Native GTK or portal dialogs | A compiled library, and GTK3 or D-Bus development packages to build |
| portable-file-dialogs | One header; runs `zenity` or `kdialog`, which most desktops have | Needs one of those programs at run time |
| tinyfiledialogs | One C file, similar approach | Older, string-heavy API |
| Dialogs drawn with ImGui | No dependency | Not native; a lot of code to write and maintain |

[ADR 0007](0007-platform-layer.md) prefers one library for both systems. That doesn't
fit here: on Windows the editor hands paths to the dialogs, and gets them back, in the
system's ANSI code page (CP1252, or CP949 on Korean Windows), while portable-file-dialogs
uses UTF-8 on Windows. Switching would break paths with non-ASCII characters, which
[ADR 0002](0002-independent-fork.md) rules out.

## Decision

- On Linux, the platform layer's dialogs (`platform/Dialogs.h`) use
  **portable-file-dialogs**, bundled as `lib/portable-file-dialogs/portable-file-dialogs.h`
  (commit `c12ea8c`, WTFPL).
- On Windows, the same interface wraps the existing Win32 code, moved unchanged.
- The editor's filter strings stay in the Win32 format (`"Name\0*.ext\0..."`); the Linux
  side converts them.

## Consequences

- Linux users need `zenity` (GNOME and most desktops) or `kdialog` (KDE) installed.
  Without either, a dialog returns "cancelled" and an error is logged.
- The filter conversion is plain code, unit tested; the dialogs themselves are on the
  manual checklist.
