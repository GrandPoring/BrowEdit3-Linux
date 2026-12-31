// Remote commands about the map's objects: models, lights, sounds, effects.
#include "EditorAccess.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/Node.h>
#include <browedit/util/Util.h>

using nlohmann::json;

namespace remote
{
	namespace
	{
		json areaArg()
		{
			return { { "type", "object" },
				{ "description", "Only objects inside this rectangle of cells (inclusive)" },
				{ "properties", { { "x1", numberArg("") }, { "y1", numberArg("") }, { "x2", numberArg("") }, { "y2", numberArg("") } } },
				{ "required", { "x1", "y1", "x2", "y2" } } };
		}
	}

	void addObjectCommands(Commands& commands)
	{
		commands.add("objects.list", "The active map's objects, filtered: id, type, name, group, position in cells (x, y, height up), and the model, sound or effect. Ids are the objects' order in the map and change when objects are added or removed.",
			{ { "type", "object" },
			  { "properties", {
				{ "type", { { "type", "string" }, { "enum", { "model", "light", "sound", "effect" } }, { "description", "Only this kind" } } },
				{ "name", stringArg("Only objects whose name, group, model or sound contains this (case ignored)") },
				{ "area", areaArg() },
				{ "offset", integerArg("Skip this many matches (default 0)", 0, 1000000) },
				{ "limit", integerArg("At most this many (default 100)", 1, 100000) },
				{ "boxes", booleanArg("Give each model's box too (what it covers in cells, its bottom and top), as objects.get") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				bool boxes = args.value("boxes", false);
				std::string type = args.value("type", std::string());
				std::string name = util::tolower(args.value("name", std::string()));
				int offset = args.value("offset", 0), limit = args.value("limit", 100);

				json list = json::array();
				int matches = 0;
				for (const auto& ref : listObjects(map))
				{
					if (!type.empty() && objectType(ref.node) != type)
						continue;
					json summary = objectSummary(map, ref);
					if (!name.empty())
					{
						std::string text = util::tolower(summary["name"].get<std::string>() + "\n" + summary.value("group", "") + "\n" +
							summary.value("model", "") + "\n" + summary.value("sound", ""));
						if (text.find(name) == std::string::npos)
							continue;
					}
					if (args.contains("area"))
					{
						const json& a = args["area"];
						float x = summary["position"]["x"], y = summary["position"]["y"];
						if (x < std::min(a["x1"].get<float>(), a["x2"].get<float>()) || x > std::max(a["x1"].get<float>(), a["x2"].get<float>()) ||
							y < std::min(a["y1"].get<float>(), a["y2"].get<float>()) || y > std::max(a["y1"].get<float>(), a["y2"].get<float>()))
							continue;
					}
					if (matches++ >= offset && (int)list.size() < limit)
					{
						ModelBox box;
						if (boxes && modelBox(map, ref.node, box))
							summary["box"] = boxJson(box);
						list.push_back(summary);
					}
				}
				return json{ { "objects", list }, { "total", matches } };
			});

		commands.add("objects.get", "Everything about one or more objects: position (with the ground's height there), rotation in degrees, scale, the type's properties (a light's colour and range, a model's animation, a sound's volume...), and for a model its box: x1, y1 to x2, y2 in the same cell coordinates as positions (a model just covering cells 10 to 12 spans 9.5 to 12.5), width and depth in cells, bottom and top heights.",
			{ { "type", "object" },
			  { "properties", {
				{ "id", integerArg("An object id from objects.list", 0, 10000000) },
				{ "ids", { { "type", "array" }, { "items", { { "type", "integer" } } }, { "description", "Several ids" } } },
				{ "name", stringArg("Or one object by name (group\\name, or the name alone if only one has it)") },
				{ "names", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Several names" } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				if ((int)args.contains("id") + (int)args.contains("ids") + (int)args.contains("name") + (int)args.contains("names") != 1)
					throw Error("arguments", "args: give id, ids, name or names");
				if (args.contains("id"))
					return objectDetails(map, findObject(map, args["id"].get<int>()));
				if (args.contains("name"))
					return objectDetails(map, findObject(map, args["name"].get<std::string>()));
				json list = json::array();
				if (args.contains("ids"))
					for (int id : args["ids"])
						list.push_back(objectDetails(map, findObject(map, id)));
				else
					for (const std::string& name : args["names"])
						list.push_back(objectDetails(map, findObject(map, name)));
				return json{ { "objects", list } };
			});
	}
}
