#pragma once
// A helper program the editor talks to in messages over its standard input and output:
// ragfx-host.exe under Wine (docs/adr/0020-rageffects-under-wine.md). Linux only; Windows
// loads RagEffects.dll in the editor's own process.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace platform
{
	class HostProcess
	{
	public:
		HostProcess() = default;
		~HostProcess();   // stops the program
		HostProcess(const HostProcess&) = delete;
		HostProcess& operator=(const HostProcess&) = delete;

		// Starts argv[0] (looked up in PATH) with these arguments and environment variables
		// added to the editor's. Its stderr stays the editor's.
		bool start(const std::vector<std::string>& argv, const std::vector<std::pair<std::string, std::string>>& environment = {});
		// One message: an 8-byte header (type, payload size) and the payload.
		bool send(const std::vector<uint8_t>& message);
		// The next message's type and payload; false if the program closed its output, the
		// stream is broken or nothing came within timeoutMs.
		bool receive(uint32_t& type, std::vector<uint8_t>& payload, int timeoutMs);
		bool running() const { return pid > 0; }
		// Closes its input, gives it a moment to end, then kills it.
		void stop();

		// The first program called `name` in PATH, or "" (a name with a slash is returned as it is).
		static std::string findInPath(const std::string& name);

	private:
		bool readAll(uint8_t* data, size_t size, int timeoutMs);
		int pid = -1;
		int input = -1;    // the program's stdin, our end
		int output = -1;   // the program's stdout, our end
	};
}
