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
