// Remote commands that find things to put on a map: models and textures, in the GRFs and
// the RO folder.
#include "EditorAccess.h"

#include <browedit/BrowEdit.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Util.h>

#include <map>

using nlohmann::json;

namespace remote
{
	namespace
	{
		// Files under data\<folder>\ with one of the extensions, matching the arguments.
		// Names come back relative to data\<folder>\, in UTF-8, as maps refer to them.
		json find(BrowEdit* browEdit, const json& args, const std::string& folder, const std::vector<std::string>& extensions)
		{
			std::string prefix = "data\\" + folder + "\\";
			std::string query = util::tolower(args.value("query", std::string()));
			std::string inFolder = util::tolower(args.value("folder", std::string()));
			std::replace(inFolder.begin(), inFolder.end(), '/', '\\');
			int limit = args.value("limit", 50);

			// Only names a map uses, from tags.json ("map:prontera").
			std::set<std::string> usedBy;
			bool byMap = args.contains("map");
			if (byMap)
			{
				auto tag = browEdit->tagList.find("map:" + util::tolower(args["map"].get<std::string>()));
				if (tag == browEdit->tagList.end())
					throw Error("editor", "no list of what " + args["map"].get<std::string>() + " uses (tags.json has map:<name> tags for the game's maps)");
				for (const auto& file : tag->second)
					usedBy.insert(util::tolower(file));
			}

			std::map<std::string, std::string> found; // lower case -> as named
			for (const auto& file : util::FileIO::listAllFiles())
			{
				if (file.size() <= prefix.size() || !util::iequals(file.substr(0, prefix.size()), prefix))
					continue;
				bool extensionOk = false;
				for (const auto& extension : extensions)
					extensionOk = extensionOk || (file.size() > extension.size() && util::iequals(file.substr(file.size() - extension.size()), extension));
				if (!extensionOk)
					continue;
				std::string name = util::gameToUtf8(file.substr(prefix.size()));
				std::string lower = util::tolower(name);
				if (!query.empty() && lower.find(query) == std::string::npos)
					continue;
				if (!inFolder.empty() && lower.rfind(inFolder, 0) != 0)
					continue;
				if (byMap && usedBy.find(util::tolower(prefix) + lower) == usedBy.end())
					continue;
				found.emplace(lower, name);
			}

			json list = json::array();
			for (const auto& [lower, name] : found)
				if ((int)list.size() < limit)
					list.push_back(name);
			return json{ { folder == "model" ? "models" : folder == "wav" ? "sounds" : "textures", list }, { "total", found.size() } };
		}

		json findArgs(const std::string& example, const std::string& folderExample)
		{
			return { { "type", "object" },
				{ "properties", {
					{ "query", stringArg("Part of the name (case ignored), e.g. " + example) },
					{ "folder", stringArg("Only in this folder, e.g. " + folderExample) },
					{ "map", stringArg("Only those the game's map of this name uses, e.g. payon") },
					{ "limit", integerArg("At most this many (default 50)", 1, 100000) } } } };
		}
	}

	void addResourceCommands(Commands& commands)
	{
		commands.add("models.find", "Finds models (.rsm, .rsm2) to place. Names are relative to data\\model\\, as objects.add_model takes them; many are Korean. Filter by part of the name, by folder, or by a game map that uses them.",
			findArgs("tree", "prontera"),
			[](BrowEdit* browEdit, const json& args) { return find(browEdit, args, "model", { ".rsm", ".rsm2" }); });

		commands.add("textures.find", "Finds ground textures (.bmp, .tga, .jpg, .png). Names are relative to data\\texture\\, as the ground refers to them. Filter by part of the name, by folder, or by a game map that uses them.",
			findArgs("grass", "prontera"),
			[](BrowEdit* browEdit, const json& args) { return find(browEdit, args, "texture", { ".bmp", ".tga", ".jpg", ".png" }); });

		commands.add("sounds.find", "Finds sounds (.wav) to place. Names are relative to data\\wav\\, as objects_add_sound takes them. Filter by part of the name, by folder, or by a game map that uses them.",
			findArgs("water", "effect"),
			[](BrowEdit* browEdit, const json& args) { return find(browEdit, args, "wav", { ".wav" }); });
	}
}
