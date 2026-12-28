#pragma once
// Loading a shared library (.dll / .so) at run time (docs/adr/0007-platform-layer.md, 0008-rageffects-optional.md).
#include <string>

namespace platform
{
	class Library
	{
	public:
		Library() = default;
		~Library();
		Library(const Library&) = delete;
		Library& operator=(const Library&) = delete;

		// Loads the library. Returns false if it couldn't; error() says why.
		bool open(const std::string& path);
		bool isOpen() const { return handle != nullptr; }
		// The address of an exported function or variable, or nullptr.
		void* symbol(const char* name) const;
		void close();
		const std::string& error() const { return lastError; }

	private:
		void* handle = nullptr;
		std::string lastError;
	};
}
