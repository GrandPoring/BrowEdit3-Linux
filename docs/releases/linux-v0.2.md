Korean names, tested saving, and a few fixes on top of 0.1.

## New

- **Korean names show as Korean**: models, textures, sounds and effects in the object
  picker, texture lists and properties, with a bundled Korean font (Nanum Gothic). Until
  now they showed as Latin-1 garbage (`À¯ÀúÀÎÅÍÆäÀÌ½º` for `유저인터페이스`), on Windows too.
  What's written into maps and looked up in GRFs is the same bytes as before, so the
  game reads saved maps exactly as it did. Checked in game: a map saved by this version
  loads on an rAthena server and in the client.
- Folder paths with accents (`/home/joão/ro`) show as named in the configuration.
- Maps load and save unchanged: an automated test compares the bytes. Twelve real maps
  (towns, fields, a dungeon) come out identical, apart from the leftover bytes Gravity's
  tools leave after texture names, which BrowEdit writes as zeros.

## Fixed

- Configuration: the GRF list's Up, Down and Add buttons were cut off in a narrow window.
- Configuration: a GRF row's Browse now opens at that GRF.

## Running it

As 0.1: built on Ubuntu 24.04 for x86-64 (glibc 2.38 or newer).

```sh
sudo apt install libglfw3 zenity
tar -xzf browedit3-linux-x86_64.tar.gz
cd browedit3 && ./browedit3
```

Or in a container, with only Docker on the host: see `.devcontainer/README.md` in the
repository.

## Good to know

- `tags.json` and prefabs are still written the old way, so older versions read them.
- The font now holds every Hangul syllable: about 32 MB more video memory, and 0.1 s at
  start-up.
- Saving a map rebuilds its quadtree (bounding boxes); animated models make it differ
  slightly from one save to the next. To keep it as loaded, turn off "Recalculate
  quadtree on save" in the configuration.

## Known limits

- No effect previews (RagEffects is a closed-source Windows library); effects show as
  markers.
- Compiled `.lub` effect scripts can't be decompiled on Linux (GrfCL is a Windows tool).
- Encrypted GRF entries can't be read; they're skipped with a message.
- Not tested yet: Wayland, the model editor.

The full list of changes is in [docs/LinuxPort.md](https://github.com/GrandPoring/BrowEdit3-Linux/blob/dev/docs/LinuxPort.md).
