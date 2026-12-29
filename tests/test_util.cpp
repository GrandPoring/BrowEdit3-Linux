// browedit/util/Util.h
#include <doctest.h>

#include <browedit/components/Gnd.h>
#include <browedit/math/Ray.h>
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

// The editor's ray tests use abs on floats; a bare abs() is the integer one on Linux,
// which let a ray hit a triangle's plane well outside the triangle (tiles beside slopes
// were picked, walkability came out too high).
TEST_CASE("a ray down onto a slope finds the ground under it")
{
	Gnd gnd(4, 4);
	// Raise the corner columns 0 to 2 by 10: tiles 0 and 1 flat at 10, tile 2 slopes to 0.
	for (int x = 0; x < 4; x++)
		for (int y = 0; y < 4; y++)
			for (int k = 0; k < 4; k++)
				if (x + k % 2 <= 2)
					gnd.cubes[x][y]->heights[k] -= 10;
	for (int cx = 0; cx < 8; cx++)
	{
		float wx = cx * 5 + 2.5f;
		math::Ray ray(glm::vec3(wx, 1000, 32.5f), glm::vec3(0, -1, 0));
		float expected = wx <= 20 ? 10 : (wx >= 30 ? 0 : 10 - (wx - 20));
		CAPTURE(cx);
		CHECK(gnd.rayCast(ray, true).y == doctest::Approx(expected));
	}
}

TEST_CASE("a ray beside a triangle misses it")
{
	math::Ray ray(glm::vec3(-5, 10, 0.5f), glm::vec3(0, -1, 0));
	std::vector<glm::vec3> triangle = { glm::vec3(0, 0, 0), glm::vec3(10, 0, 0), glm::vec3(0, 0, 10) };
	float t = 0;
	CHECK_FALSE(ray.LineIntersectPolygon(triangle, t));
	ray.origin = glm::vec3(1, 10, 1);
	CHECK(ray.LineIntersectPolygon(triangle, t));
	CHECK(t == doctest::Approx(10));
}
