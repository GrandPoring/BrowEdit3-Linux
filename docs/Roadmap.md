# Roadmap

Status: 0.4 released (2026-12-29). 0.5 planned below, not started. Branch `v0.5` from
`dev`, one `feature/<name>` per milestone, merged with `--no-ff` (ADR 0016).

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

### M11: cinematic mode in the GUI
Found making a 55-second shot of a test map (the first real recording on Linux).
- [ ] Keyframes that can be found: a new map's first keyframe is put at (50, 50, 50) in
      world units, a corner of the map, and with one keyframe there's no path to see.
      Put it at the current camera; add **Add keyframe at the camera** and **Go to
      keyframe** buttons. Check the report that keyframes and the camera didn't show at all
      (the path isn't drawn while the preview box is ticked).
- [ ] Positions in cells and height, as the rest of the editor and the remote commands
      use, instead of world units with Z running north to south (world units in a tooltip).
- [ ] "Look in movement direction" as the keyframe *before* a stretch is unfinished
      (a TODO upstream: the camera keeps its last direction).
- [ ] Turning: the turn rate grows with the time since the last rotation keyframe, so a
      long stretch whips round at its end. A rate that doesn't depend on how long the
      stretch is.
- [ ] Past the last keyframe the camera jumps back to the first (the tracks wrap). Stop at
      the last keyframe, or make the length follow it.
- [ ] Video export: the file name is relative to the folder BrowEdit was started from
      (a recording landed in the source checkout). Default next to the map, with a save
      dialog. A codec choice: H.264 (plays everywhere) besides H.265; ffmpeg's errors shown
      in the editor, not only on the console.
- Upstream bugs among these are noted as upstream bugs in the release notes.

### M12: cinematic remote commands
- [ ] `cinematic.get`, `cinematic.set`: the length and both tracks, keyframes in cells and
      height; position keyframes with their curve handle, rotation keyframes with the
      focus type (point, movement direction, fixed), target and turn speed. One undo step.
- [ ] `cinematic.frame {time}`: a screenshot of what the camera sees at that time, so a
      shot can be checked without recording it.
- [ ] `cinematic.record {file, fps, width, height, codec, quality}`: starts the export and
      answers at once; `cinematic.status` gives progress, like `light.bake`.
- [ ] A check that a path doesn't pass through models (the camera inside a tree), as
      `cinematic.check` or in `cinematic.get`'s answer.

### M13: pictures for checking a map
Pictures that scripts, tests and assistants take to see whether a map looks right.
- [ ] `view.screenshot` options: `selection: false` (default) hides the selection outline
      and gizmos; `fog: true` draws fog as the game does (the editor can, its view toggle
      is just off); `grid: false`.
- [ ] A camera at a point: `view.look_from {x, y, height, toward: {x, y, height}}`, for
      ground-level pictures (along a road, at a fence, under a tree). `view.look_at`
      only orbits a point, and a close orbit ends up inside models.
- [ ] `view.select {ids}`: select objects in the editor so the person at it sees which
      ones a script means; `view.select {}` clears.
- [ ] Several pictures in one call: `view.screenshots {views: [...]}`, as one contact
      sheet, for a review that needs twenty angles.
- [ ] Maybe: `view.stats`: models, triangles and lights in view from a camera, to find
      the heavy spots of a map (a test map slowed down in the game client; unknown why).

### M14: map.resize
The 0.4 notes list it as a known limit: the GUI's crop has no undo, keeps objects outside
the new edges and leaks the tiles it cuts.
- [ ] `map.resize {left, right, top, bottom}` in tiles, growing (new tiles flat, with a
      texture given) or shrinking each side. Objects move with the ground; those left
      outside are removed and listed in the answer. Water zones, walkability and the
      lightmap follow. One undo step.
- [ ] The GUI's crop on the same code, so it gains undo and the fixes.

### M15: leftovers
- [ ] The "data folder not found" warning box: it shows only when BrowEdit's own `data/`
      folder (shaders, hotkeys) is missing, so it's not seen in normal use. A test that
      starts the editor without it and checks the box comes up (zenity) and the editor
      exits.
- [ ] Model editor: a test that it opens a model, imports a `.glb` and saves an `.rsm`
      (the ground for 3D models, below).
- [ ] Docs: tick what's done in LinuxPort.md's Phase 6 list (sound preview, a real
      cinematic recording).

### Tests
- End to end in CI, with no game data: a camera path set and read back, a frame at a
  time, a short recording (ffmpeg on the runner), screenshots with and without selection
  and fog, resize both ways with undo.
- Unit tests: keyframe coordinate conversion, turn rate, resize bookkeeping.

Rough effort: M11 two or three sessions; M12 two; M13 one or two; M14 two; M15 one.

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
