#include "RswEffects.h"

#include <cstring>

namespace util
{
	namespace
	{
		struct Reader
		{
			const std::vector<uint8_t>& data;
			size_t at = 0;
			bool ok = true;
			bool skip(size_t n) { if (at + n > data.size()) ok = false; else at += n; return ok; }
			template<class T> T get() { T v{}; if (at + sizeof(T) > data.size()) { ok = false; return v; } std::memcpy(&v, &data[at], sizeof(T)); at += sizeof(T); return v; }
			std::string string(size_t n)
			{
				if (at + n > data.size()) { ok = false; return std::string(); }
				std::string s(reinterpret_cast<const char*>(&data[at]), n);
				at += n;
				return s.substr(0, s.find('\0'));
			}
		};
	}

	bool readRswEffects(const std::vector<uint8_t>& rsw, std::vector<RswEffectInfo>& effects, std::string& error)
	{
		effects.clear();
		if (rsw.size() < 6 || std::memcmp(rsw.data(), "GRSW", 4) != 0)
		{
			error = "not an .rsw";
			return false;
		}
		Reader r{ rsw, 4 };
		int version = (r.get<uint8_t>() << 8) | r.get<uint8_t>();
		int build = 0;
		if (version >= 0x205)
			build = r.get<int32_t>();
		if (version >= 0x202)
			r.skip(1);
		r.skip(40 + 40);                        // ini, gnd
		if (version > 0x104)
			r.skip(40);                         // gat
		r.skip(40);                             // source
		if (version < 0x206)
		{
			if (version >= 0x103) r.skip(4);    // water height
			if (version >= 0x108) r.skip(16);   // water type, amplitude, speed, pitch
			if (version >= 0x109) r.skip(4);    // texture animation speed
		}
		if (version >= 0x105) r.skip(32);       // light: longitude, latitude, diffuse, ambient
		if (version >= 0x107) r.skip(4);        // shadow opacity
		if (version >= 0x106) r.skip(16);       // ground bounds
		if (version >= 0x207)
		{
			int32_t n = r.get<int32_t>();
			if (n < 0 || !r.skip(size_t(n) * 4))
				r.ok = false;
		}
		int32_t count = r.get<int32_t>();
		if (!r.ok || count < 0 || count > 10000000)
		{
			error = "bad header";
			return false;
		}
		for (int32_t i = 0; i < count && r.ok; i++)
		{
			int32_t type = r.get<int32_t>();
			switch (type)
			{
			case 1:   // model
				if (version >= 0x103) r.skip(40 + 12);
				if (version >= 0x206 && build >= 186) r.skip(1);
				if (version >= 0x207) r.skip(4);
				r.skip(80 + 80 + 36);
				break;
			case 2:   // light
				r.skip(80 + 12 + 12 + 4);
				break;
			case 3:   // sound
				r.skip(80 + 80 + 12 + 16 + (version >= 0x200 ? 4 : 0));
				break;
			case 4: { // effect
				RswEffectInfo e;
				e.name = r.string(80);
				e.position.x = r.get<float>(); e.position.y = r.get<float>(); e.position.z = r.get<float>();
				e.id = r.get<int32_t>();
				e.loop = r.get<float>();
				for (float& p : e.params)
					p = r.get<float>();
				if (r.ok)
					effects.push_back(e);
				break;
			}
			default:
				error = "unknown object type " + std::to_string(type);
				return false;
			}
		}
		if (!r.ok)
		{
			error = "the file is cut off";
			return false;
		}
		return true;
	}

	bool readGndSize(const std::vector<uint8_t>& gnd, int& width, int& height)
	{
		if (gnd.size() < 14 || std::memcmp(gnd.data(), "GRGN", 4) != 0)
			return false;
		std::memcpy(&width, &gnd[6], 4);
		std::memcpy(&height, &gnd[10], 4);
		return width > 0 && height > 0 && width < 100000 && height < 100000;
	}
}
