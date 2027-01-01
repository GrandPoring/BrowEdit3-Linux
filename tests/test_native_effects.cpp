// The editor's own map effects (docs/adr/0021-native-map-effects.md), driven through the
// same functions and callbacks as RagEffects.dll: a sprite made here, and the torch from a
// real GRF (BROWEDIT_TEST_GRF) against what the DLL drew (tools/effects-capture).
#include <doctest.h>

#include <browedit/components/NativeEffects.h>
#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>
#include <json.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace
{
	// The camera tools/effects-capture uses: 800 x 600, 45 degree view, looking at the
	// centre of a 40 x 40 tile map from `distance` at `pitch` degrees; projection * view *
	// scale(1, -1, 1), column-major, as RswEffectRenderer sends it.
	void viewProjection(float distance, float pitchDegrees, float out[16])
	{
		float pitch = pitchDegrees * 3.14159265f / 180.0f;
		float ex = 200, ey = distance * std::sin(pitch), ez = 210 + distance * std::cos(pitch);
		float fx = 200 - ex, fy = -ey, fz = 210 - ez, l = std::sqrt(fx * fx + fy * fy + fz * fz);
		fx /= l; fy /= l; fz /= l;
		float sx = -fz, sy = 0, sz = fx;
		l = std::sqrt(sx * sx + sy * sy + sz * sz);
		sx /= l; sy /= l; sz /= l;
		float ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
		float view[16] = { sx, ux, -fx, 0,  sy, uy, -fy, 0,  sz, uz, -fz, 0,
			-(sx * ex + sy * ey + sz * ez), -(ux * ex + uy * ey + uz * ez), fx * ex + fy * ey + fz * ez, 1 };
		for (int r = 0; r < 4; r++)
			view[4 + r] = -view[4 + r];
		float f = 1.0f / std::tan(22.5f * 3.14159265f / 180.0f), aspect = 800.0f / 600, n = 1, far = 5000;
		float projection[16] = { f / aspect, 0, 0, 0,  0, f, 0, 0,  0, 0, (far + n) / (n - far), -1,  0, 0, 2 * far * n / (n - far), 0 };
		for (int c = 0; c < 4; c++)
			for (int r = 0; r < 4; r++)
			{
				float sum = 0;
				for (int k = 0; k < 4; k++)
					sum += projection[k * 4 + r] * view[c * 4 + k];
				out[c * 4 + r] = sum;
			}
	}

	// What a game mode's callbacks saw.
	struct Seen
	{
		int textures = 0;
		std::vector<uint8_t> firstPixels;
		std::vector<RagEffects::RenderQueue> queues;
		std::vector<std::vector<RagEffects::RenderCommandData>> commands;
		std::vector<std::vector<RagEffects::RenderVertex>> vertices;
		void clear() { queues.clear(); commands.clear(); vertices.clear(); }
	};
	Seen seen;
	std::map<std::string, std::vector<uint8_t>> files;   // served by GetData; empty: from FileIO

	uint8_t* getData(int, const char* path, uint32_t* size)
	{
		std::vector<uint8_t> data;
		if (!files.empty())
		{
			auto it = files.find(path);
			if (it == files.end())
				return nullptr;
			data = it->second;
		}
		else if (std::istream* is = util::FileIO::open(std::string("data\\") + path))
		{
			std::stringstream ss;
			ss << is->rdbuf();
			std::string s = ss.str();
			data.assign(s.begin(), s.end());
			delete is;
		}
		else
			return nullptr;
		*size = uint32_t(data.size());
		auto* out = new uint8_t[data.size()];
		std::memcpy(out, data.data(), data.size());
		return out;
	}
	void freeData(uint8_t* data) { delete[] data; }

	int createSpriteTexture(unsigned char*, int w, int h, int pixelSize, unsigned char* pixels)
	{
		if (seen.textures == 0)
			seen.firstPixels.assign(pixels, pixels + std::min(pixelSize, w * h * 4));
		return 100 + seen.textures++;
	}
	int createTexture(const char*, uint32_t* w, uint32_t* h, uint32_t* tw, uint32_t* th)
	{
		*w = *h = *tw = *th = 64;   // the bubbles' bitmaps are 64 x 64
		return 200 + seen.textures++;
	}
	bool requestInfo(int, char*, char*) { return false; }
	void renderCompleted(RagEffects::RenderQueue* q, RagEffects::RenderCommandData* c, RagEffects::RenderVertex* v)
	{
		seen.queues.push_back(*q);
		seen.commands.emplace_back(c, c + q->commandCount);
		seen.vertices.emplace_back(v, v + q->numVertices);
	}

	RagEffects::EngineCallbacks engineCallbacks{ freeData, getData };
	RagEffects::GameModeCallbacks gameModeCallbacks{ createSpriteTexture, createTexture, renderCompleted, requestInfo };

	struct Bytes
	{
		std::vector<uint8_t> b;
		template<class T> Bytes& put(T v) { uint8_t t[sizeof(T)]; std::memcpy(t, &v, sizeof(T)); b.insert(b.end(), t, t + sizeof(T)); return *this; }
		Bytes& raw(std::initializer_list<uint8_t> v) { b.insert(b.end(), v); return *this; }
	};

	std::string writeDefinitions(const std::string& text)
	{
		auto path = std::filesystem::temp_directory_path() / "browedit_native_effects_test.json";
		std::ofstream(path) << text;
		return path.string();
	}

	// A frame as RswEffectRenderer does it, for one game mode.
	void frame(const native_effects::Functions& fx, int64_t mode, float distance = 80, float pitch = 45)
	{
		float centre[3] = { 200, 0, 210 }, matrix[16];
		viewProjection(distance, pitch, matrix);
		int viewport[2] = { 800, 600 }, progress = 0;
		fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &mode);
		fx.SendCommand(RagEffects::C_SET_BROWEDIT_CENTER, centre);
		fx.SendCommand(RagEffects::C_SET_VIEW_PROJECTION_MAT, matrix);
		fx.SendCommand(RagEffects::C_SET_VIEWPORT_SIZE, viewport);
		fx.SendCommand(RagEffects::C_ON_PROGRESS, &progress);
		fx.SendCommand(RagEffects::C_RENDER, nullptr);
	}

	native_effects::Functions start(const std::string& definitions, int64_t mode)
	{
		seen = Seen();
		REQUIRE(native_effects::load(writeDefinitions(definitions)));
		native_effects::setManualClock(true);
		auto fx = native_effects::functions();
		fx.SendCommand(RagEffects::C_INIT, nullptr);
		fx.RegisterEngineCallbacks(&engineCallbacks);
		fx.SendCommand(RagEffects::C_CREATE_GAMEMODE, &mode);
		fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &mode);
		fx.RegisterGameModeCallbacks(&gameModeCallbacks);
		return fx;
	}
}

TEST_CASE("a native sprite effect draws the .act layer where the DLL would, animates, and ends")
{
	// sprite\test\dot: two RGBA images 4 x 2; one action of two frames, 50 ms each, one layer
	// 10 sprite pixels up, scale 2, coloured.
	Bytes spr;
	spr.raw({ 'S', 'P', 0x00, 0x02 }).put<uint16_t>(0).put<uint16_t>(2);
	for (int image = 0; image < 2; image++)
	{
		spr.put<uint16_t>(4).put<uint16_t>(2);
		for (int i = 0; i < 8; i++)
			spr.raw({ 255, 30, 20, uint8_t(10 + image) });   // ABGR: a 255, b 30, g 20, r 10 + image
	}
	Bytes act;
	act.raw({ 'A', 'C', 0x02, 0x02 }).put<uint16_t>(1);
	for (int i = 0; i < 10; i++) act.raw({ 0 });
	act.put<uint32_t>(2);
	for (int f = 0; f < 2; f++)
	{
		for (int i = 0; i < 32; i++) act.raw({ 0 });
		act.put<uint32_t>(1).put<int32_t>(0).put<int32_t>(-10).put<int32_t>(f).put<int32_t>(0);
		act.raw({ 255, 128, 64, 200 }).put<float>(2.0f).put<int32_t>(0).put<int32_t>(1);
		act.put<int32_t>(-1);   // sound
	}
	act.put<uint32_t>(0);       // 2.1: no sound names
	act.put<float>(2.0f);       // 2.2: 2 x 25 ms
	files = { { "sprite\\test\\dot.spr", spr.b }, { "sprite\\test\\dot.act", act.b } };

	auto fx = start(R"({"effects": {"900": {"lifetime": 30, "parts": [{"type": "sprite", "file": "sprite\\test\\dot", "lift": 10}]}}})", 1);
	CHECK(fx.GetDefaultLifetime(900) == 30);
	CHECK(fx.GetDefaultLifetime(901) == 100);
	fx.LaunchEffect(900, 7, glm::vec3(0, 0, 0), nullptr);
	fx.LaunchEffect(901, 8, glm::vec3(0, 0, 0), nullptr);   // not defined: nothing
	CHECK(fx.GetObjectCount() == 1);

	native_effects::stepFrames(1);
	frame(fx, 1);
	REQUIRE(seen.queues.size() == 1);
	CHECK(seen.queues[0].flags == (RagEffects::SrcAlpha_OneMinusSrcAlpha | RagEffects::AlphaBlend));
	REQUIRE(seen.commands[0].size() == 1);
	CHECK(seen.commands[0][0].vertexCount == 4);
	CHECK(seen.commands[0][0].textureId == 100);
	CHECK(seen.textures == 1);
	// Handed over as BGRA: b 30, g 20, r 10, a 255.
	REQUIRE(seen.firstPixels.size() >= 4);
	CHECK(seen.firstPixels[0] == 30);
	CHECK(seen.firstPixels[2] == 10);
	const auto v = seen.vertices[0];   // a copy: seen is cleared below
	REQUIRE(v.size() == 4);
	CHECK(v[0].diffuse == 0xc8ff8040u);   // a 200, r 255, g 128, b 64

	// Size and place, from the camera: the anchor 10 world units up, then the layer 10
	// sprite pixels higher on screen; 4 x 2 pixels at scale 2.
	float m[16];
	viewProjection(80, 45, m);
	auto project = [&](float x, float y, float z, float& sx, float& sy, float& w) {
		float c[4];
		for (int r = 0; r < 4; r++)
			c[r] = m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r];
		sx = (c[0] / c[3] + 1) * 400; sy = (1 - c[1] / c[3]) * 300; w = c[3];
	};
	float ax, ay, aw;
	project(200, -10, 210, ax, ay, aw);
	float pixels = std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]) * 300 / aw * 0.1418f;
	float width = v[2].x - v[0].x, height = v[1].y - v[0].y;
	CHECK(width == doctest::Approx(8 * pixels).epsilon(0.001));
	CHECK(height == doctest::Approx(4 * pixels).epsilon(0.001));
	CHECK((v[0].x + v[2].x) / 2 == doctest::Approx(ax).epsilon(0.001));
	CHECK((v[0].y + v[1].y) / 2 == doctest::Approx(ay - 10 * pixels).epsilon(0.001));
	CHECK(v[0].rhw == doctest::Approx(1 / aw));

	// 50 ms frames at 60 a second: the second image from frame 3.
	native_effects::stepFrames(3);
	seen.clear();
	frame(fx, 1);
	REQUIRE(seen.commands.size() == 1);
	CHECK(seen.commands[0][0].textureId == 101);

	// A second map's game mode sees nothing of it.
	int64_t other = 2;
	fx.SendCommand(RagEffects::C_CREATE_GAMEMODE, &other);
	fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &other);
	fx.RegisterGameModeCallbacks(&gameModeCallbacks);
	seen.clear();
	frame(fx, 2);
	CHECK(seen.queues.empty());
	CHECK(fx.GetObjectCount() == 0);

	// Moved, then gone after its lifetime (30 frames).
	int64_t first = 1;
	fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &first);
	RagEffects::UpdatePositionCmd move{ 7, glm::vec3(10, 0, 0) };
	fx.SendCommand(RagEffects::C_UPDATE_OBJECT_POS, &move);
	seen.clear();
	frame(fx, 1);
	REQUIRE(seen.vertices.size() == 1);
	CHECK(seen.vertices[0][0].x > v[0].x + 10);
	native_effects::stepFrames(40);
	seen.clear();
	frame(fx, 1);
	CHECK(seen.queues.empty());
	CHECK(fx.GetObjectCount() == 0);

	// Destroyed by uid.
	fx.LaunchEffect(900, 9, glm::vec3(0, 0, 0), nullptr);
	CHECK(fx.GetObjectCount() == 1);
	int uid = 9;
	fx.SendCommand(RagEffects::C_DESTROY_OBJECT, &uid);
	CHECK(fx.GetObjectCount() == 0);
	files.clear();
	native_effects::reset();
}

TEST_CASE("the native torch matches what RagEffects.dll drew (with BROWEDIT_TEST_GRF)")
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
	files.clear();
	std::ifstream in(std::string(BROWEDIT_SOURCE_DIR) + "/data/effects/native.json");
	std::stringstream ss;
	ss << in.rdbuf();
	auto fx = start(ss.str(), 1);
	fx.LaunchEffect(47, 1, glm::vec3(0, 0, 0), nullptr);
	native_effects::stepFrames(1);
	frame(fx, 1);
	REQUIRE(seen.queues.size() == 1);
	CHECK(seen.queues[0].flags == 80);
	REQUIRE(seen.vertices[0].size() == 8);
	CHECK(seen.textures == 2);   // the flame frame and the glow
	// The DLL, camera 80 away at 45 degrees (tools/effects-capture --effect 47): the flame
	// quad 363.2 pixels wide centred at 392.0, 128.1, colour f0ffffff; then the glow, fff34d.
	const auto& v = seen.vertices[0];
	CHECK(v[2].x - v[0].x == doctest::Approx(363.2).epsilon(0.02));
	CHECK((v[0].x + v[2].x) / 2 == doctest::Approx(392.0).epsilon(0.01));
	CHECK((v[0].y + v[1].y) / 2 == doctest::Approx(128.1).epsilon(0.05));
	CHECK(v[0].diffuse == 0xf0ffffffu);
	CHECK((v[4].diffuse & 0xffffffu) == 0xfff34du);

	// Maps give most torches a param 1 (0.6 the commonest): the DLL draws the flame that
	// many times its size, shrunk about a point 10 up (0.4: 14.2 units wide instead of 35.5,
	// from 7.2 to 21.3 high instead of 2.5 to 37.9: its bottom 13% of the way up the big one).
	const float full = v[2].x - v[0].x;
	const float fullTop = std::min(v[0].y, v[1].y), fullBottom = std::max(v[0].y, v[1].y);
	seen.clear();
	float params[4] = { 0.4f, 0, 0, 0 };
	fx.LaunchEffect(47, 2, glm::vec3(0, 0, 0), params);
	native_effects::stepFrames(1);
	frame(fx, 1);
	const auto& small = seen.vertices.back();
	REQUIRE(small.size() == 16);   // both torches
	CHECK(small[10].x - small[8].x == doctest::Approx(full * 0.4f).epsilon(0.01));
	const float smallBottom = std::max(small[8].y, small[9].y);
	CHECK((fullBottom - smallBottom) / (fullBottom - fullTop) == doctest::Approx(0.13).epsilon(0.3));
	native_effects::reset();
}

TEST_CASE("native flames sized by the map's param, as the DLL does (690: full at 20)")
{
	files.clear();
	auto fx = start(R"({"effects": {
		"920": {"lifetime": 99999999, "params": {"size": [1, 20]}, "parts": [{"type": "billboards", "textures": ["effect\\flame.bmp"], "size": 28.3}]}
	}})", 1);
	auto width = [&](float param) {
		seen.clear();
		float params[4] = { param, 0, 0, 0 };
		fx.LaunchEffect(920, int(param) + 1, glm::vec3(0, 0, 0), params);
		native_effects::stepFrames(1);
		frame(fx, 1);
		const auto& v = seen.vertices.back();
		const size_t last = v.size() - 4;
		return v[last + 2].x - v[last].x;
	};
	const float full = width(0);
	CHECK(width(10) == doctest::Approx(full * 0.5f).epsilon(0.01));
	CHECK(width(5) == doctest::Approx(full * 0.25f).epsilon(0.01));
	native_effects::reset();
}

TEST_CASE("native bubbles (STR) match what RagEffects.dll drew (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping the bubbles");
		return;
	}
	util::FileIO::begin();
	util::FileIO::addGrf(platform::internalPath(grf));
	util::FileIO::end();
	files.clear();
	// The DLL picked bubble2.str for its capture; the same here.
	std::ifstream in(std::string(BROWEDIT_SOURCE_DIR) + "/data/effects/native.json");
	std::stringstream ss;
	ss << in.rdbuf();
	auto definitions = nlohmann::json::parse(ss.str());
	definitions["effects"]["109"]["parts"][0]["files"] = { "bubble2.str" };
	auto fx = start(definitions.dump(), 1);
	fx.LaunchEffect(109, 1, glm::vec3(0, 0, 0), nullptr);
	native_effects::stepFrames(30);
	frame(fx, 1);
	REQUIRE(seen.queues.size() == 1);
	CHECK(seen.queues[0].flags == 102);
	const auto& c = seen.commands[0];
	const auto& v = seen.vertices[0];
	for (size_t i = 0; i < c.size(); i++)
		MESSAGE("quad " << i << ": texture " << c[i].textureId << " blend " << c[i].sourceBlend << "," << c[i].destinationBlend
			<< " corners " << v[i * 4].x << "," << v[i * 4].y << " / " << v[i * 4 + 2].x << "," << v[i * 4 + 2].y << " rhw " << v[i * 4].rhw << " z " << v[i * 4].z
			<< " colour " << std::hex << v[i * 4].diffuse << std::dec);
	// The DLL at frame 30 (tools/effects-capture --effect 109, camera 80 away at 45 degrees):
	// four quads 96.4 pixels wide, the first centred at 400, 248.9, blend 5, 7, colour cc93c9ff.
	REQUIRE(c.size() == 4);
	float left = std::min(v[0].x, v[2].x), right = std::max(v[0].x, v[2].x);
	float top = std::min(v[0].y, v[2].y), bottom = std::max(v[0].y, v[2].y);
	CHECK(right - left == doctest::Approx(96.4).epsilon(0.03));
	CHECK((left + right) / 2 == doctest::Approx(400.0).epsilon(0.01));
	CHECK((top + bottom) / 2 == doctest::Approx(248.9).epsilon(0.03));
	CHECK(v[0].z == 0.0f);   // over everything, as the DLL
	CHECK(c[0].sourceBlend == 5);
	CHECK(c[0].destinationBlend == 7);
	native_effects::reset();
}

namespace
{
	// Where RswEffectRenderer's matrix puts a point of the effect's own space (x, up, z).
	glm::vec2 projectPoint(glm::vec3 p, float distance = 80, float pitch = 45)
	{
		float m[16];
		viewProjection(distance, pitch, m);
		glm::vec4 world(200 + p.x, -p.y, 210 - p.z, 1), clip(0);
		for (int r = 0; r < 4; r++)
			clip[r] = m[r] * world.x + m[4 + r] * world.y + m[8 + r] * world.z + m[12 + r];
		return { (clip.x / clip.w + 1) * 400, (1 - clip.y / clip.w) * 300 };
	}
}

TEST_CASE("native procedural effects: waterfall curtain, light beam, rising rings, billboards")
{
	files.clear();
	auto fx = start(R"({"effects": {
		"910": {"lifetime": 1000, "parts": [{"type": "curtain", "textures": ["effect\\a.tga", "effect\\b.tga"], "along": "z", "height": 80, "segment": 40,
			"color": "50ffffff", "blend": [5, 6], "layers": [[0, 10, 0]]}]},
		"911": {"lifetime": 1000, "parts": [{"type": "beam", "textures": ["effect\\c.tga"], "top": [0, 50, 0], "radius": 4, "sides": 5,
			"tubes": [[1, 0], [0.5, 30]], "color": "28e6ffe6", "blend": [5, 2]}]},
		"912": {"lifetime": 1000, "parts": [{"type": "rings", "textures": ["effect\\d.tga"], "radii": [3], "height": 40, "flare": 2, "sides": 4,
			"riseStart": 0, "riseFrames": 10, "stagger": 0, "fallStart": 100000}]},
		"913": {"lifetime": 1000, "parts": [{"type": "billboards", "textures": ["effect\\e.tga", "effect\\f.tga"], "frameTime": 2, "size": 10,
			"layers": ["80ff0000", "8000ff00"], "motion": {"count": 1}}]}
	}})", 1);

	SUBCASE("curtain: segments down a plane, textures in turn")
	{
		fx.LaunchEffect(910, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.queues.size() == 1);
		REQUIRE(seen.commands[0].size() == 4);   // 2 segments, 2 triangles each
		CHECK(seen.commands[0][0].sourceBlend == 5);
		CHECK(seen.commands[0][0].destinationBlend == 6);
		CHECK(seen.commands[0][0].textureId != seen.commands[0][2].textureId);
		CHECK(seen.vertices[0][0].diffuse == 0x50ffffff);
	}
	SUBCASE("beam: nested tubes of quads")
	{
		fx.LaunchEffect(911, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.queues.size() == 1);
		CHECK(seen.commands[0].size() == 2 * 5 * 2);
		CHECK(seen.commands[0][0].destinationBlend == 2);
	}
	SUBCASE("rings: rise over riseFrames")
	{
		fx.LaunchEffect(912, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(2);
		frame(fx, 1);
		REQUIRE(seen.queues.size() == 1);
		CHECK(seen.commands[0].size() == 4 * 2);
		auto topY = [&]() { float y = 1e9f; for (auto& v : seen.vertices.back()) y = std::min(y, v.y); return y; };
		float early = topY();
		seen.clear();
		native_effects::stepFrames(20);
		for (int i = 0; i < 20; i++)
			frame(fx, 1);
		float risen = topY();
		CHECK(risen < early - 20);   // higher on screen
		float expected = 1e9f;   // the top ring: radius 3 + flare 2, 40 up, 4 corners
		for (int k = 0; k < 4; k++)
			expected = std::min(expected, projectPoint({ 5 * std::cos(k * 1.5708f), 40, 5 * std::sin(k * 1.5708f) }).y);
		CHECK(risen == doctest::Approx(expected).epsilon(0.01));
	}
	SUBCASE("billboards: at the effect, a quad per colour layer, textures cycling")
	{
		fx.LaunchEffect(913, 1, glm::vec3(5, 0, 0), nullptr);   // RSW x 5
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.queues.size() == 1);
		REQUIRE(seen.commands[0].size() == 2);
		CHECK(seen.vertices[0][0].diffuse == 0x80ff0000);
		CHECK(seen.vertices[0][4].diffuse == 0x8000ff00);
		glm::vec2 centre(0);
		for (int k = 0; k < 4; k++)
			centre += glm::vec2(seen.vertices[0][k].x, seen.vertices[0][k].y) / 4.0f;
		glm::vec2 expected = projectPoint({ 5, 0, 0 });
		CHECK(centre.x == doctest::Approx(expected.x).epsilon(0.01));
		CHECK(centre.y == doctest::Approx(expected.y).epsilon(0.01));
		uint32_t first = seen.commands[0][0].textureId;
		seen.clear();
		native_effects::stepFrames(2);
		frame(fx, 1);
		frame(fx, 1);
		REQUIRE(!seen.commands.empty());
		CHECK(seen.commands.back()[0].textureId != first);
	}
	native_effects::reset();
}

TEST_CASE("native planes: flat or upright quads, turned and sized by the map's params")
{
	files.clear();
	auto fx = start(R"({"effects": {
		"914": {"lifetime": 1000, "parts": [{"type": "plane", "textures": ["effect\\g.tga", "effect\\h.tga"], "frameTime": 3, "size": 20,
			"lift": 1, "color": "40ffffff", "blend": [5, 2]}]},
		"915": {"lifetime": 1000, "parts": [{"type": "plane", "textures": ["effect\\g.tga"], "facing": "z", "size": [10, 20], "at": [0, 10, 0]}]},
		"916": {"lifetime": 1000, "params": {"size": [1, 10], "turn": 2}, "parts": [{"type": "plane", "textures": ["effect\\g.tga"], "size": 20}]},
		"917": {"lifetime": 1000, "parts": [{"type": "plane", "textures": ["effect\\g.tga"], "size": 20, "flip": true, "spin": 90}]},
		"918": {"lifetime": 1000, "parts": []}
	}})", 1);
	auto near = [](const RagEffects::RenderVertex& v, glm::vec3 p) {
		glm::vec2 expected = projectPoint(p);
		return v.x == doctest::Approx(expected.x).epsilon(0.001) && v.y == doctest::Approx(expected.y).epsilon(0.001);
	};

	SUBCASE("flat: two triangles on the ground, its textures in turn")
	{
		fx.LaunchEffect(914, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.queues.size() == 1);
		REQUIRE(seen.commands[0].size() == 2);
		CHECK(seen.commands[0][0].destinationBlend == 2);
		CHECK(seen.vertices[0][0].diffuse == 0x40ffffff);
		CHECK(near(seen.vertices[0][0], { -10, 1, 10 }));   // the texture's top left
		CHECK(near(seen.vertices[0][1], { 10, 1, 10 }));
		CHECK(seen.vertices[0][0].u == 0);
		uint32_t first = seen.commands[0][0].textureId;
		seen.clear();
		native_effects::stepFrames(3);
		for (int i = 0; i < 3; i++)
			frame(fx, 1);
		CHECK(seen.commands.back()[0].textureId != first);
	}
	SUBCASE("upright: across x, centred where at puts it")
	{
		fx.LaunchEffect(915, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.commands.size() == 1);
		CHECK(near(seen.vertices[0][0], { -5, 20, 0 }));
		CHECK(near(seen.vertices[0][2], { 5, 0, 0 }));
	}
	SUBCASE("params: param1 / 10 its size, param2 degrees its turn")
	{
		float params[4] = { 20, 90, 0, 0 };
		fx.LaunchEffect(916, 1, glm::vec3(0, 0, 0), params);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.commands.size() == 1);
		CHECK(near(seen.vertices[0][0], { -20, 0, -20 }));   // (-20, 20) turned a quarter
		CHECK(near(seen.vertices[0][1], { -20, 0, 20 }));
	}
	SUBCASE("flip mirrors the texture; spin turns it a frame at a time")
	{
		fx.LaunchEffect(917, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		REQUIRE(seen.commands.size() == 1);
		CHECK(seen.vertices[0][0].u == 1);
		CHECK(near(seen.vertices[0][0], { -10, 0, -10 }));   // a quarter turn after one frame
	}
	SUBCASE("no parts: nothing drawn, as the DLL draws nothing")
	{
		fx.LaunchEffect(918, 1, glm::vec3(0, 0, 0), nullptr);
		native_effects::stepFrames(1);
		frame(fx, 1);
		CHECK(seen.queues.empty());
		CHECK(fx.GetDefaultLifetime(918) == 1000);
	}
	native_effects::reset();
}

TEST_CASE("native falling particles: started one after another, back at the top when they land")
{
	files.clear();
	auto fx = start(R"({"effects": {
		"919": {"lifetime": 99999999, "parts": [{"type": "billboards", "textures": ["effect\\leaf.tga"], "size": 2,
			"motion": {"count": 2, "spread": 20, "startUp": 30, "speedUp": -1, "fallTo": 10}}]}
	}})", 1);
	auto centreY = [&](int quad) {
		float y = 0;
		for (int k = 0; k < 4; k++)
			y += seen.vertices.back()[quad * 4 + k].y / 4;
		return y;
	};
	fx.LaunchEffect(919, 1, glm::vec3(0, 0, 0), nullptr);
	native_effects::stepFrames(5);
	frame(fx, 1);
	REQUIRE(seen.commands.back().size() == 1);   // the second starts at frame 10
	CHECK(centreY(0) == doctest::Approx(projectPoint({ 0, 25, 0 }).y).epsilon(0.001));
	seen.clear();
	native_effects::stepFrames(20);   // frame 25: the first fell 25 of its 20, so it's 5 down again
	frame(fx, 1);
	REQUIRE(seen.commands.back().size() == 2);
	CHECK(centreY(0) == doctest::Approx(projectPoint({ 0, 25, 0 }).y).epsilon(0.001));
	CHECK(centreY(1) == doctest::Approx(projectPoint({ 0, 15, 0 }).y).epsilon(0.001));
	native_effects::reset();
}

TEST_CASE("a bad native effect definition is skipped, the others load")
{
	files.clear();
	auto fx = start(R"({"effects": {
		"920": {"parts": [{"type": "billboards", "textures": ["effect\\a.tga"], "color": "not a colour"}]},
		"921": {"parts": [{"type": "beam", "textures": ["effect\\a.tga"], "radius": "four"}]},
		"922": {"lifetime": 77, "parts": [{"type": "beam", "textures": ["effect\\a.tga"]}]}
	}})", 1);
	auto ids = native_effects::definedIds();
	CHECK(std::find(ids.begin(), ids.end(), 920) == ids.end());
	CHECK(std::find(ids.begin(), ids.end(), 921) == ids.end());
	CHECK(fx.GetDefaultLifetime(922) == 77);
	native_effects::reset();
}
