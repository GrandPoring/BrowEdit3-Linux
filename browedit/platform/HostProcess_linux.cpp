#include "HostProcess.h"
#include "RagfxProtocol.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace platform
{
	HostProcess::~HostProcess()
	{
		stop();
	}

	std::string HostProcess::findInPath(const std::string& name)
	{
		if (name.find('/') != std::string::npos)
			return name;
		const char* path = std::getenv("PATH");
		std::string dirs = path ? path : "/usr/bin:/bin";
		size_t start = 0;
		while (start <= dirs.size())
		{
			size_t end = dirs.find(':', start);
			if (end == std::string::npos)
				end = dirs.size();
			std::string candidate = dirs.substr(start, end - start) + "/" + name;
			if (end > start && access(candidate.c_str(), X_OK) == 0)
				return candidate;
			start = end + 1;
		}
		return "";
	}

	bool HostProcess::start(const std::vector<std::string>& argv, const std::vector<std::pair<std::string, std::string>>& environment)
	{
		if (argv.empty() || running())
			return false;
		std::string program = findInPath(argv[0]);
		if (program.empty())
			return false;

		int toChild[2], fromChild[2];
		if (pipe2(toChild, O_CLOEXEC) != 0)
			return false;
		if (pipe2(fromChild, O_CLOEXEC) != 0)
		{
			close(toChild[0]);
			close(toChild[1]);
			return false;
		}

		// The environment: the editor's, with these set (replaced if already there).
		std::vector<std::string> env;
		for (char** e = environ; *e; e++)
		{
			std::string entry = *e;
			bool replaced = false;
			for (auto& [key, value] : environment)
				if (entry.compare(0, key.size() + 1, key + "=") == 0)
					replaced = true;
			if (!replaced)
				env.push_back(entry);
		}
		for (auto& [key, value] : environment)
			env.push_back(key + "=" + value);
		std::vector<char*> envp, args;
		for (auto& e : env)
			envp.push_back(e.data());
		envp.push_back(nullptr);
		std::vector<std::string> argvCopy = argv;
		for (auto& a : argvCopy)
			args.push_back(a.data());
		args.push_back(nullptr);

		posix_spawn_file_actions_t actions;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_adddup2(&actions, toChild[0], STDIN_FILENO);
		posix_spawn_file_actions_adddup2(&actions, fromChild[1], STDOUT_FILENO);
		pid_t child;
		int result = posix_spawn(&child, program.c_str(), &actions, nullptr, args.data(), envp.data());
		posix_spawn_file_actions_destroy(&actions);
		close(toChild[0]);
		close(fromChild[1]);
		if (result != 0)
		{
			close(toChild[1]);
			close(fromChild[0]);
			return false;
		}
		pid = child;
		input = toChild[1];
		output = fromChild[0];
		// A write to a program that died must fail, not kill the editor.
		signal(SIGPIPE, SIG_IGN);
		return true;
	}

	bool HostProcess::send(const std::vector<uint8_t>& message)
	{
		if (input < 0)
			return false;
		size_t done = 0;
		while (done < message.size())
		{
			ssize_t n = ::write(input, message.data() + done, message.size() - done);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				return false;
			done += static_cast<size_t>(n);
		}
		return true;
	}

	bool HostProcess::readAll(uint8_t* data, size_t size, int timeoutMs)
	{
		auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
		size_t done = 0;
		while (done < size)
		{
			int left = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count());
			if (left <= 0)
				return false;
			pollfd p = { output, POLLIN, 0 };
			int ready = poll(&p, 1, left);
			if (ready < 0 && errno == EINTR)
				continue;
			if (ready <= 0)
				return false;
			ssize_t n = ::read(output, data + done, size - done);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				return false;   // closed: the program ended
			done += static_cast<size_t>(n);
		}
		return true;
	}

	bool HostProcess::receive(uint32_t& type, std::vector<uint8_t>& payload, int timeoutMs)
	{
		if (output < 0)
			return false;
		uint8_t header[ragfx::HeaderSize];
		if (!readAll(header, sizeof(header), timeoutMs))
			return false;
		ragfx::Msg msg;
		uint32_t size;
		if (!ragfx::parseHeader(header, msg, size))
			return false;
		type = static_cast<uint32_t>(msg);
		payload.resize(size);
		return size == 0 || readAll(payload.data(), size, timeoutMs);
	}

	void HostProcess::stop()
	{
		if (input >= 0)
			close(input);
		input = -1;
		if (pid > 0)
		{
			int status;
			for (int i = 0; i < 50 && waitpid(pid, &status, WNOHANG) == 0; i++)   // up to half a second
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			if (waitpid(pid, &status, WNOHANG) == 0)
			{
				kill(pid, SIGKILL);
				waitpid(pid, &status, 0);
			}
		}
		pid = -1;
		if (output >= 0)
			close(output);
		output = -1;
	}
}
