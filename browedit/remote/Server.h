#pragma once
// Listens for remote commands and runs them on the main thread, once per frame
// (docs/adr/0019-remote-commands.md).
#include "Commands.h"

#include <atomic>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform { class LocalServer; class LocalConnection; }

namespace remote
{
	class Server
	{
		struct Request
		{
			std::string line;
			std::promise<std::string> answer;
		};
		struct Connection
		{
			std::unique_ptr<platform::LocalConnection> socket;
			std::thread thread;
			std::atomic<bool> done = false;
		};

		Commands commands;
		std::unique_ptr<platform::LocalServer> listener;
		std::thread acceptThread;
		std::atomic<bool> stopping = false;

		std::mutex mutex; // guards queue and connections
		std::deque<std::shared_ptr<Request>> queue;
		std::vector<std::unique_ptr<Connection>> connections;

		std::string logPath;

		void acceptLoop();
		void serve(Connection* connection);
		void log(const std::string& direction, const std::string& line);
	public:
		Server();
		~Server();

		// Starts listening at path (empty: the default). false with error set if it can't.
		bool start(const std::string& path, std::string& error);
		// Runs the commands that arrived since the last call. Main thread only.
		void poll(BrowEdit* browEdit);
		void stop();

		std::string socketPath;
	};
}
