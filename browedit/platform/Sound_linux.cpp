#include "Sound.h"

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>

#include <iostream>
#include <memory>
#include <mutex>
#include <vector>

namespace platform
{
	namespace
	{
		// One sound at a time, like PlaySound. The engine starts on first use.
		struct Player
		{
			std::mutex mutex;
			bool triedEngine = false;
			bool engineOk = false;
			ma_engine engine;
			// The sound playing now, and what it reads from. Kept until the next sound replaces them.
			std::vector<char> data;
			bool hasSound = false;
			ma_decoder decoder;
			ma_sound sound;

			void stopCurrent()
			{
				if (!hasSound)
					return;
				ma_sound_uninit(&sound);
				ma_decoder_uninit(&decoder);
				hasSound = false;
			}

			~Player()
			{
				stopCurrent();
				if (engineOk)
					ma_engine_uninit(&engine);
			}
		};

		Player& player()
		{
			static Player p;
			return p;
		}
	}

	bool canDecodeSound(const void* data, size_t size)
	{
		if (data == nullptr || size == 0)
			return false;
		ma_decoder decoder;
		if (ma_decoder_init_memory(data, size, nullptr, &decoder) != MA_SUCCESS)
			return false;
		ma_uint64 frames = 0;
		bool ok = ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS;
		ma_decoder_uninit(&decoder);
		return ok;
	}

	bool playSound(const void* data, size_t size)
	{
		if (!canDecodeSound(data, size))
			return false;

		Player& p = player();
		std::lock_guard<std::mutex> lock(p.mutex);
		if (!p.triedEngine)
		{
			p.triedEngine = true;
			p.engineOk = ma_engine_init(nullptr, &p.engine) == MA_SUCCESS;
			if (!p.engineOk)
				std::cerr << "No sound device; sounds won't play" << std::endl;
		}
		if (!p.engineOk)
			return false;

		p.stopCurrent();
		const char* bytes = static_cast<const char*>(data);
		p.data.assign(bytes, bytes + size);
		if (ma_decoder_init_memory(p.data.data(), p.data.size(), nullptr, &p.decoder) != MA_SUCCESS)
			return false;
		if (ma_sound_init_from_data_source(&p.engine, &p.decoder, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &p.sound) != MA_SUCCESS)
		{
			ma_decoder_uninit(&p.decoder);
			return false;
		}
		p.hasSound = true;
		return ma_sound_start(&p.sound) == MA_SUCCESS;
	}
}
