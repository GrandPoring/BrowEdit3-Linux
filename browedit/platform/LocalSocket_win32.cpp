#include "LocalSocket.h"

// Not available on Windows yet (docs/adr/0019-remote-commands.md): the same messages
// over a local TCP port with a token, later.
namespace platform
{
	std::string defaultRemoteSocketPath()
	{
		return "";
	}

	std::unique_ptr<LocalServer> listenLocal(const std::string&, std::string& error)
	{
		error = "remote commands aren't available on Windows yet";
		return nullptr;
	}
}
