// RagEffects.dll under Wine (docs/adr/0020-rageffects-under-wine.md): the messages between
// the editor and ragfx-host.exe, the helper process, and (when Wine and the host are there)
// the real DLL drawing an effect.
#include <doctest.h>

#include <browedit/platform/HostProcess.h>
#include <browedit/platform/RagfxProtocol.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <thread>

using ragfx::Msg;

TEST_CASE("a ragfx message reads back as it was written")
{
	ragfx::Writer w;
	w.put<int32_t>(-7).put<float>(1.5f).putString("effect\\torch.bmp").putBlob("\x01\x02\x03", 3).put<uint8_t>(9);
	auto message = w.message(Msg::GetData);
	REQUIRE(message.size() == ragfx::HeaderSize + w.bytes.size());

	Msg type;
	uint32_t size;
	REQUIRE(ragfx::parseHeader(message.data(), type, size));
	CHECK(type == Msg::GetData);
	CHECK(size == w.bytes.size());

	ragfx::Reader r(message.data() + ragfx::HeaderSize, size);
	CHECK(r.get<int32_t>() == -7);
	CHECK(r.get<float>() == 1.5f);
	CHECK(r.getString() == "effect\\torch.bmp");
	uint32_t blobSize;
	const uint8_t* blob = r.getBlob(blobSize);
	REQUIRE(blobSize == 3);
	CHECK(blob[2] == 3);
	CHECK(r.get<uint8_t>() == 9);
	CHECK(r.ok);
	CHECK(r.left == 0);
}

TEST_CASE("reading past a ragfx message's end gives zeros and clears ok")
{
	std::vector<uint8_t> payload = { 1, 0 };
	ragfx::Reader r(payload);
	CHECK(r.get<int32_t>() == 0);
	CHECK_FALSE(r.ok);
	CHECK(r.getString().empty());
}

TEST_CASE("a ragfx header with an absurd size is refused")
{
	uint32_t header[2] = { 41, ragfx::MaxPayload + 1 };
	Msg type;
	uint32_t size;
	CHECK_FALSE(ragfx::parseHeader(reinterpret_cast<uint8_t*>(header), type, size));
}

TEST_CASE("the commands the editor sends have known payload sizes, others don't")
{
	CHECK(ragfx::commandPayloadSize(0) == 4);     // destroy object
	CHECK(ragfx::commandPayloadSize(1) == 24);    // camera data
	CHECK(ragfx::commandPayloadSize(2) == 64);    // view projection matrix
	CHECK(ragfx::commandPayloadSize(4) == 12);    // centre
	CHECK(ragfx::commandPayloadSize(5) == 8);     // viewport
	CHECK(ragfx::commandPayloadSize(7) == 16);    // update object position
	CHECK(ragfx::commandPayloadSize(8) == 0);     // init
	CHECK(ragfx::commandPayloadSize(13) == 0);    // render
	CHECK(ragfx::commandPayloadSize(14) == 4);    // on progress
	CHECK(ragfx::commandPayloadSize(17) == 8);    // set active game mode
	CHECK(ragfx::commandPayloadSize(3) == -1);
	CHECK(ragfx::commandPayloadSize(99) == -1);
	CHECK(ragfx::requestInfoOutputSize(0) == 4);
	CHECK(ragfx::requestInfoOutputSize(2) == 8);
	CHECK(ragfx::requestInfoOutputSize(3) == 48);
	CHECK(ragfx::requestInfoOutputSize(4) == 0);
}

TEST_CASE("resourceNamesLength measures whole entries and how many fit")
{
	ragfx::Writer w;
	for (const char* name : { "ab", "cde", "f" })
	{
		w.put<int32_t>(static_cast<int32_t>(std::strlen(name))).putBytes(name, std::strlen(name)).put<uint8_t>(0);
	}
	int fitting;
	CHECK(ragfx::resourceNamesLength(w.bytes.data(), w.bytes.size(), 3, fitting, 1000) == 7 + 8 + 6);
	CHECK(fitting == 3);
	ragfx::resourceNamesLength(w.bytes.data(), w.bytes.size(), 3, fitting, 15);
	CHECK(fitting == 2);
	CHECK(ragfx::resourceNamesLength(w.bytes.data(), 10, 3, fitting, 1000) == 7);   // the second entry is cut off
}

TEST_CASE("HostProcess exchanges messages with a program")
{
	platform::HostProcess cat;
	REQUIRE(cat.start({ "cat" }));
	auto message = ragfx::Writer().put<int32_t>(42).putString("hello").message(Msg::Return);
	REQUIRE(cat.send(message));
	uint32_t type;
	std::vector<uint8_t> payload;
	REQUIRE(cat.receive(type, payload, 5000));
	CHECK(type == static_cast<uint32_t>(Msg::Return));
	ragfx::Reader r(payload);
	CHECK(r.get<int32_t>() == 42);
	CHECK(r.getString() == "hello");
	cat.stop();
	CHECK_FALSE(cat.running());
}

TEST_CASE("HostProcess gives up on a program that says nothing, or has ended")
{
	platform::HostProcess quiet;
	REQUIRE(quiet.start({ "sleep", "5" }));
	uint32_t type;
	std::vector<uint8_t> payload;
	auto start = std::chrono::steady_clock::now();
	CHECK_FALSE(quiet.receive(type, payload, 200));
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
	quiet.stop();

	platform::HostProcess ended;
	REQUIRE(ended.start({ "true" }));
	CHECK_FALSE(ended.receive(type, payload, 5000));
}

TEST_CASE("HostProcess passes environment variables and finds programs in PATH")
{
	CHECK_FALSE(platform::HostProcess::findInPath("sh").empty());
	CHECK(platform::HostProcess::findInPath("no-such-program-browedit").empty());
	CHECK(platform::HostProcess::findInPath("./relative/name") == "./relative/name");

	platform::HostProcess shell;
	// Prints a Return message whose payload is the variable's 4 characters.
	REQUIRE(shell.start({ "sh", "-c", "printf ')\\000\\000\\000\\004\\000\\000\\000%s' \"$RAGFX_TEST\"" }, { { "RAGFX_TEST", "abcd" } }));
	uint32_t type;
	std::vector<uint8_t> payload;
	REQUIRE(shell.receive(type, payload, 5000));
	CHECK(type == 41);
	CHECK(std::string(payload.begin(), payload.end()) == "abcd");
}

// The real thing: data/RagEffects.dll in ragfx-host.exe under Wine, answering its callbacks
// as the editor would (no files, textures 64 x 64). Skipped without Wine or the host (built
// only when MinGW-w64 is installed). Waterfall 349 needs no game files.
namespace
{
	struct WineRagEffects
	{
		platform::HostProcess host;
		bool ready = false;
		int textures = 0, frames = 0, vertices = 0;   // vertices: in the frames since the last count reset

		WineRagEffects()
		{
			namespace fs = std::filesystem;
			std::string wine = platform::HostProcess::findInPath("wine");
			fs::path exe = fs::path(BROWEDIT_BINARY_DIR) / "ragfx-host.exe";
			fs::path dll = fs::path(BROWEDIT_SOURCE_DIR) / "data" / "RagEffects.dll";
			if (wine.empty() || !fs::exists(exe) || !fs::exists(dll))
				return;
			std::string windowsDll = "Z:" + dll.string();
			for (char& c : windowsDll)
				if (c == '/')
					c = '\\';
			std::string prefix = (fs::path(BROWEDIT_BINARY_DIR) / "wineprefix").string();
			fs::create_directories(prefix);
			REQUIRE(host.start({ wine, exe.string(), windowsDll }, { { "WINEPREFIX", prefix }, { "WINEDEBUG", "-all" }, { "WINEDLLOVERRIDES", "mscoree=;mshtml=" } }));
			uint32_t type;
			std::vector<uint8_t> payload;
			REQUIRE(host.receive(type, payload, 180000));
			REQUIRE(type == static_cast<uint32_t>(Msg::Hello));
			ragfx::Reader r(payload);
			CHECK(r.get<uint32_t>() == ragfx::ProtocolVersion);
			bool loaded = r.get<uint8_t>() != 0;
			std::string error = r.getString();
			INFO(error);
			REQUIRE(loaded);
			ready = true;
		}
		~WineRagEffects()
		{
			if (ready)
				call(Msg::Quit, {});
		}

		int32_t call(Msg msg, const ragfx::Writer& args)
		{
			uint32_t type;
			std::vector<uint8_t> payload;
			REQUIRE(host.send(args.message(msg)));
			for (;;)
			{
				REQUIRE(host.receive(type, payload, 20000));
				ragfx::Reader r(payload);
				switch (static_cast<Msg>(type))
				{
				case Msg::Return: return r.get<int32_t>();
				case Msg::GetData: REQUIRE(host.send(ragfx::Writer().put<uint8_t>(0).putBlob(nullptr, 0).message(Msg::ReplyGetData))); break;
				case Msg::CreateTexture:
					textures++;
					REQUIRE(host.send(ragfx::Writer().put<int32_t>(textures).put<uint32_t>(64).put<uint32_t>(64).put<uint32_t>(64).put<uint32_t>(64).message(Msg::ReplyCreateTexture)));
					break;
				case Msg::CreateSpriteTexture: REQUIRE(host.send(ragfx::Writer().put<int32_t>(++textures).message(Msg::ReplyCreateSpriteTexture))); break;
				case Msg::RequestInfo: {
					int requestType = r.get<int32_t>();
					std::vector<uint8_t> zeros(ragfx::requestInfoOutputSize(requestType));
					REQUIRE(host.send(ragfx::Writer().put<uint8_t>(1).putBytes(zeros.data(), zeros.size()).message(Msg::ReplyRequestInfo)));
					break;
				}
				case Msg::RenderCompleted: {
					REQUIRE(payload.size() >= ragfx::QueueHeaderSize);
					uint32_t counts[2];
					std::memcpy(counts, payload.data() + 16, sizeof(counts));
					CHECK(payload.size() == ragfx::QueueHeaderSize + counts[0] * ragfx::CommandSize + counts[1] * ragfx::VertexSize);
					frames++;
					vertices += static_cast<int>(counts[1]);
					break;
				}
				default: FAIL("unexpected message " << type);
				}
			}
		}
		int32_t command(int c, const void* data, size_t size) { return call(Msg::SendCommand, ragfx::Writer().put<int32_t>(c).putBytes(data, size)); }

		// What the editor's effect renderer does for a map: its own game mode, with callbacks.
		void createGameMode(int64_t id)
		{
			command(16, &id, 8);
			command(17, &id, 8);
			call(Msg::RegisterGameModeCallbacks, {});
		}
		// One frame of a game mode, as the renderer draws a map: launching effect 349 as uid
		// `launch` if given; true if the DLL stepped.
		bool frame(int64_t gameMode, int launch = 0)
		{
			// A camera 80 up and 80 back from the origin, looking at it: perspective (45 degrees,
			// 4:3) times look-at times a flip of y, column-major, as the editor sends it.
			float matrix[16];
			float ex = 0, ey = 80, ez = -80, f = 1.0f / std::tan(0.3927f), aspect = 800.0f / 600, n = 1, far = 5000;
			float fx = -ex, fy = -ey, fz = -ez, l = std::sqrt(fx * fx + fy * fy + fz * fz);
			fx /= l; fy /= l; fz /= l;
			float sx = -fz, sy = 0, sz = fx;
			l = std::sqrt(sx * sx + sy * sy + sz * sz);
			sx /= l; sy /= l; sz /= l;
			float ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
			float view[16] = { sx, ux, -fx, 0,  -sy, -uy, fy, 0,  sz, uz, -fz, 0,
				-(sx * ex + sy * ey + sz * ez), -(ux * ex + uy * ey + uz * ez), fx * ex + fy * ey + fz * ez, 1 };
			float projection[16] = { f / aspect, 0, 0, 0,  0, f, 0, 0,  0, 0, (far + n) / (n - far), -1,  0, 0, 2 * far * n / (n - far), 0 };
			for (int c = 0; c < 4; c++)
				for (int r = 0; r < 4; r++)
				{
					float sum = 0;
					for (int k = 0; k < 4; k++)
						sum += projection[k * 4 + r] * view[c * 4 + k];
					matrix[c * 4 + r] = sum;
				}
			float camera[6] = { 0, -45, 0.785f, 0.49f, 5000, 50 };
			float centre[3] = { 0, 0, 0 };
			int viewport[2] = { 800, 600 };
			command(17, &gameMode, 8);
			command(4, centre, sizeof(centre));
			command(1, camera, sizeof(camera));
			command(2, matrix, sizeof(matrix));
			command(5, viewport, sizeof(viewport));
			int mode = 0;
			bool stepped = command(14, &mode, 4) != 0;
			if (stepped && launch)
				call(Msg::LaunchEffect, ragfx::Writer().put<int32_t>(349).put<int32_t>(launch).put<float>(0).put<float>(0).put<float>(0)
					.put<float>(0).put<float>(0).put<float>(0).put<float>(0));
			command(13, nullptr, 0);
			std::this_thread::sleep_for(std::chrono::milliseconds(16));   // the DLL steps by the clock
			return stepped;
		}
	};
}

TEST_CASE("RagEffects.dll draws an effect through ragfx-host.exe under Wine, each map's in its own game mode")
{
	WineRagEffects fx;
	if (!fx.ready)
	{
		MESSAGE("skipped: needs wine, ragfx-host.exe in the build folder and data/RagEffects.dll");
		return;
	}
	fx.command(8, nullptr, 0);   // C_INIT
	fx.call(Msg::RegisterEngineCallbacks, {});
	// Two maps open, as two effect renderers: the waterfall only on the first.
	fx.createGameMode(1111);
	fx.createGameMode(2222);
	bool launched = false;
	for (int i = 0; i < 240 && fx.vertices == 0; i++)
		if (fx.frame(1111, launched ? 0 : 1))
			launched = true;
	CHECK(fx.textures > 0);
	CHECK(fx.frames > 0);
	CHECK(fx.vertices > 0);

	// The second map has no effects: nothing of the first's may show there.
	fx.vertices = 0;
	for (int i = 0; i < 30; i++)
		fx.frame(2222);
	CHECK(fx.vertices == 0);
	fx.vertices = 0;
	for (int i = 0; i < 30; i++)
		fx.frame(1111);
	CHECK(fx.vertices > 0);
}

// The object picker's effect preview makes a game mode of its own and destroys it when it
// closes; the map's game mode, and its effects, must live on.
TEST_CASE("destroying one game mode under Wine leaves the others drawing")
{
	WineRagEffects fx;
	if (!fx.ready)
	{
		MESSAGE("skipped: needs wine, ragfx-host.exe in the build folder and data/RagEffects.dll");
		return;
	}
	fx.command(8, nullptr, 0);
	fx.call(Msg::RegisterEngineCallbacks, {});
	fx.createGameMode(1111);
	bool launched = false;
	for (int i = 0; i < 240 && fx.vertices == 0; i++)
		if (fx.frame(1111, launched ? 0 : 1))
			launched = true;
	REQUIRE(fx.vertices > 0);

	int64_t preview = 3333;
	fx.createGameMode(preview);
	for (int i = 0; i < 10; i++)
		fx.frame(preview);
	fx.command(17, &preview, 8);
	fx.command(18, &preview, 8);   // C_DESTROY_GAMEMODE

	fx.vertices = 0;
	for (int i = 0; i < 60; i++)
		fx.frame(1111);
	CHECK(fx.vertices > 0);
}
