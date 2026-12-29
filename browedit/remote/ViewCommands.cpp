// Remote commands for the active map view: the camera and screenshots.
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/components/Gnd.h>
#include <browedit/gl/FBO.h>

#include <glm/glm.hpp>

using nlohmann::json;

namespace remote
{
	json cameraJson(MapView* view)
	{
			auto gnd = view->map->rootNode->getComponent<Gnd>();
			glm::vec2 cell = gnd ? coordinates::worldToCell(view->cameraCenter, gnd->width, gnd->height) : glm::vec2(0);
			auto round2 = [](float f) { return std::round(f * 100) / 100; };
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
		};
	}

	json picture(BrowEdit* browEdit, MapView* view, const json& args)
	{
		if (!view->map->rootNode->getComponent<Gnd>())
			throw Error("editor", "the map has no ground to draw");
		int width = args.value("width", 1024), height = args.value("height", 768);
		std::string format = args.value("format", std::string("jpeg"));

		// The view's own switches for this one picture, put back after it.
		struct Switches
		{
			bool viewGat, viewGatGat, viewModels, viewLights, viewSounds, viewEffectIcons, viewSelectionOutline, viewFog;
			float gatOpacity;
		} saved = { view->viewGat, view->viewGatGat, view->viewModels, view->viewLights, view->viewSounds, view->viewEffectIcons,
			view->viewSelectionOutline, view->viewFog, view->gatOpacity };
		bool walk = args.value("walk", false), icons = args.value("icons", false);
		view->viewGat = view->viewGatGat = walk;
		if (walk)
			view->gatOpacity = 0.6f;
		view->viewModels = args.value("models", true);
		view->viewLights = view->viewSounds = view->viewEffectIcons = icons;
		view->viewSelectionOutline = args.value("selection", false);
		view->viewFog = args.value("fog", false);

		// The view's own framebuffer, at this size for one render; the next frame sizes
		// it back to its window.
		view->fbo->resize(width, height);
		view->outlineFbo->resize(width, height);
		view->render(browEdit);

		view->viewGat = saved.viewGat;
		view->viewGatGat = saved.viewGatGat;
		view->viewModels = saved.viewModels;
		view->viewLights = saved.viewLights;
		view->viewSounds = saved.viewSounds;
		view->viewEffectIcons = saved.viewEffectIcons;
		view->viewSelectionOutline = saved.viewSelectionOutline;
		view->viewFog = saved.viewFog;
		view->gatOpacity = saved.gatOpacity;

		int length = 0;
		char* data = format == "png" ? view->fbo->saveToMemoryPng(length) : view->fbo->saveToMemoryJpeg(args.value("quality", 85), length);
		if (!data || length <= 0)
			throw Error("editor", "the picture couldn't be encoded");
		std::string encoded = base64((const unsigned char*)data, length);
		delete[] data;
		return json{ { "format", format }, { "width", width }, { "height", height }, { "data", encoded } };
	}

	void addViewCommands(Commands& commands)
	{
		commands.add("view.get", "Where the active view's camera looks: the cell at the centre of the view (x, y, height), its distance, pitch (0 level to 90 straight down) and yaw in degrees, and whether it's a top-down (orthographic) view.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&) { return cameraJson(activeView(browEdit)); });

		commands.add("view.look_at", "Points the active view's camera at a cell or an object. Unset values stay as they are. top_down: an orthographic view from straight above, where distance is the width of ground shown, in world units (5 per cell).",
			{ { "type", "object" },
			  { "properties", {
				{ "x", numberArg("Cell x") }, { "y", numberArg("Cell y") },
				{ "object", integerArg("Or an object id from objects.list", 0, 10000000) },
				{ "distance", { { "type", "number" }, { "minimum", 10 }, { "maximum", 100000 }, { "description", "From the camera to the point, world units (a cell is 5)" } } },
				{ "pitch", { { "type", "number" }, { "minimum", 0 }, { "maximum", 90 }, { "description", "Degrees down from level; 90 is straight down" } } },
				{ "yaw", numberArg("Degrees around the vertical; 0 looks along the map's y axis") },
				{ "top_down", booleanArg("Orthographic, from straight above") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				Map* map = view->map;
				auto gnd = map->rootNode->getComponent<Gnd>();
				if (!gnd)
					throw Error("editor", "the map has no ground");
				if (args.contains("object") && (args.contains("x") || args.contains("y")))
					throw Error("arguments", "args: give x and y, or object");
				if (args.contains("x") != args.contains("y"))
					throw Error("arguments", "args: give both x and y");

				if (args.contains("object"))
				{
					json position = objectSummary(map, findObject(map, args["object"]))["position"];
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
	}
}
