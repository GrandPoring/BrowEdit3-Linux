// effects-capture: runs RagEffects.dll in ragfx-host.exe under Wine, launches one effect
// from a fixed camera and writes what the DLL asked for and drew as JSON: the files and
// textures it loaded, and for chosen frames its render queues (flags, commands, vertices).
// The yardstick for the editor's own map effects (docs/adr/0021-native-map-effects.md).
// With --native it runs the editor's own effects (data/effects/native.json) instead and
// writes the same JSON, for compare.py to set the two side by side.
//
//   browedit_effects_capture --grf /path/data.grf [--grf ...] --effect 47 [--frames 90]
//       [--dump 10,30,60] [--distance 80] [--pitch 45] [--params 1,0,0,0] [--look dx,dz] [--at x,z]
//       [--out capture.json]
//       [--dll data/RagEffects.dll] [--host build/ragfx-host.exe] [--native data/effects/native.json]
//
// --params are the effect's four parameters, as a map gives them (param1 to param4; many
// effects read a size or a turn from them; default 0).
// The camera looks at the map's origin (0, 0, 0 in RSW coordinates, the centre of a
// 40 x 40 tile map) from `distance` away at `pitch` degrees, 800 x 600, 45 degree view.
#include <browedit/components/NativeEffects.h>
#include <browedit/components/RagEffects.h>
#include <browedit/platform/HostProcess.h>
#include <browedit/platform/RagfxProtocol.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Util.h>

namespace
{
	float launchParams[4] = {};   // --params: the effect's param1 to param4
	float lookX = 0, lookZ = 0;   // --look: the camera's target, from the map's centre (RSW units)
	float atX = 0, atZ = 0;       // --at: where the effect is launched (RSW units)
}

#include <json.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <thread>

using ragfx::Msg;
using json = nlohmann::json;

namespace
{
	constexpr int Width = 800, Height = 600;
	constexpr float MapCentreX = 200, MapCentreZ = 210;   // 40 x 40 tiles: 5 * 40, 5 * 40 + 10

	// projection * view * scale(1, -1, 1), column-major, as RswEffectRenderer sends it: the
	// camera at `distance` from the map's centre, `pitch` degrees above it, looking north.
	void viewProjection(float distance, float pitchDegrees, float out[16])
	{
		float pitch = pitchDegrees * 3.14159265f / 180.0f;
		float ex = MapCentreX + lookX, ey = distance * std::sin(pitch), ez = MapCentreZ + lookZ + distance * std::cos(pitch);
		float tx = MapCentreX + lookX, ty = 0, tz = MapCentreZ + lookZ;
		float fx = tx - ex, fy = ty - ey, fz = tz - ez, l = std::sqrt(fx * fx + fy * fy + fz * fz);
		fx /= l; fy /= l; fz /= l;
		// right = forward x up(0,1,0)
		float sx = -fz, sy = 0, sz = fx;
		l = std::sqrt(sx * sx + sy * sy + sz * sz);
		sx /= l; sy /= l; sz /= l;
		float ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
		float view[16] = { sx, ux, -fx, 0,  sy, uy, -fy, 0,  sz, uz, -fz, 0,
			-(sx * ex + sy * ey + sz * ez), -(ux * ex + uy * ey + uz * ez), fx * ex + fy * ey + fz * ez, 1 };
		// scale(1, -1, 1): negate the y column.
		for (int r = 0; r < 4; r++)
			view[4 + r] = -view[4 + r];
		float f = 1.0f / std::tan(22.5f * 3.14159265f / 180.0f), aspect = float(Width) / Height, n = 1, far = 5000;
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

	std::string hex(uint32_t v)
	{
		char b[16];
		std::snprintf(b, sizeof(b), "%08x", v);
		return b;
	}

	// What the editor's own effects asked for and drew (--native), in the DLL capture's shape.
	struct NativeCapture
	{
		json files = json::array(), textures = json::array(), queues = json::array();
		int textureIds = 100;
		bool keepVertices = false;
	};
	NativeCapture native;

	uint8_t* nativeGetData(int mode, const char* path, uint32_t* size)
	{
		std::istream* is = util::FileIO::open(std::string("data\\") + path);
		native.files.push_back({ { "mode", mode }, { "path", util::gameToUtf8(path) }, { "found", is != nullptr } });
		if (!is)
			return nullptr;
		std::stringstream ss;
		ss << is->rdbuf();
		delete is;
		std::string data = ss.str();
		*size = uint32_t(data.size());
		auto* out = new uint8_t[data.size()];
		std::memcpy(out, data.data(), data.size());
		return out;
	}
	void nativeFreeData(uint8_t* data) { delete[] data; }
	int nativeSpriteTexture(unsigned char*, int w, int h, int pixelSize, unsigned char*)
	{
		native.textures.push_back({ { "id", ++native.textureIds }, { "kind", "sprite" }, { "width", w }, { "height", h }, { "pixels", pixelSize } });
		return native.textureIds;
	}
	int nativeTexture(const char* path, uint32_t* w, uint32_t* h, uint32_t* tw, uint32_t* th)
	{
		*w = *h = *tw = *th = 64;
		native.textures.push_back({ { "id", ++native.textureIds }, { "path", util::gameToUtf8(path) }, { "kind", "file" } });
		return native.textureIds;
	}
	bool nativeRequestInfo(int, char*, char*) { return false; }
	void nativeRenderCompleted(RagEffects::RenderQueue* q, RagEffects::RenderCommandData* c, RagEffects::RenderVertex* v)
	{
		json queue = { { "type", q->type }, { "flags", q->flags }, { "discard", q->discardValue }, { "comparison", q->comparisonFunc },
			{ "commands", json::array() }, { "vertexCount", q->numVertices } };
		for (uint32_t i = 0; i < q->commandCount; i++)
			queue["commands"].push_back({ { "vertices", c[i].vertexCount }, { "depth", c[i].depthFlags }, { "src", c[i].sourceBlend },
				{ "dst", c[i].destinationBlend }, { "texture", (int32_t)c[i].textureId }, { "primitive", c[i].primitiveType } });
		if (native.keepVertices)
		{
			queue["vertices"] = json::array();
			for (uint32_t i = 0; i < q->numVertices && i < 4000; i++)
				queue["vertices"].push_back({ v[i].x, v[i].y, v[i].z, v[i].rhw, hex(v[i].diffuse), v[i].u, v[i].v });
		}
		native.queues.push_back(queue);
	}

	int captureNative(const std::string& definitions, int effect, int frames, float distance, float pitch, const std::set<int>& dump, const std::string& out)
	{
		if (!native_effects::load(definitions))
			return 1;
		native_effects::setManualClock(true);
		auto fx = native_effects::functions();
		RagEffects::EngineCallbacks engine{ nativeFreeData, nativeGetData };
		RagEffects::GameModeCallbacks callbacks{ nativeSpriteTexture, nativeTexture, nativeRenderCompleted, nativeRequestInfo };
		int64_t gameMode = 1;
		fx.SendCommand(RagEffects::C_INIT, nullptr);
		fx.RegisterEngineCallbacks(&engine);
		fx.SendCommand(RagEffects::C_CREATE_GAMEMODE, &gameMode);
		fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &gameMode);
		fx.RegisterGameModeCallbacks(&callbacks);

		json result, dumps = json::array(), stats = json::array();
		result["effect"] = effect;
		result["native"] = true;
		result["camera"] = { { "distance", distance }, { "pitch", pitch }, { "width", Width }, { "height", Height }, { "fov", 45 } };
		result["defaultLifetime"] = fx.GetDefaultLifetime(effect);
		float matrix[16];
		viewProjection(distance, pitch, matrix);
		result["matrix"] = std::vector<float>(matrix, matrix + 16);
		float centre[3] = { MapCentreX, 0, MapCentreZ };
		int viewport[2] = { Width, Height };
		bool launched = false;
		for (int frame = 0; frame < frames; frame++)
		{
			fx.SendCommand(RagEffects::C_SET_ACTIVE_GAMEMODE, &gameMode);
			fx.SendCommand(RagEffects::C_SET_BROWEDIT_CENTER, centre);
			fx.SendCommand(RagEffects::C_SET_VIEW_PROJECTION_MAT, matrix);
			fx.SendCommand(RagEffects::C_SET_VIEWPORT_SIZE, viewport);
			native_effects::stepFrames(1);
			int mode = 0;
			fx.SendCommand(RagEffects::C_ON_PROGRESS, &mode);
			if (!launched)
			{
				fx.LaunchEffect(effect, 1, glm::vec3(atX, 0, atZ), launchParams);
				launched = true;
			}
			native.queues = json::array();
			native.keepVertices = dump.count(frame) > 0;
			fx.SendCommand(RagEffects::C_RENDER, nullptr);
			stats.push_back({ { "frame", frame }, { "objects", fx.GetObjectCount() }, { "queues", native.queues.size() } });
			if (dump.count(frame))
				dumps.push_back({ { "frame", frame }, { "queues", native.queues } });
		}
		result["files"] = native.files;
		result["textures"] = native.textures;
		result["requests"] = json::array();
		result["frames"] = stats;
		result["dumps"] = dumps;
		std::ofstream(out) << result.dump(1);
		std::cout << "wrote " << out << " (native): " << native.files.size() << " files, " << native.textures.size() << " textures, " << dumps.size() << " dumped frames" << std::endl;
		native_effects::reset();
		return 0;
	}
}

int main(int argc, char** argv)
{
	std::vector<std::string> grfs;
	int effect = 47, frames = 90;
	float distance = 80, pitch = 45;
	std::set<int> dump = { 10, 30, 60 };
	std::string out = "capture.json", dll = "data/RagEffects.dll", hostExe = "build/ragfx-host.exe", nativeDefinitions;
	for (int i = 1; i + 1 < argc; i += 2)
	{
		std::string a = argv[i], v = argv[i + 1];
		if (a == "--grf") grfs.push_back(v);
		else if (a == "--effect") effect = std::stoi(v);
		else if (a == "--frames") frames = std::stoi(v);
		else if (a == "--distance") distance = std::stof(v);
		else if (a == "--pitch") pitch = std::stof(v);
		else if (a == "--out") out = v;
		else if (a == "--dll") dll = v;
		else if (a == "--host") hostExe = v;
		else if (a == "--native") nativeDefinitions = v;
		else if (a == "--look" || a == "--at")
		{
			std::stringstream ss(v);
			std::string xs, zs;
			std::getline(ss, xs, ',');
			std::getline(ss, zs, ',');
			float x = std::stof(xs), z = zs.empty() ? 0 : std::stof(zs);
			(a == "--look" ? lookX : atX) = x;
			(a == "--look" ? lookZ : atZ) = z;
		}
		else if (a == "--params")
		{
			std::stringstream ss(v);
			int k = 0;
			for (std::string n; std::getline(ss, n, ',') && k < 4;)
				launchParams[k++] = std::stof(n);
		}
		else if (a == "--dump")
		{
			dump.clear();
			std::stringstream ss(v);
			for (std::string n; std::getline(ss, n, ',');)
				dump.insert(std::stoi(n));
		}
		else { std::cerr << "unknown option " << a << std::endl; return 2; }
	}

	util::FileIO::begin();
	for (auto& g : grfs)
		util::FileIO::addGrf(g);
	util::FileIO::end();
	if (!nativeDefinitions.empty())
		return captureNative(nativeDefinitions, effect, frames, distance, pitch, dump, out);

	namespace fs = std::filesystem;
	std::string wine = platform::HostProcess::findInPath("wine");
	if (wine.empty() || !fs::exists(dll) || !fs::exists(hostExe))
	{
		std::cerr << "needs wine, " << dll << " and " << hostExe << std::endl;
		return 1;
	}
	std::string windowsDll = "Z:" + fs::absolute(dll).string();
	for (char& c : windowsDll)
		if (c == '/')
			c = '\\';
	const char* prefixSetting = std::getenv("BROWEDIT_WINEPREFIX");
	std::string prefix = prefixSetting ? prefixSetting : (fs::temp_directory_path() / "browedit-capture-wine").string();
	fs::create_directories(prefix);

	platform::HostProcess host;
	if (!host.start({ wine, fs::absolute(hostExe).string(), windowsDll }, { { "WINEPREFIX", prefix }, { "WINEDEBUG", "-all" }, { "WINEDLLOVERRIDES", "mscoree=;mshtml=" } }))
		return 1;
	uint32_t type;
	std::vector<uint8_t> payload;
	if (!host.receive(type, payload, 180000) || type != static_cast<uint32_t>(Msg::Hello))
	{
		std::cerr << "no hello from the host" << std::endl;
		return 1;
	}

	json result;
	result["effect"] = effect;
	result["camera"] = { { "distance", distance }, { "pitch", pitch }, { "width", Width }, { "height", Height }, { "fov", 45 } };
	json files = json::array(), textures = json::array(), requests = json::array(), dumps = json::array(), stats = json::array();
	int frame = 0, textureIds = 100;
	json frameQueues;

	auto call = [&](Msg msg, const ragfx::Writer& args) -> int32_t {
		if (!host.send(args.message(msg)))
			throw std::runtime_error("host gone");
		for (;;)
		{
			if (!host.receive(type, payload, 20000))
				throw std::runtime_error("no answer");
			ragfx::Reader r(payload);
			switch (static_cast<Msg>(type))
			{
			case Msg::Return: return r.get<int32_t>();
			case Msg::GetData: {
				int mode = r.get<int32_t>();
				std::string path = r.getString();
				std::istream* is = util::FileIO::open("data\\" + path);
				std::string data;
				if (is)
				{
					std::stringstream ss;
					ss << is->rdbuf();
					data = ss.str();
					delete is;
				}
				files.push_back({ { "mode", mode }, { "path", util::gameToUtf8(path) }, { "found", is != nullptr }, { "size", data.size() } });
				host.send(ragfx::Writer().put<uint8_t>(is ? 1 : 0).putBlob(data.data(), data.size()).message(Msg::ReplyGetData));
				break;
			}
			case Msg::CreateTexture: {
				std::string path = r.getString();
				// Sizes from the file when it's there (BMP/TGA headers aren't read here: 0 means unknown).
				int id = ++textureIds;
				textures.push_back({ { "id", id }, { "path", util::gameToUtf8(path) }, { "kind", "file" } });
				host.send(ragfx::Writer().put<int32_t>(id).put<uint32_t>(64).put<uint32_t>(64).put<uint32_t>(64).put<uint32_t>(64).message(Msg::ReplyCreateTexture));
				break;
			}
			case Msg::CreateSpriteTexture: {
				int w = r.get<int32_t>(), h = r.get<int32_t>(), pixelSize = r.get<int32_t>();
				bool palette = r.get<uint8_t>() != 0;
				int id = ++textureIds;
				textures.push_back({ { "id", id }, { "kind", "sprite" }, { "width", w }, { "height", h }, { "pixels", pixelSize }, { "palette", palette } });
				host.send(ragfx::Writer().put<int32_t>(id).message(Msg::ReplyCreateSpriteTexture));
				break;
			}
			case Msg::RequestInfo: {
				int requestType = r.get<int32_t>();
				float in[2] = {};
				if (const uint8_t* p = r.getBytes(8))
					std::memcpy(in, p, 8);
				requests.push_back({ { "type", requestType }, { "in", { in[0], in[1] } } });
				std::vector<uint8_t> zeros(ragfx::requestInfoOutputSize(requestType));
				host.send(ragfx::Writer().put<uint8_t>(1).putBytes(zeros.data(), zeros.size()).message(Msg::ReplyRequestInfo));
				break;
			}
			case Msg::RenderCompleted: {
				uint32_t q[6];
				std::memcpy(q, payload.data(), sizeof(q));
				float discard;
				std::memcpy(&discard, payload.data() + 8, 4);
				const uint8_t* commands = payload.data() + ragfx::QueueHeaderSize;
				const uint8_t* vertices = commands + q[4] * ragfx::CommandSize;
				json queue = { { "type", q[0] }, { "flags", q[1] }, { "discard", discard }, { "comparison", (int)q[3] }, { "commands", json::array() }, { "vertices", json::array() } };
				for (uint32_t c = 0; c < q[4]; c++)
				{
					int32_t vc; uint32_t ic, src, dst, tex, prim; uint16_t depth;
					const uint8_t* p = commands + c * ragfx::CommandSize;
					std::memcpy(&vc, p, 4); std::memcpy(&ic, p + 4, 4); std::memcpy(&depth, p + 8, 2);
					std::memcpy(&src, p + 12, 4); std::memcpy(&dst, p + 16, 4); std::memcpy(&tex, p + 20, 4); std::memcpy(&prim, p + 24, 4);
					queue["commands"].push_back({ { "vertices", vc }, { "depth", depth }, { "src", src }, { "dst", dst }, { "texture", (int32_t)tex }, { "primitive", prim } });
				}
				bool keep = dump.count(frame) > 0;
				for (uint32_t v = 0; keep && v < q[5] && v < 4000; v++)
				{
					float f[4], uv[2]; uint32_t diffuse, specular;
					const uint8_t* p = vertices + v * ragfx::VertexSize;
					std::memcpy(f, p, 16); std::memcpy(&diffuse, p + 16, 4); std::memcpy(&specular, p + 20, 4); std::memcpy(uv, p + 24, 8);
					queue["vertices"].push_back({ f[0], f[1], f[2], f[3], hex(diffuse), uv[0], uv[1] });
				}
				queue["vertexCount"] = q[5];
				if (!keep)
					queue.erase("vertices");
				frameQueues.push_back(queue);
				break;
			}
			default:
				throw std::runtime_error("unexpected message " + std::to_string(type));
			}
		}
	};
	auto command = [&](int c, const void* data, size_t size) { return call(Msg::SendCommand, ragfx::Writer().put<int32_t>(c).putBytes(data, size)); };

	try
	{
		command(8, nullptr, 0);
		call(Msg::RegisterEngineCallbacks, {});
		int64_t gameMode = 1;
		command(16, &gameMode, 8);
		command(17, &gameMode, 8);
		call(Msg::RegisterGameModeCallbacks, {});
		result["defaultLifetime"] = call(Msg::GetDefaultLifetime, ragfx::Writer().put<int32_t>(effect));

		float matrix[16];
		viewProjection(distance, pitch, matrix);
		result["matrix"] = std::vector<float>(matrix, matrix + 16);
		float camera[6] = { 0, -pitch, 0.785398f, 1.0f, 5000, distance / 2 };
		float centre[3] = { MapCentreX, 0, MapCentreZ };
		int viewport[2] = { Width, Height };
		bool launched = false;
		auto start = std::chrono::steady_clock::now();
		while (frame < frames)
		{
			command(17, &gameMode, 8);
			command(4, centre, sizeof(centre));
			command(1, camera, sizeof(camera));
			command(2, matrix, sizeof(matrix));
			command(5, viewport, sizeof(viewport));
			int mode = 0;
			bool stepped = command(14, &mode, 4) != 0;
			if (stepped)
			{
				if (!launched)
				{
					ragfx::Writer w;
					w.put<int32_t>(effect).put<int32_t>(1).put<float>(atX).put<float>(0).put<float>(atZ);
					for (float p : launchParams)
						w.put<float>(p);
					call(Msg::LaunchEffect, w);
					launched = true;
				}
				frameQueues = json::array();
				command(13, nullptr, 0);
				stats.push_back({ { "frame", frame }, { "objects", call(Msg::GetObjectCount, {}) }, { "queues", frameQueues.size() } });
				if (dump.count(frame))
					dumps.push_back({ { "frame", frame }, { "queues", frameQueues } });
				frame++;
			}
			std::this_thread::sleep_until(start + std::chrono::milliseconds(17 * (frame + 1)));
		}
		call(Msg::Quit, {});
	}
	catch (const std::exception& e)
	{
		std::cerr << "capture stopped: " << e.what() << std::endl;
		result["error"] = e.what();
	}
	result["files"] = files;
	result["textures"] = textures;
	result["requests"] = requests;
	result["frames"] = stats;
	result["dumps"] = dumps;
	std::ofstream(out) << result.dump(1);
	std::cout << "wrote " << out << ": " << files.size() << " files, " << textures.size() << " textures, " << dumps.size() << " dumped frames" << std::endl;
	return result.contains("error") ? 1 : 0;
}
