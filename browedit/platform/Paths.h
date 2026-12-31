#pragma once
// Turning the editor's paths into paths on disk and back (docs/adr/0014-paths-on-linux.md).
#include <string>

namespace platform
{
	// The editor's form of a path (backslashes, any case, CP949 bytes) as a path to open
	// or create on this system. On Windows, unchanged.
	std::string diskPath(const std::string& path);

	// A name read from the disk in the editor's form: backslashes, CP949 where it can be.
	// On Windows, unchanged.
	std::string internalPath(const std::string& path);

	// The file a path names, in the editor's form, if it exists: an absolute path as it
	// is, a relative one from the current folder. "" if there's no such file. For file
	// dialogs to start at the file a setting names.
	std::string existingFile(const std::string& path);

	// An environment variable's value, "" if it isn't set. (MSVC's /sdl refuses getenv.)
	std::string environment(const char* name);
}
