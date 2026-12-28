#pragma once
// Playing sounds (docs/adr/0007-platform-layer.md, 0013-sound-on-linux.md).
#include <cstddef>

namespace platform
{
	// Plays a whole sound file (a .wav) held in memory, in the background. The data is
	// copied, so the caller may free it at once. A new sound replaces the one playing.
	// Returns false if it can't be decoded or played.
	bool playSound(const void* data, size_t size);

	// True if the data can be decoded as a sound. Needs no sound device.
	bool canDecodeSound(const void* data, size_t size);
}
