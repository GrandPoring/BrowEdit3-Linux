// The editor's remote commands (docs/RemoteCommands.md): shared helpers, and the map and
// editor commands. Each runs on the main thread; edits go through the same undo actions
// as the GUI.
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/MapResize.h>
#include <browedit/actions/DeleteObjectAction.h>
#include <browedit/actions/GroupAction.h>
#include <browedit/actions/MapResizeAction.h>
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Util.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <set>

using nlohmann::json;

namespace remote
{
	Map* activeMap(BrowEdit* browEdit)
	{
		return activeView(browEdit)->map;
	}

	MapView* activeView(BrowEdit* browEdit)
	{
		// Views map.close marked closed go at the end of this frame; skip them.
		if (browEdit->activeMapView && browEdit->activeMapView->map && browEdit->activeMapView->opened)
			return browEdit->activeMapView;
		for (auto& view : browEdit->mapViews)
			if (view.opened)
				return &view;
		throw Error("editor", "no map is open (map.open or map.new)");
	}

	json mapInfo(Map* map)
	{
		auto rsw = map->rootNode->getComponent<Rsw>();
		auto gnd = map->rootNode->getComponent<Gnd>();
		auto gat = map->rootNode->getComponent<Gat>();

		std::map<std::string, int> counts = { { "model", 0 }, { "light", 0 }, { "sound", 0 }, { "effect", 0 } };
		for (const auto& ref : listObjects(map))
			counts[objectType(ref.node)]++;

		json info = {
			{ "name", util::gameToUtf8(map->name) },
			{ "changed", map->changed },
			{ "objects", { { "models", counts["model"] }, { "lights", counts["light"] }, { "sounds", counts["sound"] }, { "effects", counts["effect"] } } },
		};
		if (rsw)
			info["rsw_version"] = rsw->version;
		// Ground tiles (.gnd) and walkability cells (.gat, two per tile each way):
		// positions in commands are cells, as in @warp.
		if (gnd)
			info["ground"] = { { "width", gnd->width }, { "height", gnd->height } };
		if (gat)
			info["cells"] = { { "width", gat->width }, { "height", gat->height } };
		return info;
	}

	std::vector<ObjectRef> listObjects(Map* map)
	{
		std::vector<ObjectRef> objects;
		map->rootNode->traverse([&](Node* node)
		{
			if (auto object = node->getComponent<RswObject>())
				objects.push_back(ObjectRef{ (int)objects.size(), node, object });
		});
		return objects;
	}

	ObjectRef findObject(Map* map, int id)
	{
		auto objects = listObjects(map);
		if (id < 0 || id >= (int)objects.size())
			throw Error("editor", "no object with id " + std::to_string(id) + " (the map has " + std::to_string(objects.size()) + "; ids change when objects are added or removed)");
		return objects[id];
	}

	ObjectRef findObject(Map* map, const std::string& name)
	{
		auto objects = listObjects(map);
		std::vector<ObjectRef> alone;
		for (const auto& ref : objects)
		{
			if (ref.node->name == name)
				return ref;
			auto slash = ref.node->name.rfind('\\');
			if (slash != std::string::npos && ref.node->name.substr(slash + 1) == name)
				alone.push_back(ref);
		}
		if (alone.size() == 1)
			return alone[0];
		if (alone.empty())
			throw Error("editor", "no object named " + name + " (objects_list gives names, as group\\name)");
		std::string which;
		for (size_t i = 0; i < alone.size() && i < 5; i++)
			which += (i ? ", " : "") + alone[i].node->name;
		throw Error("editor", std::to_string(alone.size()) + " objects are named " + name + " (" + which + (alone.size() > 5 ? "..." : "") + "): give the group too");
	}

	std::string objectType(Node* node)
	{
		if (node->getComponent<RswModel>()) return "model";
		if (node->getComponent<RswLight>()) return "light";
		if (node->getComponent<RswSound>()) return "sound";
		if (node->getComponent<RswEffect>()) return "effect";
		return "object";
	}

	std::string groupOf(Node* node)
	{
		std::string group;
		for (Node* p = node->parent; p && p->parent; p = p->parent)
			group = p->name + (group.empty() ? "" : "\\" + group);
		return group;
	}

	namespace
	{

		json position(Map* map, RswObject* object)
		{
			auto gnd = map->rootNode->getComponent<Gnd>();
			glm::vec2 cell = gnd ? coordinates::objectToCell(glm::vec2(object->position.x, object->position.z), gnd->width, gnd->height) : glm::vec2(0);
			auto round2 = [](float f) { return std::round(f * 100) / 100; };
			return { { "x", round2(cell.x) }, { "y", round2(cell.y) }, { "height", round2(coordinates::objectHeight(object->position.y)) } };
		}
	}

	json objectSummary(Map* map, const ObjectRef& ref)
	{
		json summary = {
			{ "id", ref.id },
			{ "type", objectType(ref.node) },
			{ "name", ref.node->name },
			{ "position", position(map, ref.object) },
		};
		std::string group = groupOf(ref.node);
		if (!group.empty())
			summary["group"] = group;
		if (auto model = ref.node->getComponent<RswModel>())
			summary["model"] = model->fileName;
		if (auto sound = ref.node->getComponent<RswSound>())
			summary["sound"] = sound->fileName;
		if (auto effect = ref.node->getComponent<RswEffect>())
			summary["effect_id"] = effect->id;
		return summary;
	}

	bool modelBox(Map* map, Node* node, ModelBox& box)
	{
		auto renderer = node->getComponent<RsmRenderer>();
		auto model = node->getComponent<RswModel>();
		auto gnd = map->rootNode->getComponent<Gnd>();
		if (!renderer || !model || !gnd)
			return false;
		renderer->calculateMatrix(); // the box follows the latest move, before the next frame
		if (!renderer->isMatrixCached())
			return false;
		glm::vec2 a = coordinates::worldToCell(model->aabb.min, gnd->width, gnd->height);
		glm::vec2 b = coordinates::worldToCell(model->aabb.max, gnd->width, gnd->height);
		box.x1 = std::min(a.x, b.x);
		box.x2 = std::max(a.x, b.x);
		box.y1 = std::min(a.y, b.y);
		box.y2 = std::max(a.y, b.y);
		box.bottom = model->aabb.min.y;
		box.top = model->aabb.max.y;
		return true;
	}

	json boxJson(const ModelBox& box)
	{
		auto r = [](float v) { return std::round(v * 10) / 10; };
		return { { "x1", r(box.x1) }, { "y1", r(box.y1) }, { "x2", r(box.x2) }, { "y2", r(box.y2) },
			{ "width", r(box.x2 - box.x1) }, { "depth", r(box.y2 - box.y1) },
			{ "bottom", r(box.bottom) }, { "top", r(box.top) } };
	}

	json objectDetails(Map* map, const ObjectRef& ref)
	{
		json details = objectSummary(map, ref);
		details["rotation"] = { { "x", ref.object->rotation.x }, { "y", ref.object->rotation.y }, { "z", ref.object->rotation.z } };
		details["scale"] = { { "x", ref.object->scale.x }, { "y", ref.object->scale.y }, { "z", ref.object->scale.z } };
		details["position"]["ground_height"] = groundHeight(map, details["position"]["x"], details["position"]["y"]);
		// The type's own properties, as the editor stores them in .extra.json.
		json properties;
		if (auto model = ref.node->getComponent<RswModel>())
			properties = *model;
		else if (auto light = ref.node->getComponent<RswLight>())
			properties = *light;
		else if (auto sound = ref.node->getComponent<RswSound>())
			properties = *sound;
		else if (auto effect = ref.node->getComponent<RswEffect>())
			properties = *effect;
		if (!properties.is_null())
			details["properties"] = properties;
		if (auto lub = ref.node->getComponent<LubEffect>())
		{
			json emitter = *lub;
			emitter.erase("pos");   // the object's position is what's saved
			emitter.erase("animatedTexture");
			details["emitter"] = emitter;
		}
		ModelBox box;
		if (modelBox(map, ref.node, box))
			details["box"] = boxJson(box);
		return details;
	}

	float groundHeight(Map* map, float cellX, float cellY)
	{
		// The ground itself, not walkability: walkability's heights only follow the ground
		// when worked out again (walk.from_ground), so after ground.heights they're stale.
		auto gnd = map->rootNode->getComponent<Gnd>();
		if (!gnd)
			return 0;
		// A tile is 2 x 2 cells; a cell's centre is a whole number, so tile t spans cells
		// 2t - 0.5 to 2t + 1.5. Bilinear over the tile's corners (h1 south-west, h2
		// south-east, h3 north-west, h4 north-east; down positive).
		float fx = (cellX + 0.5f) / 2, fy = (cellY + 0.5f) / 2;
		int tx = (int)std::floor(fx), ty = (int)std::floor(fy);
		if (!gnd->inMap(glm::ivec2(tx, ty)))
			return 0;
		float u = fx - tx, v = fy - ty;
		auto cube = gnd->cubes[tx][ty];
		float h = glm::mix(glm::mix(cube->h1, cube->h2, u), glm::mix(cube->h3, cube->h4, u), v);
		return std::round(-h * 100) / 100;
	}

	json integerArg(const std::string& description, int minimum, int maximum)
	{
		return { { "type", "integer" }, { "description", description }, { "minimum", minimum }, { "maximum", maximum } };
	}
	json numberArg(const std::string& description) { return { { "type", "number" }, { "description", description } }; }
	json stringArg(const std::string& description) { return { { "type", "string" }, { "description", description } }; }
	json booleanArg(const std::string& description) { return { { "type", "boolean" }, { "description", description } }; }

	std::string base64(const unsigned char* data, size_t size)
	{
		static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string out;
		out.reserve((size + 2) / 3 * 4);
		for (size_t i = 0; i < size; i += 3)
		{
			unsigned int n = data[i] << 16;
			if (i + 1 < size) n |= data[i + 1] << 8;
			if (i + 2 < size) n |= data[i + 2];
			out += table[(n >> 18) & 63];
			out += table[(n >> 12) & 63];
			out += i + 1 < size ? table[(n >> 6) & 63] : '=';
			out += i + 2 < size ? table[n & 63] : '=';
		}
		return out;
	}

	void Commands::addEditorCommands()
	{
		addMapCommands(*this);
		addObjectCommands(*this);
		addResourceCommands(*this);
		addEffectCommands(*this);
		addViewCommands(*this);
		addEditCommands(*this);
		addGroundCommands(*this);
		addPreviewCommands(*this);
		addCopyCommands(*this);
		addCinematicCommands(*this);

		add("batch", "Runs several commands in order as one undo step, all or nothing: if one fails, the ones before it are taken back and the error says which (commands[i]). For many small changes in one call. Not for map_*, editor_*, edit_*, light_bake or batch itself. Commands in a batch see models added earlier in it, but walk_from_ground needs them drawn first: run it after the batch.",
			{ { "type", "object" },
			  { "properties", {
				{ "commands", { { "type", "array" }, { "description", "Each {command: the dotted name, e.g. objects.add_model, args: {...}}" },
					{ "items", { { "type", "object" },
						{ "properties", { { "command", stringArg("e.g. objects.add_model") }, { "args", { { "type", "object" }, { "additionalProperties", true } } } } },
						{ "required", { "command" } } } } } },
				{ "label", stringArg("The undo step's name (default: batch)") } } },
			  { "required", { "commands" } } },
			[this](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				const json& list = args["commands"];
				// A command's own name, or its tool name (dots as underscores: objects_add_model).
				auto resolve = [this](std::string name)
				{
					if (commands.count(name))
						return name;
					for (const auto& [known, command] : commands)
					{
						std::string tool = known;
						std::replace(tool.begin(), tool.end(), '.', '_');
						if (tool == name)
							return known;
					}
					return name; // unknown: run says so
				};
				for (size_t i = 0; i < list.size(); i++)
				{
					std::string name = resolve(list[i]["command"]);
					for (const char* refused : { "map.", "editor.", "edit.", "commands.", "batch", "light.bake" })
						if (name.rfind(refused, 0) == 0)
							throw Error("arguments", "args.commands[" + std::to_string(i) + "]: " + name + " can't run in a batch");
				}
				return asOneStep(browEdit, map, "remote: " + args.value("label", std::string("batch")), [&]()
				{
					json results = json::array();
					for (size_t i = 0; i < list.size(); i++)
					{
						std::string name = resolve(list[i]["command"]);
						try { results.push_back(run(browEdit, name, list[i].value("args", json::object()))); }
						catch (const Error& e) { throw Error(e.layer, "commands[" + std::to_string(i) + "] " + name + ": " + e.what()); }
					}
					return json{ { "results", results } };
				});
			});

		add("editor.quit", "Closes the editor. Refuses if a map has unsaved changes, unless discard_changes is true.",
			{ { "type", "object" },
			  { "properties", { { "discard_changes", booleanArg("Close even with unsaved changes, losing them") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				if (!args.value("discard_changes", false))
					for (auto map : browEdit->maps)
						if (map->changed)
							throw Error("editor", util::gameToUtf8(map->name) + " has unsaved changes (discard_changes: true closes anyway)");
				for (auto map : browEdit->maps)
					map->changed = false; // no "save changes?" prompt
				glfwSetWindowShouldClose(browEdit->window, GLFW_TRUE);
				return json::object();
			});
	}

	namespace
	{
		// "prontera", "prontera.rsw" or "data\prontera.rsw" to data\prontera.rsw, in the
		// game's encoding.
		std::string mapFile(const std::string& name)
		{
			std::string file = util::utf8ToGame(name);
			std::replace(file.begin(), file.end(), '/', '\\');
			if (file.size() > 5 && util::iequals(file.substr(0, 5), "data\\"))
				file = file.substr(5);
			if (file.size() > 4 && util::iequals(file.substr(file.size() - 4), ".rsw"))
				file = file.substr(0, file.size() - 4);
			if (file.empty() || file.find_first_of("\\:") != std::string::npos)
				throw Error("arguments", "args.name: a map name, like prontera");
			return "data\\" + file + ".rsw";
		}
	}

	Map* openMap(BrowEdit* browEdit, const std::string& name)
	{
		std::string file = mapFile(name);
		for (auto map : browEdit->maps)
			if (util::iequals(map->name, file))
				for (auto& view : browEdit->mapViews)
					if (view.map == map && view.opened)
						return map;
		throw Error("editor", "the map " + name + " isn't open (map_open it first; keep it open as a reference)");
	}

	void addMapCommands(Commands& commands)
	{
		commands.add("map.info", "The active map: name, size in ground tiles and in walkability cells (the coordinates of @warp), file version, how many objects of each kind, and whether it has unsaved changes. Also lists the open maps.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				json info = mapInfo(activeMap(browEdit));
				json open = json::array();
				for (auto map : browEdit->maps)
					for (auto& view : browEdit->mapViews)
						if (view.map == map && view.opened)
						{
							open.push_back(util::gameToUtf8(map->name));
							break;
						}
				info["open_maps"] = open;
				return info;
			});

		commands.add("map.list", "Maps the editor can open (from the GRFs and the RO folder), by name. Optional filter: part of the name.",
			{ { "type", "object" },
			  { "properties", {
				{ "filter", stringArg("Part of the name, e.g. prt or _fild") },
				{ "limit", integerArg("At most this many (default 200)", 1, 100000) } } } },
			[](BrowEdit*, const json& args)
			{
				std::string filter = util::tolower(args.value("filter", std::string()));
				std::set<std::string> names;
				for (const auto& file : util::FileIO::listAllFiles())
				{
					if (file.size() < 10 || !util::iequals(file.substr(0, 5), "data\\") || !util::iequals(file.substr(file.size() - 4), ".rsw"))
						continue;
					std::string name = util::tolower(util::gameToUtf8(file.substr(5, file.size() - 9)));
					if (name.find('\\') != std::string::npos || name.find(filter) == std::string::npos)
						continue;
					names.insert(name);
				}
				int limit = args.value("limit", 200);
				json list = json::array();
				for (const auto& name : names)
					if ((int)list.size() < limit)
						list.push_back(name);
				return json{ { "maps", list }, { "total", names.size() } };
			});

		commands.add("map.open", "Opens a map from the GRFs or the RO folder and makes it the active map. If it's already open, makes it active. Loading a big map takes a few seconds.",
			{ { "type", "object" },
			  { "properties", { { "name", stringArg("Map name, e.g. prontera") } } },
			  { "required", { "name" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				std::string file = mapFile(args["name"]);
				for (auto& view : browEdit->mapViews)
					if (view.map->name == file && view.opened)
					{
						browEdit->activeMapView = &view;
						view.focusWanted = 30; // or the focused window takes it back next frame
						return mapInfo(view.map);
					}
				if (!util::FileIO::exists(file))
					throw Error("editor", "no map " + args["name"].get<std::string>() + " in the GRFs or the RO folder (map.list lists them)");
				browEdit->loadMap(file);
				browEdit->activeMapView = &browEdit->mapViews.back();
				return mapInfo(browEdit->activeMapView->map);
			});

		commands.add("map.close", "Closes a map (all its views) and frees its memory, as closing its tab does. Without name, the active map; with others: true, every map but the active one. Refuses a map with unsaved changes unless discard_changes is true.",
			{ { "type", "object" },
			  { "properties", {
				{ "name", stringArg("Map name, e.g. payon") },
				{ "others", booleanArg("Close every map except the active one") },
				{ "discard_changes", booleanArg("Close even with unsaved changes, losing them") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				if (args.contains("name") && args.value("others", false))
					throw Error("arguments", "args: give name or others, not both");
				std::vector<Map*> closing;
				if (args.value("others", false))
				{
					Map* active = activeMap(browEdit);
					for (auto map : browEdit->maps)
						if (map != active)
							closing.push_back(map);
				}
				else if (args.contains("name"))
				{
					std::string file = mapFile(args["name"]);
					for (auto map : browEdit->maps)
						if (map->name == file)
							closing.push_back(map);
					if (closing.empty())
						throw Error("editor", args["name"].get<std::string>() + " isn't open");
				}
				else
					closing.push_back(activeMap(browEdit));

				if (!args.value("discard_changes", false))
					for (auto map : closing)
						if (map->changed)
							throw Error("editor", util::gameToUtf8(map->name) + " has unsaved changes (map.save first, or discard_changes: true)");
				json closed = json::array();
				for (auto map : closing)
				{
					// The frame loop removes the views and frees the map, as for a closed tab.
					for (auto& view : browEdit->mapViews)
						if (view.map == map)
							view.opened = false;
					closed.push_back(util::gameToUtf8(map->name));
				}
				return json{ { "closed", closed } };
			});

		commands.add("map.new", "Creates an empty map and opens it, as File > New. width and height are in ground tiles (a tile is two walkability cells each way). Not saved until map.save.",
			{ { "type", "object" },
			  { "properties", {
				{ "name", stringArg("Map name, without data\\ or .rsw, e.g. my_town") },
				{ "width", integerArg("Ground tiles, even", 2, 1024) },
				{ "height", integerArg("Ground tiles, even", 2, 1024) } } },
			  { "required", { "name", "width", "height" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				std::string file = mapFile(args["name"]);
				for (auto map : browEdit->maps)
					if (map->name == file)
						throw Error("editor", "a map named " + args["name"].get<std::string>() + " is already open");
				Map* map = new Map(file, args["width"], args["height"], browEdit);
				browEdit->maps.push_back(map);
				browEdit->mapViews.push_back(MapView(map, file + "#0"));
				browEdit->activeMapView = &browEdit->mapViews.back();
				return mapInfo(map);
			});

		commands.add("map.resize", "Grows or shrinks the active map at its edges, in ground tiles (a tile is 2 x 2 cells): left (west), right (east), top (north), bottom (south); positive adds, negative cuts. New ground is flat at height (default 0) and walkable; texture paints it (as ground.paint, scale default 4), else it's left untextured as map.new's. Objects move with the ground; those left off the map are deleted and listed. Cells move by (2 x left, 2 x bottom). Water zones and walkability follow; bake the light again after. One undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "left", integerArg("Tiles to add on the west (negative cuts)", -1024, 1024) },
				{ "right", integerArg("On the east", -1024, 1024) },
				{ "top", integerArg("On the north", -1024, 1024) },
				{ "bottom", integerArg("On the south", -1024, 1024) },
				{ "height", numberArg("Height of new ground, up positive (default 0)") },
				{ "texture", stringArg("Paint new ground with this texture (textures_find), e.g. 유저인터페이스\\grass.bmp") },
				{ "scale", integerArg("The texture's scale, as ground.paint's (default 4)", 1, 64) } } } },
			[&commands](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto gnd = map->rootNode->getComponent<Gnd>();
				auto gat = map->rootNode->getComponent<Gat>();
				if (!gnd || !gat || !map->rootNode->getComponent<Rsw>())
					throw Error("editor", "the map has no ground or walkability");
				mapresize::Margins m{ args.value("left", 0), args.value("right", 0), args.value("top", 0), args.value("bottom", 0) };
				if (m.left == 0 && m.right == 0 && m.top == 0 && m.bottom == 0)
					throw Error("arguments", "args: nothing to change");
				mapresize::Plan plan;
				if (!mapresize::plan(gnd->width, gnd->height, m, plan))
					throw Error("arguments", "args: the map would be less than a tile wide");
				if (plan.width > 1024 || plan.height > 1024)
					throw Error("arguments", "args: at most 1024 tiles each way");
				return asOneStep(browEdit, map, "remote: resize to " + std::to_string(plan.width) + " x " + std::to_string(plan.height), [&]()
				{
					auto group = new GroupAction("remote: resize");
					json removed = json::array();
					for (const auto& ref : listObjects(map))
						if (!mapresize::keeps(plan, glm::vec2(ref.object->position.x, ref.object->position.z)))
						{
							removed.push_back(objectSummary(map, ref));
							group->addAction(new DeleteObjectAction(ref.node));
						}
					group->addAction(new MapResizeAction(plan, args.value("height", 0.0f)));
					map->doAction(group, browEdit);

					if (args.contains("texture"))
					{
						int w = plan.width * 2, h = plan.height * 2;
						int east = 2 * (m.left + plan.oldWidth), north = 2 * (m.bottom + plan.oldHeight);
						std::vector<json> areas;
						if (m.left > 0) areas.push_back({ { "x1", 0 }, { "y1", 0 }, { "x2", 2 * m.left - 1 }, { "y2", h - 1 } });
						if (m.right > 0) areas.push_back({ { "x1", east }, { "y1", 0 }, { "x2", w - 1 }, { "y2", h - 1 } });
						if (m.bottom > 0) areas.push_back({ { "x1", 0 }, { "y1", 0 }, { "x2", w - 1 }, { "y2", 2 * m.bottom - 1 } });
						if (m.top > 0) areas.push_back({ { "x1", 0 }, { "y1", north }, { "x2", w - 1 }, { "y2", h - 1 } });
						for (const auto& area : areas)
							commands.run(browEdit, "ground.paint", { { "texture", args["texture"] }, { "area", area }, { "scale", args.value("scale", 4) } });
					}
					json info = mapInfo(map);
					info["removed"] = removed;
					info["cells_moved_by"] = { { "x", 2 * m.left }, { "y", 2 * m.bottom } };
					return info;
				});
			});
	}
}
