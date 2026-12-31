#pragma once
// The messages between the editor and ragfx-host.exe, which runs RagEffects.dll under Wine
// (docs/adr/0020-rageffects-under-wine.md). Shared by both sides, so plain C++17 with no
// editor or Windows headers. Both ends are x86-64, so numbers go as they are in memory.
//
// A message is a header (type, payload size: two uint32) and its payload. The editor sends
// a call; while the DLL runs it, its callbacks come back as messages, which the editor
// answers (RenderCompleted needs no answer); then Return, with the call's result.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ragfx
{
	constexpr uint32_t ProtocolVersion = 1;
	constexpr size_t HeaderSize = 8;
	constexpr uint32_t MaxPayload = 256u << 20;   // a frame is tens of KB; anything this big is a broken stream

	enum class Msg : uint32_t
	{
		// editor -> host: calls
		SendCommand = 1,              // int32 command, then its message (commandPayloadSize bytes)
		LaunchEffect = 2,             // int32 effect, int32 rid, float x y z, float params[4]
		GetObjectCount = 3,
		GetDefaultLifetime = 4,       // int32 effect
		GetResourceNames = 5,
		RegisterEngineCallbacks = 6,
		RegisterGameModeCallbacks = 7,
		Quit = 8,
		// editor -> host: answers to callbacks
		ReplyGetData = 20,            // uint8 found, blob
		ReplyCreateTexture = 21,      // int32 id, uint32 width height textureWidth textureHeight
		ReplyCreateSpriteTexture = 22,// int32 id
		ReplyRequestInfo = 23,        // uint8 ok, requestInfoOutputSize(type) bytes
		// host -> editor
		Hello = 40,                   // uint32 version, uint8 loaded, string error
		Return = 41,                  // int32 result, then what the call gives back (GetResourceNames: blob)
		GetData = 42,                 // int32 mode, string path
		CreateTexture = 43,           // string path
		CreateSpriteTexture = 44,     // int32 w h pixelSize, uint8 hasPalette, [1024 palette], blob pixels
		RequestInfo = 45,             // int32 type, RequestInfoInputSize bytes
		RenderCompleted = 46,         // the queue (QueueHeaderSize), its commands (CommandSize each), its vertices (VertexSize each)
	};

	// The sizes of RagEffects' packed structs (RagEffects.h).
	constexpr size_t QueueHeaderSize = 24;   // type, flags, discardValue, comparisonFunc, commandCount, numVertices
	constexpr size_t CommandSize = 52;       // RenderCommandData, its three pointers included
	constexpr size_t VertexSize = 32;        // x y z rhw, diffuse, specular, u v
	constexpr size_t RequestInfoInputSize = 8;   // two floats or two ints
	constexpr size_t PaletteSize = 256 * 4;

	// How many bytes SendCommand's message has, by command; -1 for a command the editor
	// doesn't send (its size isn't known).
	inline int commandPayloadSize(int command)
	{
		switch (command)
		{
		case 0: return 4;            // C_DESTROY_OBJECT: the effect's uid (int)
		case 1: return 6 * 4;        // C_SET_CAMERA_DATA: float[6]
		case 2: return 16 * 4;       // C_SET_VIEW_PROJECTION_MAT: mat4
		case 4: return 3 * 4;        // C_SET_BROWEDIT_CENTER: vec3
		case 5: return 2 * 4;        // C_SET_VIEWPORT_SIZE: int[2]
		case 7: return 4 + 3 * 4;    // C_UPDATE_OBJECT_POS: uid, vec3
		case 8: return 0;            // C_INIT
		case 12: return 0;           // C_CLEAR_WORLD
		case 13: return 0;           // C_RENDER
		case 14: return 4;           // C_ON_PROGRESS: int mode
		case 16: case 17: case 18: return 8;   // game modes: an intptr_t id
		default: return -1;
		}
	}

	// How many bytes the editor writes into RequestInfo's output, by request type. Exactly
	// that many are copied back: the DLL's buffer may be no bigger.
	inline size_t requestInfoOutputSize(int type)
	{
		switch (type)
		{
		case 0: return 4;            // REQUEST_GAT_HEIGHT: float
		case 1: return 4;            // REQUEST_GND_HEIGHT: float
		case 2: return 8;            // REQUEST_SERVER_COORD: int x, y
		case 3: return 4 * 3 * 4;    // REQUEST_GND_VERTICES: vec3[4]
		default: return 0;
		}
	}

	// Builds a payload.
	struct Writer
	{
		std::vector<uint8_t> bytes;

		Writer& putBytes(const void* data, size_t size)
		{
			if (size > 0)
				bytes.insert(bytes.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
			return *this;
		}
		template<class T> Writer& put(const T& value) { return putBytes(&value, sizeof(T)); }
		Writer& putBlob(const void* data, size_t size) { put<uint32_t>(static_cast<uint32_t>(size)); return putBytes(data, size); }
		Writer& putString(const std::string& text) { return putBlob(text.data(), text.size()); }

		// The whole message: header and payload.
		std::vector<uint8_t> message(Msg type) const
		{
			std::vector<uint8_t> out(HeaderSize);
			uint32_t header[2] = { static_cast<uint32_t>(type), static_cast<uint32_t>(bytes.size()) };
			std::memcpy(out.data(), header, HeaderSize);
			out.insert(out.end(), bytes.begin(), bytes.end());
			return out;
		}
	};

	// Reads a payload. Reading past the end gives zeros and clears ok.
	struct Reader
	{
		const uint8_t* at = nullptr;
		size_t left = 0;
		bool ok = true;

		Reader(const std::vector<uint8_t>& payload) : at(payload.data()), left(payload.size()) {}
		Reader(const uint8_t* data, size_t size) : at(data), left(size) {}

		const uint8_t* getBytes(size_t size)
		{
			if (size > left) { ok = false; at += left; left = 0; return nullptr; }
			const uint8_t* start = at;
			at += size;
			left -= size;
			return start;
		}
		template<class T> T get()
		{
			T value{};
			if (const uint8_t* p = getBytes(sizeof(T)))
				std::memcpy(&value, p, sizeof(T));
			return value;
		}
		// A blob's bytes (nullptr and size 0 if the payload is short).
		const uint8_t* getBlob(uint32_t& size)
		{
			size = get<uint32_t>();
			const uint8_t* p = getBytes(size);
			if (!p) size = 0;
			return p;
		}
		std::string getString()
		{
			uint32_t size;
			const uint8_t* p = getBlob(size);
			return p ? std::string(reinterpret_cast<const char*>(p), size) : std::string();
		}
	};

	// Reads a header: false if the size is beyond reason (a broken stream).
	inline bool parseHeader(const uint8_t* header, Msg& type, uint32_t& size)
	{
		uint32_t fields[2];
		std::memcpy(fields, header, HeaderSize);
		type = static_cast<Msg>(fields[0]);
		size = fields[1];
		return size <= MaxPayload;
	}

	// GetResourceNames' output: per name an int32 length, the name, a zero. The length of the
	// first `count` entries, and how many of them fit in `limit` bytes.
	inline size_t resourceNamesLength(const uint8_t* data, size_t available, int count, int& fitting, size_t limit)
	{
		size_t offset = 0;
		fitting = 0;
		for (int i = 0; i < count; i++)
		{
			if (offset + 4 > available)
				break;
			int32_t length;
			std::memcpy(&length, data + offset, 4);
			if (length < 0 || offset + 4 + static_cast<size_t>(length) + 1 > available)
				break;
			offset += 4 + static_cast<size_t>(length) + 1;
			if (offset <= limit)
				fitting = i + 1;
		}
		return offset;
	}
}
