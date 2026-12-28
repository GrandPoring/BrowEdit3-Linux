#include "Sound.h"

#include <Windows.h>
#include <mmsystem.h>

#include <cstring>
#include <mutex>
#include <vector>

#pragma comment(lib, "winmm.lib")

namespace platform
{
	bool canDecodeSound(const void* data, size_t size)
	{
		// PlaySound plays RIFF WAVE files.
		const char* bytes = static_cast<const char*>(data);
		return data != nullptr && size >= 12 && std::memcmp(bytes, "RIFF", 4) == 0 && std::memcmp(bytes + 8, "WAVE", 4) == 0;
	}

	bool playSound(const void* data, size_t size)
	{
		if (!canDecodeSound(data, size))
			return false;
		// SND_ASYNC reads the memory while it plays, so keep a copy until the next sound.
		static std::mutex mutex;
		static std::vector<char> playing;
		std::lock_guard<std::mutex> lock(mutex);
		PlaySoundA(NULL, NULL, 0);   // stop the previous sound before freeing its data
		const char* bytes = static_cast<const char*>(data);
		playing.assign(bytes, bytes + size);
		return PlaySoundA(playing.data(), NULL, SND_MEMORY | SND_ASYNC) != FALSE;
	}
}
