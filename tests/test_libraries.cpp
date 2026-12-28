// Phase 1: each bundled library builds on this system and works when used once.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include <zlib.h>
#include <grf.h>
#include <LzmaDec.h>
#include <imgui.h>
#include <stb/stb_image.h>
#include <tiny_gltf.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

static const std::string data_dir = BROWEDIT_TEST_DATA_DIR;

TEST_CASE("zlib compresses and decompresses")
{
	const std::string text = "hello zlib, hello zlib, hello zlib";
	std::vector<Bytef> packed(compressBound(static_cast<uLong>(text.size())));
	uLongf packed_len = static_cast<uLongf>(packed.size());
	REQUIRE(compress(packed.data(), &packed_len, reinterpret_cast<const Bytef*>(text.data()),
		static_cast<uLong>(text.size())) == Z_OK);

	std::string unpacked(text.size(), '\0');
	uLongf unpacked_len = static_cast<uLongf>(unpacked.size());
	REQUIRE(uncompress(reinterpret_cast<Bytef*>(unpacked.data()), &unpacked_len, packed.data(), packed_len) == Z_OK);
	CHECK(unpacked == text);
}

TEST_CASE("grflib reads files from a GRF")
{
	GrfError error;
	Grf* grf = grf_open((data_dir + "/tiny.grf").c_str(), "rb", &error);
	REQUIRE_MESSAGE(grf != nullptr, grf_strerror(error));

	uint32_t size = 0;
	void* data = grf_get(grf, "data\\hello.txt", &size, &error);
	REQUIRE(data != nullptr);
	CHECK(std::string(static_cast<char*>(data), size) == "hello grf");

	data = grf_get(grf, "data\\texture\\a.bmp", &size, &error);
	REQUIRE(data != nullptr);
	CHECK(size == 70);

	grf_close(grf);
}

TEST_CASE("lzma decodes a stream")
{
	// "hello lzma", from Python: lzma.compress(..., format=lzma.FORMAT_ALONE, preset 0):
	// 5 property bytes, an 8-byte unknown size, then the data with an end marker.
	const unsigned char stream[] = {
		0x5d, 0x00, 0x00, 0x04, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x34, 0x19,
		0x49, 0xdb, 0x85, 0x5c, 0x63, 0x78, 0x8b, 0x7d, 0x0b, 0x5d, 0x30, 0x23, 0xff, 0xff, 0x6d, 0x4c,
		0x00, 0x00 };
	ISzAlloc alloc = { [](ISzAllocPtr, size_t size) { return malloc(size); },
		[](ISzAllocPtr, void* address) { free(address); } };

	char out[32] = {};
	SizeT out_len = sizeof(out);
	SizeT in_len = sizeof(stream) - 13;
	ELzmaStatus status;
	REQUIRE(LzmaDecode(reinterpret_cast<Byte*>(out), &out_len, stream + 13, &in_len, stream, 5,
		LZMA_FINISH_END, &status, &alloc) == SZ_OK);
	CHECK(std::string(out, out_len) == "hello lzma");
}

TEST_CASE("lua runs a chunk")
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	REQUIRE(luaL_dostring(L, "return string.rep('ab', 3)") == 0);
	CHECK(std::string(lua_tostring(L, -1)) == "ababab");
	lua_close(L);
}

TEST_CASE("stb_image decodes a BMP from a GRF")
{
	GrfError error;
	Grf* grf = grf_open((data_dir + "/tiny.grf").c_str(), "rb", &error);
	REQUIRE(grf != nullptr);
	uint32_t size = 0;
	void* data = grf_get(grf, "data\\texture\\a.bmp", &size, &error);
	REQUIRE(data != nullptr);

	int w = 0, h = 0, channels = 0;
	unsigned char* pixels = stbi_load_from_memory(static_cast<stbi_uc*>(data), static_cast<int>(size), &w, &h, &channels, 3);
	REQUIRE(pixels != nullptr);
	CHECK(w == 2);
	CHECK(h == 2);
	CHECK(pixels[0] == 255);  // top-left is red
	CHECK(pixels[1] == 0);
	CHECK(pixels[2] == 0);
	stbi_image_free(pixels);
	grf_close(grf);
}

TEST_CASE("tinygltf parses a glTF document")
{
	const std::string doc = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"name":"root"}]})";
	tinygltf::Model model;
	tinygltf::TinyGLTF loader;
	std::string err, warn;
	REQUIRE(loader.LoadASCIIFromString(&model, &err, &warn, doc.c_str(), static_cast<unsigned int>(doc.size()), ""));
	REQUIRE(model.nodes.size() == 1);
	CHECK(model.nodes[0].name == "root");
}

TEST_CASE("imgui builds a frame without a window")
{
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;   // don't save window settings (imgui.ini) from a test
	io.DisplaySize = ImVec2(640, 480);
	unsigned char* pixels;
	int w, h;
	io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);   // builds the font atlas on the CPU
	CHECK(w > 0);

	// A new window is hidden on its first frame while imgui sizes it, so draw two.
	for (int frame = 0; frame < 2; frame++)
	{
		ImGui::NewFrame();
		ImGui::Begin("test");
		ImGui::Text("hello");
		ImGui::End();
		ImGui::Render();
	}
	CHECK(ImGui::GetDrawData()->CmdListsCount > 0);
	ImGui::DestroyContext();
}
