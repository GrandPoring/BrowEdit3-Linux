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
		// Sets a function pointer to an exported function; false (and nullptr) if it's missing.
		template<typename Function>
		bool get(const char* name, Function& function) const
		{
			function = reinterpret_cast<Function>(symbol(name));
			return function != nullptr;
		}
		void close();
		const std::string& error() const { return lastError; }

	private:
		void* handle = nullptr;
		std::string lastError;
	};
}
