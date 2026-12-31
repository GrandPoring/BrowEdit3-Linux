#include "RagEffects.h"
#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/util/FileIO.h>

#include <iostream>
#include <format>
#include <json.hpp>
#include <browedit/components/NativeEffects.h>

#ifndef _WIN32
#include <browedit/platform/HostProcess.h>
#include <browedit/platform/RagfxProtocol.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>

// Linux: RagEffects.dll runs in ragfx-host.exe under Wine (docs/adr/0020-rageffects-under-wine.md).
// The DLL's functions become calls over the host's stdin and stdout; its callbacks come back
// as messages, answered here with the editor's own callbacks, as the DLL would call them.
namespace
{
	using ragfx::Msg;

	struct Host
	{
		platform::HostProcess process;
		bool dead = false;
		RagEffects::EngineCallbacks* engine = nullptr;
		std::map<std::intptr_t, RagEffects::GameModeCallbacks*> gameModes;   // the DLL keeps one set per game mode
		std::intptr_t activeGameMode = 0;
	};
	Host* host = nullptr;
	constexpr int CallTimeoutMs = 15000;

	// BROWEDIT_RAGFX_DEBUG=1: how many messages of each kind went by, every 5 seconds.
	void countMessage(const char* what)
	{
		static const bool debug = [] { const char* v = std::getenv("BROWEDIT_RAGFX_DEBUG"); return v && *v == '1'; }();
		if (!debug)
			return;
		static std::map<std::string, int> counts;
		static auto last = std::chrono::steady_clock::now();
		counts[what]++;
		if (std::chrono::steady_clock::now() - last > std::chrono::seconds(5))
		{
			std::cerr << "RagEffects host:";
			for (auto& [name, count] : counts)
				std::cerr << " " << name << " " << count;
			std::cerr << std::endl;
			counts.clear();
			last = std::chrono::steady_clock::now();
		}
	}
	constexpr int HelloTimeoutMs = 180000;   // the first start makes Wine's prefix
	constexpr size_t ResourceNamesLimit = 1 << 16;   // RagEffects::getResourceNames' buffer

	void hostDied(const char* why)
	{
		if (!host->dead)
			std::cerr << "RagEffects: the effects host stopped (" << why << "); effects show as markers until a restart" << std::endl;
		host->dead = true;
		host->process.stop();
	}

	RagEffects::GameModeCallbacks* activeCallbacks()
	{
		auto it = host->gameModes.find(host->activeGameMode);
		return it == host->gameModes.end() ? nullptr : it->second;
	}

	bool reply(Msg type, const ragfx::Writer& w)
	{
		return host->process.send(w.message(type));
	}

	// Answers one of the DLL's callbacks; false on a message that makes no sense.
	bool answerCallback(uint32_t type, const std::vector<uint8_t>& payload)
	{
		ragfx::Reader r(payload);
		countMessage(("callback " + std::to_string(type)).c_str());
		switch (static_cast<Msg>(type))
		{
		case Msg::GetData: {
			int mode = r.get<int32_t>();
			std::string path = r.getString();
			uint32_t size = 0;
			uint8_t* data = host->engine ? host->engine->GetData(mode, path.c_str(), &size) : nullptr;
			ragfx::Writer w;
			w.put<uint8_t>(data ? 1 : 0).putBlob(data, data ? size : 0);
			if (data)
				host->engine->FreeData(data);
			return reply(Msg::ReplyGetData, w);
		}
		case Msg::CreateTexture: {
			std::string path = r.getString();
			uint32_t width = 0, height = 0, textureWidth = 0, textureHeight = 0;
			int id = -1;
			if (auto callbacks = activeCallbacks())
				id = callbacks->CreateTexture(path.c_str(), &width, &height, &textureWidth, &textureHeight);
			return reply(Msg::ReplyCreateTexture, ragfx::Writer().put<int32_t>(id).put(width).put(height).put(textureWidth).put(textureHeight));
		}
		case Msg::CreateSpriteTexture: {
			int width = r.get<int32_t>();
			int height = r.get<int32_t>();
			int pixelSize = r.get<int32_t>();
			bool hasPalette = r.get<uint8_t>() != 0;
			std::vector<unsigned char> palette;
			if (hasPalette)
				if (const uint8_t* p = r.getBytes(ragfx::PaletteSize))
					palette.assign(p, p + ragfx::PaletteSize);
			uint32_t count;
			const uint8_t* p = r.getBlob(count);
			std::vector<unsigned char> pixels(p, p + count);
			size_t needed = hasPalette ? static_cast<size_t>(pixelSize) : static_cast<size_t>(width) * height * 4;
			int id = -1;
			auto callbacks = activeCallbacks();
			if (callbacks && r.ok && width > 0 && height > 0 && pixels.size() >= needed && (!hasPalette || palette.size() == ragfx::PaletteSize))
				id = callbacks->CreateSpriteTexture(hasPalette ? palette.data() : nullptr, width, height, pixelSize, pixels.data());
			return reply(Msg::ReplyCreateSpriteTexture, ragfx::Writer().put<int32_t>(id));
		}
		case Msg::RequestInfo: {
			int requestType = r.get<int32_t>();
			char input[ragfx::RequestInfoInputSize] = {};
			if (const uint8_t* p = r.getBytes(sizeof(input)))
				std::memcpy(input, p, sizeof(input));
			char output[64] = {};
			auto callbacks = activeCallbacks();
			bool ok = callbacks && callbacks->RequestInfo(requestType, input, output);
			return reply(Msg::ReplyRequestInfo, ragfx::Writer().put<uint8_t>(ok ? 1 : 0).putBytes(output, ragfx::requestInfoOutputSize(requestType)));
		}
		case Msg::RenderCompleted: {
			if (payload.size() < ragfx::QueueHeaderSize)
				return false;
			RagEffects::RenderQueue queue;
			static_assert(sizeof(RagEffects::RenderQueue) == ragfx::QueueHeaderSize);
			static_assert(sizeof(RagEffects::RenderCommandData) == ragfx::CommandSize);
			static_assert(sizeof(RagEffects::RenderVertex) == ragfx::VertexSize);
			std::memcpy(&queue, payload.data(), sizeof(queue));
			size_t commands = static_cast<size_t>(queue.commandCount) * ragfx::CommandSize;
			size_t vertices = static_cast<size_t>(queue.numVertices) * ragfx::VertexSize;
			if (payload.size() != ragfx::QueueHeaderSize + commands + vertices)
				return false;
			// The structs are packed, so they can be read where they are.
			auto* commandData = reinterpret_cast<RagEffects::RenderCommandData*>(const_cast<uint8_t*>(payload.data()) + ragfx::QueueHeaderSize);
			auto* vertexData = reinterpret_cast<RagEffects::RenderVertex*>(const_cast<uint8_t*>(payload.data()) + ragfx::QueueHeaderSize + commands);
			if (auto callbacks = activeCallbacks())
				callbacks->RenderCompleted(&queue, commandData, vertexData);
			return true;
		}
		default:
			return false;
		}
	}

	// Sends a call and answers the DLL's callbacks until it returns; false if the host is gone.
	bool call(Msg type, const ragfx::Writer& args, std::vector<uint8_t>& result)
	{
		if (!host || host->dead)
			return false;
		countMessage(type == Msg::SendCommand ? ("command " + std::to_string(ragfx::Reader(args.bytes).get<int32_t>())).c_str() : ("call " + std::to_string(static_cast<uint32_t>(type))).c_str());
		if (!host->process.send(args.message(type)))
		{
			hostDied("it stopped reading");
			return false;
		}
		for (;;)
		{
			uint32_t messageType;
			std::vector<uint8_t> payload;
			if (!host->process.receive(messageType, payload, CallTimeoutMs))
			{
				hostDied("no answer");
				return false;
			}
			if (static_cast<Msg>(messageType) == Msg::Return)
			{
				result = std::move(payload);
				return true;
			}
			if (!answerCallback(messageType, payload))
			{
				hostDied("a message that made no sense");
				return false;
			}
		}
	}

	int callInt(Msg type, const ragfx::Writer& args = {})
	{
		std::vector<uint8_t> result;
		return call(type, args, result) ? ragfx::Reader(result).get<int32_t>() : 0;
	}

	// Stand-ins for the DLL's functions, with the same signatures.
	int hostGetObjectCount() { return callInt(Msg::GetObjectCount); }

	int hostGetDefaultLifetime(int effectId) { return callInt(Msg::GetDefaultLifetime, ragfx::Writer().put<int32_t>(effectId)); }

	void hostLaunchEffect(int effectId, int rid, glm::vec3 position, float* parameters)
	{
		ragfx::Writer w;
		w.put<int32_t>(effectId).put<int32_t>(rid).put<float>(position.x).put<float>(position.y).put<float>(position.z);
		for (int i = 0; i < 4; i++)
			w.put<float>(parameters ? parameters[i] : 0.0f);
		callInt(Msg::LaunchEffect, w);
	}

	bool hostSendCommand(int command, void* message)
	{
		int size = ragfx::commandPayloadSize(command);
		if (size < 0)
		{
			static std::set<int> warned;
			if (warned.insert(command).second)
				std::cerr << "RagEffects: command " << command << " isn't passed to the effects host" << std::endl;
			return false;
		}
		if (!message)
			size = 0;
		if (message && (command == RagEffects::C_SET_ACTIVE_GAMEMODE || command == RagEffects::C_DESTROY_GAMEMODE))
		{
			std::intptr_t id;
			std::memcpy(&id, message, sizeof(id));
			if (command == RagEffects::C_SET_ACTIVE_GAMEMODE)
				host->activeGameMode = id;
			else
				host->gameModes.erase(id);
		}
		return callInt(Msg::SendCommand, ragfx::Writer().put<int32_t>(command).putBytes(message, static_cast<size_t>(size))) != 0;
	}

	void hostRegisterEngineCallbacks(RagEffects::EngineCallbacks* callbacks)
	{
		host->engine = callbacks;
		callInt(Msg::RegisterEngineCallbacks);
	}

	void hostRegisterGameModeCallbacks(RagEffects::GameModeCallbacks* callbacks)
	{
		host->gameModes[host->activeGameMode] = callbacks;
		callInt(Msg::RegisterGameModeCallbacks);
	}

	int hostGetResourceNames(unsigned char* output)
	{
		std::vector<uint8_t> result;
		if (!call(Msg::GetResourceNames, {}, result))
			return 0;
		ragfx::Reader r(result);
		int count = r.get<int32_t>();
		uint32_t size;
		const uint8_t* names = r.getBlob(size);
		int fitting;
		ragfx::resourceNamesLength(names, size, count, fitting, ResourceNamesLimit);
		int all;
		size_t length = ragfx::resourceNamesLength(names, size, fitting, all, ResourceNamesLimit);
		if (names && length)
			std::memcpy(output, names, length);
		return fitting;
	}

	std::string cacheFolder()
	{
		if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
			return xdg;
		const char* home = std::getenv("HOME");
		return std::string(home ? home : "/tmp") + "/.cache";
	}
}

bool RagEffects::startHost()
{
	namespace fs = std::filesystem;
	// Optional: the settings' "Effect previews under Wine", or BROWEDIT_RAGFX=wine / off for one run.
	bool allowed = wineAllowed;
	if (const char* setting = std::getenv("BROWEDIT_RAGFX"); setting && *setting)
		allowed = std::string(setting) == "wine";
	if (!allowed)
		return false;

	std::error_code ec;
	std::string wine = platform::HostProcess::findInPath("wine");
	fs::path dll = fs::absolute("data/RagEffects.dll", ec);
	fs::path exe;
	std::vector<fs::path> places = { "ragfx-host.exe", "data/ragfx-host.exe" };
	if (fs::path self = fs::read_symlink("/proc/self/exe", ec); !ec)
		places.push_back(self.parent_path() / "ragfx-host.exe");
	for (auto& place : places)
		if (fs::exists(place, ec))
		{
			exe = fs::absolute(place, ec);
			break;
		}
	std::string why;
	if (!fs::exists(dll, ec))
		why = "data/RagEffects.dll not found";
	else if (exe.empty())
		why = "ragfx-host.exe not found";
	else if (wine.empty())
		why = "Wine isn't installed (wine not found)";
	if (!why.empty())
	{
		std::cerr << "Effects under Wine not started: " << why << "; the editor draws them itself" << std::endl;
		return false;
	}

	const char* prefixSetting = std::getenv("BROWEDIT_WINEPREFIX");
	std::string prefix = prefixSetting && *prefixSetting ? prefixSetting : cacheFolder() + "/browedit3/wine";
	fs::create_directories(prefix, ec);
	std::string windowsDll = "Z:" + dll.string();
	for (char& c : windowsDll)
		if (c == '/')
			c = '\\';

	std::cerr << "Effect previews: starting RagEffects.dll under Wine (the first time takes a while)" << std::endl;
	host = new Host();
	bool started = host->process.start({ wine, exe.string(), windowsDll },
		{ { "WINEPREFIX", prefix }, { "WINEDEBUG", "-all" }, { "WINEDLLOVERRIDES", "mscoree=;mshtml=" } });
	uint32_t type = 0;
	std::vector<uint8_t> payload;
	if (started && host->process.receive(type, payload, HelloTimeoutMs) && static_cast<Msg>(type) == Msg::Hello)
	{
		ragfx::Reader r(payload);
		uint32_t version = r.get<uint32_t>();
		bool loaded = r.get<uint8_t>() != 0;
		std::string error = r.getString();
		if (version == ragfx::ProtocolVersion && loaded)
		{
			GetObjectCount = hostGetObjectCount;
			GetDefaultLifetime = hostGetDefaultLifetime;
			LaunchEffect = hostLaunchEffect;
			SendCommand = hostSendCommand;
			RegisterEngineCallbacks = hostRegisterEngineCallbacks;
			RegisterGameModeCallbacks = hostRegisterGameModeCallbacks;
			GetResourceNames = hostGetResourceNames;
			_hosted = true;
			return true;
		}
		why = version != ragfx::ProtocolVersion ? "ragfx-host.exe is from another version" : error;
	}
	else
		why = started ? "the host didn't answer" : "couldn't start wine";
	std::cerr << "Effects under Wine not started: " << why << "; the editor draws them itself" << std::endl;
	host->process.stop();
	delete host;
	host = nullptr;
	return false;
}

void RagEffects::stopHost()
{
	if (!host)
		return;
	if (!host->dead && host->process.send(ragfx::Writer().message(Msg::Quit)))
	{
		uint32_t type;
		std::vector<uint8_t> payload;
		host->process.receive(type, payload, 2000);
	}
	host->process.stop();
	delete host;
	host = nullptr;
	_hosted = false;
}
#endif

RagEffects::RagEffects() {
#ifdef _WIN32
	const char* places[] = { "RagEffects.dll", "data\\RagEffects.dll" };
#else
	// dlopen only looks in the current folder when the name has a slash (docs/adr/0008).
	const char* places[] = { "./libRagEffects.so", "data/libRagEffects.so" };
#endif
	// Which engine draws the game's effects (docs/adr/0021-native-map-effects.md): the
	// library where there is one (Windows), else on Linux the Windows one under Wine if the
	// settings ask for it (ADR 0020), else the editor's own. BROWEDIT_RAGFX=native, wine or
	// off picks one for a run. Never mixed: one engine draws every effect.
	const char* choiceSetting = std::getenv("BROWEDIT_RAGFX");
	std::string choice = choiceSetting ? choiceSetting : "";
	if (choice == "off")
		return;
	if (choice != "native")
		for (const char* place : places)
			if (_library.open(place))
				break;

	if (!_library.isOpen()) {
		auto registerEngine = [this]() {
			SendCommand(RagEffectsCommands::C_INIT, 0);
			s_activeInstance = this;
			_engineCallbacks.FreeData = [](uint8_t* data) { s_activeInstance->OnFreeData(data); };
			_engineCallbacks.GetData = [](int mode, const char* path, uint32_t* outSize) { return s_activeInstance->OnGetData(mode, path, outSize); };
			RegisterEngineCallbacks(&_engineCallbacks);
		};
#ifndef _WIN32
		// No Linux build of the library: the Windows one under Wine, if asked for.
		if (choice != "native" && startHost()) {
			registerEngine();
			return;
		}
#endif
		if (native_effects::install(*this)) {
			_native = true;
			registerEngine();
		}
		return;
	}

	// Every function must be there; with one missing, run without effect previews (docs/adr/0008).
	std::string missing;
	auto need = [&](const char* name, auto& function) {
		if (!_library.get(name, function) && missing.empty())
			missing = name;
	};
	need("GetObjectCount", GetObjectCount);
	need("GetDefaultLifetime", GetDefaultLifetime);
	need("LaunchEffect", LaunchEffect);
	need("SendCommand", SendCommand);
	need("RegisterEngineCallbacks", RegisterEngineCallbacks);
	need("RegisterGameModeCallbacks", RegisterGameModeCallbacks);
	need("GetResourceNames", GetResourceNames);
	if (!missing.empty()) {
		std::cerr << "RagEffects: " << missing << " not found in the library; effect previews are off" << std::endl;
		GetObjectCount = nullptr;
		GetDefaultLifetime = nullptr;
		LaunchEffect = nullptr;
		SendCommand = nullptr;
		RegisterEngineCallbacks = nullptr;
		RegisterGameModeCallbacks = nullptr;
		GetResourceNames = nullptr;
		_library.close();
		return;
	}

	SendCommand(RagEffectsCommands::C_INIT, 0);

	s_activeInstance = this;

	_engineCallbacks.FreeData = [](uint8_t* data) {
		s_activeInstance->OnFreeData(data);
	};

	_engineCallbacks.GetData = [](int mode, const char* path, uint32_t* outSize) {
		return s_activeInstance->OnGetData(mode, path, outSize);
	};

	RegisterEngineCallbacks(&_engineCallbacks);
}

RagEffects::~RagEffects() {
#ifndef _WIN32
	stopHost();
#endif
	_library.close();
}

void RagEffects::OnFreeData(uint8_t* data) {
	delete[] data;
}

uint8_t* RagEffects::OnGetData(int mode, const char* path, uint32_t* outSize) {
	std::string path_s = "data\\" + std::string(path);

	std::istream* is = util::FileIO::open(path_s);
	*outSize = 0;

	if (!is) {
		if (missingResources.find(path_s) == missingResources.end()) {
			std::cerr << "OnGetData: Could not open " << path_s << std::endl;
			missingResources.insert(path_s);
		}
		return nullptr;
	}

	is->seekg(0, std::ios_base::end);
	std::size_t len = is->tellg();

	char* buffer = new char[len];
	is->seekg(0, std::ios_base::beg);
	is->read(buffer, len);
	delete is;

	*outSize = (std::uint32_t)len;
	return reinterpret_cast<uint8_t*>(buffer);
}

bool RagEffects::GetGroundVertics(Gat& gat, Gnd& gnd, glm::vec3 nwvert[], int cx, int cy) {
	int gndX = cx >> 1;
	int gndY = cy >> 1;

	if (!gnd.inMap(glm::vec2(gndX, gndY)) || !gat.inMap(glm::vec2(cx, cy)))
		return false;

	const float zoom = 10;

	int gndHalfWidth = gnd.width / 2;
	int gndHalfHeight = gnd.height / 2;

	nwvert[0].x = (gndX - gndHalfWidth) * zoom;
	nwvert[0].z = (gndY - gndHalfHeight) * zoom;

	nwvert[1].x = (gndX - gndHalfWidth + 1) * zoom;
	nwvert[1].z = (gndY - gndHalfHeight) * zoom;

	nwvert[2].x = (gndX - gndHalfWidth) * zoom;
	nwvert[2].z = (gndY - gndHalfHeight + 1) * zoom;

	nwvert[3].x = (gndX - gndHalfWidth + 1) * zoom;
	nwvert[3].z = (gndY - gndHalfHeight + 1) * zoom;

	auto cell = gat.cubes[cx][cy];

	for (int i = 0; i < 4; i++) {
		nwvert[i].y = cell->heights[i];
	}

	return true;
}

void RagEffects::loadJsonData() {
	if (json_loaded)
		return;

	auto effects = util::FileIO::getJson("data\\effects\\effects.json");
	effectInfos.reserve(effects.size());

	for (auto it = effects.begin(); it != effects.end(); ++it) {
		int id = std::stoi(it.key());

		auto effectInfo = &effectInfos[id];
		effectInfo->identifier = it.value().value("id", "");
		effectInfo->desc = it.value().value("desc", "");
	}

	json_loaded = true;
}

std::string RagEffects::effectIdToIdentifier(int id) {
	if (!json_loaded) {
		loadJsonData();
	}

	if (auto it = effectInfos.find(id); it != effectInfos.end()) {
		EffectInfo& info = it->second;
		return info.identifier;
	}

	return std::format("EF_UNK_{}", id);
}

std::string RagEffects::effectIdToDesc(int id) {
	if (!json_loaded) {
		loadJsonData();
	}

	if (auto it = effectInfos.find(id); it != effectInfos.end()) {
		EffectInfo& info = it->second;
		return info.desc;
	}

	return "";
}

std::vector<std::string> RagEffects::getResourceNames() {
	if (!IsLoaded())
		return {};
	std::vector<unsigned char> buffer(1 << 16);   // the DLL writes as many names as it has
	unsigned char* data = buffer.data();

	int total = GetResourceNames(data);
	int offset = 0;

	std::vector<std::string> resources;

	for (int i = 0; i < total; i++) {
		int len = *reinterpret_cast<int*>(data + offset);
		offset += 4;

		std::string r = util::gameToUtf8(std::string(reinterpret_cast<char*>(data + offset), len));
		offset += len + 1;
		resources.push_back(r);
	}

	return resources;
}