#pragma once
// File, folder and message dialogs (docs/adr/0007-platform-layer.md, 0012-file-dialogs-on-linux.md).
#include <string>
#include <vector>

namespace platform
{
	// filter is in the Win32 format: pairs of "description\0pattern;pattern\0", ending in "\0".
	// Each returns the chosen path, or "" if cancelled.
	std::string openFileDialog(const std::string& defaultFile, const char* filter);
	std::string saveFileDialog(const std::string& defaultFile, const char* filter);
	// Returns the chosen folder ending in a path separator, or "".
	std::string selectFolderDialog(const std::string& startFolder, const std::string& title);

	void showErrorMessage(const std::string& title, const std::string& message);
	void showWarningMessage(const std::string& title, const std::string& message);

	// A Win32 filter as a list of {description, "pattern pattern", ...}, the form
	// portable-file-dialogs takes; "*.*" becomes "*". The filter numbered selected
	// (from 1, as Win32's nFilterIndex) goes first, since that's the one shown.
	// Used on Linux; plain code, so it's tested on its own.
#ifndef _WIN32
	std::vector<std::string> filterToList(const char* filter, int selected = 1);
#endif
}
