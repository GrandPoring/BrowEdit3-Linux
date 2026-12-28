#include "LocalSocket.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace platform
{
	namespace
	{
		std::string lastError(const std::string& what)
		{
			return what + ": " + std::strerror(errno);
		}

		bool socketAddress(const std::string& path, sockaddr_un& address)
		{
			std::memset(&address, 0, sizeof(address));
			address.sun_family = AF_UNIX;
			if (path.size() >= sizeof(address.sun_path))
				return false;
			std::memcpy(address.sun_path, path.c_str(), path.size());
			return true;
		}

		class UnixConnection : public LocalConnection
		{
			int fd;
			std::string buffer;
		public:
			explicit UnixConnection(int fd) : fd(fd) {}
			~UnixConnection() override { ::close(fd); }

			bool readLine(std::string& line) override
			{
				while (true)
				{
					auto newline = buffer.find('\n');
					if (newline != std::string::npos)
					{
						line = buffer.substr(0, newline);
						if (!line.empty() && line.back() == '\r')
							line.pop_back();
						buffer.erase(0, newline + 1);
						return true;
					}
					char chunk[4096];
					ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
					if (n < 0 && errno == EINTR)
						continue;
					if (n <= 0)
						return false;
					buffer.append(chunk, n);
				}
			}

			bool writeLine(const std::string& line) override
			{
				std::string data = line + "\n";
				size_t sent = 0;
				while (sent < data.size())
				{
					ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
					if (n < 0 && errno == EINTR)
						continue;
					if (n <= 0)
						return false;
					sent += n;
				}
				return true;
			}

			void close() override { ::shutdown(fd, SHUT_RDWR); }
		};

		class UnixServer : public LocalServer
		{
			int fd;
			std::string path;
		public:
			UnixServer(int fd, const std::string& path) : fd(fd), path(path) {}
			~UnixServer() override
			{
				::close(fd);
				::unlink(path.c_str());
			}

			std::unique_ptr<LocalConnection> accept() override
			{
				while (true)
				{
					int client = ::accept(fd, nullptr, nullptr);
					if (client >= 0)
						return std::make_unique<UnixConnection>(client);
					if (errno != EINTR && errno != ECONNABORTED)
						return nullptr; // closed
				}
			}

			// shutdown() wakes up a blocked accept() on Linux.
			void close() override { ::shutdown(fd, SHUT_RDWR); }
		};
	}

	std::string defaultRemoteSocketPath()
	{
		const char* runtime = std::getenv("XDG_RUNTIME_DIR");
		std::string folder = runtime && *runtime ? std::string(runtime) + "/browedit3" : "/tmp/browedit3-" + std::to_string(getuid());
		return folder + "/remote.sock";
	}

	std::unique_ptr<LocalServer> listenLocal(const std::string& path, std::string& error)
	{
		sockaddr_un address;
		if (!socketAddress(path, address))
		{
			error = "socket path too long: " + path;
			return nullptr;
		}

		// The folder: only the user may open it, which is what keeps others out.
		std::filesystem::path folder = std::filesystem::path(path).parent_path();
		if (!folder.empty())
		{
			std::error_code ec;
			bool created = std::filesystem::create_directories(folder, ec);
			if (ec)
			{
				error = "can't create " + folder.string() + ": " + ec.message();
				return nullptr;
			}
			if (created)
				::chmod(folder.c_str(), 0700);
			struct stat info;
			if (::stat(folder.c_str(), &info) != 0 || info.st_uid != getuid())
			{
				error = folder.string() + " doesn't belong to this user";
				return nullptr;
			}
		}

		// A socket file left by an editor that crashed is replaced; a live one is not.
		if (std::filesystem::exists(path))
		{
			int probe = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
			bool live = probe >= 0 && ::connect(probe, (sockaddr*)&address, sizeof(address)) == 0;
			if (probe >= 0)
				::close(probe);
			if (live)
			{
				error = "another editor is already listening at " + path;
				return nullptr;
			}
			::unlink(path.c_str());
		}

		int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0)
		{
			error = lastError("socket");
			return nullptr;
		}
		mode_t old = ::umask(0177); // the socket file: owner read and write only
		bool bound = ::bind(fd, (sockaddr*)&address, sizeof(address)) == 0;
		::umask(old);
		if (!bound || ::listen(fd, 4) != 0)
		{
			error = lastError(bound ? "listen" : "bind " + path);
			::close(fd);
			return nullptr;
		}
		return std::make_unique<UnixServer>(fd, path);
	}
}
