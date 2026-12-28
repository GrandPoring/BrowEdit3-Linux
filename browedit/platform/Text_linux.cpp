#include "Text.h"

#include <iconv.h>

namespace platform
{
	namespace
	{
		bool convert(const std::string& in, const char* from, const char* to, std::string& out)
		{
			iconv_t cd = iconv_open(to, from);
			if (cd == reinterpret_cast<iconv_t>(-1))
				return false;
			out.assign(in.size() * 4 + 4, '\0');
			char* inPtr = const_cast<char*>(in.data());
			size_t inLeft = in.size();
			char* outPtr = out.data();
			size_t outLeft = out.size();
			size_t result = iconv(cd, &inPtr, &inLeft, &outPtr, &outLeft);
			iconv_close(cd);
			if (result == static_cast<size_t>(-1) || inLeft != 0)
				return false;
			out.resize(out.size() - outLeft);
			return true;
		}
	}

	bool cp949ToUtf8(const std::string& bytes, std::string& text)
	{
		return convert(bytes, "CP949", "UTF-8", text);
	}

	bool utf8ToCp949(const std::string& text, std::string& bytes)
	{
		return convert(text, "UTF-8", "CP949", bytes);
	}
}
