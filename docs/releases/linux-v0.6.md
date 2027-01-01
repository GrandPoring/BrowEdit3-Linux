The game's map effects, drawn by the editor itself on Linux: every effect in the game's
maps moves in the editor without Wine, and maps stay exactly as the game reads them.
Compiled effect scripts read on Linux, effects over remote commands, and the gaps found
while building whole maps (model reload, heights in one call, objects by name, kept
walkability, a model preview the right way round).

## New

- **The game's map effects, drawn on Linux:** torches, chimney smoke, fireflies, bubbles,
  waterfalls, forest lights, light pillars, glows, the Niflheim ghost and bats, map fog
  and more now move in the editor, with no Wine. The editor draws them itself from
  `data/effects/native.json`, each definition measured against the game's own effect
  library. 64 effect ids, which with the particle emitters below are every one of the
  38,674 effect objects in the game's maps (magic circles, Brasilis' cascades, the
  Dimensional Gorge spheres, Christmas lights, autumn leaves and sakura petals included);
  ids no map uses still show as markers. Effects that read a size or a turn from their params, as
  the cascades do, draw at the size and turn the map gives them. Maps keep the game's effect
  ids and files: what the editor draws is only a preview, nothing extra is saved.
- **Compiled effect scripts read on Linux:** a map's `.lub` effect script (its particle
  emitters, the most used map effect) is compiled Lua, which needed GrfCL, a Windows
  tool. The editor now reads it as data, on both systems, and runs nothing in it. Maps
  such as Christmas Prontera open on Linux with their emitters.
- **Effects under Wine, optional:** the game's own `RagEffects.dll` can draw effects
  instead, as on Windows. Off by default: turn on "Effect previews under Wine" in the
  settings and restart (or start with `BROWEDIT_RAGFX=wine`). It runs under Wine in
  `ragfx-host.exe`, which comes with the build. Needs Wine (`sudo apt install wine64`);
  the first start makes a Wine prefix under `~/.cache/browedit3/wine` and takes a while.
  `BROWEDIT_RAGFX=native` or `off` picks the other ways for one run. See
  docs/adr/0020-rageffects-under-wine.md and docs/adr/0021-native-map-effects.md.
- Remote commands `effects.find` (the game's effects by words, with how the editor shows
  each) and `effects.used` (which effects a game map uses, and where, without opening it).
- Particle emitters made to measure over remote commands: `objects.add_effect` takes
  their settings (texture, colour, rate, size, life, gravity...), `objects.set` changes
  them as undo steps and `objects.get` shows them. They're saved in the map's effect
  `.lub` as the GUI saves them, so the game shows them the same.
- `effects.preview`: a contact sheet of one effect over time, by id or emitter settings,
  to see what an id looks like before placing it.
- `models.reload`: reads changed model files again, without restarting the editor.
- `ground.heights_get`: the ground's heights over an area in one call.
- Objects by name: `objects.move`, `objects.rotate`, `objects.scale`, `objects.set`,
  `objects.delete` and `objects.get` take `names`, which stay put when ids renumber.
  `objects.delete` answers with what it removed.
- `walk.from_ground` keeps the cells set by hand with `walk.set` (bridge decks, fence
  lines) unless `overwrite: true`, and says how many it kept.
- `view.screenshot` and `view.screenshots` take `effects_frames`, to let the map's effects
  run first: pictures show torches lit and smoke rising.
- `browedit_effects_capture` (built on request) records what an effect draws, through
  the DLL or natively (`--native`), and `tools/effects-capture/compare.py` sets the two
  side by side.

## Fixed

- `models.preview` showed models mirrored and from the far side, so props built from it
  came out back to front. It now shows them as the map does, from the south-west.
- Undoing a change to a particle emitter's texture now shows the old texture again.
- `objects.add_effect` placed effects the editor never drew (only their markers), and
  with a repeat time of 0 they started again every frame. They're drawn now, with the
  effect's own repeat time unless `loop` is given, as the object picker does.

## Known limits

- On Windows the game's `RagEffects.dll` still draws the effects; the editor's own drawing
  is there with `BROWEDIT_RAGFX=native`, not yet a setting.
- Native drawing is fitted to the DLL's output, not exact: timings and random placement
  differ in detail. Leaves and petals fall around the effect, where the DLL places them
  around the camera's view.
