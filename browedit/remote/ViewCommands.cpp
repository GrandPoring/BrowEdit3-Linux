// Remote commands for the active map view: the camera, pictures (one, or many as a
// contact sheet), the selection the person at the editor sees, and what's in view.
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Cinematic.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/actions/SelectAction.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsm.h>
#include <browedit/components/Rsw.h>
#include <browedit/gl/FBO.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <functional>

using nlohmann::json;

extern float timeSelected;

namespace remote
{
	namespace
	{
		float round2(float f) { return std::round(f * 100) / 100; }

		Gnd* groundOf(MapView* view)
		{
			auto gnd = view->map->rootNode->getComponent<Gnd>();
			if (!gnd)
				throw Error("editor", "the map has no ground");
			return gnd;
		}

		// The view's own switches for one picture, put back when it goes.
		class Switches
		{
			MapView* view;
			bool viewGat, viewGatGat, viewModels, viewLights, viewSounds, viewEffectIcons, viewSelectionOutline, viewFog;
			float gatOpacity;
		public:
			Switches(MapView* v, const json& args)
				: view(v), viewGat(v->viewGat), viewGatGat(v->viewGatGat), viewModels(v->viewModels), viewLights(v->viewLights),
				  viewSounds(v->viewSounds), viewEffectIcons(v->viewEffectIcons), viewSelectionOutline(v->viewSelectionOutline),
				  viewFog(v->viewFog), gatOpacity(v->gatOpacity)
			{
				bool walk = args.value("walk", false), icons = args.value("icons", false);
				v->viewGat = v->viewGatGat = walk;
				if (walk)
					v->gatOpacity = 0.6f;
				v->viewModels = args.value("models", true);
				v->viewLights = v->viewSounds = v->viewEffectIcons = icons;
				v->viewSelectionOutline = args.value("selection", false);
				v->viewFog = args.value("fog", false);
			}
			~Switches()
			{
				view->viewGat = viewGat;
				view->viewGatGat = viewGatGat;
				view->viewModels = viewModels;
				view->viewLights = viewLights;
				view->viewSounds = viewSounds;
				view->viewEffectIcons = viewEffectIcons;
				view->viewSelectionOutline = viewSelectionOutline;
				view->viewFog = viewFog;
				view->gatOpacity = gatOpacity;
			}
		};

		// The view's framebuffer, at this size for one render; the next frame sizes it back
		// to its window.
		void renderAt(BrowEdit* browEdit, MapView* view, int width, int height)
		{
			view->fbo->resize(width, height);
			view->outlineFbo->resize(width, height);
			view->render(browEdit);
		}

		// The editor's camera, kept and put back (pictures from many places).
		struct Camera
		{
			glm::vec3 center;
			float distance;
			glm::vec2 rot;
			bool ortho, play;
			float time;
			explicit Camera(MapView* v) : center(v->cameraCenter), distance(v->cameraDistance), rot(v->cameraRot), ortho(v->ortho), play(v->cinematicPlay), time(timeSelected) {}
			void restore(MapView* v) const
			{
				v->cameraCenter = center;
				v->cameraDistance = distance;
				v->cameraRot = rot;
				v->ortho = ortho;
				v->cinematicPlay = play;
				timeSelected = time;
			}
		};

		json cellArg(const std::string& what)
		{
			return { { "type", "object" }, { "required", { "x", "y" } },
				{ "properties", { { "x", numberArg("Cell x") }, { "y", numberArg("Cell y") }, { "height", numberArg("Height, up positive (default: the ground there)") } } },
				{ "description", what } };
		}

		json lookAtProperties()
		{
			return {
				{ "x", numberArg("Cell x") }, { "y", numberArg("Cell y") },
				{ "object", integerArg("Or an object id from objects.list", 0, 10000000) },
				{ "distance", { { "type", "number" }, { "minimum", 10 }, { "maximum", 100000 }, { "description", "From the camera to the point, world units (a cell is 5)" } } },
				{ "pitch", { { "type", "number" }, { "minimum", 0 }, { "maximum", 90 }, { "description", "Degrees down from level; 90 is straight down" } } },
				{ "yaw", numberArg("Degrees around the vertical; 0 looks along the map's y axis") },
				{ "top_down", booleanArg("Orthographic, from straight above") } };
		}

		glm::vec3 worldOf(MapView* view, const json& cell)
		{
			auto gnd = groundOf(view);
			float x = cell["x"], y = cell["y"];
			float height = cell.contains("height") ? cell["height"].get<float>() : groundHeight(view->map, x, y);
			return coordinates::cellToWorld(glm::vec2(x, y), height, gnd->width, gnd->height);
		}

		int triangles(const Rsm::Mesh* mesh)
		{
			if (!mesh)
				return 0;
			int n = (int)mesh->faces.size();
			for (auto c : mesh->children)
				n += triangles(c);
			return n;
		}

		// Whether a box is at least partly inside the view (clip space: every corner
		// outside the same side means it isn't).
		bool inView(const glm::mat4& viewProjection, const glm::vec3& min, const glm::vec3& max)
		{
			int outside[6] = { 0, 0, 0, 0, 0, 0 };
			for (int i = 0; i < 8; i++)
			{
				glm::vec4 p = viewProjection * glm::vec4(i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1);
				if (p.x < -p.w) outside[0]++;
				if (p.x > p.w) outside[1]++;
				if (p.y < -p.w) outside[2]++;
				if (p.y > p.w) outside[3]++;
				if (p.z < -p.w) outside[4]++;
				if (p.z > p.w) outside[5]++;
			}
			for (int side : outside)
				if (side == 8)
					return false;
			return true;
		}
	}

	json cameraJson(MapView* view)
	{
		auto gnd = view->map->rootNode->getComponent<Gnd>();
		glm::vec2 cell = gnd ? coordinates::worldToCell(view->cameraCenter, gnd->width, gnd->height) : glm::vec2(0);
		return {
			{ "x", round2(cell.x) }, { "y", round2(cell.y) }, { "height", round2(view->cameraCenter.y) },
			{ "distance", round2(view->cameraDistance) },
			{ "pitch", round2(view->cameraRot.x) }, { "yaw", round2(view->cameraRot.y) },
			{ "top_down", view->ortho },
		};
	}

	json pictureProperties()
	{
		return {
			{ "width", integerArg("Pixels (default 1024)", 64, 4096) },
			{ "height", integerArg("Pixels (default 768)", 64, 4096) },
			{ "format", { { "type", "string" }, { "enum", { "jpeg", "png" } }, { "description", "jpeg (default) or png" } } },
			{ "quality", integerArg("JPEG quality (default 85)", 1, 100) },
			{ "walk", booleanArg("Draw walkability over the map (default false)") },
			{ "models", booleanArg("Draw models (default true)") },
			{ "icons", booleanArg("Draw light, sound and effect icons (default false)") },
			{ "selection", booleanArg("Draw the selection's red outline (default false)") },
			{ "fog", booleanArg("Draw the map's fog, as the game does (default false)") },
			{ "effects_frames", integerArg("Let the map's effects run this many frames first (60 a second, default 0), so torches are lit and smoke is rising; slow maps take longer", 0, 600) },
		};
	}

	// The map's effects step a frame each time they're drawn, at most every 1/60 s: draw
	// that many frames before the picture.
	void runEffects(BrowEdit* browEdit, MapView* view, const json& args, int width, int height)
	{
		int frames = args.value("effects_frames", 0);
		auto next = std::chrono::steady_clock::now();
		for (int i = 0; i < frames; i++)
		{
			next += std::chrono::microseconds(16667);
			renderAt(browEdit, view, width, height);
			std::this_thread::sleep_until(next);
		}
	}

	json picture(BrowEdit* browEdit, MapView* view, const json& args)
	{
		groundOf(view);
		int width = args.value("width", 1024), height = args.value("height", 768);
		std::string format = args.value("format", std::string("jpeg"));
		{
			Switches switches(view, args);
			runEffects(browEdit, view, args, width, height);
			renderAt(browEdit, view, width, height);
		}
		int length = 0;
		char* data = format == "png" ? view->fbo->saveToMemoryPng(length) : view->fbo->saveToMemoryJpeg(args.value("quality", 85), length);
		if (!data || length <= 0)
			throw Error("editor", "the picture couldn't be encoded");
		std::string encoded = base64((const unsigned char*)data, length);
		delete[] data;
		return json{ { "format", format }, { "width", width }, { "height", height }, { "data", encoded } };
	}

	std::vector<unsigned char> pictureRgb(BrowEdit* browEdit, MapView* view, const json& args, int width, int height)
	{
		groundOf(view);
		{
			Switches switches(view, args);
			runEffects(browEdit, view, args, width, height);
			renderAt(browEdit, view, width, height);
		}
		char* data = view->fbo->saveToMemoryRaw();
		std::vector<unsigned char> rgb((unsigned char*)data, (unsigned char*)data + width * height * 3);
		delete[] data;
		return rgb;
	}

	void lookAt(MapView* view, const json& args)
	{
		Map* map = view->map;
		auto gnd = groundOf(view);
		if (args.contains("object") && (args.contains("x") || args.contains("y")))
			throw Error("arguments", "args: give x and y, or object");
		if (args.contains("x") != args.contains("y"))
			throw Error("arguments", "args: give both x and y");
		if (args.contains("object"))
		{
			json position = objectSummary(map, findObject(map, args["object"].get<int>()))["position"];
			view->cameraCenter = coordinates::cellToWorld(glm::vec2(position["x"].get<float>(), position["y"].get<float>()), position["height"].get<float>(), gnd->width, gnd->height);
		}
		else if (args.contains("x"))
		{
			glm::vec2 cell(args["x"].get<float>(), args["y"].get<float>());
			view->cameraCenter = coordinates::cellToWorld(cell, groundHeight(map, cell.x, cell.y), gnd->width, gnd->height);
		}
		if (args.contains("distance"))
			view->cameraDistance = args["distance"];
		if (args.contains("pitch"))
			view->cameraRot.x = args["pitch"];
		if (args.contains("yaw"))
			view->cameraRot.y = args["yaw"];
		if (args.contains("top_down"))
		{
			view->ortho = args["top_down"];
			if (view->ortho)
				view->cameraRot = glm::vec2(90, 0);
		}
		view->cameraAnimating = false;
	}

	void lookFrom(MapView* view, const json& args)
	{
		glm::vec3 eye = worldOf(view, args["from"]);
		glm::vec3 target = worldOf(view, args["toward"]);
		float distance = glm::distance(eye, target);
		if (distance < 1)
			throw Error("arguments", "args: from and toward are the same place");
		auto orbit = cinematic::orbitFrom(eye, target - eye, distance);
		if (orbit.pitch < -89 || orbit.pitch > 90)
			throw Error("arguments", "args: straight up can't be shown (pitch from -89 to 90)");
		view->cameraCenter = orbit.center;
		view->cameraDistance = distance;
		view->cameraRot = glm::vec2(orbit.pitch, orbit.yaw);
		view->ortho = false;
		view->cameraAnimating = false;
	}

	void addViewCommands(Commands& commands)
	{
		commands.add("view.get", "Where the active view's camera looks: the cell at the centre of the view (x, y, height), its distance, pitch (0 level to 90 straight down) and yaw in degrees, and whether it's a top-down (orthographic) view.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&) { return cameraJson(activeView(browEdit)); });

		commands.add("view.look_at", "Points the active view's camera at a cell or an object. Unset values stay as they are. top_down: an orthographic view from straight above, where distance is the width of ground shown, in world units (5 per cell).",
			{ { "type", "object" }, { "properties", lookAtProperties() } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				lookAt(view, args);
				return cameraJson(view);
			});

		json lookFromProperties = { { "from", cellArg("Where the camera is") }, { "toward", cellArg("What it looks at") } };
		commands.add("view.look_from", "Puts the active view's camera at a place, looking toward another: pictures from the ground (along a road, at a fence, under a tree), where view.look_at's orbit would end up inside models. Heights default to the ground's; it may look up. The editor's camera then orbits the toward point.",
			{ { "type", "object" }, { "required", { "from", "toward" } }, { "properties", lookFromProperties } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				lookFrom(view, args);
				return cameraJson(view);
			});

		commands.add("view.screenshot", "A picture of the active view, as the camera sees it (view.look_at moves it), without the editor's gadgets or the selection's outline. walk: true draws walkability over it as Gat mode does (green walkable, red blocked, blue water); models: false leaves models out; icons: true shows light, sound and effect icons; selection: true draws the selection's outline; fog: true draws the map's fog as the game does. Returns the image as base64 with its format; JPEG by default, which is much smaller.",
			{ { "type", "object" }, { "properties", pictureProperties() } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				json result = picture(browEdit, view, args);
				result["camera"] = cameraJson(view);
				return result;
			});

		json viewItem = { { "type", "object" }, { "properties", lookAtProperties() } };
		viewItem["properties"]["from"] = cellArg("view.look_from's from (with toward)");
		viewItem["properties"]["toward"] = cellArg("view.look_from's toward");
		viewItem["properties"]["time"] = numberArg("Or the cinematic shot's camera at this time");
		viewItem["properties"]["label"] = stringArg("A name for this view, given back in the answer");
		json sheetProperties = pictureProperties();
		sheetProperties.erase("width");
		sheetProperties.erase("height");
		sheetProperties.erase("quality");
		sheetProperties["views"] = { { "type", "array" }, { "items", viewItem }, { "description", "1 to 36 views: each as view.look_at's arguments, from and toward as view.look_from's, or a time of the cinematic shot" } };
		sheetProperties["size"] = integerArg("Pixels wide a picture (default 384; 3:4 tall)", 64, 1024);
		sheetProperties["columns"] = integerArg("Pictures a row (default: up to 4)", 1, 8);
		commands.add("view.screenshots", "Several pictures in one image (a contact sheet), read left to right, top to bottom in the order given: a review from many angles in one call. Each view is view.look_at's arguments (unset ones as the camera is), from and toward as view.look_from's, or time for the cinematic camera. The same switches as view.screenshot, for all of them. The editor's camera is put back after.",
			{ { "type", "object" }, { "required", { "views" } }, { "properties", sheetProperties } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				auto rsw = view->map->rootNode->getComponent<Rsw>();
				const json& views = args["views"];
				if (views.empty() || views.size() > 36)
					throw Error("arguments", "args.views: 1 to 36");
				int width = args.value("size", 384);
				width -= width % 4;
				int height = width * 3 / 4;
				int columns = args.value("columns", std::min(4, (int)views.size()));
				Camera saved(view);
				std::vector<std::vector<unsigned char>> cells;
				json items = json::array();
				try
				{
					for (size_t i = 0; i < views.size(); i++)
					{
						const json& v = views[i];
						saved.restore(view);
						json item = { { "index", (int)i }, { "row", (int)i / columns }, { "column", (int)i % columns } };
						if (v.contains("label"))
							item["label"] = v["label"];
						if (v.contains("time"))
						{
							if (!rsw || rsw->cinematicTracks.size() < 2 || rsw->cinematicTracks[0].frames.empty())
								throw Error("editor", "args.views[" + std::to_string(i) + "]: the map has no camera path");
							view->cinematicPlay = true;
							timeSelected = v["time"];
							item["time"] = v["time"];
						}
						else if (v.contains("from") || v.contains("toward"))
						{
							if (!v.contains("from") || !v.contains("toward"))
								throw Error("arguments", "args.views[" + std::to_string(i) + "]: give from and toward");
							view->cinematicPlay = false;
							lookFrom(view, v);
							item["camera"] = cameraJson(view);
						}
						else
						{
							view->cinematicPlay = false;
							json at = v;
							at.erase("label");
							lookAt(view, at);
							item["camera"] = cameraJson(view);
						}
						cells.push_back(pictureRgb(browEdit, view, args, width, height));
						items.push_back(item);
					}
				}
				catch (...)
				{
					saved.restore(view);
					throw;
				}
				saved.restore(view);
				bool png = args.value("format", std::string("jpeg")) == "png";
				int sheetWidth = 0, sheetHeight = 0;
				std::string data = contactSheet(cells, width, height, columns, png, sheetWidth, sheetHeight);
				return json{ { "format", png ? "png" : "jpeg" }, { "width", sheetWidth }, { "height", sheetHeight }, { "columns", columns },
					{ "picture", { { "width", width }, { "height", height } } }, { "items", items },
					{ "data", base64((const unsigned char*)data.data(), data.size()) } };
			});

		commands.add("view.select", "Selects objects in the editor, as clicking them does, so the person at it sees which ones are meant (an undo step, as in the editor). ids: [] clears the selection.",
			{ { "type", "object" }, { "required", { "ids" } },
			  { "properties", { { "ids", { { "type", "array" }, { "items", { { "type", "integer" } } }, { "description", "Object ids from objects.list" } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				std::vector<Node*> nodes;
				json ids = json::array();
				for (int id : args["ids"].get<std::vector<int>>())
				{
					nodes.push_back(findObject(map, id).node);
					ids.push_back(id);
				}
				map->doAction(new SelectAction(map, nodes, false, false), browEdit);
				return json{ { "selected", ids } };
			});

		commands.add("view.stats", "What the active view's camera sees, to find a map's heavy spots: models in view and their triangles (the heaviest ten listed), lights, effects and sounds in view. width and height set the picture's shape (default 1024 x 768).",
			{ { "type", "object" },
			  { "properties", {
				{ "width", integerArg("Pixels (default 1024)", 64, 4096) },
				{ "height", integerArg("Pixels (default 768)", 64, 4096) } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				Map* map = view->map;
				auto gnd = groundOf(view);
				renderAt(browEdit, view, args.value("width", 1024), args.value("height", 768));
				glm::mat4 vp = view->nodeRenderContext.projectionMatrix * view->nodeRenderContext.viewMatrix;
				int models = 0, total = 0, lights = 0, effects = 0, sounds = 0;
				std::vector<std::pair<int, json>> heavy;
				for (const auto& ref : listObjects(map))
				{
					if (auto model = ref.node->getComponent<RswModel>())
					{
						if (!inView(vp, model->aabb.min, model->aabb.max))
							continue;
						auto rsm = ref.node->getComponent<Rsm>();
						int n = rsm && rsm->loaded ? triangles(rsm->rootMesh) : 0;
						models++;
						total += n;
						heavy.push_back({ n, { { "id", ref.id }, { "model", model->fileName }, { "triangles", n } } });
						continue;
					}
					glm::vec2 cell = coordinates::objectToCell(glm::vec2(ref.object->position.x, ref.object->position.z), gnd->width, gnd->height);
					glm::vec3 p = coordinates::cellToWorld(cell, coordinates::objectHeight(ref.object->position.y), gnd->width, gnd->height);
					if (!inView(vp, p, p))
						continue;
					if (ref.node->getComponent<RswLight>())
						lights++;
					else if (ref.node->getComponent<RswEffect>())
						effects++;
					else if (ref.node->getComponent<RswSound>())
						sounds++;
				}
				std::stable_sort(heavy.begin(), heavy.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
				json heaviest = json::array();
				for (size_t i = 0; i < heavy.size() && i < 10; i++)
					heaviest.push_back(heavy[i].second);
				return json{ { "models", models }, { "triangles", total }, { "lights", lights }, { "effects", effects }, { "sounds", sounds },
					{ "heaviest", heaviest }, { "camera", cameraJson(view) } };
			});
	}
}
