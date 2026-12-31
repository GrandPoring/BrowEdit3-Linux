# Plan: remote commands (BrowEdit3 for Linux 0.3)

Status: 0.3 released (M0 to M6) and 0.4 released (M7 to M10), both 2026-12-29. 0.5's
commands (M12 to M14): [Roadmap.md](Roadmap.md).

## Goal

Other programs can drive a running BrowEdit: open a map, look at it, place and edit
objects, shape the ground, set walkability, light it, save. Every change shows live in
the editor and can be undone like an edit made by hand.

Uses: end-to-end tests of the real editor in CI, scripts for repetitive edits, and tools
built on top, such as an AI assistant's bridge (kept in its own repository; it talks to
the editor only through what's described here).

## Principles

1. **One place for behaviour.** Commands call the same undo actions the GUI uses
   (`Map::doAction` with `browedit/actions/*`). There's no second code path for "a
   remote version" of an edit, so a bug in an edit shows by hand too, and a fix fixes
   both.
2. **The editor describes its own commands.** `commands.list` returns every command's
   name, description and argument schema (JSON Schema), so clients can be generic.
3. **A versioned protocol.** `editor.ping` reports the protocol version. Adding a command
   or an optional argument keeps the version; changing or removing one raises it. This
   document's protocol section is the contract.
4. **Off by default, local only.** The socket only exists when the editor is started
   with `--remote`, and only the user's own programs can reach it.
5. **Each command is one undo step**, labelled with the command (`remote: add model ...`),
   visible in the Undo stack.
6. **Every command is logged** (a "Remote commands" window, and a file) with its exact
   JSON, so any problem can be replayed with `tools/browedit-cmd`.

## Telling problems apart

When something goes wrong through a client, the first of these that fails says where the
bug is:

1. the same edit by hand in the GUI: an editor bug;
2. the same command with `tools/browedit-cmd` (copy the JSON from the log): the command
   layer;
3. only through the client: the client.

Errors name their layer: `protocol` (bad JSON, unknown command, wrong version),
`arguments` (failed validation), `editor` (the edit failed or threw).

## Protocol (version 1; docs/adr/0019-remote-commands.md)

- Start the editor with `--remote` (and `--remote-socket <path>` to choose where). It
  listens on a Unix socket, owner-only, at `$XDG_RUNTIME_DIR/browedit3/remote.sock` by
  default. Not available on Windows yet (later: the same messages over a local TCP port
  with a token).
- One JSON object per line, each way:
  - request: `{"id": 7, "command": "objects.add_model", "args": {...}}`
  - answer: `{"id": 7, "ok": true, "result": {...}}`, or
    `{"id": 7, "ok": false, "error": {"layer": "arguments", "message": "..."}}`
- A connection may send several requests; they're answered in order.
- Commands run on the **main thread**, at the start of a frame, so they never race the
  renderer or the GUI. Slow ones (loading a map, the lightmapper) answer when done; the
  client waits.
- Arguments are checked against the command's schema before it runs; unknown arguments
  are refused.
- `editor.ping` returns `{"protocol": 1, "editor": "..."}`. Adding commands or optional
  arguments keeps the protocol version; changing or removing them raises it.
- Every request and answer is written to `remote.log` beside the socket.
- Images (screenshots) come back as base64 PNG in the result.

### Commands so far

| Command | Does |
|---|---|
| `editor.ping` | protocol and editor version |
| `commands.list` | every command, its description and argument schema |
| `editor.quit` | closes the editor; refuses with unsaved changes unless `discard_changes` |
| `map.info` | the active map: name, size in tiles and cells, version, object counts, unsaved changes; the open maps |
| `map.list` | maps in the GRFs and the RO folder, by part of the name |
| `map.open` | opens a map (or makes an open one active) |
| `map.new` | `name`, `width`, `height` (ground tiles): an empty map, opened |
| `map.close` | closes a map (default the active one; `others: true` all but the active), freeing it; refuses unsaved changes unless `discard_changes` |
| `map.resize` | grows or cuts the map at each edge, in tiles; objects move with the ground, those left off are deleted and listed; new ground flat at a height, painted if a `texture` is given; one undo step |
| `map.save` | saves into the RO folder's `data\`; `as` a new name (refuses to overwrite unless `overwrite`) |
| `objects.list` | objects by `type`, `name`, `area`; id, position in cells, model or sound |
| `objects.get` | one or more objects, by id or `name`/`names`: rotation, scale, ground height, the type's properties; a model's box (cells it covers, bottom and top); a particle emitter's settings (`emitter`) |
| `objects.add_model` | a model at a cell, on the ground unless `height`; `rotation`, `scale` |
| `objects.add_light` | a light, 15 above the ground by default; `color`, `range`, `intensity` |
| `objects.add_sound` | a sound (`.wav` under `data\wav\`); `vol`, `range`, `cycle` |
| `objects.add_effect` | an effect by id; `loop`; a particle emitter (974) takes `emitter` settings: `texture`, `color` [r, g, b, a], `rate`, `size`, `life`, `scale` [min, max], `gravity`, `dir1`, `dir2`, `radius`, `rotate_angle` [x, y, z], `speed`, `srcmode`, `destmode`, `maxcount`, `zenable`, `billboard_off`, `eternity`. Saved in the map's effect `.lub`, as the GUI saves them |
| `objects.move` | `to` a cell (one object; keeps its height above ground) or `by` an offset |

Objects are picked by `id`, `ids` or `names` in `objects.move`, `objects.rotate`, `objects.scale`, `objects.set` and `objects.delete`. A name is `group\name` as `objects.list` gives it, or the name alone if only one object has it. Ids renumber when objects are added or removed; names don't, so use names across several steps.

| `objects.rotate`, `objects.scale` | models only (lights, sounds and effects keep no rotation or scale in the file) |
| `objects.set` | type properties (light colour, range...; model animation...; an emitter's `emitter` settings; name) |
| `objects.delete` | as the Delete key; answers with what it removed (name, type, place) |
| `objects.scatter` | many models over a region on a jittered grid: `spacing`, random turn and `scale`, keeping clear of `avoid` places, existing models' boxes and water; a `seed`; one undo step |
| `batch` | several commands as one undo step, all or nothing (not map, editor, edit or bake commands) |
| `edit.undo`, `edit.redo`, `edit.history` | the map's undo steps; each command is one, labelled `remote: ...` |
| `models.find` | models by `query`, `folder`, or the game `map` that uses them (tags.json) |
| `models.info` | a model's own size: width and depth in cells, height |
| `models.reload` | reads models again after their files changed (the editor keeps what it has read), with their textures; placed copies are redrawn. Without `models`, all of them, as the GUI's reload hotkey |
| `models.preview`, `textures.preview` | one picture of up to 64 models or textures in a grid, read left to right, top to bottom in the order given; the answer gives each one's row and column (and a model's size). A model is shown as the map shows it unturned, from the south-west and above |
| `textures.find` | the same for ground textures |
| `sounds.find` | the same for sounds |
| `effects.find` | the game's effects by words (name, description, id), with how the editor shows each now: `native`, `emitter` (from the map's `.lub`), `dll` or `marker`; `native: true` for only those it draws |
| `effects.preview` | a contact sheet of one effect over time (`frames`, `seconds`), as the editor draws it, on its own: by `effect_id`, or a particle emitter's `emitter` settings; `distance`, `pitch`, `yaw`, `look_height` aim the camera; `drawn` says whether anything showed (a marker-only effect shows nothing) |
| `effects.used` | which effects a game map uses, without opening it: per id the count, name, how it's shown, the repeat times, and the first `places` (cells, height) |
| `view.get` | where the camera looks, in cells; pitch, yaw, distance, top-down |
| `view.look_at` | aims the camera at a cell or an object; top-down (orthographic) view |
| `view.look_from` | the camera at a place, looking toward another (heights default to the ground's); may look up |
| `view.screenshots` | up to 36 views (`look_at` arguments, `from`/`toward`, or a cinematic `time`) in one contact sheet; the camera is put back |
| `view.select` | selects objects in the editor, so the person at it sees which ones are meant; `[]` clears |
| `view.stats` | models in view with their triangles (the heaviest ten), lights, effects and sounds in view |
| `view.screenshot` | the view as JPEG (default) or PNG, base64, without the editor's gadgets or the selection outline; `walk` draws walkability over it, `models: false` leaves models out, `icons` shows object icons, `selection` the selection outline, `fog` the map's fog, `effects_frames` lets the map's effects run that many frames first (60 a second) so torches are lit and smoke is rising; also in `view.screenshots` |
| `ground.heights` | `raise`, `set`, `flatten`, `smooth`, `noise` (hills) over a region: `area`, `circle` (with `falloff`) or `all`; `edge: "cliff"` moves whole tiles, leaving a drop |
| `ground.paint` | a texture over a region's tiles, repeating every `scale` tiles; adds it to the map's list; `rotate` (clockwise from above, north up) and `flip` for edge and corner pieces; `align: "area"` starts the copies at the area's corner |
| `ground.tiles` | the textures of an area as text: a letter per texture and a digit for its turn, a tile each |
| `ground.walls` | textures the walls where neighbouring tiles differ in height (cliffs), as Wall Edit mode; `width`, `offset`, `top`, `bottom`, `flip`; `remove` |
| `fog.get`, `fog.set` | the fog as the editor shows it, with its entry for `fogParameterTable.txt` |
| `ground.copy` | heights, textures, walls and walkability of an area of another open map, to a place on the active one; `raise` |
| `objects.copy` | the objects standing in an area of another open map, to a place on the active one, keeping their height above the ground |
| `ground.textures` | the textures the ground uses, with tile counts |
| `ground.heights_get` | the ground's heights over an `area` in one call, rows north first; `step` reads every n-th cell (and the edges); at most 10000 |
| `ground.at` | one cell: ground height, texture (with its turn, scale and corners on the image), walkability and its height |
| `walk.get` | walkability as text, one character a cell, north first |
| `walk.set` | `walkable`, `blocked`, `water` or `cliff` over a region's cells; marks them as set by hand (kept in the map's `.extra.json`) |
| `walk.from_ground` | walkability from the ground and models, as AutoGat; `models`: block (below `clearance`, default 10), raise or ignore; a model's `gatType` sets its cells; `water`; `max_step`; keeps the cells set by hand with `walk.set` (`kept`) unless `overwrite: true` |
| `water.get`, `water.set` | level (up positive), type, waves; in every zone or one (`zone`, `at`); `split` into zones |
| `light.get`, `light.set` | the sun (longitude, latitude), diffuse, ambient, intensity, lightmap ambient |
| `light.bake` | starts the lightmapper (CPU by default; `quality`, `shadows`, `gpu`, `threads`); one undo step |
| `light.status` | whether a bake runs, and its progress |
| `cinematic.get`, `cinematic.set` | the camera shot: length, positions (cells, height, curve handle; smooth if left out) and rotations (look at a point, where it's going, or a fixed way as yaw and pitch; turn speed); one undo step |
| `cinematic.frame` | a picture of what the shot's camera sees at a time, with where it is |
| `cinematic.check` | where the path goes through a model or under the ground, as time ranges |
| `cinematic.record`, `cinematic.status`, `cinematic.cancel` | records the shot with ffmpeg (H.264 or H.265, size, fps, a part of it), in the background; progress, and what happened |

Object ids are their order in the map: they change when objects are added or removed.
Model and texture names come relative to `data\model\` and `data\texture\`, in UTF-8.

### Trying it

```sh
./browedit3 --remote &
tools/browedit-cmd editor.ping
tools/browedit-cmd map.new '{"name": "test", "width": 40, "height": 40}'
tools/browedit-cmd map.info
```

## Coordinates

Positions are **walkability cells** (`x`, `y` as in `@warp map x y`: the `.gat` grid, two
per ground tile), plus a height where it matters. Commands convert to ground tiles
(`.gnd`) and world units (`.rsw`, origin at the map's centre, height negative upwards)
inside, with tests on the conversions. An ADR pins this down.

## Milestones

Each is usable on its own and ends with something real made with it.

### M0: the spike
- `--remote` opens the socket; `editor.ping` (version, protocol) and `commands.list`.
- `map.info` on the open map, run on the main thread.
- CI runs the real editor under Xvfb with Mesa (software OpenGL, the same drivers as the
  dev container), creates an empty map and drives it over the socket: the base for every
  later end-to-end test. (Maps can't load without OpenGL: textures go to the GPU when
  created.)
- `tools/browedit-cmd`: sends one command, prints the answer.
- ADR: the remote command interface (transport, threading, versioning, safety).

### M1: looking
- `map.open`, `map.info` (size, version, water, light), `map.list` (maps in the GRFs).
- `objects.list` (by type, name, area), `objects.get`.
- `models.find` (by name, folder, or `tags.json`'s `map:` tags: "models used in payon"),
  `textures.find`.
- `view.look_at`, `view.screenshot` (perspective, or top-down over an area; PNG, 1024 px
  wide by default).

### M2: objects
- `objects.add_model`, `objects.add_light`, `objects.add_sound`, `objects.add_effect`.
- `objects.move`, `objects.rotate`, `objects.scale`, `objects.set`, `objects.delete`, on
  one object or several.
- `edit.undo`, `edit.redo`, `map.save` (only into the RO folder's `data/`).

### M3: ground and walkability
- `ground.heights` (raise, set, flatten, smooth, noise; over an area, a circle with a
  soft edge, or the whole map). Corners shared by neighbouring tiles move together.
- `ground.paint` (a texture over tiles; adding it to the map is part of the same step,
  so no separate `textures.add`), `ground.textures`, `ground.at`.
- `walk.set` (walkable, blocked, water, cliff; over cells), `walk.from_ground`.
- `water.get`, `water.set` (level, type, waves).
- Found on the way: a bare `abs()` on floats is the integer one on Linux, so rays hit
  beside triangles (`feature/fix-float-abs`).

### M4: light
- `light.get`, `light.set` (sun direction, ambient, diffuse, intensity); lights come
  from M2.
- `light.bake` starts the lightmapper and answers at once; `light.status` reports progress.
  The CPU baker by default: it runs on its own thread and works under software OpenGL.
- Done on `feature/remote-ground` with M3: the light commands share its region and
  undo helpers.

### M5: new maps, into the game
- `map.new` (size in tiles) and `map.save` with `as` (from M0 and M2); a base texture is
  `ground.paint` with `all` (M3).
- `tools/rathena-add-map <rathena> <map> --data <RO>/data --grf <RO>/<map>.grf`: what was
  done by hand for the `test02` check in 0.2. It adds the map to rAthena's import files
  (`db/import/map_index.txt` with the next free number, `conf/import/map_conf.txt`) and
  writes its walkability into `db/import/map_cache.dat` as rAthena's `mapcache` tool does
  (walkable cells under the `.rsw`'s water become type 3), without building that tool.
  Running it again refreshes the cache only. `--grf` packs the `.rsw`, `.gnd` and `.gat`
  into a GRF for the client, to list first in `DATA.ini`. Restart the map server, then
  `@warp <map>`.
- Checked against a server's real `map_cache.dat`: the cells match byte for byte for the
  maps whose data is the same version (comodo, hugel, jawaii, moc_fild01).
  `tests/test_rathena_add_map.py` runs it on a made-up rAthena folder, in CI.

### M6: what the first full map missed (0.3, done)
Building a whole map through the commands (the chapel, 2026-12-28) showed these gaps:
- **Model size:** `objects.get` and `objects.list` give each model's box in cells and
  its height, so things can be placed around a building without measuring screenshots.
- **Walkability to read:** `walk.get` answers a region as text, one character a cell;
  `view.screenshot` can draw the walkability over the map, as Gat mode does.
- **Many objects at once:** `objects.scatter` (models over a region, spacing, areas and
  models to keep clear of, random turn and scale, a seed) and `batch` (several commands
  as one undo step, all or nothing).
- A model's place (its matrix and box) is worked out by `RsmRenderer::calculateMatrix`,
  which drawing calls and commands can call before the next frame. A model added
  earlier in the same batch has no meshes for the rays yet, so `walk.from_ground` refuses
  to run then rather than miss it.

## 0.4: maps that look finished

0.3 made whole maps, but textures meet with hard seams (a road against grass), cliffs
have no walls, and learning a set of models or textures took a scratch map and a
picture. The editor's GUI already does most of what's missing; these commands reach it.
Branch `v0.4`, one `feature/remote-<name>` per milestone (ADR 0016).

### M7: previews (done)
- `textures.preview {textures: [...]}`: one picture with the textures side by side, in a
  grid read left to right, top to bottom, in the order given (the answer lists it), so
  there's no question which is which. Made from the image files, without OpenGL.
- `models.preview {models: [...]}`: the same for models, each drawn small from the
  object picker's thumbnail camera, with its size in cells.
- Found on the way: the model shader's switches (fog, lighting, textures, culling) are
  shared and set by each map view's frame. Fog is on until a map view turns it off, and
  with no map it covers everything: previews set the switches themselves and put them
  back. The picker's camera draws upside down (the GUI flips the thumbnails when showing
  them); previews turn the picture upright. (0.6: that turn left the picture mirrored and
  seen from the north; previews now use the map's own orientation, see M20.)

### M8: ground detail (done)
- `ground.paint` turns and flips: `rotate` (0, 90, 180, 270) and `flip` (horizontal,
  vertical), as the texture brush's flips do, so edge and corner pieces (a path's side,
  a curve) can face any way. With `scale: 1` each tile shows the whole texture, as edge
  pieces are drawn.
- `ground.tiles {area}`: the textures of an area as text, one entry a tile, with each
  tile's turn, to check a border before looking.
- `ground.walls {area, texture, ...}`: textures on the sides between tiles of different
  height (cliffs, terraces, a well's edge), as Wall Edit mode adds them: width, offset,
  top and bottom from the heights or given; `remove` and flips too.
- Walls need a drop: `ground.heights` keeps corners shared between neighbouring tiles
  together, which makes slopes. `edge: "cliff"` moves whole tiles instead.
- Found on the way: Wall Edit mode lost one wall of a corner tile (its east and north
  walls share a cube, and one change per wall put the other's id back), fixed on
  `feature/fix-wall-corners`.

### M9: copying from a reference map (done)
- `objects.copy {from, area, to}` and `ground.copy {from, area, to}`: objects, or ground
  (heights, textures, walls, walkability), from an area of another open map to a place on
  the active one, as copy and paste between maps do in the GUI. For borrowing a whole
  corner of a game map: Prontera's fountain square, a Payon stair.
- `to` is where the area's south-west corner goes. The ground goes tile by tile, so
  areas and places round to even cells. Baked shadows aren't copied: bake again.
- Objects keep their group, rotation, scale and properties; their height is kept above
  the ground, so they sit on whatever ground is under them on the new map.

### M10: smaller (done)
- Water zones: `water.get` lists each zone with the cells it covers; `water.set` takes
  `split {width, height}`, and `zone {x, y}` or `at {x, y}` (a cell) to change one zone.
  Zones need a ground file of 0x108 or later (types and waves per zone: 0x109); a new
  map's is 0x107, so `upgrade: true` raises it to 0x109, as one undo step with the
  change. The game server reads one water level (the map file's), so walkability on the
  server follows the first zone; `walk.from_ground` follows each zone's.
- Fog: `fog.get`, `fog.set` (near, far, factor, color). The editor reads fog from
  `data\fogParameterTable.txt` and doesn't save it: the answer's `table_entry` is the
  map's entry for that file.
- The top-down view at short distances: not reproduced. The orthographic camera clips at
  ±5000, and since `view.look_at` centres on the ground's height every model shows at 60.
- Map resize: left out. The GUI's crop has no undo, keeps objects outside the new edges
  and leaks the tiles it cuts. The same is done safely, one undo step at a time, with
  `map.new` at the new size, then `ground.copy` and `objects.copy` from the old map.
  (0.5 has `map.resize`, and the GUI's crop on the same code: Roadmap.md, M14.)

## Tests

- **End to end, in CI:** the editor under Xvfb, driven over the socket: new map, add a
  light and a sound, change heights, set walkability, save, reload, compare. No game data
  needed.
- **With real game data, locally** (`BROWEDIT_TEST_GRF`, as in 0.2): open Prontera, add
  a model, save, check the bytes and the reloaded objects.
- **Unit tests:** coordinate conversions, argument validation, the message format.

## Safety

- Off unless started with `--remote`; the socket is owner-only.
- No command reads or writes outside the editor's sources (GRFs, the RO folder) and
  `data/`; saving goes into the RO folder.
- Every change is undoable; nothing reaches the disk unless `map.save` is called.

## Branches (ADR 0016)

`v0.3` from `dev`; `feature/remote-spike` (M0), `feature/remote-look` (M1),
`feature/remote-objects` (M2), `feature/remote-ground` (M3), `feature/remote-light`
(M4), `feature/remote-new-maps` (M5), each merged into `v0.3` when done. Editor bugs found
on the way: `feature/fix-<name>`, merged on their own.

Rough effort: M0 one or two sessions; M1 to M4 about two each; M5 one.
