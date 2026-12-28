// Checks on the editor's source files themselves.
#include <doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static const std::filesystem::path source_dir = BROWEDIT_SOURCE_DIR;

// GCC and clang treat "backslash, spaces, newline" as a line continuation; MSVC doesn't.
// In a comment like "else // \ " that silently comments out the next line on Linux.
TEST_CASE("no line ends with a backslash followed by spaces")
{
	std::vector<std::string> found;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(source_dir / "browedit"))
	{
		const auto ext = entry.path().extension();
		if (ext != ".cpp" && ext != ".h" && ext != ".hpp")
			continue;
		std::ifstream file(entry.path(), std::ios::binary);
		std::string line;
		for (int number = 1; std::getline(file, line); number++)
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			const auto last = line.find_last_not_of(" \t");
			if (last != std::string::npos && last + 1 < line.size() && line[last] == '\\')
				found.push_back(std::filesystem::relative(entry.path(), source_dir).string() + ":" + std::to_string(number));
		}
	}
	for (const auto& where : found)
		MESSAGE(where);
	CHECK(found.empty());
}

#include <regex>

// grflib's grfsupport.h turns snprintf into _snprintf on Windows, which MSVC's /sdl
// rejects as deprecated. Editor code formats with std::format instead.
TEST_CASE("editor code doesn't call snprintf")
{
	const std::regex call(R"(\bsnprintf\s*\()");
	std::vector<std::string> found;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(source_dir / "browedit"))
	{
		const auto ext = entry.path().extension();
		if (ext != ".cpp" && ext != ".h")
			continue;
		std::ifstream file(entry.path(), std::ios::binary);
		std::string line;
		for (int number = 1; std::getline(file, line); number++)
			if (std::regex_search(line.substr(0, line.find("//")), call))
				found.push_back(std::filesystem::relative(entry.path(), source_dir).string() + ":" + std::to_string(number));
	}
	for (const auto& where : found)
		MESSAGE(where);
	CHECK(found.empty());
}
