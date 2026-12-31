# Roadmap

Status: 0.5 released (2026-12-30): M11 to M15 below, all done. 0.6 in progress: M16 done
on `feature/ragfx-host`. Each version gets a branch from `dev`, one `feature/<name>` per milestone, merged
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
chimney smoke, waterfalls, mist, falling leaves. The game's maps rely on them. The editor
can place effects, but on Linux it can't show the game's own effects (RagEffects is a
closed Windows library), it skips compiled `.lub` effect scripts (GrfCL is a Windows
tool), and remote commands can neither find an effect by what it looks like nor set up a
particle emitter. Building a 288 x 288 race map also left a few gaps in the commands.

What there is: effects as markers; `objects.add_effect` by id; particle emitters
(`LubRenderer`) and `.str` animations drawn by the editor itself; the game's effect list
in `data/EffectTable.json` and `data/effects/effects.json` (id, name, description: 47
torch, 44 and 373 smoke, 349 to 356 waterfalls, 333 autumn leaves, 163 sakura, 233 fog).

### M16: the game's effects on Linux (RagEffects under Wine) (done)

`RagEffects.dll` (64-bit) draws nothing itself: it imports no OpenGL, takes commands
(camera, viewport, launch an effect at a place), asks the editor for heights and files
through callbacks, and hands back a render queue (quads, textures, blend flags) that the
editor draws. So it can run in another process.

- Spike (done 2026-12-30, [ADR 0020](adr/0020-rageffects-under-wine.md)): it runs under
  Wine 9 with Wine's own runtime; waterfall 349 draws with no files, torch 47 with its
  sprite from the GRF. The fallback below isn't needed.
- `ragfx-host.exe`: a small open program, built with MinGW-w64 in CI, that loads the DLL
  and serves its 16 functions over a local socket, with the render queue in shared
  memory. Callbacks (GAT and GND heights, server coordinates, ground vertices, resources
  from the GRFs) go back to the editor, which answers them.
- On Linux, `RagEffects` becomes a client of the host with the same interface, so
  `RswEffectRenderer` and the effect picker don't change. The editor starts the host
  with `wine` when the DLL and the host are found; without Wine, or if the host dies,
  effects stay markers, as now, and the log says why once.
- Fallback if Wine fails: draw the effects maps use most (torch, smoke, waterfalls,
  leaves, fog) with the editor's own emitter and STR code, from a table of what each
  looks like. (Not needed.)
- Done: `tools/ragfx-host/host.cpp`, `platform/HostProcess`, the shared
  `platform/RagfxProtocol.h`, the hosted path in `RagEffects.cpp`
  (optional, off by default: the settings' "Effect previews under Wine", or
  `BROWEDIT_RAGFX=wine` / `off` for one run; `BROWEDIT_WINEPREFIX` picks the prefix,
  `BROWEDIT_RAGFX_DEBUG=1` counts messages); tests in `tests/test_ragfx.cpp`, the last one
  the DLL drawing waterfall 349 under Wine. On the way: `objects.add_effect` never
  registered the effect with the map's effect renderer, so it stayed a marker, and its
  repeat time 0 started it again every frame; now registered, and the effect's own repeat
  time by default, as the object picker. After the first try by hand: one game mode per
  id in the host (all maps shared one, and closing the picker's preview crashed the DLL),
  a crash report instead of Wine's dialog, and Wine made opt-in.

### M17: effects over remote commands

- `effects.find {words}`: the game's effect list searched by name and description
  ("torch", "smoke", "waterfall"): id, name, description, and whether the editor can
  show it (STR, emitter, RagEffects).
- `effects.used {map}`: which effects a game map uses, how many and where, as
  `models.find {map}` does for models: what Payon or Hugel do with their torches.
- `objects.add_effect` takes an emitter's settings (texture, colour, rate, size, life,
  gravity, speed, radius, blend modes), and `objects.set` changes them: smoke, mist,
  leaves and sparks made to measure. Saved in the map's effect `.lub`, as the GUI does.
- `effects.preview {effect_id or emitter}`: a contact sheet of an effect over a second,
  so a script can see what an id looks like before placing it.
- `view.screenshot` draws effects at a chosen moment (`time`), so pictures of a map
  show its torches lit.

### M18: compiled `.lub` effect scripts without GrfCL

The game's effect scripts are Lua 5.1 bytecode holding data only (a table of emitters).
The editor embeds Lua 5.2, which can't load 5.1 bytecode, and decompiling needs GrfCL.

- A reader for Lua 5.1 bytecode data files: header, constants, and the few instructions a
  table constructor uses (new table, load constant, set field, set list, set global);
  anything else is refused, so nothing in a file is run. Tested against the game's
  effecttool scripts (decompiled once with GrfCL on Windows for the expected tables).
- Used on both systems; GrfCL stays an option on Windows. Maps such as Christmas
  Prontera then open on Linux with their emitters.

### M19: gaps from building whole maps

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
- The host: a CI job that builds `ragfx-host.exe` and, with Wine on the runner, launches
  an effect and reads back a non-empty render queue (skipped when the DLL is missing).
- The `.lub` reader: unit tests on small bytecode files made with Lua 5.1, and refusal of
  files with code in them.
- Remote commands end to end with no game data: emitter settings set and read back, saved
  and reloaded; `walk.from_ground` keeping hand-set cells; deletes by name.

Rough effort: M16 three or four sessions (the fallback about as much), M17 two,
M18 one or two, M19 one or two.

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
