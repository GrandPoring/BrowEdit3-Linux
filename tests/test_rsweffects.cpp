// util::readRswEffects: a map's effect objects without loading the map (effects.used).
#include <doctest.h>

#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/RswEffects.h>

#include <cstdlib>
#include <cstring>
#include <sstream>

namespace
{
	struct Bytes
	{
		std::vector<uint8_t> b;
		template<class T> Bytes& put(T v) { uint8_t t[sizeof(T)]; std::memcpy(t, &v, sizeof(T)); b.insert(b.end(), t, t + sizeof(T)); return *this; }
		Bytes& text(const std::string& s, size_t n) { for (size_t i = 0; i < n; i++) b.push_back(i < s.size() ? uint8_t(s[i]) : 0); return *this; }
		Bytes& zeros(size_t n) { b.insert(b.end(), n, 0); return *this; }
	};

	// A version 2.1 .rsw with a model, a light, a sound and two effects.
	std::vector<uint8_t> smallRsw()
	{
		Bytes r;
		r.text("GRSW", 4).put<uint8_t>(2).put<uint8_t>(1);
		r.text("", 40).text("test.gnd", 40).text("test.gat", 40).text("", 40);
		r.put<float>(0).put<int32_t>(0).put<float>(1).put<float>(2).put<float>(0.5f).put<int32_t>(3);   // water
		r.put<int32_t>(45).put<int32_t>(45).zeros(24).put<float>(0.5f);                                // light
		r.zeros(16);                                                                                   // ground bounds
		r.put<int32_t>(5);
		r.put<int32_t>(1).text("model", 40).zeros(12).text("tree.rsm", 80).zeros(80).zeros(36);
		r.put<int32_t>(2).text("light", 80).zeros(12).zeros(12).put<float>(50);
		r.put<int32_t>(3).text("sound", 80).text("water.wav", 80).zeros(12).zeros(16).put<float>(4);
		r.put<int32_t>(4).text("torch", 80).put<float>(-10).put<float>(-20).put<float>(30).put<int32_t>(47).put<float>(125).zeros(16);
		r.put<int32_t>(4).text("smoke", 80).put<float>(5).put<float>(-60).put<float>(-5).put<int32_t>(44).put<float>(40).put<float>(1).zeros(12);
		r.zeros(100);   // the quadtree, unread
		return r.b;
	}
}

TEST_CASE("a map's effect objects read from its .rsw")
{
	std::vector<util::RswEffectInfo> effects;
	std::string error;
	REQUIRE_MESSAGE(util::readRswEffects(smallRsw(), effects, error), error);
	REQUIRE(effects.size() == 2);
	CHECK(effects[0].name == "torch");
	CHECK(effects[0].id == 47);
	CHECK(effects[0].loop == 125);
	CHECK(effects[0].position.x == -10);
	CHECK(effects[0].position.y == -20);
	CHECK(effects[0].position.z == 30);
	CHECK(effects[1].id == 44);
	CHECK(effects[1].params[0] == 1);

	auto cut = smallRsw();
	cut.resize(cut.size() - 150);
	CHECK_FALSE(util::readRswEffects(cut, effects, error));
	CHECK_FALSE(util::readRswEffects({ 'G', 'R', 'G', 'N' }, effects, error));

	Bytes gnd;
	gnd.text("GRGN", 4).put<uint8_t>(1).put<uint8_t>(7).put<int32_t>(144).put<int32_t>(120);
	int w = 0, h = 0;
	CHECK(util::readGndSize(gnd.b, w, h));
	CHECK(w == 144);
	CHECK(h == 120);
}

TEST_CASE("the game's Hugel has 18 chimney smokes (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping hugel.rsw");
		return;
	}
	util::FileIO::begin();
	util::FileIO::addGrf(platform::internalPath(grf));
	util::FileIO::end();
	std::istream* is = util::FileIO::open("data\\hugel.rsw");
	REQUIRE(is);
	std::stringstream ss;
	ss << is->rdbuf();
	delete is;
	std::string s = ss.str();
	std::vector<util::RswEffectInfo> effects;
	std::string error;
	REQUIRE_MESSAGE(util::readRswEffects(std::vector<uint8_t>(s.begin(), s.end()), effects, error), error);
	CHECK(effects.size() == 18);
	for (const auto& e : effects)
		CHECK(e.id == 44);
}
