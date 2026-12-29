// Saving maps: a map loaded and saved unchanged must come out byte for byte the same
// (docs/adr/0017-editor-library.md). The ground (.gnd) and walkability (.gat) files.
//
// The first tests make their own small maps, so they run anywhere. The last one checks
// real maps: set BROWEDIT_TEST_GRF to an unencrypted GRF (such as a client's data.grf)
// and, optionally, BROWEDIT_TEST_MAPS to the map names (default: prontera).
#include <doctest.h>

#include <browedit/components/Gat.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/platform/Paths.h>
#include <browedit/util/FileIO.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace
{
	// A fresh folder for one test, removed afterwards.
	struct TempFolder
	{
		fs::path path;
		TempFolder()
		{
			path = fs::temp_directory_path() / ("browedit_mapfiles_" + std::to_string(getpid()) + "_" + std::to_string(counter++));
			fs::remove_all(path);
			fs::create_directories(path);
		}
		~TempFolder() { fs::remove_all(path); }
		// A file in this folder, in the editor's form of a path.
		std::string file(const std::string& name) const { return platform::internalPath((path / name).string()); }
		static inline int counter = 0;
	};

	std::string readAll(std::istream& stream)
	{
		return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
	}

	std::string readFile(const std::string& editorPath)
	{
		std::ifstream file(platform::diskPath(editorPath), std::ios::binary);
		return readAll(file);
	}

	// Makes FileIO read from the given sources only, as the editor does after loading
	// its configuration.
	void useSources(const std::vector<std::string>& directories, const std::vector<std::string>& grfs = {})
	{
		util::FileIO::begin();
		for (const auto& grf : grfs)
			util::FileIO::addGrf(grf);
		for (const auto& directory : directories)
			util::FileIO::addDirectory(directory);
		util::FileIO::end();
	}

	// A .gnd's texture names sit in fixed 40-byte fields. Gravity's tools leave leftover
	// bytes after a name's end; BrowEdit writes zeros. Both read the same, so for comparing
	// files, clear what follows each name's end.
	std::string withoutNamePadding(std::string gnd)
	{
		const size_t header = 26; // "GRGN", version, width, height, zoom, count, name length
		if (gnd.size() < header)
			return gnd;
		int count = 0, length = 0;
		std::memcpy(&count, gnd.data() + 18, sizeof(int));
		std::memcpy(&length, gnd.data() + 22, sizeof(int));
		for (size_t field = 0; field < size_t(count) * 2; field++)
		{
			size_t start = header + field * length / 2, end = start + length / 2;
			if (end > gnd.size())
				break;
			size_t nul = gnd.find('\0', start);
			if (nul < end)
				std::fill(gnd.begin() + nul, gnd.begin() + end, '\0');
		}
		return gnd;
	}

	// Where two files first differ, to tell which part of the format didn't survive.
	std::string firstDifference(const std::string& expected, const std::string& actual)
	{
		size_t i = 0;
		while (i < expected.size() && i < actual.size() && expected[i] == actual[i])
			i++;
		std::ostringstream out;
		out << "sizes " << expected.size() << " and " << actual.size() << ", first difference at byte " << i;
		return out.str();
	}
}

TEST_CASE("a .gat saved, loaded and saved again comes out the same")
{
	TempFolder folder;
	Gat gat(5, 3);
	gat.cubes[1][2]->heights[0] = -12.5f;
	gat.cubes[1][2]->heights[3] = 4.0f;
	gat.cubes[4][0]->gatType = 1;
	gat.save(folder.file("first.gat"));

	useSources({ platform::internalPath(folder.path.string()) + "\\" });
	Gat loaded("first.gat");
	CHECK(loaded.width == 5);
	CHECK(loaded.height == 3);
	CHECK(loaded.cubes[1][2]->heights[0] == -12.5f);
	CHECK(loaded.cubes[4][0]->gatType == 1);
	loaded.save(folder.file("second.gat"));

	std::string first = readFile(folder.file("first.gat")), second = readFile(folder.file("second.gat"));
	CHECK(!first.empty());
	CHECK_MESSAGE(first == second, firstDifference(first, second));
}

TEST_CASE("a .gnd saved, loaded and saved again comes out the same")
{
	TempFolder folder;
	Rsw rsw;
	Gnd gnd(4, 3);
	gnd.cubes[2][1]->heights[1] = 7.25f;
	gnd.save(folder.file("first.gnd"), &rsw);

	useSources({ platform::internalPath(folder.path.string()) + "\\" });
	Rsw loadedRsw;
	Gnd loaded("first.gnd", &loadedRsw);
	CHECK(loaded.width == 4);
	CHECK(loaded.height == 3);
	CHECK(loaded.cubes[2][1]->heights[1] == 7.25f);
	loaded.save(folder.file("second.gnd"), &loadedRsw);

	std::string first = readFile(folder.file("first.gnd")), second = readFile(folder.file("second.gnd"));
	CHECK(!first.empty());
	CHECK_MESSAGE(first == second, firstDifference(first, second));
}

TEST_CASE("real maps load and save unchanged (with BROWEDIT_TEST_GRF)")
{
	const char* grf = std::getenv("BROWEDIT_TEST_GRF");
	if (grf == nullptr || *grf == '\0')
	{
		MESSAGE("BROWEDIT_TEST_GRF isn't set: skipping the real-map check");
		return;
	}
	const char* mapList = std::getenv("BROWEDIT_TEST_MAPS");
	std::istringstream names(mapList && *mapList ? mapList : "prontera");

	TempFolder folder;
	useSources({}, { platform::internalPath(grf) });
	for (std::string name; names >> name;)
	{
		CAPTURE(name);
		for (std::string extension : { ".gnd", ".gat" })
		{
			CAPTURE(extension);
			std::string inGrf = "data\\" + name + extension;
			std::unique_ptr<std::istream> original(util::FileIO::open(inGrf));
			const std::string missing = inGrf + " isn't in the GRF";
			REQUIRE_MESSAGE(original != nullptr, missing);
			std::string expected = readAll(*original);

			std::string saved = folder.file(name + extension);
			if (extension == ".gnd")
			{
				Rsw rsw;
				Gnd(inGrf, &rsw).save(saved, &rsw);
			}
			else
				Gat(inGrf).save(saved);
			std::string actual = readFile(saved);
			if (extension == ".gnd")
			{
				expected = withoutNamePadding(expected);
				actual = withoutNamePadding(actual);
			}
			CHECK_MESSAGE(expected == actual, firstDifference(expected, actual));
		}
	}
}

TEST_CASE("a new map has no cinematic, so saving it writes a number")
{
	// cinematicLength started unset: a new map saved NaN into .extra.json, as null, and the
	// map then failed to load ("type must be number, but is null").
	Rsw rsw;
	CHECK(rsw.cinematicLength == 0.0f);
}
