#pragma once
// The effect objects of a map's .rsw, read without loading the map (for effects.used on
// game maps that aren't open). The layout is the one Rsw::load reads.
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace util
{
	struct RswEffectInfo
	{
		std::string name;       // game encoding, as stored
		glm::vec3 position;     // .rsw: x, z from the map's centre, y negative upwards
		int id = 0;
		float loop = 0;
		float params[4] = { 0, 0, 0, 0 };
	};

	// False (and error set) if it isn't an .rsw this reader knows or it's cut off.
	bool readRswEffects(const std::vector<uint8_t>& rsw, std::vector<RswEffectInfo>& effects, std::string& error);

	// A .gnd's size in ground tiles, from its header; false if it isn't one.
	bool readGndSize(const std::vector<uint8_t>& gnd, int& width, int& height);
}
