// ragfx-host.exe: runs RagEffects.dll (closed, Windows-only) for the Linux editor under Wine,
// serving its functions over standard input and output (docs/adr/0020-rageffects-under-wine.md).
// Built with MinGW-w64: x86_64-w64-mingw32-g++ -O2 -std=c++17 -static -o ragfx-host.exe host.cpp
//
//   wine ragfx-host.exe Z:\path\to\data\RagEffects.dll
//
// It sends Hello once the DLL is loaded, then answers calls until Quit or the end of its input.
// Diagnostics go to stderr; stdout carries only messages (what the DLL prints goes to stderr).
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <vector>

#include "../../browedit/platform/RagfxProtocol.h"

using ragfx::Msg;

namespace
{
	struct Vec3 { float x, y, z; };
	struct EngineCallbacks { void (*FreeData)(uint8_t*); uint8_t* (*GetData)(int, const char*, uint32_t*); };
	struct GameModeCallbacks
	{
		int (*CreateSpriteTexture)(unsigned char*, int, int, int, unsigned char*);
		int (*CreateTexture)(const char*, uint32_t*, uint32_t*, uint32_t*, uint32_t*);
		void (*RenderCompleted)(void*, void*, void*);
		bool (*RequestInfo)(int, char*, char*);
	};

	int (*GetObjectCount)() = nullptr;
	int (*GetDefaultLifetime)(int) = nullptr;
	void (*LaunchEffect)(int, int, Vec3, float*) = nullptr;
	bool (*SendCommand)(int, void*) = nullptr;
	void (*RegisterEngineCallbacks)(EngineCallbacks*) = nullptr;
	void (*RegisterGameModeCallbacks)(GameModeCallbacks*) = nullptr;
	int (*GetResourceNames)(unsigned char*) = nullptr;

	HANDLE in, out;
	std::map<int64_t, std::unique_ptr<int64_t>> gameModeIds;   // see SendCommand below

	bool readAll(void* data, DWORD size)
	{
		auto* p = static_cast<uint8_t*>(data);
		while (size > 0)
		{
			DWORD n = 0;
			if (!ReadFile(in, p, size, &n, nullptr) || n == 0)
				return false;
			p += n;
			size -= n;
		}
		return true;
	}

	bool writeAll(const void* data, DWORD size)
	{
		auto* p = static_cast<const uint8_t*>(data);
		while (size > 0)
		{
			DWORD n = 0;
			if (!WriteFile(out, p, size, &n, nullptr) || n == 0)
				return false;
			p += n;
			size -= n;
		}
		return true;
	}

	void send(Msg type, const ragfx::Writer& w = {})
	{
		auto message = w.message(type);
		if (!writeAll(message.data(), static_cast<DWORD>(message.size())))
			ExitProcess(2);   // the editor is gone
	}

	bool receive(Msg& type, std::vector<uint8_t>& payload)
	{
		uint8_t header[ragfx::HeaderSize];
		uint32_t size;
		if (!readAll(header, sizeof(header)) || !ragfx::parseHeader(header, type, size))
			return false;
		payload.resize(size);
		return size == 0 || readAll(payload.data(), size);
	}

	// Inside a callback: the editor's answer, which must be of this type.
	std::vector<uint8_t> answer(Msg expected)
	{
		Msg type;
		std::vector<uint8_t> payload;
		if (!receive(type, payload))
			ExitProcess(2);
		if (type != expected)
		{
			std::fprintf(stderr, "ragfx-host: expected answer %u, got message %u\n", (unsigned)expected, (unsigned)type);
			ExitProcess(3);
		}
		return payload;
	}

	// --- The DLL's callbacks, passed on to the editor ---------------------------------------

	void onFreeData(uint8_t* data) { std::free(data); }

	uint8_t* onGetData(int mode, const char* path, uint32_t* size)
	{
		send(Msg::GetData, ragfx::Writer().put<int32_t>(mode).putString(path ? path : ""));
		auto payload = answer(Msg::ReplyGetData);
		ragfx::Reader r(payload);
		uint8_t found = r.get<uint8_t>();
		uint32_t length;
		const uint8_t* bytes = r.getBlob(length);
		*size = 0;
		if (!found || !bytes)
			return nullptr;
		auto* copy = static_cast<uint8_t*>(std::malloc(length ? length : 1));
		std::memcpy(copy, bytes, length);
		*size = length;
		return copy;
	}

	int onCreateTexture(const char* path, uint32_t* width, uint32_t* height, uint32_t* textureWidth, uint32_t* textureHeight)
	{
		send(Msg::CreateTexture, ragfx::Writer().putString(path ? path : ""));
		auto payload = answer(Msg::ReplyCreateTexture);
		ragfx::Reader r(payload);
		int id = r.get<int32_t>();
		*width = r.get<uint32_t>();
		*height = r.get<uint32_t>();
		*textureWidth = r.get<uint32_t>();
		*textureHeight = r.get<uint32_t>();
		return id;
	}

	int onCreateSpriteTexture(unsigned char* palette, int w, int h, int pixelSize, unsigned char* pixels)
	{
		ragfx::Writer msg;
		msg.put<int32_t>(w).put<int32_t>(h).put<int32_t>(pixelSize).put<uint8_t>(palette ? 1 : 0);
		if (palette)
			msg.putBytes(palette, ragfx::PaletteSize);
		// With a palette, one index a pixel (pixelSize of them); without, BGRA.
		size_t bytes = palette ? static_cast<size_t>(pixelSize) : static_cast<size_t>(w) * h * 4;
		msg.putBlob(pixels, pixels ? bytes : 0);
		send(Msg::CreateSpriteTexture, msg);
		auto payload = answer(Msg::ReplyCreateSpriteTexture);
		return ragfx::Reader(payload).get<int32_t>();
	}

	bool onRequestInfo(int type, char* input, char* output)
	{
		send(Msg::RequestInfo, ragfx::Writer().put<int32_t>(type).putBytes(input, ragfx::RequestInfoInputSize));
		auto payload = answer(Msg::ReplyRequestInfo);
		ragfx::Reader r(payload);
		bool ok = r.get<uint8_t>() != 0;
		size_t size = ragfx::requestInfoOutputSize(type);
		if (const uint8_t* bytes = r.getBytes(size))
			std::memcpy(output, bytes, size);
		return ok;
	}

	void onRenderCompleted(void* queue, void* commands, void* vertices)
	{
		uint32_t counts[2];   // commandCount, numVertices: the queue header's last two fields
		std::memcpy(counts, static_cast<uint8_t*>(queue) + 16, sizeof(counts));
		ragfx::Writer msg;
		msg.putBytes(queue, ragfx::QueueHeaderSize);
		msg.putBytes(commands, counts[0] * ragfx::CommandSize);
		msg.putBytes(vertices, counts[1] * ragfx::VertexSize);
		send(Msg::RenderCompleted, msg);   // no answer: the editor draws it before reading on
	}

	EngineCallbacks engineCallbacks = { onFreeData, onGetData };
	GameModeCallbacks gameModeCallbacks = { onCreateSpriteTexture, onCreateTexture, onRenderCompleted, onRequestInfo };

	template<class T> bool find(HMODULE dll, const char* name, T& function)
	{
		function = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(dll, name)));
		return function != nullptr;
	}
}

namespace
{
	HMODULE effectsDll = nullptr;

	// A crash in the DLL: say where on stderr (the editor's log) and end, instead of Wine's
	// crash dialog, which would keep the host alive while the editor waits for an answer.
	LONG WINAPI crashed(EXCEPTION_POINTERS* info)
	{
		auto* record = info->ExceptionRecord;
		auto address = reinterpret_cast<uintptr_t>(record->ExceptionAddress);
		auto base = reinterpret_cast<uintptr_t>(effectsDll);
		std::fprintf(stderr, "ragfx-host: crashed, exception %08lx at %p (RagEffects.dll+%llx)\n",
			static_cast<unsigned long>(record->ExceptionCode), record->ExceptionAddress,
			static_cast<unsigned long long>(address >= base ? address - base : 0));
		std::fflush(stderr);
		ExitProcess(4);
		return EXCEPTION_EXECUTE_HANDLER;
	}
}

int main(int argc, char** argv)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	SetUnhandledExceptionFilter(crashed);
	in = GetStdHandle(STD_INPUT_HANDLE);
	out = GetStdHandle(STD_OUTPUT_HANDLE);
	// The DLL prints to stdout ("Initialized RagEffects engine"), which would break the
	// messages: keep our handle, and give everyone else stderr as stdout. Its C runtime
	// (ucrtbase) takes its stdout from here when the DLL loads it.
	SetStdHandle(STD_OUTPUT_HANDLE, GetStdHandle(STD_ERROR_HANDLE));

	std::string error;
	HMODULE dll = argc > 1 ? LoadLibraryA(argv[1]) : nullptr;
	effectsDll = dll;
	if (argc < 2)
		error = "usage: ragfx-host.exe <path to RagEffects.dll>";
	else if (!dll)
		error = "LoadLibrary failed for " + std::string(argv[1]) + ": error " + std::to_string(GetLastError());
	else if (!find(dll, "GetObjectCount", GetObjectCount) || !find(dll, "GetDefaultLifetime", GetDefaultLifetime) ||
	         !find(dll, "LaunchEffect", LaunchEffect) || !find(dll, "SendCommand", SendCommand) ||
	         !find(dll, "RegisterEngineCallbacks", RegisterEngineCallbacks) ||
	         !find(dll, "RegisterGameModeCallbacks", RegisterGameModeCallbacks) || !find(dll, "GetResourceNames", GetResourceNames))
		error = "a function is missing from RagEffects.dll";
	send(Msg::Hello, ragfx::Writer().put<uint32_t>(ragfx::ProtocolVersion).put<uint8_t>(error.empty() ? 1 : 0).putString(error));
	if (!error.empty())
		return 1;

	Msg type;
	std::vector<uint8_t> payload;
	while (receive(type, payload))
	{
		ragfx::Reader r(payload);
		ragfx::Writer result;
		switch (type)
		{
		case Msg::SendCommand: {
			int command = r.get<int32_t>();
			alignas(16) uint8_t message[256];
			size_t size = r.left;
			if (size > sizeof(message))
				size = sizeof(message);
			std::memcpy(message, r.at, size);
			void* argument = size ? message : nullptr;
			// The DLL tells game modes apart by the address of their id, not its value (the
			// editor passes the address of each map's renderer's own id): give every id its
			// own address for as long as the host runs, or all maps share one game mode.
			if ((command == 16 || command == 17 || command == 18) && size == sizeof(int64_t))
			{
				int64_t id;
				std::memcpy(&id, message, sizeof(id));
				auto& slot = gameModeIds[id];
				if (!slot)
					slot = std::make_unique<int64_t>(id);
				argument = slot.get();
			}
			result.put<int32_t>(SendCommand(command, argument) ? 1 : 0);
			break;
		}
		case Msg::LaunchEffect: {
			int effect = r.get<int32_t>();
			int rid = r.get<int32_t>();
			Vec3 position = r.get<Vec3>();
			float params[4];
			for (float& p : params)
				p = r.get<float>();
			LaunchEffect(effect, rid, position, params);
			result.put<int32_t>(0);
			break;
		}
		case Msg::GetObjectCount:
			result.put<int32_t>(GetObjectCount());
			break;
		case Msg::GetDefaultLifetime:
			result.put<int32_t>(GetDefaultLifetime(r.get<int32_t>()));
			break;
		case Msg::GetResourceNames: {
			static std::vector<uint8_t> names(1 << 20);
			int count = GetResourceNames(names.data());
			int fitting;
			size_t length = ragfx::resourceNamesLength(names.data(), names.size(), count, fitting, names.size());
			result.put<int32_t>(fitting).putBlob(names.data(), length);
			break;
		}
		case Msg::RegisterEngineCallbacks:
			RegisterEngineCallbacks(&engineCallbacks);
			result.put<int32_t>(0);
			break;
		case Msg::RegisterGameModeCallbacks:
			RegisterGameModeCallbacks(&gameModeCallbacks);
			result.put<int32_t>(0);
			break;
		case Msg::Quit:
			send(Msg::Return, ragfx::Writer().put<int32_t>(0));
			return 0;
		default:
			std::fprintf(stderr, "ragfx-host: unknown call %u\n", (unsigned)type);
			result.put<int32_t>(0);
			break;
		}
		send(Msg::Return, result);
	}
	return 0;
}
