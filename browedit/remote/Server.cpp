#include "Server.h"

#include <browedit/platform/LocalSocket.h>

#include <filesystem>
#include <fstream>
#include <iostream>

namespace remote
{
	Server::Server()
	{
		commands.addBuiltIns();
		commands.addEditorCommands();
	}

	Server::~Server()
	{
		stop();
	}

	bool Server::start(const std::string& path, std::string& error)
	{
		socketPath = path.empty() ? platform::defaultRemoteSocketPath() : path;
		listener = platform::listenLocal(socketPath, error);
		if (!listener)
			return false;
		// Every command and answer, to replay one with tools/browedit-cmd.
		logPath = (std::filesystem::path(socketPath).parent_path() / "remote.log").string();
		std::ofstream(logPath, std::ios::trunc);
		acceptThread = std::thread(&Server::acceptLoop, this);
		std::cout << "Remote commands: listening at " << socketPath << " (log: " << logPath << ")" << std::endl;
		return true;
	}

	void Server::acceptLoop()
	{
		while (!stopping)
		{
			auto socket = listener->accept();
			if (!socket)
				break;
			std::lock_guard<std::mutex> lock(mutex);
			// Clients that have gone: their threads have ended.
			std::erase_if(connections, [](const std::unique_ptr<Connection>& c)
			{
				if (!c->done)
					return false;
				c->thread.join();
				return true;
			});
			if (stopping)
				break;
			auto connection = std::make_unique<Connection>();
			connection->socket = std::move(socket);
			connection->thread = std::thread(&Server::serve, this, connection.get());
			connections.push_back(std::move(connection));
		}
	}

	void Server::serve(Connection* connection)
	{
		std::string line;
		while (!stopping && connection->socket->readLine(line))
		{
			if (line.find_first_not_of(" \t") == std::string::npos)
				continue;
			auto request = std::make_shared<Request>();
			request->line = line;
			auto answer = request->answer.get_future();
			{
				std::lock_guard<std::mutex> lock(mutex);
				if (stopping)
					break;
				queue.push_back(request);
			}
			// The main thread answers at its next frame, or stop() does.
			if (!connection->socket->writeLine(answer.get()))
				break;
		}
		connection->done = true;
	}

	void Server::poll(BrowEdit* browEdit)
	{
		std::deque<std::shared_ptr<Request>> requests;
		{
			std::lock_guard<std::mutex> lock(mutex);
			requests.swap(queue);
		}
		for (auto& request : requests)
		{
			log("->", request->line);
			std::string answer = commands.handle(browEdit, request->line);
			log("<-", answer);
			request->answer.set_value(answer);
		}
	}

	void Server::stop()
	{
		if (!listener)
			return;
		stopping = true;
		listener->close();
		if (acceptThread.joinable())
			acceptThread.join();
		{
			std::lock_guard<std::mutex> lock(mutex);
			for (auto& request : queue)
				request->answer.set_value(R"({"id":null,"ok":false,"error":{"layer":"editor","message":"the editor is closing"}})");
			queue.clear();
			for (auto& connection : connections)
				connection->socket->close();
		}
		for (auto& connection : connections)
			connection->thread.join();
		connections.clear();
		listener.reset();
	}

	void Server::log(const std::string& direction, const std::string& line)
	{
		// Screenshots make long answers; the log keeps the start.
		std::string shown = line.size() > 2000 ? line.substr(0, 2000) + "... (" + std::to_string(line.size()) + " bytes)" : line;
		std::cout << "remote " << direction << " " << (shown.size() > 300 ? shown.substr(0, 300) + "..." : shown) << std::endl;
		std::ofstream(logPath, std::ios::app) << direction << " " << shown << "\n";
	}
}
