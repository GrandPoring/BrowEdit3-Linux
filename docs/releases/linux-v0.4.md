Remote commands for maps that look finished: seamless ground textures, cliff walls,
previews of textures and models, copying from game maps, water zones and fog. Plus a fix
to Wall Edit mode.

## New

- **8 more remote commands** (53 in all):
  - `textures.preview`, `models.preview`: a contact sheet of textures, or pictures of
    models, as one image, with the size of each model in cells. To pick by looking
    rather than by name.
  - `ground.paint` turns (`rotate`) and mirrors (`flip`) textures, so edge and corner
    pieces join one texture to the next instead of a hard border.
  - `ground.tiles`: an area's textures and their turns, as text.
  - `ground.paint` `align: "area"` lays one whole copy of a texture over an area, wherever
    it starts; `ground.at` shows a tile's turn, scale and texture corners. Game maps such
    as Hugel paint at scale 4, an edge piece covering 8 x 8 cells.
  - `ground.heights` `edge: "cliff"`: raises or lowers whole tiles, leaving a drop to the
    neighbours instead of a slope.
  - `ground.walls`: textures the walls of drops (cliffs, terraces, steps), as Wall Edit
    mode does, or removes them.
  - `ground.copy`, `objects.copy`: copy an area of another open map (heights, textures,
    walls, walkability; or its models, lights, sounds and effects) to a place on the map
    being edited. To borrow a corner of a game map, or to make a map bigger or smaller.
  - `water.set` changes one zone of the water at a time, and splits the water into zones;
    `water.get` shows which cells each zone covers.
  - `fog.get`, `fog.set`: the fog as the editor shows it, and the map's entry for
    `data\fogParameterTable.txt`, where the game reads it.

  The commands and the plan behind them are in
  [docs/RemoteCommands.md](https://github.com/GrandPoring/BrowEdit3-Linux/blob/dev/docs/RemoteCommands.md).

## Fixed

- Remote commands placed objects on the walkability heights, which only follow the ground
  when `walk.from_ground` runs: after reshaping the ground, models and lights added
  without a height went in at the old height (inside a raised hill). They go on the
  ground now.
- Wall Edit mode lost one wall of a tile with walls on two sides: adding, re-applying or
  removing walls over a corner changed one of them only.
- Exporting video from Cinematic mode could corrupt memory and crash when the view's
  width times 3 wasn't a multiple of 4: reading the picture back wrote past its buffer.

## Running it

As 0.3: built on Ubuntu 24.04 for x86-64 (glibc 2.38 or newer).

```sh
sudo apt install libglfw3 zenity
tar -xzf browedit3-linux-x86_64.tar.gz
cd browedit3 && ./browedit3            # or ./browedit3 --remote
```

Or in a container, with only Docker on the host: see `.devcontainer/README.md` in the
repository.

## Good to know

- Water zones need a ground file of version 0x108 or later; a new map's is 0x107, and
  `water.set` raises it to 0x109 only when asked (`upgrade: true`). Older game clients
  can't read 0x109. The game server knows one water level, the first zone's.
- Fog isn't part of the map files: add the entry `fog.get` gives to the client's
  `fogParameterTable.txt`.
- Copied ground has no shadows: bake the lightmap again after copying.

## Known limits

- Remote commands are Linux only for now; the Windows build answers that they aren't
  available.
- No map resize command: the GUI's crop can't be undone. A new map at the new size, then
  `ground.copy` and `objects.copy` from the old one, does the same.
- As 0.3: no effect previews, no decompiling `.lub` scripts, encrypted GRF entries are
  skipped; Wayland and the model editor aren't tested yet.
