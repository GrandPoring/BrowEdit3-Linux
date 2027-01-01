#pragma once
// What the remote commands share: finding the active map and view, objects and their ids,
// and describing them in cells (Coordinates.h). Main thread only.
#include "Commands.h"

#include <string>
#include <vector>

class BrowEdit;
class Map;
class MapView;
class Node;
class RswObject;
class GroupAction;
class LubEffect;

namespace remote
{
	void addMapCommands(Commands& commands);
	void addObjectCommands(Commands& commands);
	void addResourceCommands(Commands& commands);
	void addEffectCommands(Commands& commands);

	// An emitter's settings (objects.add_effect's emitter), on a LubEffect; with a group, as undo steps.
	void setEmitter(GroupAction* group, Node* node, LubEffect* e, const nlohmann::json& settings);
	void addViewCommands(Commands& commands);
	void addEditCommands(Commands& commands);
	void addGroundCommands(Commands& commands);
	void addPreviewCommands(Commands& commands);
	void addCopyCommands(Commands& commands);
	void addCinematicCommands(Commands& commands);

	// Pictures: the switches every picture command takes (width, height, format, quality,
	// walk, models, icons, selection, fog) as schema properties, and a picture of the view
	// as its camera is now, with them. The view's own switches are put back after.
	nlohmann::json pictureProperties();
	nlohmann::json picture(BrowEdit* browEdit, MapView* view, const nlohmann::json& args);
	nlohmann::json cameraJson(MapView* view);
	// The view's picture as RGB bytes, top row first, with the same switches.
	std::vector<unsigned char> pictureRgb(BrowEdit* browEdit, MapView* view, const nlohmann::json& args, int width, int height);
	// Pictures (RGB, cellWidth x cellHeight each) in a grid, read left to right, top to
	// bottom, as JPEG or PNG bytes.
	std::string contactSheet(const std::vector<std::vector<unsigned char>>& cells, int cellWidth, int cellHeight, int columns, bool png, int& width, int& height);
	// Aims the view's camera as view.look_at and view.look_from do (throws Error).
	void lookAt(MapView* view, const nlohmann::json& args);
	void lookFrom(MapView* view, const nlohmann::json& args);

	Map* activeMap(BrowEdit* browEdit);
	MapView* activeView(BrowEdit* browEdit);
	nlohmann::json mapInfo(Map* map);

	// The map's objects in .rsw order; an object's id is its place in this list. Ids stay
	// the same until objects are added or removed.
	struct ObjectRef
	{
		int id = 0;
		Node* node = nullptr;
		RswObject* object = nullptr;
	};
	std::vector<ObjectRef> listObjects(Map* map);
	ObjectRef findObject(Map* map, int id); // throws Error("editor") if there's none
	// By name: the whole group\name, or a name alone if only one object has it. Names stay
	// when other objects are added or removed; ids don't. Throws Error("editor").
	ObjectRef findObject(Map* map, const std::string& name);
	std::string objectType(Node* node);      // model, light, sound, effect
	nlohmann::json objectSummary(Map* map, const ObjectRef& ref);
	nlohmann::json objectDetails(Map* map, const ObjectRef& ref);
	std::string groupOf(Node* node); // the object's group (folder) in the tree, "" at the top
	Map* openMap(BrowEdit* browEdit, const std::string& name); // an open map by name; throws Error("editor") if it isn't

	// A placed model's box, in the same cell coordinates as positions (a cell's centre is
	// a whole number, so a model just covering cells 10 to 12 spans 9.5 to 12.5) and
	// heights (up positive). False for anything but a loaded model.
	struct ModelBox
	{
		float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
		float bottom = 0, top = 0;
	};
	bool modelBox(Map* map, Node* node, ModelBox& box);

	// Runs fn, then makes every undo step it added into one, labelled label. If fn throws,
	// its steps are undone first: all or nothing.
	nlohmann::json asOneStep(BrowEdit* browEdit, Map* map, const std::string& label, const std::function<nlohmann::json()>& fn);
	nlohmann::json boxJson(const ModelBox& box);

	// The ground's height (up positive) at a cell, from the walkability data; 0 outside.
	float groundHeight(Map* map, float cellX, float cellY);

	// JSON Schema pieces.
	nlohmann::json integerArg(const std::string& description, int minimum, int maximum);
	nlohmann::json numberArg(const std::string& description);
	nlohmann::json stringArg(const std::string& description);
	nlohmann::json booleanArg(const std::string& description);

	std::string base64(const unsigned char* data, size_t size);
}
