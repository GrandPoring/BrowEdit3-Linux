# 13. miniaudio for sound on Linux

Date: 2026-12-28

## Status

Accepted

## Context

BrowEdit 3 previews map sounds with `PlaySound(buffer, NULL, SND_MEMORY | SND_ASYNC)`
in `components/Rsw.Sound.cpp` and `windows/ObjectPickerAll.h`: a whole `.wav` file in
memory, played once, in the background. Linux has several sound systems (PipeWire,
PulseAudio, ALSA).

On Windows, `PlaySound` already does this in one call. [ADR 0007](0007-platform-layer.md)
prefers one library for both systems, but replacing a working one-line call on Windows
gains nothing there and can't be checked by ear in CI.

miniaudio is one header, public domain or MIT-0, talks to all Linux sound systems
(loading them at run time, so nothing extra is needed to build), and decodes WAV from
memory.

## Decision

- On Linux, `platform/Sound.h` plays sounds with **miniaudio**, bundled as
  `lib/miniaudio/miniaudio.h` (0.11.26).
- On Windows, the same interface calls `PlaySound` as before ([ADR 0002](0002-independent-fork.md)).
- Playing a new sound stops the previous one, as `PlaySound` does.

## Consequences

- No new build dependency on Linux; the sound system is found at run time.
- Without a working sound device, playing a sound does nothing and logs once.
- Decoding is unit tested without a sound device; hearing it is on the manual checklist.
