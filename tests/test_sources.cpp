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

// Shaders say "#version 420" (or 330) without "compatibility", which means the core
// profile. Windows drivers forgive old names in it; Mesa on Linux doesn't.
TEST_CASE("shaders use nothing the GLSL core profile removed or reserves")
{
	// texture2D() and friends became texture(); a variable called "texture" would hide it.
	const std::regex removed(R"(\b(texture[123]D(Lod|Proj)?|textureCube|shadow[12]D|gl_FragColor|gl_FragData)\b|^\s*(varying|attribute)\b|\bvec[234]\s+texture\b)");
	// Names GLSL reserves for later use.
	const std::regex reserved(R"(\b(input|output|sample|filter|common|partition|active)\b)");
	std::vector<std::string> found;
	for (const auto& entry : std::filesystem::directory_iterator(source_dir / "data" / "shaders"))
	{
		std::ifstream file(entry.path());
		std::string line;
		for (int number = 1; std::getline(file, line); number++)
		{
			auto code = line.substr(0, line.find("//"));
			if (std::regex_search(code, removed) || std::regex_search(code, reserved))
				found.push_back(entry.path().filename().string() + ":" + std::to_string(number) + ": " + code);
		}
	}
	for (const auto& where : found)
		MESSAGE(where);
	CHECK(found.empty());
}

// A pointer member with no default starts as garbage unless every constructor sets it.
// MSVC's heap often hands out zeroed memory, which hid this on Windows; on Linux it
// crashed the editor (GndRenderer, NodeRenderContext). Give every one "= nullptr".
TEST_CASE("pointer members in the editor's headers start as nullptr")
{
	const std::regex member(R"(^\s+(const\s+)?[\w:]+(<[^;()]*>)?\s*\*\s*(\w+)\s*;\s*(//.*)?$)");
	const std::regex skip(R"(\(|\btypedef\b|\breturn\b|\bextern\b|\bstatic\b|\bfriend\b|\busing\b)");
	std::vector<std::string> found;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(source_dir / "browedit"))
	{
		if (entry.path().extension() != ".h")
			continue;
		std::ifstream file(entry.path(), std::ios::binary);
		std::string line;
		for (int number = 1; std::getline(file, line); number++)
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (!std::regex_search(line, skip) && std::regex_match(line, member))
				found.push_back(std::filesystem::relative(entry.path(), source_dir).string() + ":" + std::to_string(number));
		}
	}
	for (const auto& where : found)
		MESSAGE(where);
	CHECK(found.empty());
}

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

// MSVC's /sdl rejects getenv as deprecated, which broke the Windows build once. Code
// shared with Windows asks platform::environment; only the Linux platform files call it.
TEST_CASE("editor code reads the environment through platform::environment")
{
	const std::regex call(R"(\bgetenv\s*\()");
	std::vector<std::string> found;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(source_dir / "browedit"))
	{
		const auto ext = entry.path().extension();
		const std::string name = entry.path().filename().string();
		if ((ext != ".cpp" && ext != ".h") || name.ends_with("_linux.cpp"))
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

// A bare abs() is the C library's integer one on Linux, even for a float (MSVC picks the
// float overload): -0.5 becomes 0. std::abs picks by type everywhere.
TEST_CASE("editor code calls std::abs, not the C abs")
{
	const std::regex call(R"((^|[^\w:.])abs\s*\()");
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
