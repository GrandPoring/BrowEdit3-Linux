#include "Sprite.h"

#include <cstring>

namespace util
{
	namespace
	{
		// Little-endian reads that stop (ok = false) at the end instead of reading past it.
		struct Cursor
		{
			const std::vector<uint8_t>& data;
			size_t at = 0;
			bool ok = true;

			bool has(size_t n) { if (at + n > data.size()) ok = false; return ok; }
			template<class T> T get()
			{
				T v{};
				if (has(sizeof(T)))
				{
					std::memcpy(&v, data.data() + at, sizeof(T));
					at += sizeof(T);
				}
				return v;
			}
			void skip(size_t n) { if (has(n)) at += n; }
		};

		constexpr size_t MaxPixels = 4096 * 4096;
	}

	const SprFile::Image* SprFile::image(int index, int type) const
	{
		const auto& list = type == 1 ? rgbaImages : paletteImages;
		if (index < 0 || index >= (int)list.size())
			return nullptr;
		return &list[index];
	}

	std::vector<uint8_t> SprFile::toRgba(const Image& image) const
	{
		if (image.rgba)
			return image.pixels;
		std::vector<uint8_t> out(image.pixels.size() * 4);
		for (size_t i = 0; i < image.pixels.size(); i++)
		{
			uint8_t index = image.pixels[i];
			if (index == 0 || palette.size() < 1024)
				continue;   // transparent
			std::memcpy(&out[i * 4], &palette[index * 4], 3);
			out[i * 4 + 3] = 255;
		}
		return out;
	}

	bool SprFile::load(const std::vector<uint8_t>& data, std::string& error)
	{
		Cursor c{ data };
		if (data.size() < 6 || data[0] != 'S' || data[1] != 'P')
		{
			error = "not a sprite (no SP header)";
			return false;
		}
		c.at = 2;
		uint8_t minor = c.get<uint8_t>(), major = c.get<uint8_t>();
		version = major * 0x100 + minor;
		int paletteCount = c.get<uint16_t>();
		int rgbaCount = version >= 0x200 ? c.get<uint16_t>() : 0;
		paletteImages.clear();
		rgbaImages.clear();
		for (int i = 0; i < paletteCount && c.ok; i++)
		{
			Image image;
			image.width = c.get<uint16_t>();
			image.height = c.get<uint16_t>();
			size_t size = size_t(image.width) * image.height;
			if (size > MaxPixels)
			{
				error = "an image is too big";
				return false;
			}
			if (version >= 0x201)
			{
				// Runs of transparency: a 0 followed by how many zeros.
				size_t encoded = c.get<uint16_t>();
				if (!c.has(encoded))
					break;
				image.pixels.reserve(size);
				size_t end = c.at + encoded;
				while (c.at < end && image.pixels.size() < size)
				{
					uint8_t v = data[c.at++];
					if (v == 0 && c.at < end)
					{
						uint8_t run = data[c.at++];
						image.pixels.insert(image.pixels.end(), run == 0 ? 1 : run, 0);
					}
					else
						image.pixels.push_back(v);
				}
				c.at = end;
				image.pixels.resize(size, 0);
			}
			else
			{
				if (!c.has(size))
					break;
				image.pixels.assign(data.begin() + c.at, data.begin() + c.at + size);
				c.at += size;
			}
			paletteImages.push_back(std::move(image));
		}
		for (int i = 0; i < rgbaCount && c.ok; i++)
		{
			Image image;
			image.rgba = true;
			image.width = c.get<uint16_t>();
			image.height = c.get<uint16_t>();
			size_t size = size_t(image.width) * image.height;
			if (size > MaxPixels || !c.has(size * 4))
			{
				error = "an RGBA image is too big or cut off";
				return false;
			}
			// Stored as ABGR, bottom row first.
			image.pixels.resize(size * 4);
			for (int y = 0; y < image.height; y++)
				for (int x = 0; x < image.width; x++)
				{
					const uint8_t* p = &data[c.at + (size_t(image.height - 1 - y) * image.width + x) * 4];
					uint8_t* o = &image.pixels[(size_t(y) * image.width + x) * 4];
					o[0] = p[3]; o[1] = p[2]; o[2] = p[1]; o[3] = p[0];
				}
			c.at += size * 4;
			rgbaImages.push_back(std::move(image));
		}
		if (!c.ok)
		{
			error = "the sprite is cut off";
			return false;
		}
		palette.clear();
		if (version >= 0x101 && data.size() >= c.at + 1024)
		{
			palette.assign(data.end() - 1024, data.end());
			for (int i = 0; i < 256; i++)
				palette[i * 4 + 3] = i == 0 ? 0 : 255;
		}
		return true;
	}

	bool ActFile::load(const std::vector<uint8_t>& data, std::string& error)
	{
		Cursor c{ data };
		if (data.size() < 16 || data[0] != 'A' || data[1] != 'C')
		{
			error = "not an act file (no AC header)";
			return false;
		}
		c.at = 2;
		uint8_t minor = c.get<uint8_t>(), major = c.get<uint8_t>();
		version = major * 0x100 + minor;
		int actionCount = c.get<uint16_t>();
		c.skip(10);
		actions.assign(actionCount, Action());
		for (auto& action : actions)
		{
			uint32_t frameCount = c.get<uint32_t>();
			if (!c.ok || frameCount > 10000)
			{
				error = "bad frame count";
				return false;
			}
			action.frames.resize(frameCount);
			for (auto& frame : action.frames)
			{
				c.skip(32);   // two rectangles the client ignores
				uint32_t layerCount = c.get<uint32_t>();
				if (!c.ok || layerCount > 1000)
				{
					error = "bad layer count";
					return false;
				}
				frame.layers.resize(layerCount);
				for (auto& layer : frame.layers)
				{
					layer.x = c.get<int32_t>();
					layer.y = c.get<int32_t>();
					layer.image = c.get<int32_t>();
					layer.mirror = c.get<int32_t>() != 0;
					if (version >= 0x200)
					{
						for (auto& v : layer.color)
							v = c.get<uint8_t>();
						layer.scaleX = c.get<float>();
						layer.scaleY = version >= 0x204 ? c.get<float>() : layer.scaleX;
						layer.rotation = c.get<int32_t>();
						layer.imageType = c.get<int32_t>();
						if (version >= 0x205)
						{
							layer.width = c.get<int32_t>();
							layer.height = c.get<int32_t>();
						}
					}
				}
				if (version >= 0x200)
					frame.sound = c.get<int32_t>();
				if (version >= 0x203)
				{
					uint32_t anchors = c.get<uint32_t>();
					if (anchors > 1000)
					{
						error = "bad anchor count";
						return false;
					}
					c.skip(size_t(anchors) * 16);
				}
				if (!c.ok)
				{
					error = "the act file is cut off";
					return false;
				}
			}
		}
		sounds.clear();
		if (version >= 0x201)
		{
			uint32_t count = c.get<uint32_t>();
			for (uint32_t i = 0; i < count && c.has(40); i++)
			{
				const char* p = reinterpret_cast<const char*>(&data[c.at]);
				sounds.emplace_back(p, strnlen(p, 40));
				c.at += 40;
			}
		}
		if (version >= 0x202)
			for (auto& action : actions)
				if (c.has(4))
					action.delay = c.get<float>();
		return true;
	}
}
