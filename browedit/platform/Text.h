#pragma once
// Converting between CP949, the game's encoding for names, and UTF-8, the screen's
// (docs/adr/0018-korean-text.md).
#include <string>

namespace platform
{
	// bytes as CP949, turned into UTF-8. false if bytes aren't valid CP949.
	bool cp949ToUtf8(const std::string& bytes, std::string& text);
	// UTF-8 text turned into CP949. false if it isn't valid UTF-8, or a character has no
	// CP949 form.
	bool utf8ToCp949(const std::string& text, std::string& bytes);
}
