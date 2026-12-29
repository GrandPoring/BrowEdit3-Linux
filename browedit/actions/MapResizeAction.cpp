#include "MapResizeAction.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/components/GatRenderer.h>
#include <browedit/components/GndRenderer.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/components/WaterRenderer.h>

#include <set>

MapResizeAction::MapResizeAction(const mapresize::Plan& plan, float newHeight) : plan(plan), newHeight(newHeight)
{
}

MapResizeAction::~MapResizeAction()
{
	// Each cell belongs to the map, or to this step if the map doesn't hold it now: the
	// cut ones after the resize, the new ones after an undo.
	auto& gone = resized ? oldCubes : newCubes;
	auto& kept = resized ? newCubes : oldCubes;
	std::set<Gnd::Cube*> inUse;
	for (auto& row : kept)
		inUse.insert(row.begin(), row.end());
	for (auto& row : gone)
		for (auto c : row)
			if (!inUse.count(c))
				delete c;
	auto& goneGat = resized ? oldGat : newGat;
	auto& keptGat = resized ? newGat : oldGat;
	std::set<Gat::Cube*> gatInUse;
	for (auto& row : keptGat)
		gatInUse.insert(row.begin(), row.end());
	for (auto& row : goneGat)
		for (auto c : row)
			if (!gatInUse.count(c))
				delete c;
}

void MapResizeAction::build(Map* map)
{
	auto gnd = map->rootNode->getComponent<Gnd>();
	auto gat = map->rootNode->getComponent<Gat>();
	auto rsw = map->rootNode->getComponent<Rsw>();
	oldCubes = gnd->cubes;
	oldGat = gat->cubes;
	oldWater = rsw->water;

	newCubes.assign(plan.width, std::vector<Gnd::Cube*>(plan.height, nullptr));
	for (int x = 0; x < plan.width; x++)
		for (int y = 0; y < plan.height; y++)
		{
			glm::ivec2 old;
			if (mapresize::oldTile(plan, x, y, old))
				newCubes[x][y] = oldCubes[old.x][old.y];
			else
			{
				auto cube = new Gnd::Cube();
				for (int i = 0; i < 4; i++)
				{
					cube->heights[i] = -newHeight;
					cube->normals[i] = glm::vec3(0, -1, 0);
				}
				cube->normal = glm::vec3(0, -1, 0);
				newCubes[x][y] = cube;
			}
		}
	newGat.assign(plan.width * 2, std::vector<Gat::Cube*>(plan.height * 2, nullptr));
	for (int x = 0; x < plan.width * 2; x++)
		for (int y = 0; y < plan.height * 2; y++)
		{
			int ox = x - plan.shift.x * 2, oy = y - plan.shift.y * 2;
			if (ox >= 0 && oy >= 0 && ox < (int)oldGat.size() && oy < (int)oldGat[ox].size())
				newGat[x][y] = oldGat[ox][oy];
			else
			{
				auto cube = new Gat::Cube();
				for (int i = 0; i < 4; i++)
					cube->heights[i] = -newHeight;
				cube->gatType = 0;
				cube->normal = glm::vec3(0, -1, 0);
				newGat[x][y] = cube;
			}
		}

	// Water zones split the map evenly: keep the split, at most a zone a tile (upstream's
	// crop clamped the width by the height and the other way round).
	newWater = oldWater;
	newWater.splitWidth = glm::min(newWater.splitWidth, plan.width);
	newWater.splitHeight = glm::min(newWater.splitHeight, plan.height);
	if ((int)newWater.zones.size() > newWater.splitWidth && newWater.splitWidth > 0)
		newWater.zones.resize(newWater.splitWidth);
	for (auto& column : newWater.zones)
		if ((int)column.size() > newWater.splitHeight && newWater.splitHeight > 0)
			column.resize(newWater.splitHeight);
	built = true;
}

void MapResizeAction::apply(Map* map, BrowEdit* browEdit, bool toNew)
{
	auto gnd = map->rootNode->getComponent<Gnd>();
	auto gat = map->rootNode->getComponent<Gat>();
	auto rsw = map->rootNode->getComponent<Rsw>();
	gnd->cubes = toNew ? newCubes : oldCubes;
	gnd->width = toNew ? plan.width : plan.oldWidth;
	gnd->height = toNew ? plan.height : plan.oldHeight;
	gat->cubes = toNew ? newGat : oldGat;
	gat->width = gnd->width * 2;
	gat->height = gnd->height * 2;
	rsw->water = toNew ? newWater : oldWater;

	glm::vec2 offset = toNew ? plan.objectOffset : -plan.objectOffset;
	map->rootNode->traverse([&](Node* n)
	{
		if (auto object = n->getComponent<RswObject>())
		{
			object->position.x += offset.x;
			object->position.z += offset.y;
		}
		if (auto renderer = n->getComponent<RsmRenderer>())
			renderer->setDirty();
	});

	if (auto r = map->rootNode->getComponent<GndRenderer>())
		r->rebuildChunks();
	if (auto r = map->rootNode->getComponent<GatRenderer>())
		r->rebuildChunks();
	if (auto r = map->rootNode->getComponent<WaterRenderer>())
		r->setDirty();
	map->tileSelection.clear();
	delete rsw->quadtree;
	rsw->quadtree = new Rsw::QuadTreeNode(10 * -gnd->width / 2.0f, 10 * -gnd->height / 2.0f, (float)gnd->width * 10 - 1.0f, (float)gnd->height * 10 - 1.0f, 0);
	rsw->recalculateQuadtree(nullptr);

	// Views of this map keep looking at the same ground.
	glm::vec3 shift(10.0f * plan.shift.x, 0, -10.0f * (plan.height - plan.oldHeight - plan.shift.y));
	if (browEdit)
		for (auto& view : browEdit->mapViews)
			if (view.map == map)
			{
				view.cameraCenter += toNew ? shift : -shift;
				view.cameraTargetPos = view.cameraCenter;
			}
	resized = toNew;
}

void MapResizeAction::perform(Map* map, BrowEdit* browEdit)
{
	if (!built)
		build(map);
	apply(map, browEdit, true);
}

void MapResizeAction::undo(Map* map, BrowEdit* browEdit)
{
	apply(map, browEdit, false);
}

std::string MapResizeAction::str()
{
	return "Resize map to " + std::to_string(plan.width) + " x " + std::to_string(plan.height);
}
