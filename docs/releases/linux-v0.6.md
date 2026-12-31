(Draft, filled in milestone by milestone.)

## New

- **Effect previews on Linux, optional:** torches, smoke, waterfalls and the game's other
  effects can show in the editor as on Windows. Off by default: turn on "Effect previews
  under Wine" in the settings and restart (or start with `BROWEDIT_RAGFX=wine`). `RagEffects.dll` (closed, Windows-only) runs under
  Wine in `ragfx-host.exe`, which comes with the build and talks to the editor over a
  pipe; the editor answers it with the map's files, textures and heights. Needs Wine
  (`sudo apt install wine64`); without it, effects stay markers. The first start makes a
  Wine prefix under `~/.cache/browedit3/wine` and takes a while. See docs/adr/0020-rageffects-under-wine.md.

## Fixed

- `objects.add_effect` placed effects the editor never drew (only their markers), and
  with a repeat time of 0 they started again every frame. They're drawn now, with the
  effect's own repeat time unless `loop` is given, as the object picker does.
