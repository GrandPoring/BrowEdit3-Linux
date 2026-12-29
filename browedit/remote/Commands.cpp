#include "Commands.h"

using nlohmann::json;

namespace remote
{
	void Commands::add(const std::string& name, const std::string& description, const json& argsSchema, Handler handler)
	{
		commands[name] = Command{ description, argsSchema, std::move(handler) };
	}

	void Commands::addBuiltIns()
	{
		add("editor.ping", "Checks the editor is there. Returns the protocol version (clients should refuse versions they don't know) and the editor's version.",
			{ { "type", "object" } },
			[](BrowEdit*, const json&) { return json{ { "protocol", protocolVersion }, { "editor", editorVersion } }; });

		add("commands.list", "Lists every command with its description and the JSON Schema of its arguments.",
			{ { "type", "object" } },
			[this](BrowEdit*, const json&)
			{
				json list = json::array();
				for (const auto& [name, command] : commands)
					list.push_back({ { "name", name }, { "description", command.description }, { "args", command.args } });
				return json{ { "commands", list } };
			});
	}

	std::string Commands::handle(BrowEdit* browEdit, const std::string& line) const
	{
		json answer = { { "id", nullptr } };
		try
		{
			json request;
			try { request = json::parse(line); }
			catch (const json::exception&) { throw Error("protocol", "not valid JSON"); }
			if (!request.is_object())
				throw Error("protocol", "a request is a JSON object");
			if (request.contains("id"))
				answer["id"] = request["id"];
			if (!request.contains("command") || !request["command"].is_string())
				throw Error("protocol", "no \"command\" (a string)");

			json result = run(browEdit, request["command"], request.contains("args") ? request["args"] : json::object());
			answer["ok"] = true;
			answer["result"] = result.is_null() ? json::object() : result;
		}
		catch (const Error& e)
		{
			answer["ok"] = false;
			answer["error"] = { { "layer", e.layer }, { "message", e.what() } };
		}
		// dump() without indentation escapes newlines inside strings: one line.
		return answer.dump(-1, ' ', false, json::error_handler_t::replace);
	}

	json Commands::run(BrowEdit* browEdit, const std::string& name, const json& args) const
	{
		auto it = commands.find(name);
		if (it == commands.end())
			throw Error("protocol", "unknown command \"" + name + "\" (commands.list lists them)");
		validate(args, it->second.args);
		try { return it->second.handler(browEdit, args); }
		catch (const Error&) { throw; }
		catch (const std::exception& e) { throw Error("editor", e.what()); }
		catch (const char* e) { throw Error("editor", e); }
		catch (...) { throw Error("editor", "the command failed"); }
	}

	void validate(const json& value, const json& schema, const std::string& where)
	{
		auto fail = [&](const std::string& message) { throw Error("arguments", where + ": " + message); };

		if (schema.contains("type"))
		{
			std::string type = schema["type"];
			bool ok =
				type == "object" ? value.is_object() :
				type == "array" ? value.is_array() :
				type == "string" ? value.is_string() :
				type == "boolean" ? value.is_boolean() :
				type == "integer" ? value.is_number_integer() :
				type == "number" ? value.is_number() :
				true;
			if (!ok)
				fail("should be " + std::string(type == "integer" || type == "object" || type == "array" ? "an " : "a ") + type);
		}
		if (schema.contains("enum"))
		{
			bool found = false;
			for (const auto& option : schema["enum"])
				found = found || option == value;
			if (!found)
				fail("should be one of " + schema["enum"].dump());
		}
		if (value.is_number())
		{
			if (schema.contains("minimum") && value.get<double>() < schema["minimum"].get<double>())
				fail("should be at least " + schema["minimum"].dump());
			if (schema.contains("maximum") && value.get<double>() > schema["maximum"].get<double>())
				fail("should be at most " + schema["maximum"].dump());
		}
		if (value.is_object())
		{
			json properties = schema.value("properties", json::object());
			for (const auto& required : schema.value("required", json::array()))
				if (!value.contains(required.get<std::string>()))
					fail("\"" + required.get<std::string>() + "\" is required");
			for (const auto& [key, item] : value.items())
			{
				if (properties.contains(key))
					validate(item, properties[key], where + "." + key);
				else if (!schema.value("additionalProperties", false))
					fail("unknown argument \"" + key + "\"");
			}
		}
		if (value.is_array() && schema.contains("items"))
			for (size_t i = 0; i < value.size(); i++)
				validate(value[i], schema["items"], where + "[" + std::to_string(i) + "]");
	}
}
