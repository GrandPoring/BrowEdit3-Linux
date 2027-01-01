// Compiled Lua 5.1 effect scripts read as data (docs/Roadmap.md, M18): files compiled with
// luac 5.1 for the tests (tests/data/lub, sources next to them), and every effect script in
// a real GRF when BROWEDIT_TEST_GRF is set.
#include <doctest.h>

#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/LuaBytecode.h>

#include <sol.hpp>

#include <fstream>
#include <iterator>
#include <sstream>

namespace
{
	std::vector<uint8_t> readTestFile(const std::string& name)
	{
		std::ifstream in(std::string(BROWEDIT_TEST_DATA_DIR) + "/lub/" + name, std::ios::binary);
		return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	}
}

TEST_CASE("a compiled effect script reads back as the tables it builds")
{
	for (const char* name : { "effects.lub", "effects_stripped.lub" })
	{
		INFO(name);
		auto bytecode = readTestFile(name);
		REQUIRE(!bytecode.empty());
		std::string source, error;
		REQUIRE_MESSAGE(util::luaBytecodeToSource(bytecode, source, error), error);

		// Loaded by the editor's Lua 5.2, as Rsw::loadLubEffectFile does.
		sol::state lua;
		auto result = lua.safe_script(source, sol::script_pass_on_error);
		REQUIRE_MESSAGE(result.valid(), source);
		CHECK(lua.get<int>("_testmap_effect_version") == 2);
		sol::table emitters = lua["_testmap_emitterInfo"];
		sol::table first = emitters[1];
		CHECK(first["pos"][3].get<double>() == 100.25);
		CHECK(first["pos"][1].get<double>() == -12.5);
		CHECK(first["color"][2].get<double>() == 0.75);
		CHECK(first["texture"].get<std::string>() == "effect\\smoke2.bmp");
		CHECK(first["srcmode"].get<int>() == 10);
		CHECK(first["billboard_off"].get<bool>() == false);
		sol::table second = emitters[2];
		CHECK(second["speed"].get<double>() == -1.5);
		CHECK(second["texture"].get<std::string>() == "\xc0\xcc\xc6\xd1\xc6\xae\\leaf.bmp");   // CP949 bytes kept
		CHECK(lua["_testmap_ez2strInfo"][1]["str"].get<std::string>() == "bubble2.str");
		sol::table list = lua["_testmap_list"];
		CHECK(list.size() == 60);
		CHECK(list[51].get<int>() == 51);   // the second SETLIST block
	}
}

TEST_CASE("a compiled script that does more than build tables is refused, not run")
{
	std::string source, error;
	CHECK_FALSE(util::luaBytecodeToSource(readTestFile("code.lub"), source, error));
	CHECK(error.find("isn't data") != std::string::npos);
	CHECK_FALSE(util::luaBytecodeToSource({ 'n', 'o', 'p', 'e' }, source, error));
	auto cut = readTestFile("effects.lub");
	cut.resize(cut.size() / 2);
	CHECK_FALSE(util::luaBytecodeToSource(cut, source, error));
}

TEST_CASE("every effect script in a real GRF reads and loads (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping the game's effect scripts");
		return;
	}
	util::FileIO::begin();
	util::FileIO::addGrf(platform::internalPath(grf));
	util::FileIO::end();
	int files = 0, read = 0, emitters = 0, libraries = 0;
	std::string firstFailure;
	for (const auto& name : util::FileIO::listAllFiles())
	{
		if (name.find("effecttool") == std::string::npos || name.size() < 4 || name.substr(name.size() - 4) != ".lub")
			continue;
		std::istream* is = util::FileIO::open(name);
		if (!is)
			continue;
		std::vector<uint8_t> bytecode((std::istreambuf_iterator<char>(*is)), std::istreambuf_iterator<char>());
		delete is;
		if (bytecode.empty() || bytecode[0] != 0x1b)
			continue;   // a plain Lua file named .lub
		files++;
		std::string source, error;
		if (!util::luaBytecodeToSource(bytecode, source, error))
		{
			// The effect tool's own code libraries are code, not a map's data: refused, rightly.
			bool library = false;
			for (const char* code : { "effectfunc.lub", "effecttoolutil.lub", "effecttoolutil_ver_2.lub", "forcerendereffect.lub" })
				library = library || name.find(code) != std::string::npos;
			if (library)
			{
				libraries++;
				continue;
			}
			if (firstFailure.empty())
				firstFailure = name + ": " + error;
			continue;
		}
		sol::state lua;
		auto result = lua.safe_script(source, sol::script_pass_on_error);
		if (!result.valid())
		{
			if (firstFailure.empty())
				firstFailure = name + ": doesn't load as Lua";
			continue;
		}
		read++;
		// Count emitters in the map's table, as Rsw::loadLubEffectFile finds it.
		std::string base = name.substr(name.find_last_of('\\') + 1);
		base = base.substr(0, base.size() - 4);
		std::string map;
		for (char ch : base)
			if (ch != '@')
				map += ch;
		sol::object table = lua["_" + map + "_emitterInfo"];
		if (table.is<sol::table>())
			for (auto& entry : table.as<sol::table>())
			{
				(void)entry;
				emitters++;
			}
	}
	MESSAGE(read << " of " << files << " compiled effect scripts read, " << emitters << " emitters, " << libraries << " code libraries refused"
		<< (firstFailure.empty() ? "" : "; first failure: " + firstFailure));
	CHECK(files > 0);
	CHECK(read + libraries == files);
}
