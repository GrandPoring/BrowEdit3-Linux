#pragma once
// The bookkeeping of growing or shrinking a map at its edges (docs/Roadmap.md, M14): the
// new size, where the old tiles go, how objects move so they stay on the same ground, and
// which of them end up off the map. Used by map.resize and the GUI's crop.
#include <glm/glm.hpp>

namespace mapresize
{
	// Tiles added (positive) or cut (negative) at each side. Left is west (low x), bottom
	// is south (low tile and cell y), top is north.
	struct Margins
	{
		int left = 0, right = 0, top = 0, bottom = 0;
	};

	struct Plan
	{
		int oldWidth = 0, oldHeight = 0;   // ground tiles
		int width = 0, height = 0;
		// Old tile (x, y) is new tile (x + shift.x, y + shift.y); walkability cells shift twice that.
		glm::ivec2 shift = glm::ivec2(0);
		// Added to an object's .rsw x and z, so it stays over the same ground.
		glm::vec2 objectOffset = glm::vec2(0);
	};

	// False if the map would be less than one tile either way.
	bool plan(int width, int height, const Margins& margins, Plan& out);

	// Whether an object at this .rsw x, z (before the resize) is still on the map after.
	bool keeps(const Plan& plan, const glm::vec2& objectXZ);

	// Whether new tile (x, y) was on the old map, and which old tile it was.
	bool oldTile(const Plan& plan, int x, int y, glm::ivec2& old);
}
