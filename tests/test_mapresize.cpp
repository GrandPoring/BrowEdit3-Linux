// Growing and shrinking a map at its edges (browedit/MapResize.h, docs/Roadmap.md M14).
#include <doctest.h>

#include <browedit/MapResize.h>
#include <browedit/remote/Coordinates.h>

#include <initializer_list>

using namespace mapresize;
namespace coordinates = remote::coordinates;

TEST_CASE("plan: the new size and where old tiles go")
{
	Plan p;
	REQUIRE(plan(40, 30, { 2, 3, 4, 5 }, p));
	CHECK(p.width == 45);
	CHECK(p.height == 39);
	glm::ivec2 old;
	CHECK(oldTile(p, 2, 5, old));
	CHECK(old == glm::ivec2(0, 0));
	CHECK_FALSE(oldTile(p, 1, 5, old));       // added on the west
	CHECK_FALSE(oldTile(p, 2 + 40, 5, old));  // added on the east
	CHECK(oldTile(p, 41, 34, old));
	CHECK(old == glm::ivec2(39, 29));
	CHECK_FALSE(plan(40, 30, { -20, -20, 0, 0 }, p));   // nothing left
	CHECK(plan(40, 30, { -20, -19, 0, 0 }, p));
	CHECK(p.width == 1);
}

TEST_CASE("objects stay over the same ground")
{
	for (Margins m : { Margins{ 3, 0, 0, 0 }, Margins{ 0, 5, 0, 0 }, Margins{ 0, 0, 2, 0 }, Margins{ 0, 0, 0, 7 }, Margins{ -4, 2, 3, -6 } })
	{
		Plan p;
		REQUIRE(plan(40, 30, m, p));
		// A cell well inside the old map, as an object position before and after.
		glm::vec2 cell(30, 30);
		glm::vec2 before = coordinates::cellToObject(cell, 40, 30);
		glm::vec2 after = coordinates::cellToObject(cell + glm::vec2(2 * m.left, 2 * m.bottom), p.width, p.height);
		CHECK(before.x + p.objectOffset.x == doctest::Approx(after.x));
		CHECK(before.y + p.objectOffset.y == doctest::Approx(after.y));
	}
}

TEST_CASE("keeps: objects left off the map by a cut")
{
	Plan p;
	REQUIRE(plan(40, 30, { -5, 0, 0, -3 }, p));   // 10 cells off the west, 6 off the south
	auto at = [](float x, float y) { return coordinates::cellToObject(glm::vec2(x, y), 40, 30); };
	CHECK(keeps(p, at(10, 6)));
	CHECK(keeps(p, at(9.6f, 5.6f)));
	CHECK_FALSE(keeps(p, at(9, 20)));
	CHECK_FALSE(keeps(p, at(20, 5)));
	CHECK(keeps(p, at(79, 59)));
	REQUIRE(plan(40, 30, { 0, -1, -1, 0 }, p));
	CHECK_FALSE(keeps(p, at(79, 20)));   // east edge cut
	CHECK_FALSE(keeps(p, at(20, 58)));   // north edge cut
	CHECK(keeps(p, at(77, 57)));
}
