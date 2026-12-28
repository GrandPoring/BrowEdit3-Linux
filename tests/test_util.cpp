// browedit/util/Util.h
#include <doctest.h>

#include <browedit/util/Util.h>

TEST_CASE("size literals are powers of 1024")
{
	static_assert(1_KB == 1024);
	CHECK(3_KB == 3 * 1024ull);
	CHECK(2_MB == 2 * 1024ull * 1024ull);
	CHECK(1_GB == 1ull << 30);
	CHECK(1_TB == 1ull << 40);
	CHECK(1_PB == 1ull << 50);
}

TEST_CASE("iequals compares ASCII text ignoring case, like _stricmp == 0")
{
	CHECK(util::iequals("backside.bmp", "BackSide.BMP"));
	CHECK(util::iequals(".tga", ".TGA"));
	CHECK(util::iequals("", ""));
	CHECK_FALSE(util::iequals("black.bmp", "black.bm"));
	CHECK_FALSE(util::iequals(".gif", ".tga"));
	CHECK_FALSE(util::iequals("a", ""));
}

// The editor's paths use backslashes; std::filesystem::path only splits on them on Windows.
TEST_CASE("util::parentPath and util::fileName split the editor's paths on every system")
{
	CHECK(util::parentPath("data\\texture\\effect\\20th_firework\\fiw.str") == "data\\texture\\effect\\20th_firework");
	CHECK(util::fileName("data\\texture\\effect\\20th_firework\\fiw.str") == "fiw.str");
	CHECK(util::parentPath("data/model/camp/tent.rsm") == "data/model/camp");
	CHECK(util::fileName("data/model/camp/tent.rsm") == "tent.rsm");
	CHECK(util::parentPath("tent.rsm") == "");
	CHECK(util::fileName("tent.rsm") == "tent.rsm");
	CHECK(util::parentPath("") == "");
	CHECK(util::fileName("") == "");
}

TEST_CASE("util::colorToByte keeps lightmap colors in 0-255")
{
	CHECK(util::colorToByte(0.0f) == 0);
	CHECK(util::colorToByte(1.0f) == 255);
	CHECK(util::colorToByte(0.5f) == 127);
	CHECK(util::colorToByte(2.0f) == 255);
	// A negative channel used to wrap around in the unsigned byte (a pink map).
	CHECK(util::colorToByte(-5.0f) == 0);
}
