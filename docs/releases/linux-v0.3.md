Remote commands: another program can drive a running BrowEdit, to look at maps and
build them. Plus a tool to put a new map on an rAthena server, and fixes found on the way.

## New

- **Remote commands** (`browedit3 --remote`): the editor listens on a local socket, owner
  only, for one JSON request a line and answers each. Scripts, tests and assistants can
  use the editor as a person would, and you watch it happen. Every change is one undo
  step, in the same history as your own edits, and nothing is saved until asked.
  45 commands:
  - maps: open, new, close, save (under a new name), list the game's maps;
  - objects: list, add (models, lights, sounds, effects), move, rotate, scale, change,
    delete, scatter many over an area, and model sizes in cells;
  - the ground: heights (raise, flatten, smooth, hills), textures, walkability (set by
    hand, or worked out from the ground and models), water;
  - light: the sun's settings, and baking the lightmap;
  - looking: aim the camera at a cell or object and take a screenshot, optionally with
    walkability drawn over it; find models, textures and sounds by name, folder or the
    game map that uses them;
  - undo, redo, history, and `batch` (several commands as one undo step, all or nothing).

  Positions are walkability cells, as `@warp` counts them. `commands.list` describes
  every command and its arguments. The protocol, the commands and the plan behind them
  are in [docs/RemoteCommands.md](https://github.com/GrandPoring/BrowEdit3-Linux/blob/dev/docs/RemoteCommands.md)
  (and ADR 0019).
- `tools/browedit-cmd`: sends one command from a shell:
  `tools/browedit-cmd objects.list '{"type": "light"}'`.
- `tools/rathena-add-map <rathena> <map> --data <RO>/data --grf <RO>/<map>.grf`: puts a
  saved map on an rAthena server (map index, map list, and its walkability in the map
  cache, as rAthena's `mapcache` tool writes it, without building that tool) and packs
  its files into a GRF for the client. Running it again refreshes the cache only.

## Fixed

- A new map saved with File > Save couldn't be opened again ("type must be number, but
  is null"): its cinematic length started unset.
- Rays hit up to a triangle's size beside it on Linux, because a bare `abs()` on a float
  is the integer one there: picking with the mouse near slopes, and walkability worked
  out next to slopes, came out wrong. The lightmapper's grid walk had the same call.
- Exporting a JPEG returned freed memory.

## Running it

As 0.2: built on Ubuntu 24.04 for x86-64 (glibc 2.38 or newer).

```sh
sudo apt install libglfw3 zenity
tar -xzf browedit3-linux-x86_64.tar.gz
cd browedit3 && ./browedit3            # or ./browedit3 --remote
```

Or in a container, with only Docker on the host: see `.devcontainer/README.md` in the
repository.

## Good to know

- Remote commands are off unless BrowEdit starts with `--remote`. The socket is in
  `$XDG_RUNTIME_DIR/browedit3/` (or `--remote-socket <path>`); each request and answer
  is logged to `remote.log` beside it.
- Saving through the commands writes into the RO folder's `data\`, as File > Save does.
- `light.bake` uses the CPU lightmapper unless asked for the GPU one.

## Known limits

- Remote commands are Linux only for now; the Windows build answers that they aren't
  available.
- Ground textures change a whole tile at a time; edge and corner pieces can't be turned
  yet, so borders between textures are hard (planned for 0.4).
- As 0.2: no effect previews, no decompiling `.lub` scripts, encrypted GRF entries are
  skipped; Wayland and the model editor aren't tested yet.
