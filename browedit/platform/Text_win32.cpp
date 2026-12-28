#include "Text.h"

#include <Windows.h>

// Windows' own CP949 tables (code page 949), the same ones the game uses.
namespace platform
{
	namespace
	{
		bool toWide(const std::string& in, UINT codePage, std::wstring& wide)
		{
			if (in.empty())
			{
				wide.clear();
				return true;
			}
			int length = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, in.data(), (int)in.size(), nullptr, 0);
			if (length <= 0)
				return false;
			wide.resize(length);
			MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, in.data(), (int)in.size(), wide.data(), length);
			return true;
		}

		bool fromWide(const std::wstring& wide, UINT codePage, std::string& out)
		{
			if (wide.empty())
			{
				out.clear();
				return true;
			}
			// UTF-8 can't report characters it lacks (it has them all); 949 can.
			BOOL usedDefault = FALSE;
			BOOL* check = codePage == CP_UTF8 ? nullptr : &usedDefault;
			DWORD flags = codePage == CP_UTF8 ? 0 : WC_NO_BEST_FIT_CHARS;
			int length = WideCharToMultiByte(codePage, flags, wide.data(), (int)wide.size(), nullptr, 0, nullptr, check);
			if (length <= 0 || usedDefault)
				return false;
			out.resize(length);
			WideCharToMultiByte(codePage, flags, wide.data(), (int)wide.size(), out.data(), length, nullptr, check);
			return !usedDefault;
		}
	}

	bool cp949ToUtf8(const std::string& bytes, std::string& text)
	{
		std::wstring wide;
		return toWide(bytes, 949, wide) && fromWide(wide, CP_UTF8, text);
	}

	bool utf8ToCp949(const std::string& text, std::string& bytes)
	{
		std::wstring wide;
		return toWide(text, CP_UTF8, wide) && fromWide(wide, 949, bytes);
	}
}
