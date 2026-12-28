// CreateProcess and ShellExecute, moved from util/Util.cpp, windows/CinematicModeWindow.cpp,
// windows/HelpWindow.cpp and Map.cpp.
#include "Process.h"

#include <Windows.h>
#include <shellapi.h>

#include <thread>
#include <vector>

namespace platform
{
	int runAndWait(const std::string& commandLine)
	{
		std::vector<char> cmd(commandLine.begin(), commandLine.end());
		cmd.push_back('\0');   // CreateProcess may write to the command line
		STARTUPINFOA info = { sizeof(info) };
		PROCESS_INFORMATION processInfo = {};
		if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &info, &processInfo))
			return -1;
		WaitForSingleObject(processInfo.hProcess, INFINITE);
		DWORD exitCode = 0;
		GetExitCodeProcess(processInfo.hProcess, &exitCode);
		CloseHandle(processInfo.hProcess);
		CloseHandle(processInfo.hThread);
		return static_cast<int>(exitCode);
	}

	struct PipedProcess::State
	{
		HANDLE process = nullptr;
		HANDLE input = nullptr;    // our end of the program's stdin
		HANDLE output = nullptr;   // our end of the program's stdout and stderr
		std::thread reader;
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
		SECURITY_ATTRIBUTES saAttr = { sizeof(SECURITY_ATTRIBUTES) };
		saAttr.bInheritHandle = TRUE; // Pipe handles are inherited by the child process.
		saAttr.lpSecurityDescriptor = NULL;

		HANDLE readOut, writeOut, readIn, writeIn;
		if (!CreatePipe(&readOut, &writeOut, &saAttr, 0))
			return false;
		if (!CreatePipe(&readIn, &writeIn, &saAttr, 0))
		{
			CloseHandle(readOut);
			CloseHandle(writeOut);
			return false;
		}
		// Our ends stay with us.
		SetHandleInformation(writeIn, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(readOut, HANDLE_FLAG_INHERIT, 0);

		STARTUPINFOA si = { sizeof(STARTUPINFOA) };
		si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
		si.wShowWindow = SW_HIDE;
		si.hStdOutput = writeOut;
		si.hStdError = writeOut;
		si.hStdInput = readIn;

		std::vector<char> cmd(commandLine.begin(), commandLine.end());
		cmd.push_back('\0');
		PROCESS_INFORMATION pi = {};
		BOOL started = CreateProcessA(NULL, cmd.data(), NULL, NULL, TRUE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi);
		// The child has its own copies of its ends now.
		CloseHandle(writeOut);
		CloseHandle(readIn);
		if (!started)
		{
			CloseHandle(readOut);
			CloseHandle(writeIn);
			return false;
		}
		CloseHandle(pi.hThread);
		state->process = pi.hProcess;
		state->input = writeIn;
		state->output = readOut;
		state->finished = false;
		state->reader = std::thread([readOut, onOutput]()
		{
			char buf[4096];
			DWORD read = 0;
			while (ReadFile(readOut, buf, sizeof(buf), &read, nullptr) && read > 0)
				if (onOutput)
					onOutput(buf, read);
		});
		return true;
	}

	bool PipedProcess::write(const void* data, size_t size)
	{
		if (state->input == nullptr)
			return false;
		const char* p = static_cast<const char*>(data);
		while (size > 0)
		{
			DWORD chunk = size > 0x40000000 ? 0x40000000 : static_cast<DWORD>(size);
			DWORD written = 0;
			if (!WriteFile(state->input, p, chunk, &written, NULL) || written == 0)
				return false;
			p += written;
			size -= written;
		}
		return true;
	}

	int PipedProcess::finish()
	{
		if (state->process == nullptr || state->finished)
			return state->exitCode;
		if (state->input != nullptr)
			CloseHandle(state->input);
		state->input = nullptr;
		WaitForSingleObject(state->process, INFINITE);
		DWORD exitCode = 0;
		GetExitCodeProcess(state->process, &exitCode);
		state->exitCode = static_cast<int>(exitCode);
		if (state->reader.joinable())
			state->reader.join();
		CloseHandle(state->output);
		CloseHandle(state->process);
		state->output = nullptr;
		state->process = nullptr;
		state->finished = true;
		return state->exitCode;
	}

	bool openWithDefaultApp(const std::string& pathOrUrl)
	{
		auto result = ShellExecuteA(NULL, "open", pathOrUrl.c_str(), NULL, NULL, SW_SHOWNORMAL);
		return reinterpret_cast<INT_PTR>(result) > 32;
	}

	bool showInFileManager(const std::string& path)
	{
		std::string cmd = "/select,\"" + path + "\"";
		auto result = ShellExecuteA(NULL, "open", "explorer.exe", cmd.c_str(), NULL, SW_SHOWNORMAL);
		return reinterpret_cast<INT_PTR>(result) > 32;
	}
}
