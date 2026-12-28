#include "Library.h"

#include <dlfcn.h>

namespace platform
{
	Library::~Library()
	{
		close();
	}

	bool Library::open(const std::string& path)
	{
		close();
		handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (handle == nullptr)
		{
			const char* why = dlerror();
			lastError = why ? why : "dlopen failed";
			return false;
		}
		lastError.clear();
		return true;
	}

	void* Library::symbol(const char* name) const
	{
		if (handle == nullptr)
			return nullptr;
		return dlsym(handle, name);
	}

	void Library::close()
	{
		if (handle != nullptr)
			dlclose(handle);
		handle = nullptr;
	}
}
