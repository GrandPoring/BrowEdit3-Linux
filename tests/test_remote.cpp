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
