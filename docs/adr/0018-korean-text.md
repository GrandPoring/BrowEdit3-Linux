# 18. Korean names shown as Korean

Date: 2026-12-28

## Status

Accepted

## Context

Ragnarok's file names (models, textures, sounds, effects) are Korean, stored as CP949
bytes in GRFs and in the maps that refer to them. BrowEdit 3 shows them as Latin-1: each
byte becomes one character, so Korean reads as garbage (`À¯ÀúÀÎÅÍÆäÀÌ½º` for
`유저인터페이스`), on Windows and Linux alike.

That byte-per-character form isn't just for display. The editor keeps names in it,
compares them, and saves it in JSON: tag lists, each map's `.extra.json`, its config.
It's reversible, which is why it was used: the bytes can always be recovered and written
back into maps, which the game then reads.

The editor's font (`segoeui.ttf`) has no Hangul.

## Decision

- **The bytes never change.** What the editor writes into map files and looks up in
  GRFs stays exactly what it read. Only the text on screen changes.
- Two functions turn game names into text and back (`util::gameToUtf8`,
  `util::utf8ToGame`), replacing the Latin-1 ones (`iso_8859_1_to_utf8`,
  `utf8_to_iso_8859_1`) where they handle game names:
  - bytes that are CP949 with something beyond Latin-1 in them (Hangul, mostly) become
    that text; any other bytes become one Latin-1 character each, as before;
  - text with nothing beyond Latin-1 turns back a byte per character, as before, so what
    older versions saved reads the same; other text becomes CP949.
  
  So `utf8ToGame(gameToUtf8(bytes)) == bytes` for every byte string: tests check every
  single byte and pair of bytes, random strings, and all 218,610 file names in a
  client's `data.grf` (171,171 of them Korean).
- CP949 comes from the system: iconv on Linux, code page 949 on Windows, the one the
  game itself uses (`platform/Text.h`).
- Folder paths (the RO folder, GRFs) aren't game names; they keep their own conversion.
- The font gets Hangul glyphs merged in from **Nanum Gothic** (`data/fonts/`, SIL Open
  Font License, bundled unchanged with its licence). ImGui's font loader reads TrueType
  outlines only, which rules out the common Noto CJK fonts (CFF outlines).

## Consequences

- Korean names show as Korean in the object picker, texture lists, properties and logs.
- Names typed in the editor become CP949 when they hold Korean, as the game expects.
  Characters CP949 can't hold become `?`.
- A name whose bytes happen to be valid CP949 but meant something else (Latin-1 text
  such as `é` followed by a letter) shows as Korean. Its bytes still don't change.
- Names saved by older versions are read the old way, then shown as Korean.
- Files older versions read too (`data/tags.json`, prefabs) are still written in the old
  form, and read in either.
- The font atlas holds all 11,172 Hangul syllables: 2048x4096 (32 MB as the RGBA texture
  the OpenGL backend uploads, from about 1 MB), built in about 0.1 s at start-up. Hangul
  is drawn without horizontal oversampling to keep it at that size.
