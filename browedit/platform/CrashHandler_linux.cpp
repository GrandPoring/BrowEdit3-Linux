#include "CrashHandler.h"

#include <csignal>
#include <cstring>

#include <execinfo.h>
#include <unistd.h>

namespace platform
{
	namespace
	{
		const char* crashVersion = "";
		const int crashSignals[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS };

		// Only async-signal-safe calls in here: write, backtrace_symbols_fd, signal, raise.
		void writeText(const char* text)
		{
			ssize_t ignored = ::write(STDERR_FILENO, text, std::strlen(text));
			(void)ignored;
		}

		void onCrash(int signal)
		{
			writeText("\nBrowEdit ");
			writeText(crashVersion);
			writeText(" crashed: ");
			writeText(strsignal(signal));
			writeText("\nBacktrace:\n");
			void* frames[64];
			int count = backtrace(frames, 64);
			backtrace_symbols_fd(frames, count, STDERR_FILENO);
			// Carry on with the normal crash.
			std::signal(signal, SIG_DFL);
			std::raise(signal);
		}
	}

	void installCrashHandler(const char* version)
	{
		crashVersion = version;
		// backtrace() loads libgcc on first use, which isn't safe inside a signal handler.
		void* warmUp[1];
		backtrace(warmUp, 1);
		for (int signal : crashSignals)
			std::signal(signal, onCrash);
	}
}
