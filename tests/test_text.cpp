// Game names (CP949 bytes) shown as text, and back (docs/adr/0018-korean-text.md).
// What the editor writes into map files and looks up in GRFs must stay the exact bytes
// it read, so every byte string has to survive the trip to text and back.
#include <doctest.h>

#include <browedit/platform/Paths.h>
#include <browedit/platform/Text.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Util.h>

#include <chrono>
#include <cstdlib>
#include <imgui.h>
#include <random>
#include <string>

// "유저인터페이스" (user interface), a folder name in every client's data.grf.
static const std::string uiCp949 = "\xc0\xaf\xc0\xfa\xc0\xce\xc5\xcd\xc6\xe4\xc0\xcc\xbd\xba";
static const std::string uiUtf8 = "\xec\x9c\xa0\xec\xa0\x80\xec\x9d\xb8\xed\x84\xb0\xed\x8e\x98\xec\x9d\xb4\xec\x8a\xa4";

TEST_CASE("platform converts between CP949 and UTF-8, and says when it can't")
{
	std::string out;
	CHECK(platform::cp949ToUtf8(uiCp949, out));
	CHECK(out == uiUtf8);
	CHECK(platform::utf8ToCp949(uiUtf8, out));
	CHECK(out == uiCp949);

	CHECK_FALSE(platform::cp949ToUtf8("\xb0", out));                 // a lead byte with nothing after it
	CHECK_FALSE(platform::utf8ToCp949("\xf0\x9f\x98\x80", out));     // an emoji: no CP949 form
}

TEST_CASE("game names show as Korean text, and turn back into the same bytes")
{
	CHECK(util::gameToUtf8("data\\texture\\" + uiCp949 + "\\a.bmp") == "data\\texture\\" + uiUtf8 + "\\a.bmp");
	CHECK(util::utf8ToGame("data\\texture\\" + uiUtf8 + "\\a.bmp") == "data\\texture\\" + uiCp949 + "\\a.bmp");
	CHECK(util::gameToUtf8("prontera.rsw") == "prontera.rsw");
}

TEST_CASE("bytes that aren't Korean text show as before, as Latin-1")
{
	CHECK(util::gameToUtf8("caf\xe9") == util::iso_8859_1_to_utf8("caf\xe9"));   // a lone lead byte
	CHECK(util::gameToUtf8("\xff\xfe") == util::iso_8859_1_to_utf8("\xff\xfe")); // not CP949
	// Valid CP949 for "×", but nothing beyond Latin-1: shown the old way, so it comes back.
	CHECK(util::gameToUtf8("\xa1\xbf") == util::iso_8859_1_to_utf8("\xa1\xbf"));
}

TEST_CASE("every byte and every pair of bytes survives the trip to text and back")
{
	for (int a = 0; a < 256; a++)
	{
		std::string one(1, char(a));
		REQUIRE(util::utf8ToGame(util::gameToUtf8(one)) == one);
		for (int b = 0; b < 256; b++)
		{
			std::string two = one + char(b);
			if (util::utf8ToGame(util::gameToUtf8(two)) != two)
				FAIL_CHECK("bytes " << a << " " << b << " changed");
		}
	}
}

TEST_CASE("random byte strings survive the trip to text and back")
{
	std::mt19937 random(949);
	std::uniform_int_distribution<int> length(1, 12), byte(0, 255), kind(0, 3);
	for (int i = 0; i < 20000; i++)
	{
		std::string bytes;
		for (int n = length(random); n > 0; n--)
		{
			// Mostly Korean-looking pairs and ASCII, some anything.
			switch (kind(random))
			{
			case 0: bytes += char(0xb0 + byte(random) % 0x19); bytes += char(0xa1 + byte(random) % 0x5e); break;
			case 1: bytes += char('a' + byte(random) % 26); break;
			default: bytes += char(byte(random)); break;
			}
		}
		if (util::utf8ToGame(util::gameToUtf8(bytes)) != bytes)
			FAIL_CHECK("a string of " << bytes.size() << " bytes changed (case " << i << ")");
	}
}

TEST_CASE("names saved by older versions (each byte as a Latin-1 character) read the same")
{
	std::mt19937 random(1);
	std::uniform_int_distribution<int> byte(0, 255);
	for (int i = 0; i < 2000; i++)
	{
		std::string bytes;
		for (int n = 0; n < 8; n++)
			bytes += char(byte(random));
		REQUIRE(util::utf8ToGame(util::iso_8859_1_to_utf8(bytes)) == bytes);
	}
	CHECK(util::utf8ToGame(util::iso_8859_1_to_utf8(uiCp949)) == uiCp949);
}

TEST_CASE("text typed in the editor becomes CP949 where it can, Latin-1 as before otherwise")
{
	CHECK(util::utf8ToGame(uiUtf8) == uiCp949);
	CHECK(util::utf8ToGame("caf\xc3\xa9") == "caf\xe9");   // "café", as before
	CHECK(util::utf8ToGame("a\xf0\x9f\x98\x80") == "a?");  // no CP949 form at all
}

TEST_CASE("every file name in a real GRF survives the trip (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping the real-name check");
		return;
	}
	util::FileIO::begin();
	util::FileIO::addGrf(platform::internalPath(grf));
	util::FileIO::end();
	size_t total = 0, korean = 0, changed = 0;
	for (const auto& bytes : util::FileIO::listAllFiles())   // a GRF lists the names' bytes
	{
		std::string text = util::gameToUtf8(bytes);
		total++;
		if (text != util::iso_8859_1_to_utf8(bytes))
			korean++;
		if (util::utf8ToGame(text) != bytes)
			changed++;
	}
	MESSAGE(total << " names, " << korean << " shown as Korean, " << changed << " changed");
	CHECK(total > 0);
	CHECK(changed == 0);
}

TEST_CASE("a name cut to fit a field never splits a Korean character")
{
	// 14 bytes of Korean (7 characters): cut to 5 bytes, only 2 characters fit.
	CHECK(util::cutGameName(uiUtf8, 5) == util::gameToUtf8(uiCp949.substr(0, 4)));
	CHECK(util::cutGameName(uiUtf8, 4) == util::gameToUtf8(uiCp949.substr(0, 4)));
	CHECK(util::cutGameName("abcdef", 4) == "abcd");
	CHECK(util::cutGameName("ab", 40) == "ab");
	// Latin-1 text is cut a byte per character, as before.
	CHECK(util::cutGameName(util::iso_8859_1_to_utf8("caf\xe9s"), 4) == util::iso_8859_1_to_utf8("caf\xe9"));
}

TEST_CASE("folder paths show as the folder is named on Linux, and turn back into the same bytes")
{
	// A folder with an accent: the editor's form holds its UTF-8 bytes (ADR 0014).
	const std::string joao = "\\home\\jo\xc3\xa3o\\ro\\";
	CHECK(util::pathToUtf8(joao) == joao);
	CHECK(util::utf8ToPath(joao) == joao);
	// A Korean folder: the editor's form is CP949.
	CHECK(util::pathToUtf8("\\ro\\" + uiCp949) == "\\ro\\" + uiUtf8);
	CHECK(util::utf8ToPath("\\ro\\" + uiUtf8) == "\\ro\\" + uiCp949);
	// Configurations saved by older versions hold each byte as a Latin-1 character.
	CHECK(util::utf8ToPath(util::iso_8859_1_to_utf8(joao)) == joao);
	CHECK(util::utf8ToPath("\\mnt\\ro\\") == "\\mnt\\ro\\");
}

TEST_CASE("JSON files keep game names in the old form, and are read in either")
{
	const std::string oldForm = util::iso_8859_1_to_utf8("data\\texture\\" + uiCp949 + "\\a.bmp");
	const std::string newForm = "data\\texture\\" + uiUtf8 + "\\a.bmp";
	nlohmann::json tags = { { "map:" + uiUtf8, { newForm, "data\\model\\x.rsm" } }, { "n", 3 } };

	nlohmann::json saved = tags;
	util::gameTextToOldForm(saved);
	CHECK(saved.contains(util::iso_8859_1_to_utf8("map:" + uiCp949)));
	CHECK(saved[util::iso_8859_1_to_utf8("map:" + uiCp949)][0] == oldForm);
	CHECK(saved[util::iso_8859_1_to_utf8("map:" + uiCp949)][1] == "data\\model\\x.rsm");
	CHECK(saved["n"] == 3);

	nlohmann::json loaded = saved;
	util::gameTextToNewForm(loaded);
	CHECK(loaded == tags);
	util::gameTextToNewForm(loaded);   // already new: unchanged
	CHECK(loaded == tags);
}

TEST_CASE("the editor's font has Korean glyphs")
{
	ImGui::CreateContext();
	auto start = std::chrono::steady_clock::now();
	ImFont* font = util::addEditorFonts(ImGui::GetIO().Fonts, std::string(BROWEDIT_SOURCE_DIR) + "/data/");
	REQUIRE(font != nullptr);
	REQUIRE(ImGui::GetIO().Fonts->Build());
	auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	MESSAGE("font atlas " << ImGui::GetIO().Fonts->TexWidth << "x" << ImGui::GetIO().Fonts->TexHeight << ", built in " << ms << " ms");
	CHECK(font->FindGlyphNoFallback('A') != nullptr);
	CHECK(font->FindGlyphNoFallback(0xC720) != nullptr);   // 유, the first letter of 유저인터페이스
	CHECK(font->FindGlyphNoFallback(0xD7A3) != nullptr);   // the last Hangul syllable
	ImGui::DestroyContext();
}
