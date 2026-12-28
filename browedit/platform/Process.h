#pragma once
// Running other programs, and opening files and URLs (docs/adr/0007-platform-layer.md).
#include <functional>
#include <memory>
#include <string>

namespace platform
{
	// Runs a command line and waits for it. Returns its exit code, or -1 if it couldn't start.
	// On Linux the command line goes through /bin/sh.
	int runAndWait(const std::string& commandLine);

	// A program whose standard input we write to, with its output (stdout and stderr)
	// passed to a callback from a background thread.
	class PipedProcess
	{
	public:
		PipedProcess();
		~PipedProcess();   // closes the input and waits for the program
		PipedProcess(const PipedProcess&) = delete;
		PipedProcess& operator=(const PipedProcess&) = delete;

		bool start(const std::string& commandLine, std::function<void(const char* data, size_t size)> onOutput);
		bool write(const void* data, size_t size);
		// Closes the program's input, waits for it to end, and returns its exit code (-1 if it never started).
		int finish();

	private:
		struct State;
		std::unique_ptr<State> state;
	};

	// Opens a URL or file with the system's default program. Returns false if that failed to start.
	bool openWithDefaultApp(const std::string& pathOrUrl);
	// Shows a file in the system's file manager (its folder, on Linux).
	bool showInFileManager(const std::string& path);
}
