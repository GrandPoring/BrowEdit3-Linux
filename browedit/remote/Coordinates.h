#pragma once
// Positions in remote commands are walkability cells, the coordinates of @warp
// (docs/RemoteCommands.md, "Coordinates"). A cell's centre is a whole number: cell (3, 4)
// covers 2.5 to 3.5 in x. The map has two cells per ground tile each way.
//
// Three spaces meet here:
//  - cells: x, y from the map's corner, 5 world units each; y is the .gat row;
//  - object positions, as stored in the .rsw: x, z from the map's centre; y is height,
//    negative upwards;
//  - the editor's world (rendering and the camera): x = cells * 5, z runs the other way
//    (Gat::getServerCoord does the same conversion for the status bar).
#include <glm/glm.hpp>

namespace remote::coordinates
{
	constexpr float cellSize = 5.0f;

	// A cell position to an object's x and z (.rsw), for a map of gndWidth x gndHeight
	// ground tiles.
	inline glm::vec2 cellToObject(const glm::vec2& cell, int gndWidth, int gndHeight)
	{
		return glm::vec2(cell.x * cellSize + cellSize / 2 - cellSize * gndWidth,
			cell.y * cellSize + cellSize / 2 - cellSize * gndHeight);
	}

	inline glm::vec2 objectToCell(const glm::vec2& object, int gndWidth, int gndHeight)
	{
		return glm::vec2((object.x + cellSize * gndWidth - cellSize / 2) / cellSize,
			(object.y + cellSize * gndHeight - cellSize / 2) / cellSize);
	}

	// A cell position and a height (up positive) to the editor's world.
	inline glm::vec3 cellToWorld(const glm::vec2& cell, float height, int gndWidth, int gndHeight)
	{
		return glm::vec3(cell.x * cellSize + cellSize / 2, height,
			10.0f * gndHeight + 7.5f - cell.y * cellSize);
	}

	inline glm::vec2 worldToCell(const glm::vec3& world, int gndWidth, int gndHeight)
	{
		return glm::vec2((world.x - cellSize / 2) / cellSize, (10.0f * gndHeight + 7.5f - world.z) / cellSize);
	}

	// An object's height (.rsw y, negative up) and back.
	inline float objectHeight(float rswY) { return -rswY; }
	inline float rswY(float height) { return -height; }
}
