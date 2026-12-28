#pragma once
// What happens when BrowEdit crashes (docs/adr/0007-platform-layer.md).
// On Windows this is BugTrap, set up in BrowEdit.cpp; this header is the Linux side.

namespace platform
{
	// On a crash (SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS), prints the signal, the
	// version and a backtrace to stderr, then lets the crash continue as normal (so a
	// core dump or debugger still sees it). version must stay valid: use a literal.
	void installCrashHandler(const char* version);
}
