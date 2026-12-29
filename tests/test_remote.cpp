// Remote commands: the registry and the message format (docs/RemoteCommands.md).
#include <doctest.h>

#include <browedit/remote/Commands.h>

#include <json.hpp>
#include <string>

using nlohmann::json;

namespace
{
	remote::Commands testCommands()
	{
		remote::Commands commands;
		commands.add("test.echo", "Returns its text.",
			{ { "type", "object" }, { "properties", { { "text", { { "type", "string" } } }, { "times", { { "type", "integer" } } } } }, { "required", { "text" } } },
			[](BrowEdit*, const json& args) { return json{ { "text", args["text"] } }; });
		commands.add("test.fail", "Fails as the editor would.", { { "type", "object" } },
			[](BrowEdit*, const json&) -> json { throw remote::Error("editor", "it broke"); });
		commands.add("test.throws", "Throws something unexpected.", { { "type", "object" } },
			[](BrowEdit*, const json&) -> json { throw std::runtime_error("surprise"); });
		return commands;
	}

	json answer(remote::Commands& commands, const std::string& line)
	{
		return json::parse(commands.handle(nullptr, line));
	}
}

TEST_CASE("a command gets its arguments and answers with its id")
{
	auto commands = testCommands();
	json a = answer(commands, R"({"id": 7, "command": "test.echo", "args": {"text": "hi"}})");
	CHECK(a["id"] == 7);
	CHECK(a["ok"] == true);
	CHECK(a["result"]["text"] == "hi");
}

TEST_CASE("errors say which layer they come from")
{
	auto commands = testCommands();
	auto error = [&](const std::string& line) { json a = answer(commands, line); CHECK(a["ok"] == false); return a["error"]; };

	CHECK(error("not json")["layer"] == "protocol");
	CHECK(error(R"([1, 2])")["layer"] == "protocol");
	CHECK(error(R"({"id": 1})")["layer"] == "protocol");                                  // no command
	CHECK(error(R"({"id": 1, "command": "no.such"})")["layer"] == "protocol");
	CHECK(error(R"({"id": 1, "command": "test.echo", "args": {}})")["layer"] == "arguments"); // text is required
	CHECK(error(R"({"id": 1, "command": "test.echo", "args": {"text": 3}})")["layer"] == "arguments");
	CHECK(error(R"({"id": 1, "command": "test.echo", "args": {"text": "a", "times": 1.5}})")["layer"] == "arguments");
	CHECK(error(R"({"id": 1, "command": "test.echo", "args": {"text": "a", "extra": 1}})")["layer"] == "arguments");
	CHECK(error(R"({"id": 1, "command": "test.echo", "args": "text"})")["layer"] == "arguments");
	CHECK(error(R"({"id": 1, "command": "test.fail"})")["layer"] == "editor");
	CHECK(error(R"({"id": 1, "command": "test.fail"})")["message"] == "it broke");
	CHECK(error(R"({"id": 1, "command": "test.throws"})")["layer"] == "editor");

	// The id comes back even with an error, when there is one.
	CHECK(answer(commands, R"({"id": "x", "command": "no.such"})")["id"] == "x");
}

TEST_CASE("a free-form object argument takes any keys; the command checks them")
{
	remote::Commands commands;
	commands.add("test.set", "Sets things.",
		{ { "type", "object" }, { "properties", { { "values", { { "type", "object" }, { "additionalProperties", true } } } } } },
		[](BrowEdit*, const json& args) { return json{ { "count", args["values"].size() } }; });
	json a = answer(commands, R"({"id": 1, "command": "test.set", "args": {"values": {"range": 80, "color": {"r": 1}}}})");
	CHECK(a["ok"] == true);
	CHECK(a["result"]["count"] == 2);
	// Unknown keys are still refused outside it.
	CHECK(answer(commands, R"({"id": 1, "command": "test.set", "args": {"values": {}, "other": 1}})")["error"]["layer"] == "arguments");
}

TEST_CASE("arguments may be left out when a command needs none")
{
	auto commands = testCommands();
	CHECK(answer(commands, R"({"id": 1, "command": "test.fail"})")["error"]["layer"] == "editor");
}

TEST_CASE("the editor lists its commands with their descriptions and argument schemas")
{
	auto commands = testCommands();
	commands.addBuiltIns();
	json list = answer(commands, R"({"id": 1, "command": "commands.list"})")["result"]["commands"];
	REQUIRE(list.is_array());
	bool found = false;
	for (const auto& c : list)
		if (c["name"] == "test.echo")
		{
			found = true;
			CHECK(c["description"] == "Returns its text.");
			CHECK(c["args"]["required"][0] == "text");
		}
	CHECK(found);
}

TEST_CASE("ping tells the editor's version and the protocol version")
{
	remote::Commands commands;
	commands.addBuiltIns();
	json result = answer(commands, R"({"id": 1, "command": "editor.ping"})")["result"];
	CHECK(result["protocol"] == remote::protocolVersion);
	CHECK(result["editor"].is_string());
}

TEST_CASE("an answer is a single line")
{
	auto commands = testCommands();
	std::string line = commands.handle(nullptr, R"({"id": 1, "command": "test.echo", "args": {"text": "two\nlines"}})");
	CHECK(line.find('\n') == std::string::npos);
}

#include <browedit/remote/Coordinates.h>

TEST_CASE("cells convert to object positions and back, as the editor's status bar counts them")
{
	using namespace remote::coordinates;
	const int w = 40, h = 30; // ground tiles: 80 x 60 cells

	// The map's centre is object position (0, 0): between cells 39 and 40.
	glm::vec2 centre = objectToCell(glm::vec2(0, 0), w, h);
	CHECK(centre.x == doctest::Approx(39.5));
	CHECK(centre.y == doctest::Approx(29.5));

	// Cell (0, 0)'s centre is 2.5 units in from the corner.
	glm::vec2 corner = cellToObject(glm::vec2(0, 0), w, h);
	CHECK(corner.x == doctest::Approx(-200 + 2.5));
	CHECK(corner.y == doctest::Approx(-150 + 2.5));

	for (glm::vec2 cell : { glm::vec2(0, 0), glm::vec2(12, 57), glm::vec2(79.25f, 0.5f) })
	{
		glm::vec2 back = objectToCell(cellToObject(cell, w, h), w, h);
		CHECK(back.x == doctest::Approx(cell.x));
		CHECK(back.y == doctest::Approx(cell.y));
		glm::vec2 fromWorld = worldToCell(cellToWorld(cell, 7, w, h), w, h);
		CHECK(fromWorld.x == doctest::Approx(cell.x));
		CHECK(fromWorld.y == doctest::Approx(cell.y));
	}
}

TEST_CASE("the editor's world: x as cells, z the other way, matching where objects are drawn")
{
	using namespace remote::coordinates;
	const int w = 40, h = 30;
	glm::vec2 cell(12, 7);
	glm::vec2 object = cellToObject(cell, w, h);
	glm::vec3 world = cellToWorld(cell, 0, w, h);
	// How the editor places an object (MapView.Objectmode.cpp, Lightmapper.cpp).
	CHECK(world.x == doctest::Approx(5 * w + object.x));
	CHECK(world.z == doctest::Approx(5 * h + 10 - object.y));

	// The cell's world square, as GatRenderer draws it: x from 5x, z from 5 * rows - 5y + 5.
	CHECK(world.x == doctest::Approx(5 * cell.x + 2.5));
	CHECK(world.z == doctest::Approx(5 * (2 * h) - 5 * cell.y + 7.5));
}

TEST_CASE("run calls a command by name, checking its arguments as handle does")
{
	remote::Commands commands = testCommands();
	CHECK(commands.run(nullptr, "test.echo", { { "text", "hi" } })["text"] == "hi");
	try { commands.run(nullptr, "test.echo", json::object()); FAIL("missing argument accepted"); }
	catch (const remote::Error& e) { CHECK(e.layer == "arguments"); }
	try { commands.run(nullptr, "test.nothing", json::object()); FAIL("unknown command accepted"); }
	catch (const remote::Error& e) { CHECK(e.layer == "protocol"); }
	try { commands.run(nullptr, "test.fail", json::object()); FAIL("failure not thrown"); }
	catch (const remote::Error& e) { CHECK(e.layer == "editor"); }
}
