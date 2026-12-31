// Remote commands for the ground (heights, textures), walkability, water, and light:
// the sun's settings and baking the lightmap. Each change is one undo step through the
// editor's own actions (CubeHeightChangeAction, TileNewAction, CubeTileChangeAction,
// GndTextureAddAction, GatTileChangeAction, ObjectChangeAction, LightmapChangeAction).
//
// Regions are given in walkability cells, as everywhere: a rectangle (area), a circle
// (with a soft edge: falloff), or the whole map (all).
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Lightmapper.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/actions/CubeHeightChangeAction.h>
#include <browedit/actions/CubeTileChangeAction.h>
#include <browedit/actions/GatTileChangeAction.h>
#include <browedit/actions/GndTextureActions.h>
#include <browedit/actions/GndVersionChangeAction.h>
#include <browedit/actions/GroupAction.h>
#include <browedit/actions/ObjectChangeAction.h>
#include <browedit/actions/TileNewAction.h>
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/components/WaterRenderer.h>
#include <browedit/math/Ray.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Util.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <mutex>
#include <random>
#include <set>

using nlohmann::json;

namespace remote
{
	namespace
	{
		// Marks walkability cells as set by hand (or clears the marks), as an undo step.
		class WalkByHandAction : public Action
		{
			std::set<std::pair<int, int>> before, after;
			std::string label;
		public:
			WalkByHandAction(Rsw* rsw, const std::vector<glm::ivec2>& cells, bool mark, const std::string& label) : label(label)
			{
				before = after = rsw->walkByHand;
				for (const auto& c : cells)
					if (mark)
						after.insert({ c.x, c.y });
					else
						after.erase({ c.x, c.y });
			}
			bool changes() const { return before != after; }
			void perform(Map* map, BrowEdit*) override { map->rootNode->getComponent<Rsw>()->walkByHand = after; }
			void undo(Map* map, BrowEdit*) override { map->rootNode->getComponent<Rsw>()->walkByHand = before; }
			std::string str() override { return label; }
		};

		// --- Regions -------------------------------------------------------------------

		struct Region
		{
			enum class Kind { Rect, Circle, All } kind = Kind::All;
			float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
			float cx = 0, cy = 0, radius = 0, falloff = 0;

			// How much a point (in cell coordinates) belongs to the region, 0 to 1.
			float weight(float x, float y) const
			{
				switch (kind)
				{
				case Kind::All:
					return 1;
				case Kind::Rect:
					return x >= x1 - 0.5f && x <= x2 + 0.5f && y >= y1 - 0.5f && y <= y2 + 0.5f ? 1.0f : 0.0f;
				case Kind::Circle:
				{
					float d = std::hypot(x - cx, y - cy);
					if (d > radius)
						return 0;
					float inner = radius * (1 - falloff);
					if (d <= inner)
						return 1;
					float t = 1 - (d - inner) / (radius - inner);
					return t * t * (3 - 2 * t); // smoothstep
				}
				}
				return 0;
			}
		};

		json regionProperties(json properties)
		{
			properties["area"] = { { "type", "object" }, { "description", "A rectangle of cells, inclusive" },
				{ "properties", { { "x1", numberArg("") }, { "y1", numberArg("") }, { "x2", numberArg("") }, { "y2", numberArg("") } } },
				{ "required", { "x1", "y1", "x2", "y2" } } };
			properties["circle"] = { { "type", "object" }, { "description", "A circle: centre cell, radius in cells, falloff 0 (hard edge) to 1 (soft from the centre)" },
				{ "properties", { { "x", numberArg("") }, { "y", numberArg("") }, { "radius", numberArg("") }, { "falloff", numberArg("") } } },
				{ "required", { "x", "y", "radius" } } };
			properties["all"] = booleanArg("The whole map");
			return properties;
		}

		Region regionFrom(const json& args)
		{
			int given = (int)args.contains("area") + (int)args.contains("circle") + (int)args.value("all", false);
			if (given != 1)
				throw Error("arguments", "args: give one of area, circle, all");
			Region region;
			if (args.contains("area"))
			{
				const json& a = args["area"];
				region.kind = Region::Kind::Rect;
				region.x1 = std::min(a["x1"].get<float>(), a["x2"].get<float>());
				region.x2 = std::max(a["x1"].get<float>(), a["x2"].get<float>());
				region.y1 = std::min(a["y1"].get<float>(), a["y2"].get<float>());
				region.y2 = std::max(a["y1"].get<float>(), a["y2"].get<float>());
			}
			else if (args.contains("circle"))
			{
				const json& c = args["circle"];
				region.kind = Region::Kind::Circle;
				region.cx = c["x"];
				region.cy = c["y"];
				region.radius = c["radius"];
				region.falloff = std::clamp(c.value("falloff", 0.0f), 0.0f, 1.0f);
				if (region.radius <= 0)
					throw Error("arguments", "args.circle.radius: more than 0");
			}
			return region;
		}

		// Ground tiles and their corners in cell coordinates: tile (x, y) covers cells 2x
		// and 2x+1; its corner k sits at vertex (x + k % 2, y + k / 2), which is at cell
		// (2 * vertex - 0.5). Corner order as Gnd::Cube: h1 (low x, low y), h2, h3, h4.
		glm::vec2 vertexCell(int vx, int vy) { return glm::vec2(2.0f * vx - 0.5f, 2.0f * vy - 0.5f); }
		glm::ivec2 cornerVertex(int tx, int ty, int k) { return glm::ivec2(tx + k % 2, ty + k / 2); }
		glm::vec2 tileCentre(int tx, int ty) { return glm::vec2(2.0f * tx + 0.5f, 2.0f * ty + 0.5f); }

		Gnd* groundOf(Map* map)
		{
			auto gnd = map->rootNode->getComponent<Gnd>();
			if (!gnd)
				throw Error("editor", "the map has no ground");
			return gnd;
		}

		Gat* walkOf(Map* map)
		{
			auto gat = map->rootNode->getComponent<Gat>();
			if (!gat)
				throw Error("editor", "the map has no walkability data");
			return gat;
		}

		template<class T>
		void change(GroupAction* group, Node* node, T* field, T value, const std::string& label)
		{
			T old = *field;
			*field = value;
			group->addAction(new ObjectChangeAction<T>(node, field, old, label));
		}

		glm::vec3 colorFrom(const json& value, glm::vec3 base)
		{
			if (value.contains("r")) base.r = value["r"];
			if (value.contains("g")) base.g = value["g"];
			if (value.contains("b")) base.b = value["b"];
			return base;
		}

		json colorJson(const glm::vec3& c) { return { { "r", c.r }, { "g", c.g }, { "b", c.b } }; }

		// Smooth value noise in -1 to 1, for natural-looking hills.
		float hash2(int x, int y, int seed)
		{
			unsigned int h = (unsigned int)(x * 374761393 + y * 668265263 + seed * 2147483647u);
			h = (h ^ (h >> 13)) * 1274126177u;
			return ((h ^ (h >> 16)) & 0xffffff) / (float)0xffffff * 2 - 1;
		}
		float valueNoise(float x, float y, int seed)
		{
			int ix = (int)std::floor(x), iy = (int)std::floor(y);
			float fx = x - ix, fy = y - iy;
			auto s = [](float t) { return t * t * (3 - 2 * t); };
			float a = hash2(ix, iy, seed), b = hash2(ix + 1, iy, seed), c = hash2(ix, iy + 1, seed), d = hash2(ix + 1, iy + 1, seed);
			return glm::mix(glm::mix(a, b, s(fx)), glm::mix(c, d, s(fx)), s(fy));
		}
		float fractalNoise(float x, float y, int seed)
		{
			return 0.6f * valueNoise(x, y, seed) + 0.3f * valueNoise(x * 2, y * 2, seed + 1) + 0.1f * valueNoise(x * 4, y * 4, seed + 2);
		}

		// The ground's height (up positive) in the middle of a cell, from the ground itself.
		float surfaceAt(Gnd* gnd, int cellX, int cellY)
		{
			int tx = cellX / 2, ty = cellY / 2;
			if (!gnd->inMap(glm::ivec2(tx, ty)))
				return 0;
			auto cube = gnd->cubes[tx][ty];
			// Bilinear over the tile's corners, at the cell's centre.
			float u = (cellX % 2 == 0) ? 0.25f : 0.75f, v = (cellY % 2 == 0) ? 0.25f : 0.75f;
			float h = glm::mix(glm::mix(cube->h1, cube->h2, u), glm::mix(cube->h3, cube->h4, u), v);
			return -h;
		}

		// A texture's turn on the ground: turn in quarter turns clockwise, seen from above
		// with north up, after flipping east-west if flipped. Works on a point of one copy
		// of the texture (0 to 1 each way), so neighbouring tiles still join.
		struct Orientation
		{
			int turn = 0; // 0 to 3
			bool flipped = false;
			int code() const { return turn + (flipped ? 4 : 0); }
		};

		glm::vec2 orient(glm::vec2 p, const Orientation& o)
		{
			if (o.flipped)
				p.x = 1 - p.x;
			for (int i = 0; i < o.turn; i++)
				p = glm::vec2(1 - p.y, p.x);
			return p;
		}

		Orientation orientationFrom(const json& args)
		{
			Orientation o;
			int rotate = args.value("rotate", 0);
			if (rotate % 90 != 0)
				throw Error("arguments", "args.rotate: 0, 90, 180 or 270");
			o.turn = ((rotate / 90) % 4 + 4) % 4;
			std::string flip = args.value("flip", std::string("none"));
			if (flip == "horizontal")
				o.flipped = true;
			else if (flip == "vertical") // a north-south flip is an east-west flip turned half way
			{
				o.flipped = true;
				o.turn = (o.turn + 2) % 4;
			}
			return o;
		}

		// A tile's texture coordinates, corner by corner (v1 to v4), for tile x, y in a copy
		// repeating every scale tiles. The ground's texture coordinates run upside down
		// (as the texture brush's), hence 1 - y.
		void tileCoordinates(Gnd::Tile* tile, int x, int y, int scale, const Orientation& o)
		{
			glm::vec2* corners[4] = { &tile->v1, &tile->v2, &tile->v3, &tile->v4 };
			for (int k = 0; k < 4; k++)
			{
				glm::vec2 p((((x % scale) + scale) % scale + k % 2) / (float)scale, (((y % scale) + scale) % scale + k / 2) / (float)scale);
				p = orient(p, o);
				*corners[k] = glm::vec2(p.x, 1 - p.y);
			}
		}

		// Which turn a tile shows, from the directions its texture runs along its sides.
		int orientationOf(const Gnd::Tile* tile)
		{
			glm::vec2 du = tile->v2 - tile->v1, dv = tile->v3 - tile->v1;
			auto sign = [](glm::vec2 v) { return glm::ivec2(std::abs(v.x) >= std::abs(v.y) ? (v.x > 0 ? 1 : -1) : 0, std::abs(v.y) > std::abs(v.x) ? (v.y > 0 ? 1 : -1) : 0); };
			for (int code = 0; code < 8; code++)
			{
				Orientation o{ code % 4, code >= 4 };
				Gnd::Tile probe;
				tileCoordinates(&probe, 0, 0, 1, o);
				if (sign(probe.v2 - probe.v1) == sign(du) && sign(probe.v3 - probe.v1) == sign(dv))
					return code;
			}
			return 0;
		}

		// The water's zones and settings, before and after a change, as one undo step.
		class WaterAction : public Action
		{
			Rsw::WaterData before, after;
			void apply(Map* map, const Rsw::WaterData& data)
			{
				auto rsw = map->rootNode->getComponent<Rsw>();
				if (!rsw)
					return;
				rsw->water.zones = data.zones;
				rsw->water.splitWidth = data.splitWidth;
				rsw->water.splitHeight = data.splitHeight;
				for (auto& column : rsw->water.zones)
					for (auto& w : column)
						w.node = rsw->node;
				if (auto renderer = map->rootNode->getComponent<WaterRenderer>())
				{
					renderer->reloadTextures();
					renderer->setDirty();
				}
			}
		public:
			WaterAction(const Rsw::WaterData& before, const Rsw::WaterData& after) : before(before), after(after) {}
			void perform(Map* map, BrowEdit*) override { apply(map, after); }
			void undo(Map* map, BrowEdit*) override { apply(map, before); }
			std::string str() override { return "Water changed"; }
		};

		json waterJson(Rsw* rsw, Gnd* gnd)
		{
			json zones = json::array();
			const auto& water = rsw->water;
			int perWidth = std::max(1, gnd->width / std::max(1, water.splitWidth));
			int perHeight = std::max(1, gnd->height / std::max(1, water.splitHeight));
			for (int y = 0; y < water.splitHeight; y++)
				for (int x = 0; x < water.splitWidth; x++)
				{
					const auto& w = water.zones[x][y];
					int tx2 = x == water.splitWidth - 1 ? gnd->width - 1 : perWidth * (x + 1) - 1;
					int ty2 = y == water.splitHeight - 1 ? gnd->height - 1 : perHeight * (y + 1) - 1;
					zones.push_back({ { "x", x }, { "y", y },
						{ "cells", { { "x1", 2 * perWidth * x }, { "y1", 2 * perHeight * y }, { "x2", 2 * tx2 + 1 }, { "y2", 2 * ty2 + 1 } } },
						{ "level", -w.height }, { "type", w.type }, { "wave_height", w.amplitude }, { "wave_speed", w.waveSpeed }, { "wave_pitch", w.wavePitch }, { "anim_speed", w.textureAnimSpeed } });
				}
			return json{ { "split", { { "width", water.splitWidth }, { "height", water.splitHeight } } }, { "zones", zones },
				{ "ground_version", std::format("0x{:04x}", gnd->version) } };
		}

		const std::map<std::string, int> walkTypes = { { "walkable", 0 }, { "blocked", 1 }, { "water", 3 }, { "cliff", 5 } };

		std::string walkName(int type)
		{
			for (const auto& [name, value] : walkTypes)
				if (value == type)
					return name;
			return std::to_string(type);
		}
	}

	void addGroundCommands(Commands& commands)
	{
		Commands* registry = &commands;

		// --- Scattering models ---------------------------------------------------------

		commands.add("objects.scatter", "Places many models over a region (area, circle or all) on a jittered grid: one every spacing cells (default 5), each a random pick from models (repeat a name to make it likelier), turned at random (turn, default true), scaled between scale.min and scale.max. Keeps clear of avoid (a list of {area} or {circle}), of existing models' boxes unless avoid_models is false (except_models: names containing these don't count, e.g. trees), and of water unless on_water. A circle's falloff thins the edge. chance (0 to 1) thins everywhere. The same seed gives the same result. One undo step. Answers how many of each were placed and their group.",
			{ { "type", "object" },
			  { "properties", regionProperties({
				{ "models", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Model names from models_find" } } },
				{ "spacing", numberArg("Cells between objects (default 5)") },
				{ "jitter", numberArg("0 (a neat grid) to 0.5 (default 0.35), as a part of spacing") },
				{ "chance", numberArg("0 to 1: the share of grid points that get a model (default 1)") },
				{ "turn", booleanArg("Random rotation around y (default true)") },
				{ "scale", { { "type", "object" }, { "properties", { { "min", numberArg("") }, { "max", numberArg("") } } }, { "description", "Random scale range (default 1 to 1)" } } },
				{ "avoid", { { "type", "array" }, { "description", "Places to keep clear: each {area: {x1, y1, x2, y2}} or {circle: {x, y, radius}}" },
					{ "items", { { "type", "object" }, { "properties", regionProperties({}) } } } } },
				{ "avoid_models", booleanArg("Keep clear of existing models' boxes (default true)") },
				{ "except_models", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Existing models whose name contains one of these don't count for avoid_models" } } },
				{ "margin", numberArg("Cells kept clear around avoided models' boxes (default 0.5)") },
				{ "on_water", booleanArg("Also where the ground is under the water level (default false)") },
				{ "seed", integerArg("Default 1", 0, 1000000) },
				{ "max", integerArg("At most this many (default 500)", 1, 5000) },
				{ "group", stringArg("Group (folder) for them, no backslashes (default from the model)") } }) },
			  { "required", { "models" } } },
			[registry](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				auto rsw = map->rootNode->getComponent<Rsw>();
				json regionArgs = args;
				if (!args.contains("area") && !args.contains("circle"))
					regionArgs["all"] = true;
				Region region = regionFrom(regionArgs);
				std::vector<std::string> models = args["models"];
				if (models.empty())
					throw Error("arguments", "args.models: at least one");
				float spacing = args.value("spacing", 5.0f);
				if (spacing < 0.5f)
					throw Error("arguments", "args.spacing: at least 0.5");
				float jitter = std::clamp(args.value("jitter", 0.35f), 0.0f, 0.5f) * spacing;
				float chance = std::clamp(args.value("chance", 1.0f), 0.0f, 1.0f);
				float scaleMin = 1, scaleMax = 1;
				if (args.contains("scale"))
				{
					scaleMin = args["scale"].value("min", 1.0f);
					scaleMax = args["scale"].value("max", scaleMin);
					if (scaleMin <= 0 || scaleMax < scaleMin)
						throw Error("arguments", "args.scale: 0 < min <= max");
				}
				std::vector<Region> avoid;
				for (const auto& a : args.value("avoid", json::array()))
					avoid.push_back(regionFrom(a));
				float margin = args.value("margin", 0.5f);
				std::vector<ModelBox> boxes;
				if (args.value("avoid_models", true))
				{
					std::vector<std::string> except = args.value("except_models", std::vector<std::string>());
					for (const auto& ref : listObjects(map))
					{
						auto model = ref.node->getComponent<RswModel>();
						if (!model)
							continue;
						bool skip = false;
						for (const auto& e : except)
							skip = skip || model->fileName.find(e) != std::string::npos;
						ModelBox box;
						if (!skip && modelBox(map, ref.node, box))
							boxes.push_back(box);
					}
				}
				bool onWater = args.value("on_water", false);
				int maxCount = args.value("max", 500);

				// The region's bounds, in cells.
				float bx1 = 0, by1 = 0, bx2 = 2.0f * gnd->width - 1, by2 = 2.0f * gnd->height - 1;
				if (region.kind == Region::Kind::Rect) { bx1 = region.x1; by1 = region.y1; bx2 = region.x2; by2 = region.y2; }
				if (region.kind == Region::Kind::Circle)
				{
					bx1 = region.cx - region.radius; bx2 = region.cx + region.radius;
					by1 = region.cy - region.radius; by2 = region.cy + region.radius;
				}
				bx1 = std::max(bx1, 0.0f); by1 = std::max(by1, 0.0f);
				bx2 = std::min(bx2, 2.0f * gnd->width - 1); by2 = std::min(by2, 2.0f * gnd->height - 1);

				std::mt19937 rng(args.value("seed", 1));
				auto uniform = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
				std::vector<json> placements;
				for (float gy = by1 + spacing / 2; gy <= by2 + 0.01f; gy += spacing)
					for (float gx = bx1 + spacing / 2; gx <= bx2 + 0.01f; gx += spacing)
					{
						// Draw every random number for every point, so changing a filter doesn't move the rest.
						float x = gx + uniform(-jitter, jitter), y = gy + uniform(-jitter, jitter);
						float keep = uniform(0, 1), turn = uniform(0, 360), scale = uniform(scaleMin, std::max(scaleMin, scaleMax));
						size_t pick = (size_t)(uniform(0, 1) * models.size()) % models.size();
						if (x < 0 || y < 0 || x > 2.0f * gnd->width - 1 || y > 2.0f * gnd->height - 1)
							continue;
						if (keep >= region.weight(x, y) * chance)
							continue;
						bool clear = true;
						for (const auto& a : avoid)
							clear = clear && a.weight(x, y) <= 0;
						for (const auto& b : boxes)
							clear = clear && !(x >= b.x1 - margin && x <= b.x2 + margin && y >= b.y1 - margin && y <= b.y2 + margin);
						if (clear && !onWater && rsw && !rsw->water.zones.empty())
						{
							auto w = rsw->water.getFromGat((int)std::round(x), (int)std::round(y), gnd);
							clear = surfaceAt(gnd, (int)std::round(x), (int)std::round(y)) > -w->height;
						}
						if (!clear || (int)placements.size() >= maxCount)
							continue;
						json place = { { "model", models[pick] }, { "x", std::round(x * 100) / 100 }, { "y", std::round(y * 100) / 100 },
							{ "scale", { { "x", scale }, { "y", scale }, { "z", scale } } } };
						if (args.value("turn", true))
							place["rotation"] = { { "y", std::round(turn) } };
						if (args.contains("group"))
							place["group"] = args["group"];
						placements.push_back(place);
					}
				if (placements.empty())
					throw Error("editor", "no place in the region is clear: try a smaller spacing, fewer things to avoid, or avoid_models false");

				return asOneStep(browEdit, map, "remote: scatter " + std::to_string(placements.size()) + " models", [&]()
				{
					std::map<std::string, int> placed;
					std::set<std::string> groups;
					for (const auto& place : placements)
					{
						json added = registry->run(browEdit, "objects.add_model", place);
						placed[place["model"]]++;
						groups.insert(added.value("group", std::string()));
					}
					return json{ { "placed", placements.size() }, { "models", placed }, { "groups", groups } };
				});
			});

		// --- Heights -------------------------------------------------------------------

		commands.add("ground.heights", "Shapes the ground over a region (area, circle with falloff, or all): raise (by amount, negative lowers), set (to height), flatten (to height, or the region's average), smooth (iterations), noise (hills: amplitude, scale in cells, seed). Heights are world units, up positive; a cell is 5 wide. edge: cliff moves whole tiles, leaving a vertical drop (for ground_walls). Walkability doesn't follow by itself: run walk_from_ground after shaping. One undo step.",
			{ { "type", "object" },
			  { "properties", regionProperties({
				{ "operation", { { "type", "string" }, { "enum", { "raise", "set", "flatten", "smooth", "noise" } } } },
				{ "amount", numberArg("raise: world units (negative lowers)") },
				{ "height", numberArg("set, flatten: world units, up positive") },
				{ "iterations", integerArg("smooth: passes (default 2)", 1, 50) },
				{ "amplitude", numberArg("noise: the hills' height, world units (default 10)") },
				{ "scale", numberArg("noise: the hills' size in cells (default 16)") },
				{ "seed", integerArg("noise: a different number, different hills (default 1)", 0, 1000000) },
				{ "edge", { { "type", "string" }, { "enum", { "slope", "cliff" } }, { "description", "slope (default): corners shared with neighbouring tiles move together, so the ground stays joined. cliff: whole tiles move (those whose middle is in the region), leaving a drop to their neighbours that ground_walls can texture" } } } }) },
			  { "required", { "operation" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				Region region = regionFrom(args);
				std::string op = args["operation"];
				bool cliff = args.value("edge", std::string("slope")) == "cliff";
				if (cliff && op == "smooth")
					throw Error("arguments", "args.edge: smooth joins cliffs up; it takes no edge");
				if (op == "raise" && !args.contains("amount"))
					throw Error("arguments", "args.amount: needed to raise");
				if (op == "set" && !args.contains("height"))
					throw Error("arguments", "args.height: needed to set");

				// Corner weights, and the tiles they touch.
				std::vector<glm::ivec2> tiles;
				std::vector<std::array<float, 4>> weights;
				for (int x = 0; x < gnd->width; x++)
					for (int y = 0; y < gnd->height; y++)
					{
						std::array<float, 4> w;
						bool any = false;
						for (int k = 0; k < 4; k++)
						{
							glm::ivec2 v = cornerVertex(x, y, k);
							glm::vec2 c = vertexCell(v.x, v.y);
							w[k] = region.weight(c.x, c.y);
							any = any || w[k] > 0;
						}
						if (cliff)
						{
							// Whole tiles, by their middle: their corners part from the neighbours'.
							glm::vec2 c = tileCentre(x, y);
							float t = region.weight(c.x, c.y) >= 0.5f ? 1.0f : 0.0f;
							w = { t, t, t, t };
							any = t > 0;
						}
						if (any)
						{
							tiles.push_back(glm::ivec2(x, y));
							weights.push_back(w);
						}
					}
				if (tiles.empty())
					throw Error("editor", "the region doesn't touch the map");

				auto action = new CubeHeightChangeAction<Gnd, Gnd::Cube>(gnd, tiles);

				if (op == "raise" || op == "set" || op == "flatten" || op == "noise")
				{
					float target = 0;
					if (op == "set" || (op == "flatten" && args.contains("height")))
						target = -args["height"].get<float>();
					else if (op == "flatten")
					{
						float sum = 0, total = 0;
						for (size_t i = 0; i < tiles.size(); i++)
							for (int k = 0; k < 4; k++)
							{
								sum += gnd->cubes[tiles[i].x][tiles[i].y]->heights[k] * weights[i][k];
								total += weights[i][k];
							}
						target = total > 0 ? sum / total : 0;
					}
					float amount = args.value("amount", 0.0f);
					float amplitude = args.value("amplitude", 10.0f), scale = std::max(1.0f, args.value("scale", 16.0f));
					int seed = args.value("seed", 1);
					for (size_t i = 0; i < tiles.size(); i++)
					{
						auto cube = gnd->cubes[tiles[i].x][tiles[i].y];
						for (int k = 0; k < 4; k++)
						{
							float w = weights[i][k];
							if (w <= 0)
								continue;
							if (op == "raise")
								cube->heights[k] -= amount * w;
							else if (op == "noise")
							{
								glm::ivec2 v = cornerVertex(tiles[i].x, tiles[i].y, k);
								glm::vec2 c = vertexCell(v.x, v.y);
								cube->heights[k] -= amplitude * w * fractalNoise(c.x / scale, c.y / scale, seed);
							}
							else
								cube->heights[k] = glm::mix(cube->heights[k], target, w);
						}
					}
				}
				else // smooth: average each corner with its neighbours, on the shared corner grid
				{
					int iterations = args.value("iterations", 2);
					int vw = gnd->width + 1, vh = gnd->height + 1;
					auto vertexHeights = [&]()
					{
						std::vector<float> sum(vw * vh, 0), count(vw * vh, 0);
						for (int x = 0; x < gnd->width; x++)
							for (int y = 0; y < gnd->height; y++)
								for (int k = 0; k < 4; k++)
								{
									glm::ivec2 v = cornerVertex(x, y, k);
									sum[v.x + v.y * vw] += gnd->cubes[x][y]->heights[k];
									count[v.x + v.y * vw] += 1;
								}
						for (int i = 0; i < vw * vh; i++)
							sum[i] = count[i] > 0 ? sum[i] / count[i] : 0;
						return sum;
					};
					for (int it = 0; it < iterations; it++)
					{
						std::vector<float> v = vertexHeights();
						std::vector<float> smoothed = v;
						for (int x = 0; x < vw; x++)
							for (int y = 0; y < vh; y++)
							{
								float s = 0, n = 0;
								for (int dx = -1; dx <= 1; dx++)
									for (int dy = -1; dy <= 1; dy++)
										if (x + dx >= 0 && x + dx < vw && y + dy >= 0 && y + dy < vh)
										{
											s += v[(x + dx) + (y + dy) * vw];
											n++;
										}
								smoothed[x + y * vw] = s / n;
							}
						for (size_t i = 0; i < tiles.size(); i++)
						{
							auto cube = gnd->cubes[tiles[i].x][tiles[i].y];
							for (int k = 0; k < 4; k++)
							{
								glm::ivec2 vtx = cornerVertex(tiles[i].x, tiles[i].y, k);
								cube->heights[k] = glm::mix(cube->heights[k], smoothed[vtx.x + vtx.y * vw], weights[i][k]);
							}
						}
					}
				}

				action->setNewHeights(gnd, tiles);
				auto group = new GroupAction("remote: ground " + op);
				group->addAction(action);
				map->doAction(group, browEdit);

				float low = 1e9f, high = -1e9f;
				for (const auto& t : tiles)
					for (int k = 0; k < 4; k++)
					{
						low = std::min(low, -gnd->cubes[t.x][t.y]->heights[k]);
						high = std::max(high, -gnd->cubes[t.x][t.y]->heights[k]);
					}
				return json{ { "tiles", tiles.size() }, { "lowest", low }, { "highest", high } };
			});

		// --- Textures ------------------------------------------------------------------

		commands.add("ground.paint", "Paints a ground texture (a name from textures_find, relative to data\\texture\\) over a region's tiles; a tile is 2 x 2 cells. The texture repeats every scale tiles (default 4: one copy over 8 x 8 cells). Keeps baked shadows. One undo step.",
			{ { "type", "object" },
			  { "properties", regionProperties({
				{ "texture", stringArg("e.g. 유저인터페이스\\grass.bmp") },
				{ "scale", integerArg("Tiles per copy of the texture (default 4; 1 puts the whole texture on each tile, as edge and corner pieces are drawn)", 1, 64) },
				{ "rotate", integerArg("Degrees clockwise seen from above, north up: 0, 90, 180 or 270", 0, 270) },
				{ "flip", { { "type", "string" }, { "enum", { "none", "horizontal", "vertical" } }, { "description", "Mirror east-west (horizontal) or north-south (vertical), before turning" } } },
				{ "align", { { "type", "string" }, { "enum", { "map", "area" } }, { "description", "Where copies of the texture start: map (default; every scale tiles from the map's corner, so neighbouring paints join) or area (at the area's south-west corner: one whole copy over an area scale tiles wide)" } } } }) },
			  { "required", { "texture" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				Region region = regionFrom(args);
				std::string texture = util::utf8ToGame(args["texture"].get<std::string>());
				std::replace(texture.begin(), texture.end(), '/', '\\');
				if (!util::FileIO::exists("data\\texture\\" + texture))
					throw Error("editor", "no texture " + args["texture"].get<std::string>() + " under data\\texture\\ (textures_find finds them)");
				int scale = args.value("scale", 4);
				Orientation orientation = orientationFrom(args);
				glm::ivec2 origin(0);
				if (args.value("align", std::string("map")) == "area")
				{
					if (!args.contains("area"))
						throw Error("arguments", "args.align: area needs an area");
					origin = glm::ivec2(std::min(args["area"]["x1"].get<int>(), args["area"]["x2"].get<int>()) / 2, std::min(args["area"]["y1"].get<int>(), args["area"]["y2"].get<int>()) / 2);
				}

				auto group = new GroupAction("remote: paint " + args["texture"].get<std::string>());
				int textureIndex = -1;
				for (size_t i = 0; i < gnd->textures.size(); i++)
					if (util::iequals(gnd->textures[i]->file, texture))
						textureIndex = (int)i;
				if (textureIndex < 0)
				{
					textureIndex = (int)gnd->textures.size();
					auto add = new GndTextureAddAction(texture);
					add->perform(map, browEdit); // the new tiles refer to it
					group->addAction(add);
				}

				int id = (int)gnd->tiles.size();
				int painted = 0;
				for (int x = 0; x < gnd->width; x++)
					for (int y = 0; y < gnd->height; y++)
					{
						glm::vec2 c = tileCentre(x, y);
						if (region.weight(c.x, c.y) < 0.5f)
							continue;
						auto cube = gnd->cubes[x][y];
						auto tile = new Gnd::Tile();
						tileCoordinates(tile, x - origin.x, y - origin.y, scale, orientation);
						tile->textureIndex = (short)textureIndex;
						tile->lightmapIndex = 0;
						tile->color = glm::ivec4(255, 255, 255, 255);
						if (cube->tileUp >= 0 && cube->tileUp < (int)gnd->tiles.size())
						{
							tile->lightmapIndex = gnd->tiles[cube->tileUp]->lightmapIndex;
							tile->color = gnd->tiles[cube->tileUp]->color;
						}
						group->addAction(new TileNewAction(tile));
						group->addAction(new CubeTileChangeAction(glm::ivec2(x, y), cube, id, cube->tileFront, cube->tileSide));
						cube->tileUp = id;
						id++;
						painted++;
					}
				if (painted == 0)
				{
					group->undo(map, browEdit);
					delete group;
					throw Error("editor", "the region covers no tile's middle");
				}
				map->doAction(group, browEdit);
				return json{ { "tiles", painted }, { "texture", args["texture"] } };
			});

		commands.add("ground.heights_get", "The ground's height at each cell of an area in one call, as ground_at gives it one cell at a time (world units, up positive, to 0.01): rows north first, each west to east. step reads every step-th cell, for a bigger area at a glance; at most 10000 heights a call.",
			{ { "type", "object" }, { "required", { "area" } },
			  { "properties", { { "area", { { "type", "object" }, { "description", "A rectangle of cells, inclusive" },
				{ "properties", { { "x1", integerArg("", 0, 100000) }, { "y1", integerArg("", 0, 100000) }, { "x2", integerArg("", 0, 100000) }, { "y2", integerArg("", 0, 100000) } } },
				{ "required", { "x1", "y1", "x2", "y2" } } } },
				{ "step", integerArg("Cells between readings (default 1)", 1, 100) } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				const json& a = args["area"];
				int step = args.value("step", 1);
				int x1 = std::max(0, std::min(a["x1"].get<int>(), a["x2"].get<int>()));
				int x2 = std::min(gnd->width * 2 - 1, std::max(a["x1"].get<int>(), a["x2"].get<int>()));
				int y1 = std::max(0, std::min(a["y1"].get<int>(), a["y2"].get<int>()));
				int y2 = std::min(gnd->height * 2 - 1, std::max(a["y1"].get<int>(), a["y2"].get<int>()));
				if (x1 > x2 || y1 > y2)
					throw Error("editor", "the area is off the map");
				// The last row and column are always read, so the area's edges are there.
				std::vector<int> xs, ys;
				for (int x = x1; x <= x2; x += step) xs.push_back(x);
				if (xs.back() != x2) xs.push_back(x2);
				for (int y = y2; y >= y1; y -= step) ys.push_back(y);
				if (ys.back() != y1) ys.push_back(y1);
				if (xs.size() * ys.size() > 10000)
					throw Error("arguments", "args.area: at most 10000 heights a call (" + std::to_string(xs.size() * ys.size()) + "); use step or a smaller area");
				json rows = json::array();
				float low = 1e9f, high = -1e9f;
				for (int y : ys)
				{
					json row = json::array();
					for (int x : xs)
					{
						float h = groundHeight(map, (float)x, (float)y);
						low = std::min(low, h);
						high = std::max(high, h);
						row.push_back(h);
					}
					rows.push_back(row);
				}
				return json{ { "area", { { "x1", x1 }, { "y1", y1 }, { "x2", x2 }, { "y2", y2 } } }, { "step", step },
					{ "xs", xs }, { "ys", ys }, { "rows", rows }, { "lowest", low }, { "highest", high } };
			});

		commands.add("ground.tiles", "The ground's textures over an area as text, two characters a tile (a tile is 2 x 2 cells): a letter for the texture (legend gives them) and a digit for its turn: 0 to 3 quarter turns clockwise seen from above, 4 to 7 the same after an east-west flip, as ground_paint's rotate and flip make them. '..' is a tile with no texture. North first; at most 10000 tiles a call.",
			{ { "type", "object" },
			  { "properties", { { "area", { { "type", "object" }, { "description", "A rectangle of cells, inclusive (default the whole map)" },
				{ "properties", { { "x1", integerArg("", 0, 100000) }, { "y1", integerArg("", 0, 100000) }, { "x2", integerArg("", 0, 100000) }, { "y2", integerArg("", 0, 100000) } } },
				{ "required", { "x1", "y1", "x2", "y2" } } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Gnd* gnd = groundOf(activeMap(browEdit));
				int x1 = 0, y1 = 0, x2 = gnd->width - 1, y2 = gnd->height - 1; // tiles
				if (args.contains("area"))
				{
					const json& a = args["area"];
					x1 = std::max(0, std::min(a["x1"].get<int>(), a["x2"].get<int>()) / 2);
					x2 = std::min(gnd->width - 1, std::max(a["x1"].get<int>(), a["x2"].get<int>()) / 2);
					y1 = std::max(0, std::min(a["y1"].get<int>(), a["y2"].get<int>()) / 2);
					y2 = std::min(gnd->height - 1, std::max(a["y1"].get<int>(), a["y2"].get<int>()) / 2);
				}
				if (x1 > x2 || y1 > y2)
					throw Error("editor", "the area is off the map");
				if ((x2 - x1 + 1) * (y2 - y1 + 1) > 10000)
					throw Error("arguments", "args.area: at most 10000 tiles a call");
				const std::string letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
				std::map<int, char> letterOf;
				json legend = json::object();
				json rows = json::array();
				for (int y = y2; y >= y1; y--)
				{
					std::string row;
					for (int x = x1; x <= x2; x++)
					{
						int t = gnd->cubes[x][y]->tileUp;
						if (t < 0 || t >= (int)gnd->tiles.size() || gnd->tiles[t]->textureIndex < 0 || gnd->tiles[t]->textureIndex >= (int)gnd->textures.size())
						{
							row += "..";
							continue;
						}
						int texture = gnd->tiles[t]->textureIndex;
						if (!letterOf.count(texture))
						{
							char letter = letterOf.size() < letters.size() ? letters[letterOf.size()] : '?';
							letterOf[texture] = letter;
							legend[std::string(1, letter)] = util::gameToUtf8(gnd->textures[texture]->file);
						}
						row += letterOf[texture];
						row += (char)('0' + orientationOf(gnd->tiles[t]));
					}
					rows.push_back(row);
				}
				return json{ { "tiles", { { "x1", x1 }, { "y1", y1 }, { "x2", x2 }, { "y2", y2 } } }, { "cells", { { "x1", 2 * x1 }, { "y1", 2 * y1 }, { "x2", 2 * x2 + 1 }, { "y2", 2 * y2 + 1 } } },
					{ "rows", rows }, { "legend", legend } };
			});

		commands.add("ground.walls", "Textures the walls between neighbouring tiles of different height (cliffs, terraces, steps), as Wall Edit mode: over a region's tiles, wherever the ground drops at least min_height (default 1). width: tiles one copy of the texture spans along the wall (default 4); offset shifts it; top and bottom fix the texture's edges to heights (default: the wall's own, straight across when straight is true). flip mirrors the texture. remove: true takes the walls away instead. One undo step.",
			{ { "type", "object" },
			  { "properties", regionProperties({
				{ "texture", stringArg("e.g. 필드바닥\\휘겔필드18.bmp") },
				{ "width", integerArg("Tiles a copy of the texture spans (default 4)", 1, 64) },
				{ "offset", integerArg("Tiles to shift the texture along the wall (default 0)", -64, 64) },
				{ "top", numberArg("Height of the texture's top edge (default: each wall's own top)") },
				{ "bottom", numberArg("Height of the texture's bottom edge (default: each wall's own bottom)") },
				{ "straight", booleanArg("One top and bottom for a whole run of wall (default true)") },
				{ "flip", { { "type", "string" }, { "enum", { "none", "horizontal", "vertical" } } } },
				{ "min_height", numberArg("Smallest drop that gets a wall (default 1)") },
				{ "remove", booleanArg("Take the walls away (default false)") } }) } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				Map* map = view->map;
				Gnd* gnd = groundOf(map);
				json regionArgs = args;
				if (!args.contains("area") && !args.contains("circle"))
					regionArgs["all"] = true;
				Region region = regionFrom(regionArgs);
				bool remove = args.value("remove", false);
				if (!remove && !args.contains("texture"))
					throw Error("arguments", "args.texture: needed unless remove");
				float minHeight = args.value("min_height", 1.0f);

				// Wall Edit mode's walls: (x, y, 1) is the east side of tile x, y; (x, y, 2) its north side.
				std::vector<glm::ivec3> walls;
				for (int x = 0; x < gnd->width; x++)
					for (int y = 0; y < gnd->height; y++)
					{
						glm::vec2 c = tileCentre(x, y);
						if (region.weight(c.x, c.y) < 0.5f)
							continue;
						auto cube = gnd->cubes[x][y];
						if (x + 1 < gnd->width)
						{
							auto n = gnd->cubes[x + 1][y];
							float drop = std::max(std::abs(cube->h2 - n->h1), std::abs(cube->h4 - n->h3));
							if (remove ? cube->tileSide != -1 : drop >= minHeight)
								walls.push_back(glm::ivec3(x, y, 1));
						}
						if (y + 1 < gnd->height)
						{
							auto n = gnd->cubes[x][y + 1];
							float drop = std::max(std::abs(cube->h3 - n->h1), std::abs(cube->h4 - n->h2));
							if (remove ? cube->tileFront != -1 : drop >= minHeight)
								walls.push_back(glm::ivec3(x, y, 2));
						}
					}
				if (walls.empty())
					return json{ { "walls", 0 } };

				std::string label = remove ? "remote: remove walls" : "remote: walls " + args["texture"].get<std::string>();
				return asOneStep(browEdit, map, label, [&]()
				{
					int textureIndex = -1;
					if (!remove)
					{
						std::string texture = util::utf8ToGame(args["texture"].get<std::string>());
						std::replace(texture.begin(), texture.end(), '/', '\\');
						if (!util::FileIO::exists("data\\texture\\" + texture))
							throw Error("editor", "no texture " + args["texture"].get<std::string>() + " under data\\texture\\ (textures_find finds them)");
						for (size_t i = 0; i < gnd->textures.size(); i++)
							if (util::iequals(gnd->textures[i]->file, texture))
								textureIndex = (int)i;
						if (textureIndex < 0)
						{
							map->doAction(new GndTextureAddAction(texture), browEdit);
							textureIndex = (int)gnd->textures.size() - 1;
						}
					}

					// Wall Edit mode reads its settings from the active view and works on the
					// map's wall selection: set them for this call, then put them back.
					struct
					{
						int textureSelected, wallWidth, wallOffset;
						glm::vec2 textureEditUv1, textureEditUv2;
						bool textureBrushFlipD, textureBrushFlipH, textureBrushFlipV, wallTopAuto, wallBottomAuto, wallAutoStraight;
						float wallTop, wallBottom;
					} saved = { view->textureSelected, view->wallWidth, view->wallOffset, view->textureEditUv1, view->textureEditUv2,
						view->textureBrushFlipD, view->textureBrushFlipH, view->textureBrushFlipV, view->wallTopAuto, view->wallBottomAuto,
						view->wallAutoStraight, view->wallTop, view->wallBottom };
					std::vector<glm::ivec3> savedSelection = map->wallSelection;
					MapView* savedActive = browEdit->activeMapView;
					browEdit->activeMapView = view;
					view->textureSelected = textureIndex;
					view->textureEditUv1 = glm::vec2(0, 0);
					view->textureEditUv2 = glm::vec2(1, 1);
					view->textureBrushFlipD = false;
					view->textureBrushFlipH = args.value("flip", std::string()) == "horizontal";
					view->textureBrushFlipV = args.value("flip", std::string()) == "vertical";
					view->wallWidth = args.value("width", 4);
					view->wallOffset = args.value("offset", 0);
					view->wallTopAuto = !args.contains("top");
					view->wallTop = args.contains("top") ? -args["top"].get<float>() : 0.0f;
					view->wallBottomAuto = !args.contains("bottom");
					view->wallBottom = args.contains("bottom") ? -args["bottom"].get<float>() : 0.0f;
					view->wallAutoStraight = args.value("straight", true);
					map->wallSelection = walls;
					auto restore = [&]()
					{
						view->textureSelected = saved.textureSelected;
						view->textureEditUv1 = saved.textureEditUv1;
						view->textureEditUv2 = saved.textureEditUv2;
						view->textureBrushFlipD = saved.textureBrushFlipD;
						view->textureBrushFlipH = saved.textureBrushFlipH;
						view->textureBrushFlipV = saved.textureBrushFlipV;
						view->wallWidth = saved.wallWidth;
						view->wallOffset = saved.wallOffset;
						view->wallTopAuto = saved.wallTopAuto;
						view->wallTop = saved.wallTop;
						view->wallBottomAuto = saved.wallBottomAuto;
						view->wallBottom = saved.wallBottom;
						view->wallAutoStraight = saved.wallAutoStraight;
						map->wallSelection = savedSelection;
						browEdit->activeMapView = savedActive;
					};
					try
					{
						if (remove)
							map->wallRemoveSelected(browEdit);
						else
							map->wallReApplySelected(browEdit);
					}
					catch (...)
					{
						restore();
						throw;
					}
					restore();
					return json{ { "walls", walls.size() } };
				});
			});

		commands.add("ground.textures", "The textures the active map's ground uses, with how many tiles show each.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				Gnd* gnd = groundOf(activeMap(browEdit));
				std::vector<int> used(gnd->textures.size(), 0);
				for (int x = 0; x < gnd->width; x++)
					for (int y = 0; y < gnd->height; y++)
					{
						int t = gnd->cubes[x][y]->tileUp;
						if (t >= 0 && t < (int)gnd->tiles.size() && gnd->tiles[t]->textureIndex >= 0 && gnd->tiles[t]->textureIndex < (int)used.size())
							used[gnd->tiles[t]->textureIndex]++;
					}
				json list = json::array();
				for (size_t i = 0; i < gnd->textures.size(); i++)
					list.push_back({ { "texture", util::gameToUtf8(gnd->textures[i]->file) }, { "tiles", used[i] } });
				return json{ { "textures", list } };
			});

		commands.add("ground.at", "What's at a cell: the ground's height there, its texture, and walkability (type and height). For the texture also: turn (as ground_tiles' digit), scale (tiles one copy of the texture spans, as ground_paint's) and uv, where the tile's corners (south-west, south-east, north-west, north-east) fall on the texture image (0, 0 its top left; 1, 1 its bottom right).",
			{ { "type", "object" }, { "properties", { { "x", integerArg("Cell x", 0, 100000) }, { "y", integerArg("Cell y", 0, 100000) } } }, { "required", { "x", "y" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				int x = args["x"], y = args["y"];
				json result = { { "x", x }, { "y", y }, { "ground_height", std::round(surfaceAt(gnd, x, y) * 100) / 100 } };
				if (gnd->inMap(glm::ivec2(x / 2, y / 2)))
				{
					int t = gnd->cubes[x / 2][y / 2]->tileUp;
					if (t >= 0 && t < (int)gnd->tiles.size() && gnd->tiles[t]->textureIndex >= 0 && gnd->tiles[t]->textureIndex < (int)gnd->textures.size())
					{
						auto tile = gnd->tiles[t];
						result["texture"] = util::gameToUtf8(gnd->textures[tile->textureIndex]->file);
						result["turn"] = orientationOf(tile);
						float side = glm::length(tile->v2 - tile->v1);
						result["scale"] = side > 0.001f ? (int)std::round(1 / side) : 0;
						auto r3 = [](float f) { return std::round(f * 1000) / 1000; };
						json uv = json::array();
						for (const glm::vec2& c : { tile->v1, tile->v2, tile->v3, tile->v4 }) // texCoords runs v1, v2, v4, v3
							uv.push_back({ r3(c.x), r3(c.y) }); // image coordinates, y down
						result["uv"] = uv;
					}
					else
						result["texture"] = nullptr;
				}
				auto gat = map->rootNode->getComponent<Gat>();
				if (gat && gat->inMap(glm::ivec2(x, y)))
				{
					auto cube = gat->cubes[x][y];
					result["walk"] = walkName(cube->gatType);
					result["walk_height"] = std::round(-(cube->h1 + cube->h2 + cube->h3 + cube->h4) / 4 * 100) / 100;
				}
				return result;
			});

		// --- Walkability ---------------------------------------------------------------

		commands.add("walk.set", "Sets walkability over a region's cells: walkable, blocked, water (walkable water) or cliff (blocked, can be shot over). The cells are marked as set by hand, and walk_from_ground keeps them (a bridge deck, a fence line) unless told to overwrite; the marks are saved with the map, in its .extra.json. One undo step.",
			{ { "type", "object" },
			  { "properties", regionProperties({ { "type", { { "type", "string" }, { "enum", { "walkable", "blocked", "water", "cliff" } } } } }) },
			  { "required", { "type" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gat* gat = walkOf(map);
				Region region = regionFrom(args);
				int type = walkTypes.at(args["type"].get<std::string>());
				auto group = new GroupAction("remote: walk " + args["type"].get<std::string>());
				int count = 0;
				std::vector<glm::ivec2> inside;
				for (int x = 0; x < gat->width; x++)
					for (int y = 0; y < gat->height; y++)
						if (region.weight((float)x, (float)y) >= 0.5f)
						{
							inside.push_back(glm::ivec2(x, y));
							if (gat->cubes[x][y]->gatType == type)
								continue;
							group->addAction(new GatTileChangeAction(glm::ivec2(x, y), gat->cubes[x][y], type));
							count++;
						}
				auto rsw = map->rootNode->getComponent<Rsw>();
				auto marks = rsw ? new WalkByHandAction(rsw, inside, true, "remote: walk set by hand") : nullptr;
				if (marks && marks->changes())
					group->addAction(marks);
				else
				{
					delete marks;
					marks = nullptr;
				}
				if (count == 0 && !marks)
				{
					delete group;
					return json{ { "cells", 0 } };
				}
				map->doAction(group, browEdit);
				return json{ { "cells", count }, { "by_hand", rsw ? (int)rsw->walkByHand.size() : 0 } };
			});

		commands.add("walk.get", "Walkability as text: one row a cell row, north (higher y) first, one character a cell: . walkable, # blocked, ~ water, ^ cliff (blocked, can be shot over), digits for other types. Over an area (default the whole map); at most 40000 cells a call. With the type counts.",
			{ { "type", "object" },
			  { "properties", { { "area", { { "type", "object" }, { "description", "A rectangle of cells, inclusive" },
				{ "properties", { { "x1", integerArg("", 0, 100000) }, { "y1", integerArg("", 0, 100000) }, { "x2", integerArg("", 0, 100000) }, { "y2", integerArg("", 0, 100000) } } },
				{ "required", { "x1", "y1", "x2", "y2" } } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Gat* gat = walkOf(activeMap(browEdit));
				int x1 = 0, y1 = 0, x2 = gat->width - 1, y2 = gat->height - 1;
				if (args.contains("area"))
				{
					const json& a = args["area"];
					x1 = std::max(0, std::min(a["x1"].get<int>(), a["x2"].get<int>()));
					x2 = std::min(gat->width - 1, std::max(a["x1"].get<int>(), a["x2"].get<int>()));
					y1 = std::max(0, std::min(a["y1"].get<int>(), a["y2"].get<int>()));
					y2 = std::min(gat->height - 1, std::max(a["y1"].get<int>(), a["y2"].get<int>()));
				}
				if (x1 > x2 || y1 > y2)
					throw Error("editor", "the area is off the map");
				if ((x2 - x1 + 1) * (y2 - y1 + 1) > 40000)
					throw Error("arguments", "args.area: at most 40000 cells a call (this is " + std::to_string((x2 - x1 + 1) * (y2 - y1 + 1)) + ")");
				json rows = json::array();
				std::map<std::string, int> counts;
				for (int y = y2; y >= y1; y--)
				{
					std::string row;
					for (int x = x1; x <= x2; x++)
					{
						int type = gat->cubes[x][y]->gatType;
						counts[walkName(type)]++;
						row += type == 0 ? '.' : type == 1 ? '#' : type == 3 ? '~' : type == 5 ? '^' : (char)('0' + std::clamp(type, 0, 9));
					}
					rows.push_back(row);
				}
				return json{ { "area", { { "x1", x1 }, { "y1", y1 }, { "x2", x2 }, { "y2", y2 } } }, { "rows", rows }, { "types", counts },
					{ "legend", ". walkable  # blocked  ~ water  ^ cliff; first row is y2 (north), first column x1" } };
			});

		commands.add("walk.from_ground", "Works out walkability from the ground and the models, as the editor's AutoGat: walkability heights follow the ground; steep or stepped cells are blocked; cells under water are blocked (or water: walkable makes them walkable water). models: block (default; a model with gatCollision blocks the cells where it comes lower than clearance above the ground, so trunks and walls block and canopies, roofs and arches don't), raise (AutoGat's way: heights follow the model's top), ignore. A model's gatType (0 or more; objects_set) sets the type of every cell it covers, at any height: gatType 1 on a building keeps its inside blocked. Set gatCollision false on models that shouldn't count at all. Over the whole map unless a region is given. Cells set by hand with walk_set are kept as they are (kept says how many) unless overwrite: true, which also clears their marks. One undo step.",
			{ { "type", "object" },
			  { "properties", regionProperties({
				{ "models", { { "type", "string" }, { "enum", { "block", "raise", "ignore" } } } },
				{ "water", { { "type", "string" }, { "enum", { "block", "walkable", "ignore" } } } },
				{ "max_step", numberArg("Height difference to a neighbour that blocks, world units (default 5)") },
				{ "clearance", numberArg("models block: geometry higher than this above the ground doesn't block, world units (default 10, about a character's height)") },
				{ "overwrite", booleanArg("Work out the cells set by hand with walk_set too, and forget they were (default false)") } }) } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				Gat* gat = walkOf(map);
				auto rsw = map->rootNode->getComponent<Rsw>();
				json regionArgs = args;
				if (!args.contains("area") && !args.contains("circle"))
					regionArgs["all"] = true;
				Region region = regionFrom(regionArgs);
				std::string models = args.value("models", std::string("block"));
				std::string water = args.value("water", std::string("block"));
				float maxStep = args.value("max_step", 5.0f);
				float clearance = args.value("clearance", 10.0f);

				bool overwrite = args.value("overwrite", false);
				std::vector<glm::ivec2> cells, byHand;
				for (int x = 0; x < gat->width; x++)
					for (int y = 0; y < gat->height; y++)
						if (region.weight((float)x, (float)y) >= 0.5f)
						{
							if (rsw && rsw->walkByHand.count({ x, y }))
							{
								byHand.push_back(glm::ivec2(x, y));
								if (!overwrite)
									continue;
							}
							cells.push_back(glm::ivec2(x, y));
						}
				if (cells.empty() && byHand.empty())
					throw Error("editor", "the region doesn't touch the map");
				if (cells.empty())
					return json{ { "cells", 0 }, { "kept", byHand.size() }, { "types", json::object() } };

				struct ModelInfo { RswModel* model; RswModelCollider* collider; };
				std::vector<ModelInfo> colliders;
				if (models != "ignore")
					map->rootNode->traverse([&](Node* n)
					{
						auto model = n->getComponent<RswModel>();
						auto collider = n->getComponent<RswModelCollider>();
						if (model && collider && (model->gatCollision || model->gatType > -1))
							colliders.push_back({ model, collider });
					});
				// The rays need each model's place (worked out here if it moved) and its meshes,
				// which come from its first drawing: a model added in this frame (earlier in a
				// batch) has none yet.
				int undrawn = 0;
				for (const auto& m : colliders)
				{
					auto renderer = m.model->node->getComponent<RsmRenderer>();
					if (!renderer)
						continue;
					renderer->calculateMatrix();
					if (!renderer->hasMeshInfo())
						undrawn++;
				}
				if (undrawn > 0)
					throw Error("editor", std::to_string(undrawn) + " models haven't been drawn yet (added or moved in this batch?): run walk_from_ground on its own, after it");
				std::map<std::pair<int, int>, int> modelType; // cells a model with a gatType covers

				auto heights = new CubeHeightChangeAction<Gat, Gat::Cube>(gat, cells);
				std::map<std::pair<int, int>, bool> underModel;
				for (const auto& c : cells)
				{
					bool covered = false;
					for (int i = 0; i < 4; i++)
					{
						glm::vec3 pos = gat->getPos(c.x, c.y, i, 0.01f);
						pos.y = 1000;
						math::Ray ray(pos, glm::vec3(0, -1, 0));
						auto hit = gnd->rayCast(ray, true, c.x / 2 - 2, c.y / 2 - 2, c.x / 2 + 2, c.y / 2 + 2);
						if (hit.y > 100000 || hit.y < -100000)
							hit = gnd->rayCast(ray, true);
						float top = hit.y;
						for (const auto& m : colliders)
						{
							auto collisions = m.collider->getCollisions(ray);
							if (m.model->gatType > -1 && !collisions.empty())
								modelType[{ c.x, c.y }] = m.model->gatType;
							if (!m.model->gatCollision)
								continue;
							for (const auto& p : collisions)
								if (p.y > hit.y + 0.5f)
								{
									if (models == "raise")
										top = std::max(top, p.y);
									else if (p.y < hit.y + clearance)
										covered = true;
								}
						}
						gat->cubes[c.x][c.y]->heights[i] = -top;
					}
					// One more ray through the middle catches thin models between corners.
					if (!covered && models == "block")
					{
						glm::vec3 a = gat->getPos(c.x, c.y, 0, 0), b = gat->getPos(c.x, c.y, 3, 0);
						glm::vec3 mid = (a + b) * 0.5f;
						mid.y = 1000;
						math::Ray ray(mid, glm::vec3(0, -1, 0));
						float ground = -(gat->cubes[c.x][c.y]->h1 + gat->cubes[c.x][c.y]->h4) / 2;
						for (const auto& m : colliders)
							if (m.model->gatCollision)
								for (const auto& p : m.collider->getCollisions(ray))
									if (p.y > ground + 0.5f && p.y < ground + clearance)
										covered = true;
					}
					underModel[{ c.x, c.y }] = covered;
				}
				heights->setNewHeights(gat, cells);

				// Types from the new heights; the actions read the old types as they're made.
				std::vector<std::pair<glm::ivec2, int>> types;
				for (const auto& c : cells)
				{
					auto cube = gat->cubes[c.x][c.y];
					cube->calcNormal();
					int type = 0;
					if (glm::dot(cube->normal, glm::vec3(0, -1, 0)) < 0.9f)
						type = 1;
					for (int i = 0; i < 4 && type == 0; i++)
						for (int ii = 0; ii < 4 && type == 0; ii++)
						{
							auto& info = gat->connectInfo[i][ii];
							glm::ivec2 n = c + glm::ivec2(info.x, info.y);
							if (gat->inMap(n) && std::abs(cube->heights[i] - gat->cubes[n.x][n.y]->heights[info.z]) > maxStep)
								type = 1;
						}
					if (models == "block" && underModel[{ c.x, c.y }])
						type = 1;
					if (water != "ignore" && rsw && !rsw->water.zones.empty())
					{
						auto w = rsw->water.getFromGat(c.x, c.y, gnd);
						bool under = false;
						for (int i = 0; i < 4; i++)
							under = under || cube->heights[i] > w->height;
						if (under)
							type = water == "walkable" && type == 0 ? 3 : 1;
					}
					auto fromModel = modelType.find({ c.x, c.y });
					if (fromModel != modelType.end())
						type = fromModel->second;
					types.push_back({ c, type });
				}

				auto group = new GroupAction("remote: walkability from the ground");
				group->addAction(heights);
				if (overwrite && !byHand.empty())
					group->addAction(new WalkByHandAction(rsw, byHand, false, "remote: walk by hand forgotten"));
				std::map<std::string, int> counts;
				for (const auto& [c, type] : types)
				{
					counts[walkName(type)]++;
					if (gat->cubes[c.x][c.y]->gatType != type)
						group->addAction(new GatTileChangeAction(c, gat->cubes[c.x][c.y], type));
				}
				map->doAction(group, browEdit);
				json result = { { "cells", cells.size() }, { "types", counts }, { "kept", overwrite ? 0 : byHand.size() } };
				if (overwrite)
					result["overwritten"] = byHand.size();
				return result;
			});

		// --- Water ---------------------------------------------------------------------

		commands.add("water.get", "The map's water, zone by zone: the map can be split into zones (split: how many across and down), each with its own level (world units, up positive; water shows where the ground is below it), type (texture set) and waves. Each zone lists the cells it covers. The game server knows one level only (the first zone's), which walkability on the server follows.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				Map* map = activeMap(browEdit);
				return waterJson(map->rootNode->getComponent<Rsw>(), groundOf(map));
			});

		commands.add("water.set", "Sets the map's water: level (world units, up positive: water shows wherever the ground is lower), type (0 to 7, the texture set), wave_height, wave_speed, wave_pitch, anim_speed. In every zone, or one: zone {x, y} (from water_get) or at {x, y} (the zone covering that cell). split {width, height} first divides the map into that many zones across and down (new zones copy their neighbour); zones need a ground file of version 0x108 or later (map_info shows it), or upgrade: true to raise it to 0x109 (which older game clients can't read). A new map's water is at -10, under the ground. One undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "level", numberArg("World units, up positive") },
				{ "type", integerArg("Texture set", 0, 99) },
				{ "wave_height", numberArg("") }, { "wave_speed", numberArg("") }, { "wave_pitch", numberArg("") },
				{ "anim_speed", integerArg("Texture animation speed", 0, 1000) },
				{ "split", { { "type", "object" }, { "description", "Zones across (width) and down (height)" },
					{ "properties", { { "width", integerArg("", 1, 1000) }, { "height", integerArg("", 1, 1000) } } }, { "required", { "width", "height" } } } },
				{ "zone", { { "type", "object" }, { "description", "One zone, by its place in the grid of zones (water_get)" },
					{ "properties", { { "x", integerArg("", 0, 1000) }, { "y", integerArg("", 0, 1000) } } }, { "required", { "x", "y" } } } },
				{ "at", { { "type", "object" }, { "description", "The zone covering this cell" },
					{ "properties", { { "x", integerArg("", 0, 100000) }, { "y", integerArg("", 0, 100000) } } }, { "required", { "x", "y" } } } },
				{ "upgrade", booleanArg("Raise the ground file to version 0x109 if it's older and zones are needed (default false)") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				Gnd* gnd = groundOf(map);
				auto rsw = map->rootNode->getComponent<Rsw>();
				if (!rsw || rsw->water.zones.empty())
					throw Error("editor", "the map has no water settings");
				if (args.contains("zone") && args.contains("at"))
					throw Error("arguments", "args: zone or at, not both");

				Rsw::WaterData before = rsw->water;
				Rsw::WaterData after = rsw->water;
				int oldVersion = gnd->version, newVersion = gnd->version;
				if (args.contains("split"))
				{
					int w = args["split"]["width"], h = args["split"]["height"];
					if (w > gnd->width || h > gnd->height)
						throw Error("arguments", "args.split: at most one zone a ground tile (" + std::to_string(gnd->width) + " x " + std::to_string(gnd->height) + ")");
					if ((w > 1 || h > 1) && gnd->version < 0x108)
					{
						if (!args.value("upgrade", false))
							throw Error("editor", "water zones need a ground file of version 0x108 or later; this map's is 0x" + std::format("{:04x}", gnd->version) + " (upgrade: true raises it to 0x109, which older game clients can't read)");
						newVersion = 0x109;
					}
					std::vector<std::vector<Rsw::Water>> zones(w, std::vector<Rsw::Water>(h));
					for (int x = 0; x < w; x++)
						for (int y = 0; y < h; y++)
							zones[x][y] = before.zones[std::min(x, before.splitWidth - 1)][std::min(y, before.splitHeight - 1)];
					after.zones = zones;
					after.splitWidth = w;
					after.splitHeight = h;
				}
				if (newVersion < 0x109 && (args.contains("zone") || args.contains("at")) && (after.splitWidth > 1 || after.splitHeight > 1)
					&& (args.contains("type") || args.contains("wave_height") || args.contains("wave_speed") || args.contains("wave_pitch") || args.contains("anim_speed")))
					throw Error("editor", "a ground file of version 0x108 keeps only a level per zone; type and waves are the whole map's (upgrade: true raises it to 0x109)");

				int zx1 = 0, zy1 = 0, zx2 = after.splitWidth - 1, zy2 = after.splitHeight - 1;
				if (args.contains("zone"))
				{
					zx1 = zx2 = args["zone"]["x"];
					zy1 = zy2 = args["zone"]["y"];
					if (zx1 >= after.splitWidth || zy1 >= after.splitHeight)
						throw Error("arguments", "args.zone: the water has " + std::to_string(after.splitWidth) + " x " + std::to_string(after.splitHeight) + " zones");
				}
				if (args.contains("at"))
				{
					int cx = args["at"]["x"], cy = args["at"]["y"];
					if (cx >= 2 * gnd->width || cy >= 2 * gnd->height)
						throw Error("arguments", "args.at: off the map");
					zx1 = zx2 = std::min(after.splitWidth - 1, (cx / 2) / std::max(1, gnd->width / after.splitWidth));
					zy1 = zy2 = std::min(after.splitHeight - 1, (cy / 2) / std::max(1, gnd->height / after.splitHeight));
				}
				for (int x = zx1; x <= zx2; x++)
					for (int y = zy1; y <= zy2; y++)
					{
						auto& w = after.zones[x][y];
						if (args.contains("level")) w.height = -args["level"].get<float>();
						if (args.contains("type")) w.type = args["type"];
						if (args.contains("wave_height")) w.amplitude = args["wave_height"];
						if (args.contains("wave_speed")) w.waveSpeed = args["wave_speed"];
						if (args.contains("wave_pitch")) w.wavePitch = args["wave_pitch"];
						if (args.contains("anim_speed")) w.textureAnimSpeed = args["anim_speed"];
					}
				if (!args.contains("split") && !args.contains("level") && !args.contains("type") && !args.contains("wave_height")
					&& !args.contains("wave_speed") && !args.contains("wave_pitch") && !args.contains("anim_speed"))
					throw Error("arguments", "args: nothing to change");

				auto group = new GroupAction("remote: water");
				if (newVersion != oldVersion)
					group->addAction(new GndVersionChangeAction(oldVersion, newVersion));
				group->addAction(new WaterAction(before, after));
				map->doAction(group, browEdit);
				return waterJson(rsw, gnd);
			});

		// --- Light ---------------------------------------------------------------------

		auto lightJson = [](Rsw* rsw)
		{
			return json{ { "longitude", rsw->light.longitude }, { "latitude", rsw->light.latitude },
				{ "diffuse", colorJson(rsw->light.diffuse) }, { "ambient", colorJson(rsw->light.ambient) },
				{ "intensity", rsw->light.intensity }, { "lightmap_ambient", rsw->light.lightmapAmbient } };
		};

		auto fogJson = [](Map* map)
		{
			auto rsw = map->rootNode->getComponent<Rsw>();
			std::string name = map->name; // data\\name.rsw
			name = name.substr(name.find_last_of('\\') == std::string::npos ? 0 : name.find_last_of('\\') + 1);
			auto byte = [](float f) { return (unsigned)std::clamp((int)std::round(f * 255), 0, 255); };
			unsigned argb = (byte(rsw->fog.color.a) << 24) | (byte(rsw->fog.color.r) << 16) | (byte(rsw->fog.color.g) << 8) | byte(rsw->fog.color.b);
			std::string entry = name + "#\n" + std::format("{:g}#\n{:g}#\n0x{:08x}#\n{:g}#\n", rsw->fog.nearPlane, rsw->fog.farPlane, argb, rsw->fog.factor);
			return json{ { "near", rsw->fog.nearPlane }, { "far", rsw->fog.farPlane }, { "factor", rsw->fog.factor },
				{ "color", { { "r", rsw->fog.color.r }, { "g", rsw->fog.color.g }, { "b", rsw->fog.color.b }, { "a", rsw->fog.color.a } } },
				{ "table_entry", util::gameToUtf8(entry) } };
		};

		commands.add("fog.get", "The map's fog: near and far (0 to 1, fractions of the view distance where it starts and is full), factor (how thick), color (r, g, b, a, 0 to 1). The game reads fog from data\\fogParameterTable.txt, not the map: table_entry is this map's entry for that file.",
			{ { "type", "object" } },
			[fogJson](BrowEdit* browEdit, const json&) { return fogJson(activeMap(browEdit)); });

		commands.add("fog.set", "Sets the map's fog as the editor shows it: near, far (0 to 1), factor (0 to 1), color (r, g, b, a, 0 to 1; any of them). It isn't saved with the map: the game reads fog from data\\fogParameterTable.txt; the answer's table_entry is the entry to put there. One undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "near", numberArg("Where the fog starts, 0 to 1") },
				{ "far", numberArg("Where it's full, 0 to 1") },
				{ "factor", numberArg("How thick, 0 to 1") },
				{ "color", { { "type", "object" }, { "properties", { { "r", numberArg("") }, { "g", numberArg("") }, { "b", numberArg("") }, { "a", numberArg("") } } } } } } } },
			[fogJson](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto rsw = map->rootNode->getComponent<Rsw>();
				auto unit = [&](const char* name, float value)
				{
					if (value < 0 || value > 1)
						throw Error("arguments", std::string("args.") + name + ": 0 to 1");
					return value;
				};
				auto group = new GroupAction("remote: fog");
				try
				{
					if (args.contains("near")) change(group, rsw->node, &rsw->fog.nearPlane, unit("near", args["near"]), "Fog near");
					if (args.contains("far")) change(group, rsw->node, &rsw->fog.farPlane, unit("far", args["far"]), "Fog far");
					if (args.contains("factor")) change(group, rsw->node, &rsw->fog.factor, unit("factor", args["factor"]), "Fog factor");
					if (args.contains("color"))
					{
						glm::vec4 c = rsw->fog.color;
						const json& a = args["color"];
						if (a.contains("r")) c.r = unit("color.r", a["r"]);
						if (a.contains("g")) c.g = unit("color.g", a["g"]);
						if (a.contains("b")) c.b = unit("color.b", a["b"]);
						if (a.contains("a")) c.a = unit("color.a", a["a"]);
						change(group, rsw->node, &rsw->fog.color, c, "Fog color");
					}
				}
				catch (...)
				{
					group->undo(map, browEdit);
					delete group;
					throw;
				}
				if (group->isEmpty())
				{
					delete group;
					throw Error("arguments", "args: nothing to change");
				}
				map->doAction(group, browEdit);
				return fogJson(map);
			});

		commands.add("light.get", "The map's sun and ambient light: longitude and latitude (degrees, where the sun is), diffuse (sunlight colour), ambient (shadow colour), intensity (shadow strength in the game), lightmap_ambient.",
			{ { "type", "object" } },
			[lightJson](BrowEdit* browEdit, const json&) { return lightJson(activeMap(browEdit)->rootNode->getComponent<Rsw>()); });

		commands.add("light.set", "Sets the map's sun and ambient light. Colours 0 to 1. Shadows on the ground come from baking: light_bake after changing. One undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "longitude", integerArg("Degrees around, 0 to 360", 0, 360) },
				{ "latitude", integerArg("Degrees up, 0 to 90", 0, 90) },
				{ "diffuse", { { "type", "object" }, { "properties", { { "r", numberArg("") }, { "g", numberArg("") }, { "b", numberArg("") } } } } },
				{ "ambient", { { "type", "object" }, { "properties", { { "r", numberArg("") }, { "g", numberArg("") }, { "b", numberArg("") } } } } },
				{ "intensity", numberArg("0 to 1") },
				{ "lightmap_ambient", numberArg("0 to 1: how light baked shadows stay") } } } },
			[lightJson](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto rsw = map->rootNode->getComponent<Rsw>();
				auto group = new GroupAction("remote: light");
				Node* node = map->rootNode;
				if (args.contains("longitude")) change(group, node, &rsw->light.longitude, args["longitude"].get<int>(), "Light longitude");
				if (args.contains("latitude")) change(group, node, &rsw->light.latitude, args["latitude"].get<int>(), "Light latitude");
				if (args.contains("diffuse")) change(group, node, &rsw->light.diffuse, colorFrom(args["diffuse"], rsw->light.diffuse), "Diffuse");
				if (args.contains("ambient")) change(group, node, &rsw->light.ambient, colorFrom(args["ambient"], rsw->light.ambient), "Ambient");
				if (args.contains("intensity")) change(group, node, &rsw->light.intensity, args["intensity"].get<float>(), "Light intensity");
				if (args.contains("lightmap_ambient")) change(group, node, &rsw->light.lightmapAmbient, args["lightmap_ambient"].get<float>(), "Lightmap ambient");
				if (group->isEmpty())
				{
					delete group;
					throw Error("arguments", "args: nothing to change");
				}
				map->doAction(group, browEdit);
				return lightJson(rsw);
			});

		commands.add("light.bake", "Bakes the active map's lightmap (shadows and light objects onto the ground), as Edit > Calculate Lightmaps. Starts it and answers at once; light_status reports progress until done. quality 1 to 10 (default 2; higher is slower), shadows (default true), gpu (default false: the CPU baker works everywhere). The result is one undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "quality", integerArg("1 to 10 (default 2)", 1, 10) },
				{ "shadows", booleanArg("Shadows from the sun and models (default true)") },
				{ "gpu", booleanArg("Bake on the GPU (default false)") },
				{ "threads", integerArg("CPU threads (default: the editor's setting)", 1, 64) } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				if (browEdit->lightmapper || browEdit->windowData.progressWindowVisible)
					throw Error("editor", "a bake (or another long job) is already running: light_status");
				Map* map = activeMap(browEdit);
				auto rsw = map->rootNode->getComponent<Rsw>();
				auto gnd = groundOf(map);
				auto& settings = rsw->lightmapSettings;
				settings.quality = args.value("quality", 2);
				settings.shadows = args.value("shadows", true);
				settings.runOnGpu = args.value("gpu", false);
				settings.heightSelectionOnly = false;
				settings.rangeX = glm::ivec2(0, gnd->width);
				settings.rangeY = glm::ivec2(0, gnd->height);
				settings.additiveShadow = browEdit->config.additiveShadow;
				settings.ignoreBacksideTexture = browEdit->config.ignoreBacksideTexture;
				if (args.contains("threads"))
					browEdit->config.lightmapperThreadCount = args["threads"];
				browEdit->lightmapper = new Lightmapper(map, browEdit);
				browEdit->lightmapper->begin();
				return json{ { "started", true }, { "done", browEdit->lightmapper == nullptr } };
			});

		commands.add("light.status", "Whether a bake is running, and how far along (0 to 1).",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				std::lock_guard<std::mutex> guard(browEdit->windowData.progressMutex);
				bool running = browEdit->lightmapper != nullptr;
				return json{ { "running", running }, { "progress", running ? browEdit->windowData.progressWindowProgres : 1.0f },
					{ "step", running ? browEdit->windowData.progressWindowText : std::string("done") } };
			});
	}
}
