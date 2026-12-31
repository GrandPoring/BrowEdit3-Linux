// Remote commands that change the map's objects, undo and redo, and save. Every change
// goes through Map::doAction with the GUI's own actions (NewObjectAction,
// ObjectChangeAction, DeleteObjectAction), grouped so one command is one undo step,
// labelled "remote: ...".
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/actions/DeleteObjectAction.h>
#include <browedit/actions/GroupAction.h>
#include <browedit/actions/NewObjectAction.h>
#include <browedit/actions/ObjectChangeAction.h>
#include <browedit/components/BillboardRenderer.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/LubRenderer.h>
#include <browedit/components/RagEffects.h>
#include <browedit/components/RswEffectRenderer.h>
#include <browedit/components/Rsm.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/components/Rsw.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/ResourceManager.h>
#include <browedit/util/Util.h>

#include <filesystem>
#include <functional>

using nlohmann::json;

namespace remote
{
	namespace
	{
		// --- Schema pieces -------------------------------------------------------------

		json idsProperties(json properties)
		{
			properties["id"] = integerArg("An object id from objects_list", 0, 10000000);
			properties["ids"] = { { "type", "array" }, { "items", { { "type", "integer" } } }, { "description", "Several object ids" } };
			properties["names"] = { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Or objects by name, as objects_list gives them (group\\name, or the name alone if only one has it): names stay when other objects are added or removed, ids don't" } };
			return properties;
		}

		json xyzArg(const std::string& description, const std::string& z = "z")
		{
			return { { "type", "object" }, { "description", description },
				{ "properties", { { "x", numberArg("") }, { "y", numberArg("") }, { z, numberArg("") } } } };
		}

		// Only models keep rotation and scale in the .rsw; lights, sounds and effects keep
		// just their position.
		json placeProperties(json properties, bool model = false)
		{
			properties["x"] = numberArg("Cell x");
			properties["y"] = numberArg("Cell y");
			properties["height"] = numberArg("World units, up positive (default: on the ground there)");
			if (model)
			{
				properties["rotation"] = xyzArg("Degrees; y turns it around the vertical");
				properties["scale"] = xyzArg("1 is the model's own size");
			}
			properties["name"] = stringArg("Object name (default from what it is); made unique");
			properties["group"] = stringArg("Group (folder) in the object tree, no backslashes (default from what it is)");
			return properties;
		}

		const json requiredPlace = { "x", "y" };

		// --- Helpers -------------------------------------------------------------------

		std::vector<ObjectRef> objectsFrom(Map* map, const json& args)
		{
			if ((int)args.contains("id") + (int)args.contains("ids") + (int)args.contains("names") != 1)
				throw Error("arguments", "args: give id, ids or names");
			std::vector<ObjectRef> refs;
			if (args.contains("id"))
				refs.push_back(findObject(map, args["id"].get<int>()));
			else if (args.contains("ids"))
				for (int id : args["ids"])
					refs.push_back(findObject(map, id));
			else
				for (const std::string& name : args["names"])
					refs.push_back(findObject(map, name));
			if (refs.empty())
				throw Error("arguments", "args: an empty list");
			for (size_t i = 0; i < refs.size(); i++)
				for (size_t j = 0; j < i; j++)
					if (refs[i].node == refs[j].node)
						throw Error("arguments", "args: " + refs[i].node->name + " is given twice");
			return refs;
		}

		Gnd* groundOf(Map* map)
		{
			auto gnd = map->rootNode->getComponent<Gnd>();
			if (!gnd)
				throw Error("editor", "the map has no ground");
			return gnd;
		}

		// The .rsw position for a cell and an optional height (default: the ground's).
		glm::vec3 positionAt(Map* map, float x, float y, const json& height)
		{
			auto gnd = groundOf(map);
			glm::vec2 object = coordinates::cellToObject(glm::vec2(x, y), gnd->width, gnd->height);
			float h = height.is_number() ? height.get<float>() : groundHeight(map, x, y);
			return glm::vec3(object.x, coordinates::rswY(h), object.y);
		}

		glm::vec3 vec3From(const json& value, glm::vec3 base, const std::string& z = "z")
		{
			if (value.contains("x")) base.x = value["x"];
			if (value.contains("y")) base.y = value["y"];
			if (value.contains(z)) base.z = value[z];
			return base;
		}

		void runGroup(Map* map, BrowEdit* browEdit, GroupAction* group)
		{
			if (group->isEmpty())
			{
				delete group;
				throw Error("arguments", "args: nothing to change");
			}
			map->doAction(group, browEdit);
		}

		// Adds a node built by an add_* command, as pasting does, as one undo step.
		json addNode(BrowEdit* browEdit, Map* map, Node* node, const std::string& label)
		{
			std::string path = node->name.find('\\') != std::string::npos ? node->name.substr(0, node->name.rfind('\\')) : "";
			node->setParent(map->findAndBuildNode(path));
			node->makeNameUnique(map->rootNode);
			auto group = new GroupAction("remote: " + label + " " + node->name);
			group->addAction(new NewObjectAction(node));
			map->doAction(group, browEdit);
			for (const auto& ref : listObjects(map))
				if (ref.node == node)
					return objectSummary(map, ref);
			throw Error("editor", "the object was added but can't be found");
		}

		// The object's node name: group\name.
		std::string nodeName(const json& args, const std::string& defaultGroup, const std::string& defaultName)
		{
			std::string group = args.contains("group") ? args["group"].get<std::string>() : defaultGroup;
			std::string name = args.contains("name") ? args["name"].get<std::string>() : defaultName;
			if (group.find('\\') != std::string::npos || name.find('\\') != std::string::npos)
				throw Error("arguments", "args: no backslashes in name or group");
			if (name.empty())
				throw Error("arguments", "args.name: empty");
			return group.empty() ? name : group + "\\" + name;
		}

		void placeObject(Map* map, RswObject* object, const json& args)
		{
			object->position = positionAt(map, args["x"], args["y"], args.value("height", json()));
			if (args.contains("rotation"))
				object->rotation = vec3From(args["rotation"], object->rotation);
			if (args.contains("scale"))
				object->scale = vec3From(args["scale"], object->scale);
		}

		std::string withoutExtension(const std::string& file)
		{
			auto dot = file.rfind('.');
			auto slash = file.rfind('\\');
			return dot != std::string::npos && (slash == std::string::npos || dot > slash) ? file.substr(0, dot) : file;
		}

		std::string afterSlash(const std::string& file)
		{
			auto slash = file.rfind('\\');
			return slash == std::string::npos ? file : file.substr(slash + 1);
		}

		// One changeable property: reads the request's value, applies it, and records the
		// undo step for it.
		template<class T>
		void change(GroupAction* group, Node* node, T* field, T value, const std::string& label)
		{
			T old = *field;
			*field = value;
			group->addAction(new ObjectChangeAction<T>(node, field, old, label));
		}

		// Only models keep rotation and scale in the map file.
		void modelsOnly(const std::vector<ObjectRef>& refs, const std::string& what)
		{
			for (const auto& ref : refs)
				if (!ref.node->getComponent<RswModel>())
					throw Error("editor", ref.node->name + " is a " + objectType(ref.node) + ": only models keep " + what + " in the map file");
		}

		// Sets the properties objects_set knows on one object; throws on unknown ones.
		void setProperties(GroupAction* group, Node* node, const json& properties)
		{
			auto model = node->getComponent<RswModel>();
			auto light = node->getComponent<RswLight>();
			auto sound = node->getComponent<RswSound>();
			auto effect = node->getComponent<RswEffect>();
			for (const auto& [key, value] : properties.items())
			{
				auto number = [&]() { if (!value.is_number()) throw Error("arguments", "properties." + key + ": a number"); return value.get<float>(); };
				auto integer = [&]() { if (!value.is_number_integer()) throw Error("arguments", "properties." + key + ": an integer"); return value.get<int>(); };
				auto boolean = [&]() { if (!value.is_boolean()) throw Error("arguments", "properties." + key + ": true or false"); return value.get<bool>(); };
				auto text = [&]() { if (!value.is_string()) throw Error("arguments", "properties." + key + ": a string"); return value.get<std::string>(); };

				if (key == "name")
				{
					std::string name = text();
					std::string prefix = node->name.find('\\') != std::string::npos ? node->name.substr(0, node->name.rfind('\\') + 1) : "";
					if (name.find('\\') != std::string::npos || name.empty())
						throw Error("arguments", "properties.name: a name without backslashes");
					change(group, node, &node->name, prefix + name, "remote: rename");
				}
				else if (model && key == "animSpeed") change(group, node, &model->animSpeed, number(), "remote: set animSpeed");
				else if (model && key == "animType") change(group, node, &model->animType, integer(), "remote: set animType");
				else if (model && key == "blockType") change(group, node, &model->blockType, integer(), "remote: set blockType");
				else if (model && key == "shadowStrength") change(group, node, &model->shadowStrength, number(), "remote: set shadowStrength");
				else if (model && key == "gatCollision") change(group, node, &model->gatCollision, boolean(), "remote: set gatCollision");
				else if (model && key == "gatType") change(group, node, &model->gatType, integer(), "remote: set gatType");
				else if (model && key == "gatStraightType") change(group, node, &model->gatStraightType, integer(), "remote: set gatStraightType");
				else if (light && key == "color")
				{
					if (!value.is_object())
						throw Error("arguments", "properties.color: {r, g, b}, 0 to 1");
					glm::vec3 color = light->color;
					if (value.contains("r")) color.r = value["r"];
					if (value.contains("g")) color.g = value["g"];
					if (value.contains("b")) color.b = value["b"];
					change(group, node, &light->color, color, "remote: set color");
				}
				else if (light && key == "range") change(group, node, &light->range, number(), "remote: set range");
				else if (light && key == "intensity") change(group, node, &light->intensity, number(), "remote: set intensity");
				else if (light && key == "cutOff") change(group, node, &light->cutOff, number(), "remote: set cutOff");
				else if (light && key == "enabled") change(group, node, &light->enabled, boolean(), "remote: set enabled");
				else if (light && key == "givesShadow") change(group, node, &light->givesShadow, boolean(), "remote: set givesShadow");
				else if (light && key == "affectLightmap") change(group, node, &light->affectLightmap, boolean(), "remote: set affectLightmap");
				else if (sound && key == "fileName") change(group, node, &sound->fileName, text(), "remote: set sound");
				else if (sound && key == "vol") change(group, node, &sound->vol, number(), "remote: set volume");
				else if (sound && key == "range") change(group, node, &sound->range, number(), "remote: set range");
				else if (sound && key == "cycle") change(group, node, &sound->cycle, number(), "remote: set cycle");
				else if (effect && key == "loop") change(group, node, &effect->loop, number(), "remote: set loop");
				else if (effect && key == "emitter")
				{
					auto lub = node->getComponent<LubEffect>();
					if (!lub)
						throw Error("editor", node->name + " isn't a particle emitter (effect 974): it has no emitter settings");
					setEmitter(group, node, lub, value);
				}
				else if (effect && (key == "param1" || key == "param2" || key == "param3" || key == "param4"))
					change(group, node, &effect->params[key[5] - '1'], number(), "remote: set " + key);
				else
					throw Error("arguments", "properties." + key + ": not a property objects_set can change on a " + objectType(node) +
						" (models: animSpeed, animType, blockType, shadowStrength, gatCollision, gatType, gatStraightType; lights: color, range, intensity, cutOff, enabled, givesShadow, affectLightmap; sounds: fileName, vol, range, cycle; effects: loop, param1-4; all: name)");
			}
		}
	}

	json asOneStep(BrowEdit* browEdit, Map* map, const std::string& label, const std::function<json()>& fn)
	{
		size_t before = map->undoStack.size();
		json result;
		try { result = fn(); }
		catch (...)
		{
			// All or nothing: take back what was done, and drop it from redo too.
			size_t undone = 0;
			while (map->undoStack.size() > before)
			{
				map->undo(browEdit);
				undone++;
			}
			for (size_t i = 0; i < undone && !map->redoStack.empty(); i++)
			{
				delete map->redoStack.front();
				map->redoStack.erase(map->redoStack.begin());
			}
			throw;
		}
		if (map->undoStack.size() > before) // even one: it gets this label
		{
			auto group = new GroupAction(label);
			for (size_t i = before; i < map->undoStack.size(); i++)
				group->addAction(map->undoStack[i]); // already done: kept, not done again
			map->undoStack.resize(before);
			map->undoStack.push_back(group);
		}
		return result;
	}

	// An emitter's settings (effect 974), as the GUI's emitter panel has them; saved in the
	// map's effect .lub. With a group, each change is an undo step in it; without, they're
	// set directly (a new emitter). Throws on unknown settings or wrong values.
	void setEmitter(GroupAction* group, Node* node, LubEffect* e, const json& settings)
	{
		if (!settings.is_object())
			throw Error("arguments", "emitter: an object of settings");
		auto set = [&](auto* field, auto value, const std::string& key) {
			if (group)
				change(group, node, field, value, "remote: set emitter " + key);
			else
				*field = value;
		};
		for (const auto& [key, value] : settings.items())
		{
			auto numbers = [&](size_t n) {
				std::vector<float> v;
				if (value.is_array() && value.size() == n)
					for (const auto& x : value)
						if (x.is_number())
							v.push_back(x.get<float>());
				if (v.size() != n)
					throw Error("arguments", "emitter." + key + ": " + std::to_string(n) + " numbers");
				return v;
			};
			auto integer = [&]() { if (!value.is_number_integer()) throw Error("arguments", "emitter." + key + ": an integer"); return value.get<int>(); };
			if (key == "texture")
			{
				if (!value.is_string() || value.get<std::string>().empty())
					throw Error("arguments", "emitter.texture: a texture under data\\texture\\, e.g. effect\\smoke2.bmp");
				set(&e->texture, value.get<std::string>(), key);
			}
			else if (key == "color")
			{
				auto v = numbers(4);
				for (float c : v)
					if (c < 0 || c > 1)
						throw Error("arguments", "emitter.color: r, g, b, a from 0 to 1");
				set(&e->color, glm::vec4(v[0], v[1], v[2], v[3]), key);
			}
			else if (key == "rate" || key == "size" || key == "life" || key == "scale")
			{
				auto v = numbers(2);
				glm::vec2* field = key == "rate" ? &e->rate : key == "size" ? &e->size : key == "life" ? &e->life : &e->scale;
				set(field, glm::vec2(v[0], v[1]), key);
			}
			else if (key == "gravity" || key == "dir1" || key == "dir2" || key == "radius" || key == "rotate_angle")
			{
				auto v = numbers(3);
				glm::vec3* field = key == "gravity" ? &e->gravity : key == "dir1" ? &e->dir1 : key == "dir2" ? &e->dir2 : key == "radius" ? &e->radius : &e->rotate_angle;
				set(field, glm::vec3(v[0], v[1], v[2]), key);
			}
			else if (key == "speed")
			{
				if (!value.is_number())
					throw Error("arguments", "emitter.speed: a number");
				set(&e->speed, value.get<float>(), key);
			}
			else if (key == "srcmode") set(&e->srcmode, integer(), key);
			else if (key == "destmode") set(&e->destmode, integer(), key);
			else if (key == "maxcount") set(&e->maxcount, integer(), key);
			else if (key == "zenable") set(&e->zenable, integer(), key);
			else if (key == "billboard_off") set(&e->billboard_off, integer(), key);
			else if (key == "eternity") set(&e->eternity, integer(), key);
			else
				throw Error("arguments", "emitter." + key + ": not an emitter setting (texture, color, rate, size, life, scale, gravity, dir1, dir2, radius, rotate_angle, speed, srcmode, destmode, maxcount, zenable, billboard_off, eternity)");
		}
		e->dirty = true;
	}

	void addEditCommands(Commands& commands)
	{
		commands.add("objects.add_model", "Places a model (a name from models_find, relative to data\\model\\) at a cell. On the ground unless height is given. One undo step. Returns the new object, with its id.",
			{ { "type", "object" },
			  { "properties", placeProperties({ { "model", stringArg("e.g. 프론테라\\분수대.rsm") } }, true) },
			  { "required", { "model", "x", "y" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				std::string model = util::utf8ToGame(args["model"].get<std::string>());
				std::replace(model.begin(), model.end(), '/', '\\');
				if (!util::FileIO::exists("data\\model\\" + model))
					throw Error("editor", "no model " + args["model"].get<std::string>() + " under data\\model\\ (models_find finds them)");
				std::string defaultName = util::gameToUtf8(withoutExtension(model));
				std::string defaultGroup = defaultName.find('\\') != std::string::npos ? defaultName.substr(0, defaultName.find('\\')) : "";
				std::string name = nodeName(args, defaultGroup, afterSlash(defaultName));

				Node* node = new Node(name);
				node->addComponent(util::ResourceManager<Rsm>::load("data\\model\\" + model));
				node->addComponent(new RsmRenderer());
				auto object = new RswObject();
				node->addComponent(object);
				node->addComponent(new RswModel(util::gameToUtf8(model)));
				node->addComponent(new RswModelCollider());
				placeObject(map, object, args);
				return addNode(browEdit, map, node, "add model");
			});

		commands.add("objects.add_light", "Places a light at a cell, 15 units above the ground unless height is given. Lights affect the map when the lightmap is baked. One undo step.",
			{ { "type", "object" },
			  { "properties", placeProperties({
				{ "color", { { "type", "object" }, { "description", "0 to 1 each (default white)" },
					{ "properties", { { "r", numberArg("") }, { "g", numberArg("") }, { "b", numberArg("") } } } } },
				{ "range", numberArg("World units (default 50)") },
				{ "intensity", numberArg("Default 1") } }) },
			  { "required", requiredPlace } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto light = new RswLight();
				try { from_json(util::FileIO::getJson("data\\lights\\default.json"), *light); } catch (...) {}
				light->color = glm::vec3(1, 1, 1);
				if (args.contains("color"))
				{
					const json& c = args["color"];
					light->color = glm::vec3(c.value("r", 1.0f), c.value("g", 1.0f), c.value("b", 1.0f));
				}
				if (args.contains("range")) light->range = args["range"];
				if (args.contains("intensity")) light->intensity = args["intensity"];

				Node* node = new Node(nodeName(args, "lights", "light"));
				auto object = new RswObject();
				node->addComponent(object);
				node->addComponent(light);
				node->addComponent(new BillboardRenderer("data\\light.png", "data\\light_selected.png"));
				node->addComponent(new CubeCollider(5));
				json place = args;
				if (!place.contains("height"))
					place["height"] = groundHeight(map, args["x"], args["y"]) + 15;
				placeObject(map, object, place);
				return addNode(browEdit, map, node, "add light");
			});

		commands.add("objects.add_sound", "Places a sound (a .wav under data\\wav\\, see sounds_find) at a cell. One undo step.",
			{ { "type", "object" },
			  { "properties", placeProperties({
				{ "sound", stringArg("e.g. _prontera\\fountain.wav (relative to data\\wav\\)") },
				{ "vol", numberArg("Volume 0 to 1 (default 0.7)") },
				{ "range", numberArg("World units (default 100)") },
				{ "cycle", numberArg("Seconds between plays (default 4)") } }) },
			  { "required", { "sound", "x", "y" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				std::string file = util::utf8ToGame(args["sound"].get<std::string>());
				std::replace(file.begin(), file.end(), '/', '\\');
				if (!util::FileIO::exists("data\\wav\\" + file))
					throw Error("editor", "no sound " + args["sound"].get<std::string>() + " under data\\wav\\ (sounds_find finds them)");
				auto sound = new RswSound(util::gameToUtf8(file));
				if (args.contains("vol")) sound->vol = args["vol"];
				if (args.contains("range")) sound->range = args["range"];
				if (args.contains("cycle")) sound->cycle = args["cycle"];

				Node* node = new Node(nodeName(args, "sounds", afterSlash(util::gameToUtf8(withoutExtension(file)))));
				auto object = new RswObject();
				node->addComponent(object);
				node->addComponent(sound);
				node->addComponent(new BillboardRenderer("data\\sound.png", "data\\sound_selected.png"));
				node->addComponent(new CubeCollider(5));
				placeObject(map, object, args);
				return addNode(browEdit, map, node, "add sound");
			});

		commands.add("objects.add_effect", "Places an effect by its id (the game's effect list, effects_find; e.g. 47 torch) at a cell. A particle emitter (974) takes its settings in emitter; they're saved in the map's effect .lub. One undo step.",
			{ { "type", "object" },
			  { "properties", placeProperties({
				{ "effect_id", integerArg("Effect id", 0, 100000) },
				{ "emitter", { { "type", "object" }, { "additionalProperties", true }, { "description", "Effect 974 only: texture (under data\\texture\\, e.g. effect\\smoke2.bmp), color [r, g, b, a] 0 to 1, rate, size, life, scale [min, max], gravity, dir1, dir2, radius, rotate_angle [x, y, z], speed, srcmode, destmode (blend modes), maxcount, zenable, billboard_off, eternity. Unset ones keep the editor's defaults (white smoke)." } } },
				{ "loop", numberArg("Frames between repeats (default: the effect's own, as the object picker sets it)") } }) },
			  { "required", { "effect_id", "x", "y" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto effect = new RswEffect();
				effect->id = args["effect_id"];
				// As the object picker: the effect's own repeat time unless one is given (0 would
				// start it again every frame).
				if (args.contains("loop")) effect->loop = args["loop"];
				else if (RagEffects::getInstance()->IsLoaded()) effect->loop = (float)RagEffects::getInstance()->GetDefaultLifetime(effect->id);
				else effect->loop = 100.0f;

				Node* node = new Node(nodeName(args, "effects", "effect" + std::to_string(effect->id)));
				auto object = new RswObject();
				node->addComponent(object);
				node->addComponent(effect);
				node->addComponent(new BillboardRenderer("data\\effect.png", "data\\effect_selected.png"));
				node->addComponent(new CubeCollider(5));
				// As the object picker does: effect 974 (an emitter) needs its particle settings.
				if (effect->id == RswEffect::EffectType::Emitter)
				{
					auto lubEffect = new LubEffect();
					node->addComponent(lubEffect);
					lubEffect->texture = "smoke2.bmp";
					lubEffect->gravity = glm::vec3(0, -5, 0);
					lubEffect->color = glm::vec4(1);
					lubEffect->rate = glm::vec2(5, 15);
					lubEffect->size = glm::vec2(3, 8);
					lubEffect->life = glm::vec2(1, 5);
					lubEffect->scale = glm::vec2(1, 1);
					lubEffect->speed = 0.5f;
					lubEffect->srcmode = 10;
					lubEffect->destmode = 2;
					lubEffect->maxcount = 30;
					lubEffect->zenable = 1;
					lubEffect->eternity = 0;
					if (args.contains("emitter"))
					{
						try { setEmitter(nullptr, node, lubEffect, args["emitter"]); }
						catch (...) { delete node; throw; }
					}
					node->addComponent(new LubRenderer());
				}
				else if (args.contains("emitter"))
				{
					delete node;
					throw Error("arguments", "args.emitter: only a particle emitter (effect_id 974) has emitter settings");
				}
				// As loading a map and the object picker do: the map's effect renderer draws it
				// (with RagEffects); without this the effect stayed a marker.
				if (auto renderer = map->rootNode->getComponent<RswEffectRenderer>())
					renderer->registerEffect(effect);
				placeObject(map, object, args);
				return addNode(browEdit, map, node, "add effect");
			});

		commands.add("objects.move", "Moves objects: to a cell (one object; x, y and/or height) or by an offset (any number; x, y in cells, height in world units). Moving to a new cell without height keeps the object's height above the ground. One undo step.",
			{ { "type", "object" },
			  { "properties", idsProperties({
				{ "to", xyzArg("Cell x, y and height (up positive)", "height") },
				{ "by", xyzArg("Offset: cells in x, y; world units in height", "height") } }) } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto refs = objectsFrom(map, args);
				if (args.contains("to") == args.contains("by"))
					throw Error("arguments", "args: give to or by");
				if (args.contains("to") && refs.size() > 1)
					throw Error("arguments", "args.to: moves one object; use by for several");
				auto gnd = groundOf(map);
				auto group = new GroupAction("remote: move " + (refs.size() == 1 ? refs[0].node->name : std::to_string(refs.size()) + " objects"));
				for (const auto& ref : refs)
				{
					glm::vec2 cell = coordinates::objectToCell(glm::vec2(ref.object->position.x, ref.object->position.z), gnd->width, gnd->height);
					float height = coordinates::objectHeight(ref.object->position.y);
					float aboveGround = height - groundHeight(map, cell.x, cell.y);
					const json& d = args.contains("to") ? args["to"] : args["by"];
					glm::vec2 newCell = args.contains("to") ? glm::vec2(d.value("x", cell.x), d.value("y", cell.y)) : cell + glm::vec2(d.value("x", 0.0f), d.value("y", 0.0f));
					float newHeight;
					if (args.contains("to"))
						newHeight = d.contains("height") ? d["height"].get<float>() : groundHeight(map, newCell.x, newCell.y) + aboveGround;
					else
						newHeight = height + d.value("height", 0.0f);
					glm::vec2 object = coordinates::cellToObject(newCell, gnd->width, gnd->height);
					change(group, ref.node, &ref.object->position, glm::vec3(object.x, coordinates::rswY(newHeight), object.y), "Moving");
				}
				runGroup(map, browEdit, group);
				json moved = json::array();
				for (const auto& ref : refs)
					moved.push_back(objectSummary(map, ref));
				return json{ { "objects", moved } };
			});

		commands.add("objects.rotate", "Rotates models (only models keep a rotation in the map file), in degrees: to angles (x, y, z; y turns around the vertical) or by an amount. One undo step.",
			{ { "type", "object" },
			  { "properties", idsProperties({ { "to", xyzArg("Degrees") }, { "by", xyzArg("Degrees to add") } }) } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto refs = objectsFrom(map, args);
				if (args.contains("to") == args.contains("by"))
					throw Error("arguments", "args: give to or by");
				modelsOnly(refs, "a rotation");
				auto group = new GroupAction("remote: rotate " + (refs.size() == 1 ? refs[0].node->name : std::to_string(refs.size()) + " objects"));
				for (const auto& ref : refs)
				{
					glm::vec3 rotation = args.contains("to") ? vec3From(args["to"], ref.object->rotation) : ref.object->rotation + vec3From(args["by"], glm::vec3(0));
					change(group, ref.node, &ref.object->rotation, rotation, "Rotating");
				}
				runGroup(map, browEdit, group);
				json result = json::array();
				for (const auto& ref : refs)
					result.push_back(objectDetails(map, ref));
				return json{ { "objects", result } };
			});

		commands.add("objects.scale", "Scales models (only models keep a scale in the map file): to sizes (x, y, z; 1 is the model's own), to one size for all three (uniform), or by a factor. One undo step.",
			{ { "type", "object" },
			  { "properties", idsProperties({
				{ "to", xyzArg("Size per axis") },
				{ "uniform", numberArg("Size for all three axes") },
				{ "by", numberArg("Multiply the current size") } }) } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto refs = objectsFrom(map, args);
				if ((int)args.contains("to") + (int)args.contains("uniform") + (int)args.contains("by") != 1)
					throw Error("arguments", "args: give one of to, uniform, by");
				modelsOnly(refs, "a scale");
				auto group = new GroupAction("remote: scale " + (refs.size() == 1 ? refs[0].node->name : std::to_string(refs.size()) + " objects"));
				for (const auto& ref : refs)
				{
					glm::vec3 scale = args.contains("to") ? vec3From(args["to"], ref.object->scale) :
						args.contains("uniform") ? glm::vec3(args["uniform"].get<float>()) : ref.object->scale * args["by"].get<float>();
					change(group, ref.node, &ref.object->scale, scale, "Scaling");
				}
				runGroup(map, browEdit, group);
				json result = json::array();
				for (const auto& ref : refs)
					result.push_back(objectDetails(map, ref));
				return json{ { "objects", result } };
			});

		commands.add("objects.set", "Changes properties of objects (objects_get shows them). Models: animSpeed, animType, blockType, shadowStrength, gatCollision, gatType (the walkability walk_from_ground gives the cells it covers; -1 none), gatStraightType. Lights: color {r, g, b}, range, intensity, cutOff, enabled, givesShadow, affectLightmap. Sounds: fileName, vol, range, cycle. Effects: loop, param1 to param4; an emitter (974): emitter {settings, as objects_add_effect}. All: name. One undo step.",
			{ { "type", "object" },
			  { "properties", idsProperties({ { "properties", { { "type", "object" }, { "additionalProperties", true }, { "description", "Property names and new values" } } } }) },
			  { "required", { "properties" } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto refs = objectsFrom(map, args);
				auto group = new GroupAction("remote: set properties of " + (refs.size() == 1 ? refs[0].node->name : std::to_string(refs.size()) + " objects"));
				try
				{
					for (const auto& ref : refs)
						setProperties(group, ref.node, args["properties"]);
				}
				catch (...)
				{
					group->undo(map, browEdit); // put back what was already set
					delete group;
					throw;
				}
				runGroup(map, browEdit, group);
				json result = json::array();
				for (const auto& ref : refs)
					result.push_back(objectDetails(map, ref));
				return json{ { "objects", result } };
			});

		commands.add("objects.delete", "Deletes objects, as the Delete key does. One undo step (edit_undo brings them back). Ids of later objects change; names don't, so give names when deleting in several steps. Answers with what it removed (name, type, place).",
			{ { "type", "object" }, { "properties", idsProperties(json::object()) } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto refs = objectsFrom(map, args);
				json deleted = json::array(), removed = json::array();
				for (const auto& ref : refs)
					removed.push_back(objectSummary(map, ref));
				auto group = new GroupAction("remote: delete " + (refs.size() == 1 ? refs[0].node->name : std::to_string(refs.size()) + " objects"));
				for (const auto& ref : refs)
				{
					deleted.push_back(ref.node->name);
					group->addAction(new DeleteObjectAction(ref.node));
				}
				runGroup(map, browEdit, group);
				for (auto& object : removed)
					object.erase("id"); // gone with it
				return json{ { "deleted", deleted }, { "objects", removed } };
			});

		auto history = [](Map* map, int limit)
		{
			json undo = json::array(), redo = json::array();
			for (int i = (int)map->undoStack.size() - 1; i >= 0 && (int)undo.size() < limit; i--)
				undo.push_back(map->undoStack[i]->str());
			for (int i = (int)map->redoStack.size() - 1; i >= 0 && (int)redo.size() < limit; i--)
				redo.push_back(map->redoStack[i]->str());
			return json{ { "undo", undo }, { "redo", redo }, { "changed", map->changed } };
		};

		commands.add("edit.undo", "Undoes the last change on the active map (by remote commands or by hand), or the last steps. Returns what was undone and the history.",
			{ { "type", "object" }, { "properties", { { "steps", integerArg("How many (default 1)", 1, 1000) } } } },
			[history](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				json undone = json::array();
				for (int i = 0; i < args.value("steps", 1) && !map->undoStack.empty(); i++)
				{
					undone.push_back(map->undoStack.back()->str());
					map->undo(browEdit);
				}
				if (undone.empty())
					throw Error("editor", "nothing to undo");
				json result = history(map, 5);
				result["undone"] = undone;
				return result;
			});

		commands.add("edit.redo", "Redoes what edit_undo undid, one step or more.",
			{ { "type", "object" }, { "properties", { { "steps", integerArg("How many (default 1)", 1, 1000) } } } },
			[history](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				json redone = json::array();
				for (int i = 0; i < args.value("steps", 1) && !map->redoStack.empty(); i++)
				{
					redone.push_back(map->redoStack.back()->str());
					map->redo(browEdit);
				}
				if (redone.empty())
					throw Error("editor", "nothing to redo");
				json result = history(map, 5);
				result["redone"] = redone;
				return result;
			});

		commands.add("edit.history", "The active map's undo and redo steps, newest first, and whether it has unsaved changes.",
			{ { "type", "object" }, { "properties", { { "limit", integerArg("At most this many each (default 20)", 1, 1000) } } } },
			[history](BrowEdit* browEdit, const json& args) { return history(activeMap(browEdit), args.value("limit", 20)); });

		commands.add("map.save", "Saves the active map into the RO folder's data\\ (.rsw, .gnd, .gat), as File > Save, with the editor's backups if they're on. With as: saves under a new name (and the map keeps it); refuses to overwrite an existing file unless overwrite is true. Saving a game map under its own name puts a loose copy in the RO folder that the client uses instead of the GRF's.",
			{ { "type", "object" },
			  { "properties", {
				{ "as", stringArg("New map name, e.g. my_town") },
				{ "overwrite", booleanArg("With as: replace files already there") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				std::string problem = browEdit->config.isValid();
				if (!problem.empty())
					throw Error("editor", "the editor's configuration isn't valid (" + problem + "): set the RO folder first");
				if (args.contains("as"))
				{
					std::string name = util::utf8ToGame(args["as"].get<std::string>());
					if (name.empty() || name.find_first_of("\\/:.") != std::string::npos)
						throw Error("arguments", "args.as: a plain map name, like my_town");
					std::string file = "data\\" + name + ".rsw";
					for (auto other : browEdit->maps)
						if (other != map && other->name == file)
							throw Error("editor", "a map named " + args["as"].get<std::string>() + " is open");
					std::string disk = util::utf8ToPath(browEdit->config.ropath) + file;
					std::replace(disk.begin(), disk.end(), '\\', '/');
					if (!args.value("overwrite", false) && std::filesystem::exists(disk))
						throw Error("editor", file + " already exists in the RO folder (overwrite: true replaces it)");
					map->name = file;
					for (auto& view : browEdit->mapViews)
						if (view.map == map)
							view.viewName = file + view.viewName.substr(view.viewName.find('#'));
					auto rsw = map->rootNode->getComponent<Rsw>();
					rsw->gndFile = name + ".gnd";
					rsw->gatFile = name + ".gat";
				}
				browEdit->saveMap(map);
				std::string base = util::gameToUtf8(map->name.substr(0, map->name.size() - 4));
				return json{ { "saved", { base + ".rsw", base + ".gnd", base + ".gat" } }, { "folder", browEdit->config.ropath } };
			});
	}
}
