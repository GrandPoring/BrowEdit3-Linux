// platform::diskPath and platform::internalPath on Linux (docs/adr/0014-paths-on-linux.md).
#include <doctest.h>

#include <browedit/platform/Paths.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

// "유저인터페이스" (user interface), as RO and the editor store it, and as Linux stores it.
static const std::string uiCp949 = "\xc0\xaf\xc0\xfa\xc0\xce\xc5\xcd\xc6\xe4\xc0\xcc\xbd\xba";
static const std::string uiUtf8 = "\xec\x9c\xa0\xec\xa0\x80\xec\x9d\xb8\xed\x84\xb0\xed\x8e\x98\xec\x9d\xb4\xec\x8a\xa4";

// A fresh folder for one test, removed afterwards.
struct TempFolder
{
	fs::path path;
	TempFolder()
	{
		path = fs::temp_directory_path() / ("browedit_paths_" + std::to_string(getpid()) + "_" + std::to_string(counter++));
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempFolder() { fs::remove_all(path); }
	std::string root() const { return path.string() + "/"; }
	void touch(const std::string& relative) const
	{
		fs::create_directories((path / relative).parent_path());
		std::ofstream(path / relative) << "x";
	}
	static inline int counter = 0;
};

TEST_CASE("diskPath turns backslashes into slashes")
{
	TempFolder t;
	t.touch("data/texture/a.bmp");
	CHECK(platform::diskPath(t.root() + "data\\texture\\a.bmp") == t.root() + "data/texture/a.bmp");
}

TEST_CASE("diskPath finds files whatever the case")
{
	TempFolder t;
	t.touch("data/Texture/BackSide.BMP");
	CHECK(platform::diskPath(t.root() + "DATA\\texture\\backside.bmp") == t.root() + "data/Texture/BackSide.BMP");
}

TEST_CASE("diskPath prefers the exact name when two differ only by case")
{
	TempFolder t;
	t.touch("a.txt");
	t.touch("A.txt");
	CHECK(platform::diskPath(t.root() + "A.txt") == t.root() + "A.txt");
	CHECK(platform::diskPath(t.root() + "a.txt") == t.root() + "a.txt");
}

TEST_CASE("diskPath finds a Korean folder stored in UTF-8 from its CP949 name")
{
	TempFolder t;
	t.touch("data/texture/" + uiUtf8 + "/map/prontera.bmp");
	CHECK(platform::diskPath(t.root() + "data\\texture\\" + uiCp949 + "\\map\\prontera.bmp") ==
		t.root() + "data/texture/" + uiUtf8 + "/map/prontera.bmp");
}

TEST_CASE("diskPath keeps parts that don't exist yet, in UTF-8")
{
	TempFolder t;
	t.touch("Data/placeholder");
	// For saving: the existing folder is found, the new parts are kept as written.
	CHECK(platform::diskPath(t.root() + "data\\NewMap.rsw") == t.root() + "Data/NewMap.rsw");
	CHECK(platform::diskPath(t.root() + "data\\texture\\" + uiCp949 + "\\map") ==
		t.root() + "Data/texture/" + uiUtf8 + "/map");
}

TEST_CASE("diskPath keeps new parts that are already UTF-8")
{
	// A name typed into a save dialog on Linux is UTF-8 already.
	// "각각" in UTF-8 is also valid CP949 (EA B0, 81 EA, B0 81), so it mustn't be "converted".
	const std::string utf8Name = "\xea\xb0\x81\xea\xb0\x81.rsw";
	TempFolder t;
	CHECK(platform::diskPath(t.root() + uiUtf8 + ".rsw") == t.root() + uiUtf8 + ".rsw");
	CHECK(platform::diskPath(t.root() + utf8Name) == t.root() + utf8Name);
}

TEST_CASE("diskPath sees files created after an earlier lookup")
{
	TempFolder t;
	t.touch("data/one.txt");
	CHECK(platform::diskPath(t.root() + "data\\TWO.txt") == t.root() + "data/TWO.txt");
	t.touch("data/two.txt");
	CHECK(platform::diskPath(t.root() + "data\\TWO.txt") == t.root() + "data/two.txt");
}

TEST_CASE("diskPath works with relative paths")
{
	TempFolder t;
	t.touch("Data/DefaultHotkeys.json");
	auto previous = fs::current_path();
	fs::current_path(t.path);
	std::string found = platform::diskPath("data\\defaulthotkeys.json");
	std::string foundDot = platform::diskPath(".\\data\\defaulthotkeys.json");
	fs::current_path(previous);
	CHECK(found == "Data/DefaultHotkeys.json");
	CHECK(foundDot == "./Data/DefaultHotkeys.json");
}

TEST_CASE("diskPath leaves ordinary paths alone")
{
	CHECK(platform::diskPath("") == "");
	CHECK(platform::diskPath("/") == "/");
	CHECK(platform::diskPath("config.json") == "config.json");
}

TEST_CASE("internalPath gives the editor's form of a name read from disk")
{
	CHECK(platform::internalPath("data/texture/a.bmp") == "data\\texture\\a.bmp");
	CHECK(platform::internalPath("data/texture/" + uiUtf8 + "/map") == "data\\texture\\" + uiCp949 + "\\map");
	// Names that aren't valid UTF-8, or have no CP949 form, stay as they are.
	CHECK(platform::internalPath("odd\xff.txt") == "odd\xff.txt");
	CHECK(platform::internalPath("smile\xf0\x9f\x98\x80.txt") == "smile\xf0\x9f\x98\x80.txt");
}

TEST_CASE("existingFile finds a file by an absolute or a relative path, for a dialog to start at")
{
	TempFolder folder;
	folder.touch("Data.GRF");
	// An absolute path in the editor's form (as the configuration stores GRFs on Linux).
	std::string absolute = platform::internalPath(folder.root() + "Data.GRF");
	CHECK(platform::existingFile(absolute) == absolute);
	CHECK(platform::existingFile(platform::internalPath(folder.root() + "data.grf")) != "");

	// A relative path is relative to the current folder.
	auto before = fs::current_path();
	fs::current_path(folder.path);
	CHECK(platform::existingFile("Data.GRF") == platform::internalPath((folder.path / "Data.GRF").string()));
	fs::current_path(before);

	CHECK(platform::existingFile(platform::internalPath(folder.root() + "missing.grf")) == "");
	CHECK(platform::existingFile(platform::internalPath(folder.path.string())) == "");  // a folder, not a file
	CHECK(platform::existingFile("") == "");
}
