#include "Process.h"

#include <cerrno>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <thread>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace platform
{
	namespace
	{
		// Starts /bin/sh -c commandLine. Returns the child's pid, or -1.
		pid_t spawnShell(const std::string& commandLine, posix_spawn_file_actions_t* actions)
		{
			const char* argv[] = { "/bin/sh", "-c", commandLine.c_str(), nullptr };
			pid_t pid;
			if (posix_spawn(&pid, "/bin/sh", actions, nullptr, const_cast<char**>(argv), environ) != 0)
				return -1;
			return pid;
		}

		// Waits for a child; its exit code, or -1 if it was killed by a signal.
		int waitFor(pid_t pid)
		{
			int status = 0;
			while (waitpid(pid, &status, 0) < 0)
				if (errno != EINTR)
					return -1;
			return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
		}

		// Starts a program with its arguments, not waiting for it. Reaps it in the background.
		bool spawnDetached(const char* program, const std::string& argument)
		{
			const char* argv[] = { program, argument.c_str(), nullptr };
			pid_t pid;
			if (posix_spawnp(&pid, program, nullptr, nullptr, const_cast<char**>(argv), environ) != 0)
			{
				std::cerr << "Could not start " << program << std::endl;
				return false;
			}
			std::thread([pid]() { waitFor(pid); }).detach();
			return true;
		}
	}

	int runAndWait(const std::string& commandLine)
	{
		pid_t pid = spawnShell(commandLine, nullptr);
		if (pid < 0)
			return -1;
		return waitFor(pid);
	}

	struct PipedProcess::State
	{
		pid_t pid = -1;
		int input = -1;       // our end of the program's stdin
		std::thread reader;   // reads the program's stdout and stderr
		int exitCode = -1;
		bool finished = false;
	};

	PipedProcess::PipedProcess() : state(std::make_unique<State>()) {}

	PipedProcess::~PipedProcess()
	{
		finish();
	}

	bool PipedProcess::start(const std::string& commandLine, std::function<void(const char*, size_t)> onOutput)
	{
		// Writing to a program that has exited raises SIGPIPE, which would end BrowEdit.
		// Ignore it, so write() just fails instead.
		std::signal(SIGPIPE, SIG_IGN);

		int in[2], out[2];
		if (pipe2(in, O_CLOEXEC) != 0)
			return false;
		if (pipe2(out, O_CLOEXEC) != 0)
		{
			::close(in[0]); ::close(in[1]);
			return false;
		}
		posix_spawn_file_actions_t actions;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO);
		posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
		posix_spawn_file_actions_adddup2(&actions, out[1], STDERR_FILENO);
		pid_t pid = spawnShell(commandLine, &actions);
		posix_spawn_file_actions_destroy(&actions);
		::close(in[0]);
		::close(out[1]);
		if (pid < 0)
		{
			::close(in[1]);
			::close(out[0]);
			return false;
		}
		state->pid = pid;
		state->input = in[1];
		state->finished = false;
		int output = out[0];
		state->reader = std::thread([output, onOutput]()
		{
			char buf[4096];
			while (true)
			{
				ssize_t n = ::read(output, buf, sizeof(buf));
				if (n < 0 && errno == EINTR)
					continue;
				if (n <= 0)
					break;
				if (onOutput)
					onOutput(buf, static_cast<size_t>(n));
			}
			::close(output);
		});
		return true;
	}

	bool PipedProcess::write(const void* data, size_t size)
	{
		if (state->input < 0)
			return false;
		const char* p = static_cast<const char*>(data);
		while (size > 0)
		{
			ssize_t n = ::write(state->input, p, size);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				return false;
			p += n;
			size -= static_cast<size_t>(n);
		}
		return true;
	}

	int PipedProcess::finish()
	{
		if (state->pid < 0 || state->finished)
			return state->exitCode;
		if (state->input >= 0)
			::close(state->input);
		state->input = -1;
		state->exitCode = waitFor(state->pid);
		if (state->reader.joinable())
			state->reader.join();
		state->finished = true;
		return state->exitCode;
	}

	bool openWithDefaultApp(const std::string& pathOrUrl)
	{
		return spawnDetached("xdg-open", pathOrUrl);
	}

	bool showInFileManager(const std::string& path)
	{
		// xdg-open has no "select this file"; open the folder it's in.
		std::filesystem::path p(path);
		std::error_code ec;
		if (!std::filesystem::is_directory(p, ec))
			p = p.parent_path();
		return spawnDetached("xdg-open", p.empty() ? "." : p.string());
	}
}
