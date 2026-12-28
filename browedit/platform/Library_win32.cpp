#include "Library.h"

#include <Windows.h>

namespace platform
{
	Library::~Library()
	{
		close();
	}

	bool Library::open(const std::string& path)
	{
		close();
		handle = LoadLibraryA(path.c_str());
		if (handle == nullptr)
		{
			lastError = "LoadLibrary failed with error " + std::to_string(GetLastError());
			return false;
		}
		lastError.clear();
		return true;
	}

	void* Library::symbol(const char* name) const
	{
		if (handle == nullptr)
			return nullptr;
		return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
	}

	void Library::close()
	{
		if (handle != nullptr)
			FreeLibrary(static_cast<HMODULE>(handle));
		handle = nullptr;
	}
}
