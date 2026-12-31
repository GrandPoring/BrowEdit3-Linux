// Remote commands about the game's effects: which there are and how the editor shows them
// (effects.find), and which a game map uses (effects.used). docs/Roadmap.md, M19.
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/components/RagEffects.h>
#include <browedit/components/Rsw.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/RswEffects.h>
#include <browedit/util/Util.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

using nlohmann::json;

namespace remote
{
	namespace
	{
		struct EffectEntry
		{
			std::string identifier, description, nativeName;
			bool native = false;
		};

		// The game's effect list (data/effects/effects.json) with the editor's own definitions
		// (data/effects/native.json).
		std::map<int, EffectEntry> effectList()
		{
			std::map<int, EffectEntry> list;
			try
			{
				json effects = util::FileIO::getJson("data\\effects\\effects.json");
				for (auto it = effects.begin(); it != effects.end(); ++it)
				{
					auto& e = list[std::stoi(it.key())];
					e.identifier = it.value().value("id", "");
					e.description = it.value().value("desc", "");
				}
			}
			catch (...)
			{
			}
			try
			{
				json native = util::FileIO::getJson("data\\effects\\native.json");
				if (native.contains("effects") && native["effects"].is_object())
					for (auto it = native["effects"].begin(); it != native["effects"].end(); ++it)
					{
						auto& e = list[std::stoi(it.key())];
						e.native = true;
						e.nativeName = it.value().value("name", "");
					}
			}
			catch (...)
			{
			}
			return list;
		}

		bool isLubEffect(int id)
		{
			switch (id)
			{
			case RswEffect::Emitter: case RswEffect::AnimatedEmitter: case RswEffect::EvilsPaw:
			case RswEffect::WindEffect: case RswEffect::MagicFloor: case RswEffect::Ez2Str:
				return true;
			default:
				return false;
			}
		}

		// How the editor shows an effect now: drawn by the editor from the map's .lub
		// ("emitter"), by its own definitions ("native"), by RagEffects.dll ("dll"), or as a
		// marker.
		std::string shownAs(int id, const EffectEntry* entry)
		{
			if (isLubEffect(id))
				return "emitter";
			auto ragEffects = RagEffects::getInstance();
			if (ragEffects->IsNative())
				return entry && entry->native ? "native" : "marker";
			if (ragEffects->IsLoaded())
				return "dll";
			return "marker";
		}

		json describe(int id, const EffectEntry* entry)
		{
			json j = { { "effect_id", id }, { "shown", shownAs(id, entry) } };
			if (entry)
			{
				j["name"] = entry->identifier;
				if (!entry->description.empty())
					j["description"] = entry->description;
				if (!entry->nativeName.empty() && entry->nativeName != entry->identifier)
					j["native_name"] = entry->nativeName;
			}
			return j;
		}

		std::vector<uint8_t> readAll(const std::string& path)
		{
			std::vector<uint8_t> data;
			if (std::istream* is = util::FileIO::open(path))
			{
				std::stringstream ss;
				ss << is->rdbuf();
				std::string s = ss.str();
				data.assign(s.begin(), s.end());
				delete is;
			}
			return data;
		}
	}

	void addEffectCommands(Commands& commands)
	{
		commands.add("effects.find", "Finds the game's effects by what they are: words matched against the name (EF_TORCH), the description and the id. Each comes with how the editor shows it now: native (drawn by the editor), emitter (a particle emitter set up in the map's .lub), dll (drawn by RagEffects.dll), or marker.",
			{ { "type", "object" },
				{ "properties", {
					{ "query", stringArg("Words, all of which must match (case ignored), e.g. torch, smoke, waterfall") },
					{ "native", booleanArg("Only effects the editor draws itself (default false)") },
					{ "limit", integerArg("At most this many (default 50)", 1, 100000) } } } },
			[](BrowEdit*, const json& args)
			{
				std::vector<std::string> words;
				std::stringstream ss(util::tolower(args.value("query", std::string())));
				for (std::string w; ss >> w;)
					words.push_back(w);
				bool onlyNative = args.value("native", false);
				int limit = args.value("limit", 50);
				json list = json::array();
				int total = 0;
				for (const auto& [id, entry] : effectList())
				{
					std::string text = util::tolower(std::to_string(id) + " " + entry.identifier + " " + entry.description + " " + entry.nativeName);
					bool match = true;
					for (const auto& w : words)
						match = match && text.find(w) != std::string::npos;
					if (!match || id < 0)
						continue;
					json j = describe(id, &entry);
					if (onlyNative && j["shown"] != "native" && j["shown"] != "emitter")
						continue;
					total++;
					if ((int)list.size() < limit)
						list.push_back(j);
				}
				return json{ { "effects", list }, { "total", total } };
			});

		commands.add("effects.used", "Which effects a game map uses: each id with how many there are, its name and how the editor shows it, the repeat times used and where the first few stand (cells and height). Read from the map's .rsw in the GRFs or the RO folder; the map needn't be open. Particle emitters (974 and the other .lub effects) are set up in the map's effect .lub.",
			{ { "type", "object" },
				{ "properties", {
					{ "map", stringArg("A game map's name, e.g. payon, hugel, prt_fild08") },
					{ "places", integerArg("At most this many places per effect (default 5)", 0, 100000) } } },
				{ "required", { "map" } } },
			[](BrowEdit*, const json& args)
			{
				std::string map = args["map"].get<std::string>();
				std::string base = util::utf8ToGame(map);
				if (base.size() > 4 && util::iequals(base.substr(base.size() - 4), ".rsw"))
					base = base.substr(0, base.size() - 4);
				auto rsw = readAll("data\\" + base + ".rsw");
				if (rsw.empty())
					throw Error("editor", "no map " + map + " (data\\" + map + ".rsw isn't in the GRFs or the RO folder)");
				std::vector<util::RswEffectInfo> effects;
				std::string error;
				if (!util::readRswEffects(rsw, effects, error))
					throw Error("editor", "couldn't read " + map + ".rsw: " + error);
				int width = 0, height = 0;
				bool sized = util::readGndSize(readAll("data\\" + base + ".gnd"), width, height);
				int places = args.value("places", 5);

				auto list = effectList();
				std::map<int, std::vector<const util::RswEffectInfo*>> byId;
				for (const auto& e : effects)
					byId[e.id].push_back(&e);
				std::vector<std::pair<int, std::vector<const util::RswEffectInfo*>>> sorted(byId.begin(), byId.end());
				std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });

				json out = json::array();
				auto round1 = [](float v) { return std::round(v * 10) / 10; };
				for (const auto& [id, uses] : sorted)
				{
					auto it = list.find(id);
					json j = describe(id, it == list.end() ? nullptr : &it->second);
					j["count"] = uses.size();
					std::map<float, int> loops;
					for (auto* e : uses)
						loops[e->loop]++;
					json loopList = json::array();
					for (const auto& [loop, n] : loops)
						loopList.push_back({ { "loop", loop }, { "count", n } });
					j["loops"] = loopList;
					json where = json::array();
					for (auto* e : uses)
					{
						if ((int)where.size() >= places)
							break;
						json p = { { "height", round1(coordinates::objectHeight(e->position.y)) } };
						if (sized)
						{
							glm::vec2 cell = coordinates::objectToCell(glm::vec2(e->position.x, e->position.z), width, height);
							p["x"] = round1(cell.x);
							p["y"] = round1(cell.y);
						}
						where.push_back(p);
					}
					j["places"] = where;
					out.push_back(j);
				}
				return json{ { "map", map }, { "effects", out }, { "total", effects.size() } };
			});
	}
}
