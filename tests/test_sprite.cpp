// The game's sprites (.spr images, .act animations): small files made here, and the torch
// from a real GRF when BROWEDIT_TEST_GRF is set.
#include <doctest.h>

#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Sprite.h>

#include <cstring>
#include <sstream>

namespace
{
	struct Bytes
	{
		std::vector<uint8_t> b;
		template<class T> Bytes& put(T v) { uint8_t t[sizeof(T)]; std::memcpy(t, &v, sizeof(T)); b.insert(b.end(), t, t + sizeof(T)); return *this; }
		Bytes& raw(std::initializer_list<uint8_t> v) { b.insert(b.end(), v); return *this; }
	};
}

TEST_CASE("an SPR 2.1 reads its run-length palette image, its RGBA image and its palette")
{
	Bytes f;
	f.raw({ 'S', 'P', 0x01, 0x02 }).put<uint16_t>(1).put<uint16_t>(1);
	// Palette image 3 x 2: 5, 0, 0 / 0, 7, 9 -> encoded 5, (0 x 3), 7, 9
	f.put<uint16_t>(3).put<uint16_t>(2).put<uint16_t>(5).raw({ 5, 0, 3, 7, 9 });
	// RGBA image 1 x 2, stored ABGR bottom row first: bottom (a=255, b=3, g=2, r=1), top (a=128, b=6, g=5, r=4)
	f.put<uint16_t>(1).put<uint16_t>(2).raw({ 255, 3, 2, 1, 128, 6, 5, 4 });
	for (int i = 0; i < 256; i++)
		f.raw({ uint8_t(i), uint8_t(i + 1), uint8_t(i + 2), 0 });

	util::SprFile spr;
	std::string error;
	REQUIRE(spr.load(f.b, error));
	CHECK(spr.version == 0x201);
	REQUIRE(spr.paletteImages.size() == 1);
	REQUIRE(spr.rgbaImages.size() == 1);
	CHECK(spr.paletteImages[0].pixels == std::vector<uint8_t>{ 5, 0, 0, 0, 7, 9 });
	// Top row first, RGBA.
	CHECK(spr.rgbaImages[0].pixels == std::vector<uint8_t>{ 4, 5, 6, 128, 1, 2, 3, 255 });
	auto rgba = spr.toRgba(spr.paletteImages[0]);
	CHECK(rgba[0] == 5); CHECK(rgba[1] == 6); CHECK(rgba[2] == 7); CHECK(rgba[3] == 255);
	CHECK(rgba[4 + 3] == 0);   // index 0: transparent
	CHECK(spr.image(0, 1) == &spr.rgbaImages[0]);
	CHECK(spr.image(1, 0) == nullptr);
}

TEST_CASE("an SPR that is cut off or isn't one is refused")
{
	util::SprFile spr;
	std::string error;
	CHECK_FALSE(spr.load({ 'X', 'Y', 0, 2, 0, 0 }, error));
	Bytes f;
	f.raw({ 'S', 'P', 0x00, 0x02 }).put<uint16_t>(0).put<uint16_t>(1).put<uint16_t>(100).put<uint16_t>(100).raw({ 1, 2, 3 });
	CHECK_FALSE(spr.load(f.b, error));
	CHECK_FALSE(error.empty());
}

TEST_CASE("an ACT 2.5 reads layers, frame sounds, anchors, sound names and frame times")
{
	Bytes f;
	f.raw({ 'A', 'C', 0x05, 0x02 }).put<uint16_t>(1);
	for (int i = 0; i < 10; i++) f.raw({ 0 });
	f.put<uint32_t>(2);   // frames
	for (int frame = 0; frame < 2; frame++)
	{
		for (int i = 0; i < 32; i++) f.raw({ 0 });
		f.put<uint32_t>(1);   // one layer
		f.put<int32_t>(-3).put<int32_t>(-40 - frame).put<int32_t>(frame).put<int32_t>(frame);
		f.raw({ 255, 243, 77, 30 }).put<float>(1.5f).put<float>(0.5f).put<int32_t>(90 * frame).put<int32_t>(1);
		f.put<int32_t>(0).put<int32_t>(0);   // 2.5: width, height
		f.put<int32_t>(frame == 1 ? 0 : -1);   // sound
		f.put<uint32_t>(1).put<int32_t>(0).put<int32_t>(5).put<int32_t>(6).put<int32_t>(0);   // one anchor
	}
	f.put<uint32_t>(1);
	const char name[40] = "effect\\torch.wav";
	f.b.insert(f.b.end(), name, name + 40);
	f.put<float>(2.5f);

	util::ActFile act;
	std::string error;
	REQUIRE(act.load(f.b, error));
	CHECK(act.version == 0x205);
	REQUIRE(act.actions.size() == 1);
	REQUIRE(act.actions[0].frames.size() == 2);
	const auto& layer = act.actions[0].frames[1].layers.at(0);
	CHECK(layer.x == -3);
	CHECK(layer.y == -41);
	CHECK(layer.image == 1);
	CHECK(layer.mirror);
	CHECK(layer.color[1] == 243);
	CHECK(layer.color[3] == 30);
	CHECK(layer.scaleX == 1.5f);
	CHECK(layer.scaleY == 0.5f);
	CHECK(layer.rotation == 90);
	CHECK(layer.imageType == 1);
	CHECK(act.actions[0].frames[1].sound == 0);
	REQUIRE(act.sounds.size() == 1);
	CHECK(act.sounds[0] == "effect\\torch.wav");
	CHECK(act.actions[0].delay == 2.5f);
}

TEST_CASE("the torch sprite reads from a real GRF (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping the torch");
		return;
	}
	util::FileIO::begin();
	util::FileIO::addGrf(platform::internalPath(grf));
	util::FileIO::end();
	auto read = [](const std::string& name) {
		std::vector<uint8_t> data;
		if (std::istream* is = util::FileIO::open(name))
		{
			std::stringstream ss;
			ss << is->rdbuf();
			std::string s = ss.str();
			data.assign(s.begin(), s.end());
			delete is;
		}
		return data;
	};
	// sprite\이팩트\torch_01 (CP949 bytes, as the GRF names it)
	std::string base = "data\\sprite\\\xc0\xcc\xc6\xd1\xc6\xae\\torch_01";
	auto sprData = read(base + ".spr"), actData = read(base + ".act");
	REQUIRE(!sprData.empty());
	REQUIRE(!actData.empty());
	util::SprFile spr;
	util::ActFile act;
	std::string error;
	REQUIRE(spr.load(sprData, error));
	REQUIRE(act.load(actData, error));
	// What RagEffects.dll made of it (tools/effects-capture): 8 RGBA images, one 64 x 64, seven 128 x 128.
	CHECK(spr.rgbaImages.size() == 8);
	REQUIRE(!spr.rgbaImages.empty());
	CHECK(spr.rgbaImages[0].width == 64);
	REQUIRE(!act.actions.empty());
	MESSAGE("torch: act " << std::hex << act.version << std::dec << ", " << act.actions.size() << " actions, "
		<< act.actions[0].frames.size() << " frames, delay " << act.actions[0].delay);
	for (size_t i = 0; i < act.actions[0].frames.size() && i < 3; i++)
		for (const auto& l : act.actions[0].frames[i].layers)
			MESSAGE("frame " << i << ": image " << l.image << " type " << l.imageType << " at " << l.x << "," << l.y
				<< " scale " << l.scaleX << "x" << l.scaleY << " rot " << l.rotation << " color " << int(l.color[0]) << "," << int(l.color[1]) << "," << int(l.color[2]) << "," << int(l.color[3]));
}
