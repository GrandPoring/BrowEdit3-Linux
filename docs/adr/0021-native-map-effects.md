# 21. Map effects drawn by the editor; Wine as an option and a yardstick

Date: 2026-12-30

## Status

Accepted. Narrows [ADR 0020](0020-rageffects-under-wine.md): the host stays, optional.

## Context

M16 runs `RagEffects.dll` under Wine ([ADR 0020](0020-rageffects-under-wine.md)), and it
works. But Wine is a heavy dependency for one part of a native Linux editor: a Wine
prefix, a Windows runtime, a second process that can crash. Mixing (some effects native,
the rest through Wine) would keep all of that for a few effects.

Maps use few effects. In the game's `data.grf` (1,055 maps, about 33,600 effect objects)
there are 30 effect ids; particle emitters (974) are 67%, and with torch, fireflies,
bubbles and smoke 93%; ten ids make 99%. The editor already draws particle emitters and
STR animations, and `data/EffectTable.json` describes many effects as parts it could draw
(sprites, STR animations, quads, with their files).

## Decision

- The editor draws map effects itself on Linux: a sprite reader and renderer (`.spr`,
  `.act`), native effects built from `EffectTable.json`'s parts, and hand-made
  definitions, in a data file, for the ids maps use that the table leaves to the
  client's code. Compiled `.lub` emitter scripts get a data-only reader (M18).
- Ids without a native effect stay markers; never part native, part DLL.
- The Wine host stays optional (off by default): when on, the DLL draws every effect, as
  on Windows. Windows keeps the DLL by default, with native drawing as a setting.
- The DLL is the yardstick: a tool draws each effect natively and through the DLL from the
  same camera and time and scores the difference, for making the definitions and in tests
  where Wine is there.

## Consequences

- No Wine needed for effects on Linux; the editor can read sprites (useful beyond
  effects).
- The native effects only look like the game's as far as the definitions go; the
  comparison tool keeps that measurable. Rare effects (waterfalls, skills) stay markers
  until someone needs them, or the Wine option draws them.
- Two drawing paths to keep: native, and the DLL (Windows, and Wine on Linux).

## Notes after M17 and M18

- The usage count above came from pattern-matching map files. Parsing every map's objects
  gives 38,674 effect objects and 68 ids: emitters 59%, and a longer tail of lights and
  glows (946, 690, 693, 713 and others) than counted.
- `EffectTable.json`'s parts weren't used: the ids maps use aren't in it. Every native
  effect is a definition in `data/effects/native.json`, measured from the DLL's output
  (`browedit_effects_capture`, then `--native` and `compare.py` to check).
- 44 ids were native after M17 (an earlier count of 72 was wrong); with the `.lub`
  emitters that's 98.5% of the effect objects in the game's maps. Maps keep the game's
  ids and files; nothing editor-only is saved.

## Notes after the rare ids

- 15 more ids (59 in all): with the emitters, 99.97% of the effect objects. Left: 0, 9
  and 4 (12 objects), skill hits that maps place by mistake or for a moment.
- A new part, `plane`: one quad fixed in the world, flat or upright, its textures in
  turn, spinning, with a size pulse. Magic circles (650, 651, 687, 688, 695), Brasilis'
  water (821, 838). Some of the DLL's planes have their texture mirrored: `flip`.
- Params: some effects read their size and turn from the map's param1 and param2 (821's
  cascade is param1 wide, 838 param1 / 20, 687 and 688 param1 / 40, the spheres param1 /
  100; param2 turns 821 and 838). A definition's `params` says which; the capture tool
  takes `--params` to measure them. Without params (0) the size is as defined.
- 165 (Christmas lights): the DLL draws its sprite a fraction of a pixel wide, with or
  without params, though the game shows the lights. The native one draws the sprite at
  its own size, one of its five colours per launch (`actions`).
- 846 draws only black with additive blending in the DLL, so nothing shows: its
  definition has no parts.

## Notes on closing 0.6

- The last ids maps use: 0 and 9 (a hit's ring and sparkles, a cylinder of light), 4
  (a lens flare a fraction of a unit wide in the DLL: no parts, like 846), and leaves
  (333) and sakura (163), which no game map uses but maps can. All 38,674 effect objects
  in the game's maps now draw natively; 64 ids.
- Leaves and petals keep a fixed number falling, each at its own speed, and start again
  at the top somewhere else when they reach `fallTo` (closed form, so any frame can be
  drawn on its own); `spread` starts a burst's particles one after another. Moving
  sprites pick one of `actions` per particle. Both the DLL and the editor place them
  around the effect (measured with the camera and the effect moved apart,
  `--look` and `--at`); the DLL only skips those out of view.
- 946's lights now blink as the DLL's: lit about 60% of the time on average, dark about
  28% (measured over 30 seconds; before, lit 46%).
- Windows: native drawing is `BROWEDIT_RAGFX=native` for now, not a setting yet.

## Notes after 0.6

- Flames are sized by the map's param 1, as the DLL draws them: the torch (47) at param
  times its size (maps give most torches 0.6), the coloured flames (690, 691, 696) at
  param / 20. The torch shrinks about the point it stands on, 10 up. Before, the editor
  drew every flame at full size, up to twice the game's. Smoke (44) and fireflies (45)
  don't change with their params in the DLL.
- `browedit_effects_capture --look dx,dz --at x,z` moves the camera's target and the
  effect apart, to see what an effect places by the camera and what by itself.
