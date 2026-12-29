#pragma once
// Remote commands: what other programs can ask a running editor to do
// (docs/RemoteCommands.md, docs/adr/0019-remote-commands.md).
#include <json.hpp>

#include <functional>
#include <map>
#include <stdexcept>
#include <string>

class BrowEdit;

namespace remote
{
	// Raised when commands change or go away; adding commands or optional arguments
	// keeps it.
	constexpr int protocolVersion = 1;
	// The editor's own version, for clients' logs.
	constexpr const char* editorVersion = "BrowEdit3 for Linux 0.5 (in development)";

	// A failed command. layer is "protocol", "arguments" or "editor", so a client can
	// tell where the problem is.
	class Error : public std::runtime_error
	{
	public:
		std::string layer;
		Error(const std::string& layer, const std::string& message) : std::runtime_error(message), layer(layer) {}
	};

	using Handler = std::function<nlohmann::json(BrowEdit*, const nlohmann::json& args)>;

	class Commands
	{
		struct Command
		{
			std::string description;
			nlohmann::json args; // JSON Schema of the arguments object
			Handler handler;
		};
		std::map<std::string, Command> commands;
	public:
		void add(const std::string& name, const std::string& description, const nlohmann::json& argsSchema, Handler handler);
		// editor.ping and commands.list.
		void addBuiltIns();
		// Every command the editor offers.
		void addEditorCommands();

		// Runs one request line, returns one answer line (without the newline). Call on the
		// main thread: handlers change the editor.
		std::string handle(BrowEdit* browEdit, const std::string& line) const;
		// Runs one command by name, as handle does for a request: checks the arguments,
		// calls it, throws Error (with its layer) if it fails.
		nlohmann::json run(BrowEdit* browEdit, const std::string& name, const nlohmann::json& args) const;
	};

	// Checks a value against the subset of JSON Schema commands use: type (object, string,
	// integer, number, boolean, array), properties, required, enum, minimum, maximum,
	// items, additionalProperties. Unknown properties are refused unless additionalProperties
	// is true, to catch misspelt arguments. Throws Error
	// with layer "arguments".
	void validate(const nlohmann::json& value, const nlohmann::json& schema, const std::string& where = "args");
}
