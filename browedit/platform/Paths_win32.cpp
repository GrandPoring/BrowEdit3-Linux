#include "Paths.h"

// Windows reads the editor's paths as they are (docs/adr/0014-paths-on-linux.md).
namespace platform
{
	std::string diskPath(const std::string& path)
	{
		return path;
	}

	std::string internalPath(const std::string& path)
	{
		return path;
	}
}
