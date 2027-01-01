# BrowEdit3 for Linux

A native Linux port of [BrowEdit 3](https://github.com/Borf/BrowEdit3), Borf's map editor
for Ragnarok Online. It opens, edits and saves the same `.rsw`, `.gnd` and `.gat` maps,
reading data from GRF files or a client's `data` folder, without Wine.

The Windows version still builds from this repository as before; the port only adds to
it. This is an independent fork: changes here aren't sent upstream.

## Download

Ready-made builds for x86-64 Linux are on the
[releases page](https://github.com/GrandPoring/BrowEdit3-Linux/releases). The newest is
**0.2**, which shows Korean names as Korean. Everything opens and works on Ubuntu 24.04
with Intel and NVIDIA GPUs, with some limits (no effect previews, for one) listed in the
release notes.

```sh
sudo apt install libglfw3 zenity
tar -xzf browedit3-linux-x86_64.tar.gz
cd browedit3 && ./browedit3
```

Effect previews (torches, smoke, waterfalls) come from `RagEffects.dll`, a closed Windows
library. Optionally, with Wine installed (`sudo apt install wine64`) and "Effect previews
under Wine" on in the settings, the editor runs it through `ragfx-host.exe`, which comes
with the build; otherwise effects show as markers
([ADR 0020](docs/adr/0020-rageffects-under-wine.md)).

## Build it

In a container, with only Docker on the host (or VS Code's "Reopen in Container"):

```sh
BROWEDIT_RO_DIR=/path/to/your/ro-client .devcontainer/setup-host.sh
cd .devcontainer
docker compose run --rm browedit .devcontainer/browedit.sh test   # build and test
docker compose run --rm browedit .devcontainer/browedit.sh run    # start the editor
```

The container sees only this checkout and the RO folder you name; see
[.devcontainer/README.md](.devcontainer/README.md).

Or on the host (Ubuntu 24.04; clang only, GCC can't build the editor):

```sh
sudo apt install build-essential clang cmake libglfw3-dev zlib1g-dev libgl-dev zenity
sudo apt install g++-mingw-w64-x86-64 wine64   # optional: builds and tests ragfx-host.exe (effect previews)
CC=clang CXX=clang++ cmake -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

More in [docs/LinuxPort.md](docs/LinuxPort.md#building-on-linux-so-far). The Windows build
is unchanged: open `BrowEdit3.sln` in Visual Studio.

## Using BrowEdit

The user manual is in [docs/](docs/Readme.md), the same pages as the editor's Help
window: configuration, object editing, lightmapping, and the map file formats.

## How the port is done

- [docs/LinuxPort.md](docs/LinuxPort.md): the plan, phase by phase, with what was
  tested and what broke on Linux.
- [docs/adr/](docs/adr/README.md): the decisions and why they were made.
- [docs/Roadmap.md](docs/Roadmap.md): what's next (0.5) and later.
- Tests: `tests/` (doctest, run with `ctest`). CI builds Windows and Linux on every push.
