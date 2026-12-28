#include "Dialogs.h"

#include <portable-file-dialogs.h>

#include <iostream>
#include <string_view>

namespace platform
{
	std::vector<std::string> filterToList(const char* filter, int selected)
	{
		std::vector<std::string> list;
		if (filter == nullptr)
			return list;
		// Pairs of NUL-terminated strings, ending with an empty one.
		const char* p = filter;
		while (*p != '\0')
		{
			std::string description = p;
			p += description.size() + 1;
			std::string patterns = p;
			p += patterns.size() + 1;

			// Win32 separates patterns with ';', portable-file-dialogs with spaces.
			std::string converted;
			size_t start = 0;
			while (start <= patterns.size())
			{
				size_t end = patterns.find(';', start);
				if (end == std::string::npos)
					end = patterns.size();
				std::string_view one(patterns.data() + start, end - start);
				if (!one.empty())
				{
					if (!converted.empty())
						converted += ' ';
					converted += (one == "*.*") ? std::string_view("*") : one;
				}
				start = end + 1;
			}
			list.push_back(description);
			list.push_back(converted);
			if (patterns.empty())
				break;
		}
		size_t first = static_cast<size_t>(selected - 1) * 2;
		if (selected > 1 && first + 1 < list.size())
		{
			auto description = list[first], patterns = list[first + 1];
			list.erase(list.begin() + first, list.begin() + first + 2);
			list.insert(list.begin(), { description, patterns });
		}
		return list;
	}

	namespace
	{
		bool dialogsAvailable()
		{
			static bool available = pfd::settings::available();
			static bool warned = false;
			if (!available && !warned)
			{
				std::cerr << "No dialog program found: install zenity or kdialog to use file dialogs" << std::endl;
				warned = true;
			}
			return available;
		}
	}

	// The Win32 dialogs open with the second filter selected (nFilterIndex = 2).
	std::string openFileDialog(const std::string& defaultFile, const char* filter)
	{
		if (!dialogsAvailable())
			return "";
		auto files = pfd::open_file("Open", defaultFile, filterToList(filter, 2)).result();
		return files.empty() ? "" : files[0];
	}

	std::string saveFileDialog(const std::string& defaultFile, const char* filter)
	{
		if (!dialogsAvailable())
			return "";
		return pfd::save_file("Save as", defaultFile, filterToList(filter, 2)).result();
	}

	std::string selectFolderDialog(const std::string& startFolder, const std::string& title)
	{
		if (!dialogsAvailable())
			return "";
		std::string folder = pfd::select_folder(title, startFolder, pfd::opt::force_path).result();
		if (!folder.empty() && folder.back() != '/')
			folder += '/';
		return folder;
	}

	void showErrorMessage(const std::string& title, const std::string& message)
	{
		std::cerr << title << ": " << message << std::endl;
		if (dialogsAvailable())
			pfd::message(title, message, pfd::choice::ok, pfd::icon::error).result();
	}

	void showWarningMessage(const std::string& title, const std::string& message)
	{
		std::cerr << title << ": " << message << std::endl;
		if (dialogsAvailable())
			pfd::message(title, message, pfd::choice::ok, pfd::icon::warning).result();
	}
}
