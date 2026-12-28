#pragma once
// A local socket only the user's own programs can reach, for remote commands
// (docs/adr/0019-remote-commands.md). On Linux a Unix socket in a folder only the
// user can open; not available on Windows yet.
#include <memory>
#include <string>

namespace platform
{
	// One client's connection. Blocking; used from the connection's own thread.
	class LocalConnection
	{
	public:
		virtual ~LocalConnection() = default;
		// The next line, without its newline. false when the client has gone or the
		// connection was closed.
		virtual bool readLine(std::string& line) = 0;
		// Sends line and a newline. false if the client has gone.
		virtual bool writeLine(const std::string& line) = 0;
		// Wakes up a blocked readLine, from any thread.
		virtual void close() = 0;
	};

	class LocalServer
	{
	public:
		virtual ~LocalServer() = default;
		// Waits for the next client. nullptr once close() was called.
		virtual std::unique_ptr<LocalConnection> accept() = 0;
		// Stops accepting and wakes up a blocked accept(), from any thread.
		virtual void close() = 0;
	};

	// Where the editor listens unless told otherwise: on Linux
	// $XDG_RUNTIME_DIR/browedit3/remote.sock.
	std::string defaultRemoteSocketPath();

	// Starts listening at path, creating its folder (owner only) if needed. If another
	// editor already listens there, fails. nullptr with error set on failure.
	std::unique_ptr<LocalServer> listenLocal(const std::string& path, std::string& error);
}
