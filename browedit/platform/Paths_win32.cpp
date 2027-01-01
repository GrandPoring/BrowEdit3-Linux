#include "Paths.h"

#include <cstdlib>
#include <filesystem>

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

	std::string existingFile(const std::string& path)
	{
		if (path.empty())
			return "";
		std::filesystem::path disk = diskPath(path);
		if (disk.is_relative())
			disk = std::filesystem::current_path() / disk;
		std::error_code error;
		if (!std::filesystem::is_regular_file(disk, error))
			return "";
		return internalPath(disk.string());
	}

	std::string environment(const char* name)
	{
		char* value = nullptr;
		size_t length = 0;
		if (_dupenv_s(&value, &length, name) != 0 || !value)
			return "";
		std::string result(value);
		free(value);
		return result;
	}
}
