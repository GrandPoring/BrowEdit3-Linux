// Remote commands that copy part of another open map (a reference) into the active one:
// its objects, or its ground (heights, textures, walls, walkability). As copy and paste
// between maps in the GUI, but placed at a given cell instead of under the mouse.
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/Node.h>
#include <browedit/actions/CubeHeightChangeAction.h>
#include <browedit/actions/CubeTileChangeAction.h>
#include <browedit/actions/GatTileChangeAction.h>
#include <browedit/actions/GndTextureActions.h>
#include <browedit/actions/GroupAction.h>
#include <browedit/actions/NewObjectAction.h>
#include <browedit/actions/TileNewAction.h>
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/util/Util.h>

#include <algorithm>
#include <cmath>
#include <map>

using nlohmann::json;

namespace remote
{
	namespace
	{
		struct CellArea
		{
			int x1, y1, x2, y2;
		};

		json copyProperties(const std::string& what)
		{
			return {
				{ "from", stringArg("The open map to copy from (a reference: keep it open while copying), e.g. prontera") },
				{ "area", { { "type", "object" }, { "description", "The cells to copy " + what + " from, in the other map, inclusive" },
					{ "properties", { { "x1", integerArg("", 0, 100000) }, { "y1", integerArg("", 0, 100000) }, { "x2", integerArg("", 0, 100000) }, { "y2", integerArg("", 0, 100000) } } },
					{ "required", { "x1", "y1", "x2", "y2" } } } },
				{ "to", { { "type", "object" }, { "description", "The cell on the active map where the area's south-west corner (x1, y1) goes" },
					{ "properties", { { "x", integerArg("", -100000, 100000) }, { "y", integerArg("", -100000, 100000) } } },
					{ "required", { "x", "y" } } } } };
		}

		CellArea areaFrom(const json& a)
		{
			return { std::min(a["x1"].get<int>(), a["x2"].get<int>()), std::min(a["y1"].get<int>(), a["y2"].get<int>()),
				std::max(a["x1"].get<int>(), a["x2"].get<int>()), std::max(a["y1"].get<int>(), a["y2"].get<int>()) };
		}

		Gnd* groundOf(Map* map)
		{
			auto gnd = map->rootNode->getComponent<Gnd>();
			if (!gnd)
				throw Error("editor", "the map has no ground");
			return gnd;
		}
	}

	void addCopyCommands(Commands& commands)
	{
		commands.add("objects.copy", "Copies the objects (models, lights, sounds, effects) standing in an area of another open map onto the active map, keeping how they sit relative to each other and their height above the ground. to is where the area's south-west corner goes. Keep the other map open as a reference while copying; close it after. ground_copy copies the ground under them. One undo step.",
			{ { "type", "object" }, { "properties", copyProperties("objects") }, { "required", { "from", "area", "to" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* target = activeMap(browEdit);
				Map* source = openMap(browEdit, args["from"]);
				Gnd* sourceGnd = groundOf(source);
				Gnd* targetGnd = groundOf(target);
				CellArea area = areaFrom(args["area"]);
				glm::vec2 shift(args["to"]["x"].get<int>() - area.x1, args["to"]["y"].get<int>() - area.y1);

				std::vector<std::pair<Node*, glm::vec3>> copies; // new node, its position in cells and height above ground
				for (const auto& ref : listObjects(source))
				{
					glm::vec2 cell = coordinates::objectToCell(glm::vec2(ref.object->position.x, ref.object->position.z), sourceGnd->width, sourceGnd->height);
					if (cell.x < area.x1 - 0.5f || cell.x > area.x2 + 0.5f || cell.y < area.y1 - 0.5f || cell.y > area.y2 + 0.5f)
						continue;
					float above = coordinates::objectHeight(ref.object->position.y) - groundHeight(source, cell.x, cell.y);
					json data = *ref.node;
					std::string group = groupOf(ref.node);
					Node* node = new Node((group.empty() ? "" : group + "\\") + ref.node->name);
					node->addComponentsFromJson(data["components"], target);
					copies.push_back({ node, glm::vec3(cell + shift, above) });
				}
				if (copies.empty())
					throw Error("editor", "no objects stand in that area of " + args["from"].get<std::string>());

				int outside = 0;
				int placed = 0;
				json result = asOneStep(browEdit, target, "remote: copy objects from " + args["from"].get<std::string>(), [&]()
				{
					for (auto& [node, place] : copies)
					{
						if (place.x < 0 || place.y < 0 || place.x > 2 * targetGnd->width - 1 || place.y > 2 * targetGnd->height - 1)
						{
							outside++;
							delete node;
							node = nullptr;
							continue;
						}
						auto object = node->getComponent<RswObject>();
						glm::vec2 pos = coordinates::cellToObject(glm::vec2(place.x, place.y), targetGnd->width, targetGnd->height);
						object->position = glm::vec3(pos.x, coordinates::rswY(groundHeight(target, place.x, place.y) + place.z), pos.y);
						std::string name = node->name;
						std::string path = name.find('\\') != std::string::npos ? name.substr(0, name.rfind('\\')) : "";
						node->name = name.substr(name.rfind('\\') == std::string::npos ? 0 : name.rfind('\\') + 1);
						node->setParent(target->findAndBuildNode(path));
						node->makeNameUnique(target->rootNode);
						auto group = new GroupAction();
						group->addAction(new NewObjectAction(node));
						target->doAction(group, browEdit);
						node = nullptr; // the map owns it now
						placed++;
					}
					return json{ { "copied", placed }, { "outside", outside } };
				});
				for (auto& [node, place] : copies)
					delete node; // only those never placed (an error part way)
				return result;
			});

		commands.add("ground.copy", "Copies the ground of an area of another open map onto the active map: heights, textures (added to this map as needed), walls, and walkability, tile by tile (a tile is 2 x 2 cells, so the area and to are rounded to even cells). raise shifts all heights. Baked shadows aren't copied: bake again after. Keep the other map open as a reference while copying; close it after. One undo step.",
			{ { "type", "object" },
			  { "properties", [] { json p = copyProperties("the ground"); p["raise"] = numberArg("World units to add to every copied height (default 0)"); return p; }() },
			  { "required", { "from", "area", "to" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* target = activeMap(browEdit);
				Map* source = openMap(browEdit, args["from"]);
				if (source == target)
					throw Error("arguments", "args.from: another map than the active one");
				Gnd* src = groundOf(source);
				Gnd* dst = groundOf(target);
				Gat* srcGat = source->rootNode->getComponent<Gat>();
				Gat* dstGat = target->rootNode->getComponent<Gat>();
				CellArea area = areaFrom(args["area"]);
				int tx1 = std::max(0, area.x1 / 2), ty1 = std::max(0, area.y1 / 2);
				int tx2 = std::min(src->width - 1, area.x2 / 2), ty2 = std::min(src->height - 1, area.y2 / 2);
				int ox = args["to"]["x"].get<int>() / 2 - tx1, oy = args["to"]["y"].get<int>() / 2 - ty1;
				float raise = args.value("raise", 0.0f);

				// Source tile -> target tile, for those that land on the map.
				std::vector<std::pair<glm::ivec2, glm::ivec2>> tiles;
				for (int x = tx1; x <= tx2; x++)
					for (int y = ty1; y <= ty2; y++)
						if (dst->inMap(glm::ivec2(x + ox, y + oy)))
							tiles.push_back({ glm::ivec2(x, y), glm::ivec2(x + ox, y + oy) });
				if (tiles.empty())
					throw Error("editor", "nothing of that area lands on the active map at to");

				return asOneStep(browEdit, target, "remote: copy ground from " + args["from"].get<std::string>(), [&]()
				{
					// Textures first: each source texture's index on this map, adding it if needed.
					std::map<int, int> textureIndex;
					for (const auto& [from, to] : tiles)
						for (int i = 0; i < 3; i++)
						{
							int id = src->cubes[from.x][from.y]->tileIds[i];
							if (id < 0 || id >= (int)src->tiles.size())
								continue;
							int t = src->tiles[id]->textureIndex;
							if (t < 0 || t >= (int)src->textures.size() || textureIndex.count(t))
								continue;
							int found = -1;
							for (size_t ii = 0; ii < dst->textures.size(); ii++)
								if (util::iequals(dst->textures[ii]->file, src->textures[t]->file))
									found = (int)ii;
							if (found < 0)
							{
								target->doAction(new GndTextureAddAction(src->textures[t]->file), browEdit);
								found = (int)dst->textures.size() - 1;
							}
							textureIndex[t] = found;
						}

					auto group = new GroupAction();
					std::vector<glm::ivec2> targets;
					for (const auto& [from, to] : tiles)
						targets.push_back(to);
					auto heights = new CubeHeightChangeAction<Gnd, Gnd::Cube>(dst, targets);
					int nextId = (int)dst->tiles.size();
					std::vector<std::pair<glm::ivec2, glm::ivec3>> tileIds;
					for (const auto& [from, to] : tiles)
					{
						auto s = src->cubes[from.x][from.y];
						auto d = dst->cubes[to.x][to.y];
						for (int k = 0; k < 4; k++)
							d->heights[k] = s->heights[k] - raise;
						glm::ivec3 ids(-1);
						for (int i = 0; i < 3; i++)
						{
							int id = s->tileIds[i];
							if (id < 0 || id >= (int)src->tiles.size())
								continue;
							auto tile = new Gnd::Tile(*src->tiles[id]);
							tile->textureIndex = (short)(textureIndex.count(tile->textureIndex) ? textureIndex[tile->textureIndex] : 0);
							tile->lightmapIndex = 0; // the other map's shadows don't belong here: bake again
							group->addAction(new TileNewAction(tile));
							ids[i] = nextId++;
						}
						tileIds.push_back({ to, ids });
					}
					heights->setNewHeights(dst, targets);
					group->addAction(heights);
					for (const auto& [to, ids] : tileIds) // one change per cube, with all three ids
						group->addAction(new CubeTileChangeAction(to, dst->cubes[to.x][to.y], ids.x, ids.y, ids.z));

					int cells = 0;
					if (srcGat && dstGat)
					{
						std::vector<glm::ivec2> gatTargets;
						std::vector<std::pair<glm::ivec2, glm::ivec2>> gatCells;
						for (const auto& [from, to] : tiles)
							for (int i = 0; i < 4; i++)
							{
								glm::ivec2 f = from * 2 + glm::ivec2(i % 2, i / 2), t = to * 2 + glm::ivec2(i % 2, i / 2);
								if (srcGat->inMap(f) && dstGat->inMap(t))
								{
									gatCells.push_back({ f, t });
									gatTargets.push_back(t);
								}
							}
						auto gatHeights = new CubeHeightChangeAction<Gat, Gat::Cube>(dstGat, gatTargets);
						for (const auto& [f, t] : gatCells)
							for (int k = 0; k < 4; k++)
								dstGat->cubes[t.x][t.y]->heights[k] = srcGat->cubes[f.x][f.y]->heights[k] - raise;
						gatHeights->setNewHeights(dstGat, gatTargets);
						group->addAction(gatHeights);
						for (const auto& [f, t] : gatCells)
							if (dstGat->cubes[t.x][t.y]->gatType != srcGat->cubes[f.x][f.y]->gatType)
								group->addAction(new GatTileChangeAction(t, dstGat->cubes[t.x][t.y], srcGat->cubes[f.x][f.y]->gatType));
						cells = (int)gatCells.size();
					}
					target->doAction(group, browEdit);
					return json{ { "tiles", tiles.size() }, { "cells", cells }, { "textures", textureIndex.size() } };
				});
			});
	}
}
