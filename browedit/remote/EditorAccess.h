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

namespace remote
{
	void addMapCommands(Commands& commands);
	void addObjectCommands(Commands& commands);
	void addResourceCommands(Commands& commands);
	void addViewCommands(Commands& commands);
	void addEditCommands(Commands& commands);
	void addGroundCommands(Commands& commands);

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
	std::string objectType(Node* node);      // model, light, sound, effect
	nlohmann::json objectSummary(Map* map, const ObjectRef& ref);
	nlohmann::json objectDetails(Map* map, const ObjectRef& ref);

	// The ground's height (up positive) at a cell, from the walkability data; 0 outside.
	float groundHeight(Map* map, float cellX, float cellY);

	// JSON Schema pieces.
	nlohmann::json integerArg(const std::string& description, int minimum, int maximum);
	nlohmann::json numberArg(const std::string& description);
	nlohmann::json stringArg(const std::string& description);
	nlohmann::json booleanArg(const std::string& description);

	std::string base64(const unsigned char* data, size_t size);
}
