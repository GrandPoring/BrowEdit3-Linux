# 20. RagEffects under Wine, in a host process

Date: 2026-12-30

## Status

Accepted; narrowed by [ADR 0021](0021-native-map-effects.md): optional, and the yardstick
for the editor's own map effects.

## Context

Effect previews come from `data/RagEffects.dll`, closed and Windows-only
([ADR 0008](0008-rageffects-optional.md)), so Linux shows effects as markers. Maps
without their torches, smoke and waterfalls look unfinished.

The DLL draws nothing itself: it imports no OpenGL. It takes commands (camera, viewport,
launch an effect), asks the editor for files, textures, heights and coordinates through
callbacks, and hands back a render queue (a header, draw commands and one vertex array)
that the editor draws.

A spike (2026-12-30) loaded it under Wine 9 from a small MinGW-w64 program with stub
callbacks:
- It loads and initialises with Wine's own `msvcp140`, `vcruntime140`, `vcruntime140_1`
  and `gdiplus`; nothing from Microsoft is needed.
- Waterfall 349 draws with no files (its textures come through `CreateTexture`); torch 47
  draws once it gets `sprite\이펙트\torch_01.spr` and `.act`; house smoke 373 asks for its
  sprite the same way.
- `C_ON_PROGRESS` paces itself by the clock (one step per 1/60 s).
- `GetResourceNames` crashes before a game mode exists (the editor only calls it after).
- A frame of the waterfall is about 60 KB; vertex pointers inside draw commands are
  unused by the editor, only the one vertex array.

## Decision

- `ragfx-host.exe`: a small open program (C++, built with MinGW-w64, its runtime linked
  in statically) that loads `RagEffects.dll` and serves its functions to the editor over
  its standard input and output. Calls are synchronous: the editor sends a call; while
  it runs, the DLL's callbacks come back to the editor as messages, which it answers;
  then the call's result. Frames go across as the header, the commands and the vertices.
- Optional, off by default: Wine for only one part of a native editor is a heavy
  dependency, so it starts only when the settings' "Effect previews under Wine" is on
  (`Config::effectsUnderWine`), or with `BROWEDIT_RAGFX=wine` for one run (`off` turns it
  off for one run). A native drawing of effects would replace it, if there's ever one.
- On Linux, when that's on and there's no native library, `RagEffects` starts the host with `wine`
  (its own prefix under the user's cache folder, never the default one) and becomes its
  client behind the same interface, so `RswEffectRenderer` and the effect picker don't
  change. The callbacks are answered by the editor's own code, as on Windows (files from
  the GRFs, textures, ground heights).
- Without Wine, the DLL or the host, or if the host dies, effects stay markers, and the
  log says why once (ADR 0008 still holds).
- The message format lives in one header shared by both sides, with unit tests on Linux.
- The DLL tells game modes (one per open map, and one for the picker's preview) apart by
  the address of their id, not its value: the host keeps one address per id for as long
  as it runs. (Copying every command to one buffer gave all maps one game mode: effects
  moved between maps, and closing the picker's preview destroyed the map's game mode,
  which crashed the DLL.)
- A crash in the DLL prints its exception and offset to the log and ends the host,
  instead of Wine's crash dialog.
  CI builds the host and, with Wine on the runner, launches effect 349 and checks that a
  frame comes back.

## Consequences

- Effect previews on Linux for anyone with Wine, which RO players on Linux mostly have.
- One more program in the release (`ragfx-host.exe`, a few hundred KB) and a slower
  first start while Wine makes its prefix.
- A frame crosses a pipe: fine for the editor's frame rate (tens of KB a frame).
- Windows is unchanged: it loads the DLL in process, as before.
