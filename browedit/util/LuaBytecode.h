#pragma once
// Compiled Lua 5.1 data files (the game's .lub effect scripts) read without running them:
// the few instructions a file of table constructors uses (load constant, new table, set
// field, set list, set global, move) are followed on a small register machine, and the
// globals they set come back as Lua source, which the editor's Lua 5.2 loads as before.
// Anything else (a call, a function, arithmetic, a jump) refuses the whole file.
// docs/Roadmap.md, M18.
#include <cstdint>
#include <string>
#include <vector>

namespace util
{
	// Lua source assigning the file's globals, in the order it sets them; false (and error
	// set) if it isn't Lua 5.1 bytecode or does more than build tables.
	bool luaBytecodeToSource(const std::vector<uint8_t>& bytecode, std::string& source, std::string& error);
}
