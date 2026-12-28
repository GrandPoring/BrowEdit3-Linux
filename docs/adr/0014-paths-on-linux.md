# 14. Paths on Linux

Date: 2026-12-28

## Status

Accepted

## Context

BrowEdit 3 writes every path the way Windows and the RO client do:

- backslashes (`data\texture\foo.bmp`), often mixed with a folder that ends in `/`;
- any letter case, since Windows file names ignore case, and GRF names are lowercased
  before lookup;
- Korean names as CP949 bytes (`data\texture\유저인터페이스\map` is stored as
  `\xc0\xaf\xc0\xfa...`), because that's how GRF files and the client store them.

On Linux, `\` is an ordinary character in a file name, names are case-sensitive, and
names on disk are UTF-8: an RO `data` folder extracted on Linux has `유저인터페이스` in
UTF-8. The editor builds these paths in about 200 places, so changing them all isn't
practical, and it would make every upstream merge conflict ([ADR 0002](0002-independent-fork.md)).

## Decision

- The editor keeps its internal form (backslashes, any case, CP949). GRF lookups don't
  change.
- Where a path reaches the disk, it goes through `platform::diskPath(path)`
  (`platform/Paths.h`). On Windows it returns the path unchanged. On Linux it:
  1. turns `\` into `/`;
  2. resolves each part of the path that doesn't exist as written by looking for an
     entry in that folder with the same name ignoring ASCII case, or, for names that
     aren't plain ASCII, the same name converted from CP949 to UTF-8;
  3. leaves parts that don't exist yet (a file about to be saved) as written, converted
     from CP949 to UTF-8 when they aren't plain ASCII.
  Folder listings are cached and re-read when the folder's modification time changes.
- File names read from a folder go the other way through `platform::internalPath`:
  `/` becomes `\`, and UTF-8 names become CP949 when they can, so they match the names
  the editor and the GRFs use.
- CP949 conversion uses glibc's `iconv`; nothing new to install.
- `config.json`, `imgui.ini`, backups and the editor's own `data/` stay relative to the
  working directory, as on Windows: BrowEdit runs from the folder it's unpacked in.
  Where they go when BrowEdit is installed system-wide is left to packaging (Phase 7).

## Consequences

- A loose `data` folder copied from Windows, or extracted on Linux, works without
  renaming anything.
- Two names in one folder that differ only by case are ambiguous; the exact match wins,
  otherwise the first one found. Windows can't have both anyway.
- Each call site that opens or saves a file on disk needs `diskPath`. Reads through
  `FileIO` get it in one place, its folder source.
- `diskPath` is plain code with no desktop involved, so it's unit tested with temporary
  folders.
