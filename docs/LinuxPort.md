# Linux port plan

Goal: build and run BrowEdit 3 natively on Linux (no Wine), while keeping the Windows
build working. We assume the upstream maintainer
([Borf/BrowEdit3](https://github.com/Borf/BrowEdit3)) can't be reached, so this is an
independent fork ([ADR 0002](adr/0002-independent-fork.md)).

Decisions are recorded in [`adr/`](adr/README.md).

## Starting point

Surveyed on 2026-12-27 at upstream commit `1c9f1ed`.

- The core is already portable: GLFW, OpenGL (glad), ImGui, glm, Lua/sol2, zlib,
  lzma, grflib, tinygltf, stb, json. All of them are bundled as source except GLFW,
  which is bundled only as Windows `.lib`/`.dll` files.
- About 115 source files and ~40,000 lines in `browedit/`. About 20 of the files
  call Windows APIs; about 13 more include `Windows.h` without using it.
- A clang syntax check on Linux fails in 100 of 116 files at first. With four
  mechanical fixes, 83 still fail, with ~130 distinct errors, many of them knock-on
  errors from a few missing headers.
- `data/RagEffects.dll` (map effect previews) is a closed, prebuilt Windows DLL with
  no source in the repo.
- Three files in `browedit/` aren't in the Visual Studio project and don't compile
  (`util/MapSkyDataParser.cpp`, `actions/WaterZoneSelectAction.cpp`,
  `windows/ObjectSelectWindow.Objects.cpp`): dead code, not part of the port.

## Principles

1. **The Windows build must keep working** after every step
   ([ADR 0002](adr/0002-independent-fork.md)). Check it in the GitHub Actions Windows
   build (`.github/workflows/msbuild.yml`).
2. **Test-driven, and only what a test asks for** ([ADR 0003](adr/0003-test-driven-development.md)):
   red, green, refactor, then stop. Tests use doctest and CTest
   ([ADR 0004](adr/0004-doctest-and-ctest.md)).
3. **Small, isolated changes**, so upstream updates merge with few conflicts.
4. **One platform layer, few `#ifdef`s** ([ADR 0007](adr/0007-platform-layer.md)).
5. **Prefer small cross-platform libraries** to two hand-written versions (file
   dialogs, audio), each choice with its own ADR.

## Branches

See [ADR 0005](adr/0005-phase-branches-merged-into-dev.md) for the phases below (done,
up to Linux 0.1), and [ADR 0016](adr/0016-release-and-feature-branches.md) for what came
after: a `v<x.y>` branch per release, with `feature/<name>` branches merged into it.

- `master`: mirrors upstream. Add the remote once:
  `git remote add upstream https://github.com/Borf/BrowEdit3.git`
- `dev`: the port so far. Only finished phases and upstream syncs are merged into it.
- `phase/<n>-<name>`: one branch per phase below, from `dev`, merged into `dev` with
  `--no-ff` when its "done when" is met.

## Building on Linux (so far)

In a container, with only Docker on the host: see
[.devcontainer/README.md](../.devcontainer/README.md) ([ADR 0015](adr/0015-dev-container.md)).

On the host, on Ubuntu 24.04:

```sh
sudo apt install build-essential clang cmake libglfw3-dev zlib1g-dev libgl-dev
CC=clang CXX=clang++ cmake -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

This builds `build/browedit3`. It runs from a folder that has BrowEdit's `data/`, and
writes `config.json` and `imgui.ini` there, so rather than the repository root (where
`imgui.ini` is tracked) use a folder of its own:

```sh
mkdir -p ~/browedit3 && ln -sfn "$PWD/data" ~/browedit3/data && ln -sfn "$PWD/docs" ~/browedit3/docs
cd ~/browedit3 && /path/to/BrowEdit3-Linux/build/browedit3
```

File dialogs need `zenity` or `kdialog` at run time.

If GCC 14 is also installed, clang 18 uses its standard library and crashes compiling
`MapView.cpp`. Point it at GCC 13's:
`cmake -B build -DCMAKE_CXX_FLAGS=--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/13`
(the Linux CI job does this).

## Phases

### Phase 0: preparation (done)

- [x] Decisions recorded as ADRs (`docs/adr/`).
- [x] The Linux setup the port targets ([ADR 0009](adr/0009-linux-toolchain.md)).
- [ ] Add the `upstream` remote (before the first upstream sync).

### Phase 1: a CMake build (`phase/1-cmake`, done)

- [x] `CMakeLists.txt` at the root, reading its source list from `BrowEdit3.vcxproj`
      ([ADR 0006](adr/0006-cmake-reads-the-visual-studio-project.md)), with Windows-only
      files excluded (`lib/glad/src/wgl.c`). `Patcher/` isn't part of it.
- [x] doctest bundled in `lib/doctest/`, a `browedit_tests` executable, and CTest.
- [x] Bundled libraries built as static targets (lua, lzma, grflib, imgui and its
      backends, imGuIZMO, glad, stb, tinygltf).
- [x] GLFW and zlib from the system on Linux
      ([ADR 0010](adr/0010-system-zlib-on-linux.md): the bundled zlib calls Windows-only
      functions).
- [x] grflib built without edits: `__int64`, `_fseeki64`/`_ftelli64` and GNU89 inline
      rules set from CMake.
- [x] Same defines as the Visual Studio project, minus the Windows ones.
- [x] C++20; warnings on for our code, off for bundled libraries.
- [x] The `.vcxproj` is untouched, and the GitHub Actions Windows build passes (run #3).
      The workflow needed three fixes to run on the fork: it now runs on `dev` and
      `phase/**` (and by hand), its version step works with one-digit run numbers, and
      only upstream's `master` publishes releases.
- [x] Tests pass with clang 18 and GCC 13: zlib round trip, reading files from a tiny
      GRF (`tests/data/tiny.grf`), decoding a BMP from it, an LZMA stream, a Lua chunk,
      a glTF document, and an imgui frame without a window.
- [x] The editor target (`cmake --build build -t browedit3`, not built by default yet)
      reaches the Phase 2 compile errors.

Done when: `cmake -B build && cmake --build build` builds every bundled library and the
test executable on Linux, tests show each library works (one small use each, for
example a zlib round trip and reading a tiny GRF), and the editor target reaches the
compile errors of Phase 2.

### Phase 2: standard C++ fixes (`phase/2-compile-fixes`)

Changes that are correct on every compiler, with no `#ifdef`s. The check is the
`browedit_core` target: every editor file except the Phase 3 list (`PHASE3_PENDING` in
`CMakeLists.txt`) compiles in the default build.

- [x] `util/Util.h`: user-defined literals take `unsigned long long`, not `uint64_t`
      (blocked 63 files). Test: `tests/test_util.cpp`.
- [x] Includes with forward slashes and the real case (`BVH.h`, `MapView.Objectmode.cpp`).
- [x] Missing standard headers: `<list>` (`BrowEdit.h`), `<thread>` (`GatEditWindow.cpp`),
      `<cstring>` (`gl/FBO.cpp`), `<stdexcept>`.
- [x] `std::exception("text")` → `std::runtime_error("text")` (`Rsm.cpp`, `FileIO.cpp`).
- [x] Standard C++ where MSVC was lenient: `template<>` on `Rsw.cpp`'s specializations,
      `extern template` in `WaterEditWindow.cpp`, a forward declaration in `Map.h`, an
      invalid one removed from `WaterHeightChangeAction.h`.
- [x] `sprintf_s` → `snprintf` (5 files); `_stricmp` → `util::iequals` (3 files, tested).
- [x] `#include <Windows.h>` removed from 22 files that used nothing from it.
      `RagEffects.h` keeps the DLL handle as `void*`, so it no longer needs `Windows.h`.
- [x] **Comments ending in a backslash and a space** (12 places, e.g.
      `// remove data\model\ `): GCC and clang join the next line into the comment,
      MSVC doesn't, so on Linux the next line silently disappeared. Fixed, and
      `tests/test_sources.cpp` now fails if one comes back.
- [x] Linux builds use clang ([ADR 0011](adr/0011-clang-is-the-linux-compiler.md)): GCC
      rejects the `Gnd::Tile` union, used in ~140 places.
- Moved to Phase 3 (they're in Phase 3 files): `Util.cpp`'s `DataTypeGetInfo`, the GL
      debug callback's signature (`BrowEdit.glfw.cpp`), `<glfw/glfw3native.h>`
      (`Config.cpp`).
- `__int64` in grflib: done in Phase 1, from CMake.
- [x] The Windows build in CI.

Done when: every file not listed in Phase 3 compiles on Linux and still on Windows.

### Phase 3: the platform layer (`phase/3-platform`)

`browedit/platform/`: one header per feature, `*_linux.cpp` built by CMake on Linux,
`*_win32.cpp` listed in the `.vcxproj` for Windows. Tests: `tests/test_platform.cpp`.

| Feature | Was (file) | Now | Linux |
|---|---|---|---|
| Open, save and folder dialogs | `GetOpenFileName`, `GetSaveFileName`, `SHBrowseForFolder` (`util/Util.cpp`) | `platform/Dialogs.h` | portable-file-dialogs ([ADR 0012](adr/0012-file-dialogs-on-linux.md)); the Win32 code is unchanged on Windows |
| Error and warning boxes | `MessageBox` (`Config.cpp`, `Map.cpp`) | `platform/Dialogs.h` | portable-file-dialogs, and also printed to stderr |
| Run a program; pipe data into one | `CreateProcess` (`util/Util.cpp` for GrfCL, `windows/CinematicModeWindow.cpp` for ffmpeg) | `platform/Process.h` | `posix_spawn` through `/bin/sh`, with pipes |
| Open a URL or show a file | `ShellExecute` (`windows/HelpWindow.cpp`, `Map.cpp`) | `platform/Process.h` | `xdg-open` (shows the file's folder) |
| Play a sound from memory | `PlaySound` (`components/Rsw.Sound.cpp`, `windows/ObjectPickerAll.h`) | `platform/Sound.h` | miniaudio ([ADR 0013](adr/0013-sound-on-linux.md)) |
| Load a shared library | `LoadLibraryA`, `GetProcAddress` (`components/RagEffects.cpp`) | `platform/Library.h` | `dlopen` (`./libRagEffects.so`, `data/libRagEffects.so`) |
| Crash reports | BugTrap (`BrowEdit.cpp`) | BugTrap stays on Windows | `platform/CrashHandler.h`: prints a backtrace to stderr |

Done:

- [x] The table above, test-first where a test can run without a desktop, a sound
      device or a user (10 test cases).
- [x] `util/Console.cpp`, `BrowEdit.glfw.cpp`: these already had Linux branches from
      upstream; they now compile. Upstream's GLX code never had (`glxGetGPUIDsAMD`
      for `glXGetGPUIDsAMD`) and needs X11, so it's gone: on Linux the status bar
      shows free GPU memory but not the total on AMD.
- [x] `Util.cpp`'s `DataTypeGetInfo` redeclaration, `<GLFW/glfw3.h>`'s case, a
      `sprintf_s` with no arguments, Windows-only includes.
- [x] `PlaySound` with `SND_ASYNC` was given a buffer that was freed right after the
      call (it reads it while playing). `platform::playSound` keeps a copy.
- [x] The whole editor compiles and links on Linux with clang; `browedit3` is in the
      default build.
- [x] The Windows build in CI. The `*_win32.cpp` files, written on Linux, compiled on
      the first try once `snprintf` was replaced (grflib redefines it).
- Left as they were: the window icon (`WM_SETICON`, Windows only; Linux has no
      icon yet, Phase 6), the fast-GPU exports, memory use on Linux (upstream's
      `getrusage` code, which shows the peak, not the current use), the CPU counter in
      `Toolbar.cpp` (commented out upstream).
- Not ported: `windows/ObjectSelectWindow.Objects.cpp` still calls `PlaySound`, but
      it isn't in the project (dead code upstream).

Manual checklist, for a desktop (Phase 6 repeats it with real maps):

- [x] File dialogs: open a map, save as, pick the RO folder, pick ffmpeg; on GNOME
      (zenity). KDE (kdialog): not tested.
- [x] The "data folder not found" warning shows a box (0.5: tested end to end with a
      stand-in zenity; the editor now exits with an error code there).
- [x] Sound preview on a sound object. (The object picker's Play: not yet.)
- [x] Help window links open the browser; "export walkable minimap" opens the folder.
- [x] Cinematic video export with ffmpeg: ffmpeg starts and gets the pipe (a map with no
      camera tracks records 0 frames, as on Windows). A real recording: a 55-second
      1080p shot of a test map (2026-12-29).
- [x] A crash (e.g. `kill -SEGV`) prints a backtrace.
- [x] Phase 4: open a map from a GRF; from the client's loose `data` folder; save it
      and check the files land next to the originals, not in new folders. (A folder
      extracted on Linux with Korean names: not tested.)

### Phase 4: files and paths (`phase/4-paths`)

The editor keeps writing paths the Windows way (backslashes, any case, CP949 bytes for
Korean names); `platform::diskPath` turns them into real paths where they reach the
disk, and `platform::internalPath` goes the other way ([ADR 0014](adr/0014-paths-on-linux.md)).
Both do nothing on Windows. Tests: `tests/test_paths.cpp`.

- [x] GRF lookups unchanged (lowercase, backslashes).
- [x] Files on disk: `\` → `/`, each part found ignoring case; folder listings cached
      and re-read when a folder changes.
- [x] Korean names: a CP949 name finds the UTF-8 folder on disk; new folders are
      created in UTF-8; names read from disk become CP949, like the GRFs'. Uses
      glibc's `iconv`.
- [x] `FileIO`'s folder source (`util/FileIO.cpp`): opens, checks and lists through
      the two functions, which covers reading the editor's `data/` and loose RO files.
- [x] Every other place that opens, saves or creates something on disk (saving maps,
      models and lub files, backups, prefabs, light templates, hotkeys, tags,
      minimap and shadow/colour map images, exports, screenshots).
- [x] Dialog results come back in the editor's form, so the code that splits paths on
      `\` keeps working with Linux dialogs.
- [x] `config.json`, `imgui.ini`, backups: in the working directory, as on Windows;
      system-wide installs are a Phase 7 question (ADR 0014).
- [x] Checked without a display: `browedit3` reads `data\defaulthotkeys.json`, loads
      `data/` into FileIO and stops at `glfwInit` (no display).
- [ ] Done when: BrowEdit opens maps and textures from a GRF and from a loose `data`
      folder, including Korean-named folders. **Needs a desktop** (manual checklist).
- [x] A non-ASCII RO folder path on Linux (`/home/joão/ro`) was found, but showed
      as `joÃ£o` in the configuration. Since 0.2 it shows as named
      (`util::pathToUtf8`, ADR 0018).

### Phase 5: RagEffects (`phase/5-rageffects`)

See [ADR 0008](adr/0008-rageffects-optional.md).

- [x] Loading goes through `platform::Library` (done in Phase 3).
- [x] Every function is looked up with `Library::get` (tested); if one is missing,
      RagEffects says which, unloads the library and the editor runs without effect
      previews, as when there's no library at all.
- [x] The callers (`RswEffectRenderer`, the effect picker) already check
      `IsLoaded()` before each use; `getResourceNames` now checks too.
- [x] On Linux it looks for `./libRagEffects.so`, then `data/libRagEffects.so`.
- (0.6: the editor draws the game's map effects itself, from `data/effects/native.json`
      ([ADR 0021](adr/0021-native-map-effects.md)); the DLL under Wine through
      `ragfx-host.exe` is an option, off by default ([ADR 0020](adr/0020-rageffects-under-wine.md)).
      `BROWEDIT_RAGFX=native`, `wine` or `off` picks for one run.) Before that:
- Linux has no effect previews until a Linux build of RagEffects exists (it's closed
      source). Effects still show as markers and can be placed and edited.
- [x] Manual: on Linux, the start-up log says the library wasn't found once, and maps
      with effects open and render.

### Phase 6: run it and fix what breaks (`phase/6-testing`)

- [x] Start-up, configuration window, opening a map.
- [x] Every edit mode: object, texture, height, wall, gat, water, color, shadow,
      cinematic (each opens on Mesa; sprite mode has no code upstream).
- [x] Saving `.gnd` and `.gat` (0.2): `tests/test_mapfiles.cpp` loads and saves maps
      unchanged and compares the bytes. In CI with small made-up maps; locally with real
      ones from an unencrypted GRF:
      `BROWEDIT_TEST_GRF=/path/to/data.grf BROWEDIT_TEST_MAPS="prontera payon" ctest --test-dir build`.
      Twelve maps came out identical, except the leftover bytes after each texture name
      in `.gnd` files, which Gravity's tools leave and BrowEdit writes as zeros.
- [x] Saving `.rsw`: tested end to end since 0.3 (`tests/remote_e2e.py` saves maps with
      objects, light, water, fog and a camera shot, opens them again and compares).
- [x] CPU and GPU lightmappers (the GPU one needs GLSL 4.30; check Mesa and NVIDIA).
      CPU lightmapper on Mesa/Intel works. Note it lights only from light objects: official
      maps have none, so it flattens their baked shadows, as on Windows. The GPU lightmapper
      needs `GL_ARB_bindless_texture`, which Mesa's Intel driver lacks. On NVIDIA (PRIME offload) it
      works: shadows in about 0.3 s on Prontera.
- [x] Sound preview (Phase 5's check) and cinematic export (a real recording, 2026-12-29).
- [x] Model editor: its `.glb` import and `.rsm` saving are unit tested
      (`tests/test_modelimport.cpp`, 0.5); the window opens on Mesa.
- [ ] Wayland and X11 (GLFW 3.3 on Wayland can need `GLFW_PLATFORM` tweaks or
      XWayland).

Found while testing on a desktop (Ubuntu 24.04, Mesa):

- [x] Shaders used `texture2D()`, which the core profile removed; Mesa refused them
      (also a variable named `output`, a reserved word). Fixed, with a test.
- [x] GRFs didn't open: their paths from the dialog are in the editor's form and
      went to `grf_open` without `diskPath`. Same for the ffmpeg path. Fixed.
- [x] Opening Prontera hung for good. SpringRO's own GRFs are encrypted by its client
      (`spring.dll`); grflib read those entries as empty files, and the `.lub` loader's
      `while (!eof())` never ends on a failed stream. Now an unreadable GRF entry is
      logged and skipped (the next GRF's copy is used), and the loader stops on errors.
      Windows had the same hang. SpringRO maps need unencrypted files from its team.
- [x] Crash drawing the ground: `GndRenderer`'s `gnd` and `rsw` pointers were never
      initialized, and `render()` treats null as "not looked up yet". MSVC's heap
      often starts zeroed; Linux's doesn't. 32 such null-tested pointer members now
      default to `nullptr`. Builds default to `RelWithDebInfo`, so crash backtraces
      resolve to lines with `addr2line -f -C -e build/browedit3 <offset>`.
- [x] Crash in the object picker: model thumbnails are drawn with a
      `NodeRenderContext` whose `outlineFbo` was never set. All 82 pointer members
      in the editor's headers without a default now start as `nullptr`, and
      `tests/test_sources.cpp` fails on any new one (upstream merges included).
- [x] `.str` effect textures were looked up without their folder:
      `std::filesystem::path` only splits on `\` on Windows. New `util::parentPath`
      and `util::fileName` (tested) split the editor's paths on both systems; used for
      STR textures, "show in object picker" and the skybox names.
- [x] A GRF file read a second time was reported as unreadable: grflib leaves the
      error untouched for cached files. The error now starts as success.
- [x] Saving: `test01.rsw/.gnd/.gat`, `.extra.json` and the effect `.lub` landed in the
      RO folder's existing `data/` folders.
- [x] A light with a negative color channel (typed into the R/G/B fields, which ImGui
      doesn't clamp) turned the lightmap pink: negative values wrapped around in the
      color bytes. Both lightmappers now clamp to 0-255, and the color fields to 0-1.
      Upstream bug.
- [x] GPU lightmapper (NVIDIA) crashed gathering model triangles: a face with no
      valid texture has `texId = -1`, which was used as an index (`textures[-1]`).
      Now such faces, and textures that didn't load, keep -1 ("no texture"). An
      upstream bug; Windows reads out of bounds too.
- [x] Panels torn off the main window (ImGui multi-viewport) couldn't be moved,
      resized or docked back: GLFW 3.3 on Linux leaves them to the window manager.
      Multi-viewport is now off on Linux; panels stay inside the main window.
- [x] Korean object and texture names showed as Latin-1 garbage, on Windows too. Since
      0.2 they show as Korean, with a bundled Korean font, and the bytes written to maps
      don't change ([ADR 0018](adr/0018-korean-text.md)). Checked by saving a map as a new
      name unchanged: the `.gnd`, `.gat` and `.extra.json` came out identical, and the
      `.rsw` too apart from its own file names and the quadtree.
- The `.rsw` quadtree (bounding boxes, rebuilt on each save from the ground and the
      models' collision faces) differs slightly between two saves of the same map with
      the same version (under 0.01 on Prontera): animated models are measured in the pose
      they're in when saving. Upstream behaviour; harmless for the game. To save it
      exactly as loaded, turn off "Recalculate quadtree on save" in the configuration.
- Same as on Windows, not port bugs: Korean names in the terminal log (the bytes are
      printed as they are); `GPU(0 B / 0 B)` on Intel (Mesa doesn't report video memory).
- [x] Compiled `.lub` effect scripts needed GrfCL (a Windows .NET tool) to decompile;
      on Linux they were skipped. 0.6 reads them as data (`util/LuaBytecode.h`, M18).
      `mapskydata.lub` holds code and still needs GrfCL.
- [x] Configuration window: the GRF list's Up and Down buttons were cut off in a narrow
      window (they worked). The path field now gives up its width to the buttons. (0.2)
- [x] Configuration window: a GRF row's file dialog didn't start at the current file
      (Windows-only `:` check in `Config.cpp`); `platform::existingFile` now. (0.2)

### Phase 7: packaging and CI (`phase/7-ci`)

- [x] `.github/workflows/linux.yml`: on `dev` and `phase/**`, builds with clang on
      Ubuntu 24.04, runs the tests and uploads `browedit3-linux-x86_64.tar.gz` (the
      executable, `data/` and `docs/`) as a build artifact. Checked in a clean `ubuntu:24.04`
      container; not yet run on GitHub.
- [x] Linux build instructions in `docs/Readme.md`.
- [x] Releases: pushing a `linux-v*` tag builds the tarball (with `imgui.ini`'s default
      layout) and publishes a GitHub release with the notes in `docs/releases/<tag>.md`.
      First one: `linux-v0.1`, after Phase 6's first desktop session. The unticked
      Phase 6 items carry over to the next release.
- [ ] Later an AppImage or Flatpak. With a system-wide install, `config.json` and `imgui.ini` need a home of their own
      (`~/.config/browedit3/`); that's an ADR to write then (ADR 0014).

### Keeping up with upstream (ongoing)

Upstream can't be coordinated with, but its releases can still be merged in
([ADR 0005](adr/0005-phase-branches-merged-into-dev.md)):

- [ ] After each upstream release: update `master` from `upstream/master`, merge it into
      a `sync/<date>` branch from `dev`, move any new Windows calls into the platform
      layer, run the tests, merge into `dev`.

## Risks

| Risk | Impact | Mitigation |
|---|---|---|
| RagEffects stays Windows-only | No effect previews on Linux | Make it optional (Phase 5) |
| Upstream can't be reached | A fork we maintain alone | Keep changes small and isolated ([ADR 0002](adr/0002-independent-fork.md)) |
| Upstream moves fast | Conflicts | Sync after each release; keep platform code in one place |
| GPU driver differences | Rendering or lightmapper bugs | Test Mesa and NVIDIA early (Phase 6) |
| File name case and encoding | Missing textures and models | Phase 4, tested with a real `data` folder |
| The `.vcxproj` and CMake drift apart | A broken Windows build | Windows CI on every change |

## Rough effort

| Phase | Estimate |
|---|---|
| 1–2 (CMake, standard fixes) | 1–2 days |
| 3 (platform layer) | 2–4 days |
| 4–5 (paths, RagEffects optional) | 1–2 days |
| 6 (testing and fixes) | 2–5 days, depending on what breaks |
| 7 (CI, packaging) | 1 day |

Test-first work adds a little time to each phase, and saves it in Phase 6.

About 1–2 weeks to a usable native build.
