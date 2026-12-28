// The Win32 dialogs, moved from util/Util.cpp and kept as they were (docs/adr/0012-file-dialogs-on-linux.md).
#include "Dialogs.h"

#include <Windows.h>
#include <commdlg.h>
#include <ShlObj_core.h>
#include <direct.h>

#include <cstring>
#include <filesystem>

namespace platform
{
	namespace
	{
		std::string fileDialog(const std::string& defaultFile, const char* filter, bool save)
		{
			CoInitializeEx(0, 0);
			char curdir[MAX_PATH];
			_getcwd(curdir, MAX_PATH);

			char fileName[1024] = {};
			strncpy_s(fileName, sizeof(fileName), defaultFile.c_str(), _TRUNCATE);

			OPENFILENAMEA ofn = {};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = GetActiveWindow();
			ofn.lpstrFile = fileName;
			ofn.nMaxFile = sizeof(fileName);
			ofn.lpstrFilter = filter;
			ofn.nFilterIndex = 2;
			ofn.lpstrFileTitle = NULL;
			ofn.nMaxFileTitle = 0;
			ofn.lpstrInitialDir = NULL;
			ofn.Flags = OFN_PATHMUSTEXIST | OFN_ENABLESIZING | OFN_OVERWRITEPROMPT;
			BOOL chosen = save ? GetSaveFileNameA(&ofn) : GetOpenFileNameA(&ofn);
			_chdir(curdir);   // the dialogs change the working directory
			return chosen ? std::string(fileName) : std::string();
		}

		int CALLBACK browseCallback(HWND hwnd, UINT uMsg, LPARAM lParam, LPARAM lpData)
		{
			if (uMsg == BFFM_INITIALIZED)
				::SendMessageA(hwnd, BFFM_SETSELECTIONA, TRUE, lpData);
			return 0;
		}
	}

	std::string openFileDialog(const std::string& defaultFile, const char* filter)
	{
		return fileDialog(defaultFile, filter, false);
	}

	std::string saveFileDialog(const std::string& defaultFile, const char* filter)
	{
		return fileDialog(defaultFile, filter, true);
	}

	std::string selectFolderDialog(const std::string& startFolder, const std::string& title)
	{
		CoInitializeEx(0, 0);
		CHAR szDir[MAX_PATH];
		std::string path = startFolder;
		if (path.find(":") == std::string::npos)
			path = std::filesystem::current_path().string() + "\\" + path;

		BROWSEINFOA bInfo = {};
		bInfo.hwndOwner = GetActiveWindow();
		bInfo.pidlRoot = NULL;
		bInfo.pszDisplayName = szDir;
		bInfo.lpszTitle = title.c_str();
		bInfo.ulFlags = 0;
		bInfo.lpfn = browseCallback;
		bInfo.lParam = (LPARAM)path.c_str();
		bInfo.iImage = -1;

		LPITEMIDLIST lpItem = SHBrowseForFolderA(&bInfo);
		if (lpItem == NULL)
			return "";
		SHGetPathFromIDListA(lpItem, szDir);
		CoTaskMemFree(lpItem);
		std::string folder = szDir;
		if (folder.empty() || folder.back() != '\\')
			folder += "\\";
		return folder;
	}

	void showErrorMessage(const std::string& title, const std::string& message)
	{
		MessageBoxA(NULL, message.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
	}

	void showWarningMessage(const std::string& title, const std::string& message)
	{
		MessageBoxA(NULL, message.c_str(), title.c_str(), MB_OK);
	}
}
