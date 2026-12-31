# Roadmap

Status: 0.5 released (2026-12-30): M11 to M15 below, all done. 0.6 in progress: M16, M17,
M18, M19 and M20 done (native map effects, compiled `.lub` scripts read as data, effects
over remote commands, gaps from building maps). Each version gets a branch from `dev`, one `feature/<name>`
per milestone, merged
with `--no-ff` (ADR 0016).

What came before: [LinuxPort.md](LinuxPort.md) (the port, 0.1 and 0.2) and
[RemoteCommands.md](RemoteCommands.md) (remote commands, M0 to M10, 0.3 and 0.4).

Out of scope for now: putting a map into the game (server files, client tables for music,
fog and map names, minimaps). Scripts around the editor do that for testing; the editor
stays an editor.

## 0.5: camera shots, pictures for checking, resizing

Building a whole map over remote commands in 0.4 showed three gaps. Cinematic mode works,
but making a shot means typing world coordinates into keyframes that are hard to find.
The pictures a script takes to check a map show the editor's selection outline and no
fog, so they aren't what a player sees. And resizing a map still means building a new one
and copying.

### M11: cinematic mode in the GUI (done)
Found making a 55-second shot of a test map (the first real recording on Linux).
- [x] Keyframes that can be found. The reported "nothing shows" was upstream's time
      becoming NaN on a map with no length (`fmod` by 0), for good: no camera, no path,
      even after a length was set. Fixed; a new shot starts with a keyframe where the
      camera is (upstream: world 50, 50, 50, a corner of the map); **Add at camera** and
      **Go to camera** buttons; the path over the shot's real length (upstream: 0 to 20 s)
      and a camera marker that stays visible at any distance, with a line the way it looks.
- [x] Positions in cells and height, world units in a tooltip.
- [x] The camera as a function of time (`browedit/Cinematic.h`), the same for preview,
      playback and recording: "look in movement direction" as the keyframe before works
      (upstream: a TODO, the camera kept its last direction), the turn no longer depends
      on the frame rate or what was played before, and turn speed is in radians a second
      (upstream turned twice as fast as its number).
- [x] Past the last keyframe the camera stays there (upstream went round to the first).
- [x] Video export: next to the map by default with a file dialog; H.264 or H.265; the file
      name quoted (upstream: a space split it); ffmpeg's errors shown in the window.
- Also: new keyframes from a double-click start where the path is (upstream: world 0, 0, 0);
  the properties window has a first-use size (with nothing selected it came up 32 pixels
  wide, under the main one) and always ends its ImGui window.
- Manual page: [CinematicMode.md](CinematicMode.md).

### M12: cinematic remote commands (done)
- [x] `cinematic.get`, `cinematic.set`: the length and both tracks, keyframes in cells and
      height; positions with their curve handle (a smooth Catmull-Rom path when left out),
      rotations with the focus (point, movement, fixed; directions as yaw and pitch, as
      `view.look_at`'s), target and turn speed. One undo step (a new undo action: the GUI's
      cinematic edits have none).
- [x] `cinematic.frame {time}`: a picture of what the camera sees then, with its place
      and direction.
- [x] `cinematic.record {file, fps, width, height, codec, quality, from, to}`: answers at
      once; `cinematic.status` gives progress and the result, `cinematic.cancel` stops it.
      The GUI's Record uses the same recorder, so the editor no longer freezes while it
      records, and shows a progress bar with Cancel.
- [x] `cinematic.check`: where the path goes through a model (by the models' triangles,
      not their boxes) or under the ground, as time ranges.
- Also: the editor's version in `editor.ping` said 0.3 in 0.4 (now 0.5); keyframes have a
  virtual destructor (upstream deleted them by base pointer); ffmpeg on the CI runner.

### M13: pictures for checking a map (done)
Pictures that scripts, tests and assistants take to see whether a map looks right.
- [x] `view.screenshot` options: the selection outline is left out unless `selection:
      true`; `fog: true` draws the fog as the game does. (No `grid` switch: pictures never
      had the editor's grids, which are drawn with the other gadgets.)
- [x] `view.look_from {from, toward}`: a camera at a point, for ground-level pictures; it
      may look up (the editor's camera now allows a pitch down to -89 when set this way;
      dragging still keeps 0 to 90).
- [x] `view.select {ids}`; `ids: []` clears.
- [x] `view.screenshots {views}`: up to 36 views in one contact sheet; a view is
      `view.look_at`'s arguments, `from` and `toward`, or a time of the cinematic shot.
- [x] `view.stats`: models in view and their triangles (the heaviest ten), lights,
      effects and sounds in view.

### M14: map.resize (done)
The 0.4 notes list it as a known limit: the GUI's crop has no undo, keeps objects outside
the new edges and leaks the tiles it cuts.
- [x] `map.resize {left, right, top, bottom}` in tiles, growing (new ground flat at a
      `height`, walkable, painted with a `texture` if given) or cutting each side. Objects
      move with the ground; those left off the map are deleted and listed. Water zones
      and walkability follow. One undo step. The bookkeeping is in `browedit/MapResize.h`
      (unit tests), the change in `MapResizeAction`.
- [x] The GUI's crop on the same code: undo, objects off the map removed, the cut tiles
      freed with the undo step.
- Upstream bugs fixed on the way: walkability wasn't drawn on added ground (its renderer
  kept the first size's chunks); the crop clamped the water split's width by the map's
  height and the other way round; the crop window returned between ImGui's Begin and
  End when a map had no ground.
- Lightmaps aren't redone: bake again after a resize. Tiles of cut ground stay in the
  ground file's list until Optimize tiles (the undo step needs them).

### M15: leftovers (done)
- [x] The "data folder not found" warning box: an end-to-end test starts the editor in
      a folder without `data/`, with a stand-in `zenity` that records what it shows, and
      checks the box and the exit. The editor now exits with code 1 there (upstream: 0).
- [x] Model editor: the `.glb` import moved out of the window into
      `browedit/ModelImport.h`, with a unit test that imports a made-up `.glb`, saves an
      `.rsm` and opens it again. Upstream bugs fixed in it: interleaved vertex data was
      read at the wrong stride (Blender's exports), whole buffer views were read instead of
      the accessor's count, and a part without a material, texture coordinates or an index
      list crashed it.
- [x] Docs: LinuxPort.md's Phase 6 list ticked (sound preview, recording, the warning box,
      `.rsw` saving, the model editor).

### Tests
- End to end in CI, with no game data: a camera path set and read back, a frame at a
  time, a short recording (ffmpeg on the runner), screenshots with and without selection
  and fog, resize both ways with undo.
- Unit tests: keyframe coordinate conversion, turn rate, resize bookkeeping.

Rough effort: M11 two or three sessions; M12 two; M13 one or two; M14 two; M15 one.

## 0.6: effects, and the gaps from building whole maps

Maps built over remote commands in 0.5 look finished, except for what moves: torches,
chimney smoke, mist, fireflies, bubbles. The game's maps rely on them. The editor can
place effects, but on Linux it shows the game's own effects only as markers (RagEffects
is a closed Windows library), it skips compiled `.lub` effect scripts (GrfCL is a Windows
tool), and remote commands can neither find an effect by what it looks like nor set up a
particle emitter. Building a 288 x 288 race map also left a few gaps in the commands.

Replanned after M16 ([ADR 0021](adr/0021-native-map-effects.md)): running the Windows
library under Wine works, but Wine for one part of a native editor is a heavy
dependency. The editor draws map effects itself; Wine stays an option and the yardstick.

What maps use, counted in the game's `data.grf` (1,055 maps, 38,674 effect objects, 68
ids; an earlier count by pattern-matching said 33,600 and 30): particle emitters (974)
59%, torch (47) 11%, fireflies (45) 6%, bubbles (109) 3%, white lights (946) 3%, smoke
(44) 3%, red torch flames (690) and glows (693) 2% each, then a long tail of lights,
glows, forest lights, waterfalls, pillars and the Niflheim ghost and bats.

What there is: effects as markers; `objects.add_effect` by id; particle emitters
(`LubRenderer`) and `.str` animations drawn by the editor itself; the game's effect list
in `data/effects/effects.json` (id, name, description) and `data/EffectTable.json` (how
many are drawn: SPR sprites, STR animations, 2D and 3D quads, with their files).

### M16: RagEffects under Wine, optional (done)

`RagEffects.dll` draws nothing itself: it takes commands, asks the editor for files and
heights through callbacks, and hands back a render queue the editor draws. So it runs in
another process: `ragfx-host.exe` (MinGW-w64) loads it under Wine and serves it over
stdin and stdout; on Linux `RagEffects` is its client behind the same interface
([ADR 0020](adr/0020-rageffects-under-wine.md)).

- Optional, off by default: the settings' "Effect previews under Wine", or
  `BROWEDIT_RAGFX=wine` / `off` for one run; `BROWEDIT_WINEPREFIX` picks the prefix,
  `BROWEDIT_RAGFX_DEBUG=1` counts messages. When on, the DLL draws all effects, as on
  Windows; it's never mixed with the native drawing below.
- Fixed after the first try by hand: one game mode per id in the host (all maps shared
  one, and closing the picker's preview crashed the DLL); a crash prints its exception
  instead of Wine's dialog. Also `objects.add_effect` now registers the effect with the
  map's effect renderer (it stayed a marker) and takes the effect's own repeat time.
- Tests in `tests/test_ragfx.cpp`: the messages, the helper process, and the DLL drawing
  waterfall 349, two maps apart, and surviving a closed preview.

### M17: the game's map effects, drawn by the editor (done)

Done: a sprite reader (`util/Sprite.h`), and `NativeEffects`, an engine behind
RagEffects' own interface that draws from `data/effects/native.json`: sprites (torch,
smoke, fireflies, ghost, bats), STR animations (bubbles), and procedural parts measured
from the DLL's output (waterfall curtains, light beams, rising rings, billboards with
texture cycling, colour layers, spin, drift and blinking; planes for magic circles and
small cascades). 59 ids: with the `.lub` emitters of M18, 99.97% of the effect objects in
the game's maps (all but 12, three skill-hit effects placed on maps); the rest stay markers.
Maps keep the game's effect ids and files: native drawing is only the editor's preview.
The yardstick is `browedit_effects_capture --native` with `tools/effects-capture/compare.py`
rather than a separate tool. EffectTable.json's parts weren't needed: the ids maps use
aren't in it. Skipped: leaves (333) and sakura (163), which the DLL doesn't draw in view
either, and the rare skill-like ids (21, 94, 165, 651, 821, 838 and a few others).

The plan as written:

- A reader for the game's sprites (`.spr` palettes and images, `.act` actions and
  frames) and a renderer for them facing the camera, with their frame timing and blend
  modes. Torches and many map effects are sprites; the editor can't read them today.
- A native effect for each id from `data/EffectTable.json`'s parts the editor can draw:
  SPR (the new renderer), STR (`StrRenderer`), 2D and 3D quads; one effect can combine
  several, as the table does.
- Hand-made definitions, in a data file next to the table, for the ids maps use that the
  table leaves to the client's code: smoke 44, fireflies 45, forest lights, the Niflheim
  ghost and bats, light pillars; each made from emitters and sprites to look like the
  game's.
- In order of use: torch, fireflies, bubbles, smoke first; then the rest of the 99%.
  Ids with no native effect stay markers, and the log lists them once per map.
- `RswEffectRenderer` draws native effects on Linux by default; on Windows the DLL stays
  the default, with native as a setting, so both can be compared there too.
- The yardstick: `tools/effects-compare` draws an effect natively and through the DLL
  (under Wine on Linux) from the same camera and time, side by side with a difference
  score, for each id in the list. Used while making the definitions and in tests.

### M18: compiled `.lub` effect scripts without GrfCL (done)

Done: `util/LuaBytecode.h` follows the table-building instructions on a small register
machine and gives the globals back as Lua source; anything else refuses the file. Used
by `util::loadLubFileToString` on both systems, GrfCL only as a fallback on Windows. In
the game's data.grf 300 of 304 compiled effect scripts read (23,386 emitters); the 4
refused are the effect tool's own code libraries. Tests compile small files with luac
5.1. `mapskydata.lub` holds code and still needs GrfCL.

The plan as written:

The game's effect scripts are Lua 5.1 bytecode holding data only (a table of emitters).
They set up the particle emitters (974), two thirds of all map effects. The editor
embeds Lua 5.2, which can't load 5.1 bytecode, and decompiling needs GrfCL.

- A reader for Lua 5.1 bytecode data files: header, constants, and the few instructions a
  table constructor uses (new table, load constant, set field, set list, set global);
  anything else is refused, so nothing in a file is run. Tested against the game's
  effecttool scripts (decompiled once with GrfCL on Windows for the expected tables).
- Used on both systems; GrfCL stays an option on Windows. Maps such as Christmas
  Prontera then open on Linux with their emitters.

### M19: effects over remote commands

Done: `effects.find`, `effects.used` (with `util/RswEffects.h`, reading a map's effects
without opening it), emitter settings in `objects.add_effect`, `objects.set` and
`objects.get`, `effects.preview`, and `effects_frames` on screenshots. The screenshot
option counts frames rather than a `time`: effects step a frame each time they're drawn,
so letting them run is what gives a lit torch; a chosen moment would need every effect to
rewind.

The plan as written:

- `effects.find {words}`: the game's effect list searched by name and description
  ("torch", "smoke", "bubble"): id, name, description, and how the editor shows it
  (native, emitter, marker).
- `effects.used {map}`: which effects a game map uses, how many and where, as
  `models.find {map}` does for models: what Payon or Hugel do with their torches.
- `objects.add_effect` takes an emitter's settings (texture, colour, rate, size, life,
  gravity, speed, radius, blend modes), and `objects.set` changes them: smoke, mist,
  leaves and sparks made to measure. Saved in the map's effect `.lub`, as the GUI does.
- `effects.preview {effect_id or emitter}`: a contact sheet of an effect over a second,
  so a script can see what an id looks like before placing it.
- `view.screenshot` draws effects at a chosen moment (`time`), so pictures of a map
  show its torches lit.

### M20: gaps from building whole maps

Done. `models.preview` had two faults in one: its camera sat under the model with "up"
reversed, so the picture came out turned half round, and turning only its rows back left
it mirrored, seen from the north-north-east. It now turns the model as the map does and
looks from the south-west with an upright camera; the test builds a model with coloured
posts at three corners and checks the map and the preview agree. Hand-set walkability is
marked on the map (in `.extra.json`, which the game doesn't read), and the marks are part
of the undo step.

The plan as written:

- `models.reload {model}`: the editor caches models, so a changed `.rsm` needs a new name
  or a restart today.
- `ground.heights_get {area}`: the ground's heights for an area in one call; scripts now
  send thousands of `ground.at` in a batch.
- `models.preview` shows a model from behind and mirrored, which led a script to build
  props back to front. Fix it to show the front as the map does, with a test on a model
  that isn't symmetric.
- `walk.from_ground {area}` wipes what was set by hand (`walk.set`: raised bridge decks,
  blocked fence lines). Keep hand-set cells unless `overwrite: true`, and say how many
  were kept.
- Objects by name: ids renumber after a delete, so deleting a lamp and then its light by
  the old id deleted the wrong light. `objects.delete` and `objects.move` take `names`
  (stable, e.g. `lights\light_031`), and `objects.delete` answers with what it removed.

### Tests

- Sprites: unit tests on small `.spr` and `.act` files made for the tests (palette and
  RGBA images, frames, timing), and on a real torch when a GRF is given.
- Native effects: each definition loads and draws something; with Wine and the DLL,
  `effects-compare` scores stay under a threshold for the ids done (skipped without).
- The `.lub` reader: unit tests on small bytecode files made with Lua 5.1, and refusal of
  files with code in them.
- Remote commands end to end with no game data: emitter settings set and read back, saved
  and reloaded; `walk.from_ground` keeping hand-set cells; deletes by name.
- Builds and tests run with capped memory and CPU (CI runners have little; locally they
  shouldn't starve the desktop).

Rough effort: M16 done; M17 three or four sessions (sprites one, the table one, the
hand-made definitions and comparing one or two), M18 one or two, M19 two, M20 one or two.

## Later: 3D models with textures

Making new low-poly models with their textures and bringing them into the editor (and,
when map-to-game is in scope, the game). Low polygon counts and small painted textures
are what Ragnarok's look is built on.

What's there: the model editor saves `.rsm`, and its **Import file** reads a `.glb`
(glTF binary) with one mesh into the selected mesh.

- **Import, fuller:** a `.glb` with several meshes and their hierarchy; its textures
  written as the game's image files (`.bmp`, magenta for see-through) under
  `data\texture\`; the pivot and bounding box set as the editor expects; a choice of
  `.rsm` version (1.x for older clients, 2.x).
- **Checks against the style:** triangle count, texture size and colours compared with
  the game's own models of the same kind (a house, a fence, a lamp), so a new model fits
  in.
- **Remote commands:** `models.import {file, as}` (a `.glb` into an `.rsm` and its
  textures in the RO folder's `data\`, one step), then the existing `models.preview` and
  `objects.add_model` to look at and place it. Scripts and assistants could then make a
  model in a 3D tool, import it and place it.
- **Into the game:** the model and its textures packed for the client, once putting maps
  into the game is in scope.
