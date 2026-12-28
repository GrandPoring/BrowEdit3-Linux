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
}
