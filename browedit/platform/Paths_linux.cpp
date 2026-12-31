#include "Paths.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <iconv.h>

namespace fs = std::filesystem;

namespace platform
{
	namespace
	{
		bool isAscii(const std::string& s)
		{
			return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
		}

		// Converts with iconv; false if any of it can't be converted.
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

		bool isUtf8(const std::string& s)
		{
			std::string ignored;
			return convert(s, "UTF-8", "UTF-8", ignored);
		}

		// A name from the editor: CP949, unless it's valid UTF-8 already (from a dialog, or
		// typed in). Korean CP949 text is almost never valid UTF-8.
		std::string cp949ToUtf8(const std::string& name)
		{
			std::string utf8;
			if (isAscii(name) || isUtf8(name) || !convert(name, "CP949", "UTF-8", utf8))
				return name;
			return utf8;
		}

		bool asciiIEquals(const std::string& a, const std::string& b)
		{
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y)
			{
				auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
				return lower(x) == lower(y);
			});
		}

		// Folder listings, re-read when the folder's modification time changes.
		struct Listing
		{
			fs::file_time_type modified;
			std::vector<std::string> names;
		};
		std::mutex cacheMutex;
		std::unordered_map<std::string, Listing> cache;

		// The entry in folder that matches name (ignoring case, or as CP949), or "".
		std::string findInFolder(const std::string& folder, const std::string& name)
		{
			std::error_code ec;
			fs::path dir = fs::absolute(folder.empty() ? fs::path(".") : fs::path(folder), ec);
			if (ec)
				return "";
			auto modified = fs::last_write_time(dir, ec);
			if (ec)
				return "";

			std::lock_guard<std::mutex> lock(cacheMutex);
			auto& listing = cache[dir.string()];
			if (listing.names.empty() || listing.modified != modified)
			{
				listing.modified = modified;
				listing.names.clear();
				for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
					listing.names.push_back(it->path().filename().string());
			}
			const std::string utf8 = cp949ToUtf8(name);
			for (const auto& candidate : { name, utf8 })
			{
				for (const auto& entry : listing.names)
					if (entry == candidate)
						return entry;
				for (const auto& entry : listing.names)
					if (asciiIEquals(entry, candidate))
						return entry;
			}
			return "";
		}
	}

	std::string diskPath(const std::string& path)
	{
		if (path.empty())
			return path;
		std::string p = path;
		std::replace(p.begin(), p.end(), '\\', '/');

		std::error_code ec;
		if (fs::exists(p, ec))
			return p;

		// Resolve one part at a time.
		std::string result = p[0] == '/' ? "/" : "";
		bool missing = false;   // once a part is missing, the rest can't exist either
		size_t start = 0;
		while (start < p.size())
		{
			size_t end = p.find('/', start);
			if (end == std::string::npos)
				end = p.size();
			std::string part = p.substr(start, end - start);
			start = end + 1;
			if (part.empty())
				continue;
			if (!result.empty() && result.back() != '/')
				result += '/';
			if (part == "." || part == "..")
			{
				result += part;
				continue;
			}
			if (!missing && !fs::exists(result + part, ec))
			{
				std::string found = findInFolder(result, part);
				if (!found.empty())
				{
					result += found;
					continue;
				}
				missing = true;
			}
			result += missing ? cp949ToUtf8(part) : part;
		}
		if (p.back() == '/' && (result.empty() || result.back() != '/'))
			result += '/';
		return result;
	}

	std::string internalPath(const std::string& path)
	{
		std::string p = path;
		std::replace(p.begin(), p.end(), '/', '\\');
		std::string cp949;
		if (!isAscii(p) && convert(p, "UTF-8", "CP949", cp949))
			return cp949;
		return p;
	}

	std::string existingFile(const std::string& path)
	{
		if (path.empty())
			return "";
		std::filesystem::path disk = diskPath(path);
		if (disk.is_relative())
			disk = std::filesystem::current_path() / disk;
		std::error_code error;
		if (!std::filesystem::is_regular_file(disk, error))
			return "";
		return internalPath(disk.string());
	}

	std::string environment(const char* name)
	{
		const char* value = std::getenv(name);
		return value ? value : "";
	}
}
