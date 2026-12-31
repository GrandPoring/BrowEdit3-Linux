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
- 72 ids are native; with the `.lub` emitters that's 98.5% of the effect objects in the
  game's maps. Maps keep the game's ids and files; nothing editor-only is saved.
- Windows: native drawing is `BROWEDIT_RAGFX=native` for now, not a setting yet.
