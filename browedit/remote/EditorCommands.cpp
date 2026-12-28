// The editor's remote commands (docs/RemoteCommands.md). Each runs on the main thread;
// edits go through the same undo actions as the GUI.
#include "Commands.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/util/Util.h>

#include <GLFW/glfw3.h>

using nlohmann::json;

namespace remote
{
	namespace
	{
		Map* activeMap(BrowEdit* browEdit)
		{
			if (browEdit->activeMapView && browEdit->activeMapView->map)
				return browEdit->activeMapView->map;
			if (!browEdit->mapViews.empty())
				return browEdit->mapViews.front().map;
			throw Error("editor", "no map is open");
		}

		json mapInfo(Map* map)
		{
			auto rsw = map->rootNode->getComponent<Rsw>();
			auto gnd = map->rootNode->getComponent<Gnd>();
			auto gat = map->rootNode->getComponent<Gat>();

			json counts = { { "models", 0 }, { "lights", 0 }, { "sounds", 0 }, { "effects", 0 } };
			map->rootNode->traverse([&](Node* node)
			{
				if (node->getComponent<RswModel>()) counts["models"] = counts["models"].get<int>() + 1;
				if (node->getComponent<RswLight>()) counts["lights"] = counts["lights"].get<int>() + 1;
				if (node->getComponent<RswSound>()) counts["sounds"] = counts["sounds"].get<int>() + 1;
				if (node->getComponent<RswEffect>()) counts["effects"] = counts["effects"].get<int>() + 1;
			});

			json info = {
				{ "name", util::gameToUtf8(map->name) },
				{ "changed", map->changed },
				{ "objects", counts },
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
	}

	void Commands::addEditorCommands()
	{
		add("map.info", "The active map: name, size in ground tiles and in walkability cells (the coordinates of @warp), file version, how many objects of each kind, and whether it has unsaved changes. Also lists the open maps.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				json info = mapInfo(activeMap(browEdit));
				json open = json::array();
				for (auto map : browEdit->maps)
					open.push_back(util::gameToUtf8(map->name));
				info["open_maps"] = open;
				return info;
			});

		add("map.new", "Creates an empty map and opens it, as File > New. width and height are in ground tiles (a tile is two walkability cells each way). Not saved until map.save.",
			{ { "type", "object" },
			  { "properties", {
				{ "name", { { "type", "string" }, { "description", "Map name, without data\\ or .rsw, e.g. my_town" } } },
				{ "width", { { "type", "integer" }, { "minimum", 2 }, { "maximum", 1024 }, { "description", "Ground tiles, even" } } },
				{ "height", { { "type", "integer" }, { "minimum", 2 }, { "maximum", 1024 }, { "description", "Ground tiles, even" } } } } },
			  { "required", { "name", "width", "height" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				std::string name = util::utf8ToGame(args["name"].get<std::string>());
				if (name.empty() || name.find_first_of("\\/:.") != std::string::npos)
					throw Error("arguments", "args.name: a plain name, like my_town");
				std::string file = "data\\" + name + ".rsw";
				for (auto map : browEdit->maps)
					if (map->name == file)
						throw Error("editor", "a map named " + args["name"].get<std::string>() + " is already open");
				Map* map = new Map(file, args["width"], args["height"], browEdit);
				browEdit->maps.push_back(map);
				browEdit->mapViews.push_back(MapView(map, file + "#0"));
				browEdit->activeMapView = &browEdit->mapViews.back();
				return mapInfo(map);
			});

		add("editor.quit", "Closes the editor. Refuses if a map has unsaved changes, unless discard_changes is true.",
			{ { "type", "object" },
			  { "properties", { { "discard_changes", { { "type", "boolean" } } } } } },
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
}
