#include "LuaBytecode.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <variant>

namespace util
{
	namespace
	{
		struct Table;
		// nil, boolean, number, string, table
		using Value = std::variant<std::monostate, bool, double, std::string, std::shared_ptr<Table>>;

		struct Table
		{
			std::vector<std::pair<Value, Value>> entries;   // insertion order, as the file builds it

			void set(const Value& key, const Value& value)
			{
				for (auto& e : entries)
					if (e.first == key)
					{
						e.second = value;
						return;
					}
				entries.emplace_back(key, value);
			}
		};

		struct Reader
		{
			const std::vector<uint8_t>& data;
			size_t at = 0;
			int sizeT = 4;
			bool ok = true;

			bool has(size_t n) { if (at + n > data.size()) ok = false; return ok; }
			uint8_t byte() { return has(1) ? data[at++] : 0; }
			template<class T> T get() { T v{}; if (has(sizeof(T))) { std::memcpy(&v, &data[at], sizeof(T)); at += sizeof(T); } return v; }
			uint64_t size() { return sizeT == 8 ? get<uint64_t>() : get<uint32_t>(); }
			std::string string()
			{
				uint64_t n = size();
				if (n == 0 || !has(n))
					return std::string();
				std::string s(reinterpret_cast<const char*>(&data[at]), size_t(n - 1));   // without the closing NUL
				at += n;
				return s;
			}
		};

		struct Function
		{
			std::vector<uint32_t> code;
			std::vector<Value> constants;
			int protos = 0;
		};

		bool readFunction(Reader& r, Function& f, std::string& error, int depth = 0)
		{
			if (depth > 50)
			{
				error = "functions nested too deep";
				return false;
			}
			r.string();          // source name
			r.get<int32_t>();    // line defined
			r.get<int32_t>();    // last line defined
			r.byte(); r.byte(); r.byte(); r.byte();   // upvalues, parameters, vararg, stack size
			int32_t n = r.get<int32_t>();
			if (!r.ok || n < 0 || !r.has(size_t(n) * 4))
			{
				error = "bad code size";
				return false;
			}
			f.code.resize(n);
			for (auto& i : f.code)
				i = r.get<uint32_t>();
			n = r.get<int32_t>();
			if (n < 0 || n > 10000000)
			{
				error = "bad constant count";
				return false;
			}
			for (int32_t i = 0; i < n && r.ok; i++)
			{
				switch (r.byte())
				{
				case 0: f.constants.emplace_back(std::monostate{}); break;
				case 1: f.constants.emplace_back(r.byte() != 0); break;
				case 3: f.constants.emplace_back(r.get<double>()); break;
				case 4: f.constants.emplace_back(r.string()); break;
				default:
					error = "unknown constant type";
					return false;
				}
			}
			f.protos = r.get<int32_t>();
			for (int32_t i = 0; i < f.protos && r.ok; i++)
			{
				Function inner;
				if (!readFunction(r, inner, error, depth + 1))
					return false;
			}
			// Debug information: line numbers, locals, upvalue names.
			n = r.get<int32_t>();
			if (n > 0)
				r.has(size_t(n) * 4) ? void(r.at += size_t(n) * 4) : void();
			n = r.get<int32_t>();
			for (int32_t i = 0; i < n && r.ok; i++)
			{
				r.string();
				r.get<int32_t>();
				r.get<int32_t>();
			}
			n = r.get<int32_t>();
			for (int32_t i = 0; i < n && r.ok; i++)
				r.string();
			if (!r.ok)
				error = "the file is cut off";
			return r.ok;
		}

		void writeString(std::string& out, const std::string& s)
		{
			out += '"';
			for (unsigned char c : s)
			{
				if (c == '"' || c == '\\')
				{
					out += '\\';
					out += char(c);
				}
				else if (c < 32 || c == 127)
				{
					char b[8];
					std::snprintf(b, sizeof(b), "\\%03d", c);
					out += b;
				}
				else
					out += char(c);   // Korean (CP949) bytes pass through as they are
			}
			out += '"';
		}

		bool writeValue(std::string& out, const Value& v, int depth)
		{
			if (depth > 100)
				return false;
			if (std::holds_alternative<std::monostate>(v))
				out += "nil";
			else if (auto b = std::get_if<bool>(&v))
				out += *b ? "true" : "false";
			else if (auto d = std::get_if<double>(&v))
			{
				char b[40];
				if (std::isfinite(*d) && *d == std::floor(*d) && std::abs(*d) < 1e15)
					std::snprintf(b, sizeof(b), "%.0f", *d);
				else if (std::isnan(*d))
					std::snprintf(b, sizeof(b), "(0/0)");
				else if (std::isinf(*d))
					std::snprintf(b, sizeof(b), *d > 0 ? "math.huge" : "-math.huge");
				else
					std::snprintf(b, sizeof(b), "%.17g", *d);
				out += b;
			}
			else if (auto s = std::get_if<std::string>(&v))
				writeString(out, *s);
			else if (auto t = std::get_if<std::shared_ptr<Table>>(&v))
			{
				out += "{";
				bool first = true;
				for (auto& [key, value] : (*t)->entries)
				{
					if (std::holds_alternative<std::monostate>(value))
						continue;
					if (!first)
						out += ", ";
					first = false;
					out += "[";
					if (!writeValue(out, key, depth + 1))
						return false;
					out += "] = ";
					if (!writeValue(out, value, depth + 1))
						return false;
				}
				out += "}";
			}
			return true;
		}

		const char* opName(int op)
		{
			static const char* names[] = { "MOVE", "LOADK", "LOADBOOL", "LOADNIL", "GETUPVAL", "GETGLOBAL", "GETTABLE", "SETGLOBAL",
				"SETUPVAL", "SETTABLE", "NEWTABLE", "SELF", "ADD", "SUB", "MUL", "DIV", "MOD", "POW", "UNM", "NOT", "LEN", "CONCAT",
				"JMP", "EQ", "LT", "LE", "TEST", "TESTSET", "CALL", "TAILCALL", "RETURN", "FORLOOP", "FORPREP", "TFORLOOP", "SETLIST",
				"CLOSE", "CLOSURE", "VARARG" };
			return op >= 0 && op < int(sizeof(names) / sizeof(names[0])) ? names[op] : "?";
		}
	}

	bool luaBytecodeToSource(const std::vector<uint8_t>& bytecode, std::string& source, std::string& error)
	{
		Reader r{ bytecode };
		if (bytecode.size() < 12 || std::memcmp(bytecode.data(), "\x1bLua", 4) != 0)
		{
			error = "not Lua bytecode";
			return false;
		}
		if (bytecode[4] != 0x51 || bytecode[5] != 0)
		{
			error = "not Lua 5.1 bytecode";
			return false;
		}
		if (bytecode[6] != 1 || bytecode[7] != 4 || (bytecode[8] != 4 && bytecode[8] != 8) || bytecode[9] != 4 || bytecode[10] != 8 || bytecode[11] != 0)
		{
			error = "Lua 5.1 bytecode for another machine (endianness or sizes)";
			return false;
		}
		r.sizeT = bytecode[8];
		r.at = 12;
		Function main;
		if (!readFunction(r, main, error))
			return false;

		std::vector<Value> registers(256);
		std::map<std::string, Value> globals;
		std::vector<std::string> order;   // globals in the order they're first set
		auto rk = [&](int x) -> Value {
			if (x & 0x100)
			{
				int k = x & 0xFF;
				return k < int(main.constants.size()) ? main.constants[k] : Value{};
			}
			return registers[x & 0xFF];
		};
		auto constantString = [&](int k, std::string& name) {
			if (k < 0 || k >= int(main.constants.size()) || !std::holds_alternative<std::string>(main.constants[k]))
				return false;
			name = std::get<std::string>(main.constants[k]);
			return true;
		};

		for (size_t pc = 0; pc < main.code.size(); pc++)
		{
			uint32_t i = main.code[pc];
			int op = i & 0x3F, a = (i >> 6) & 0xFF, c = (i >> 14) & 0x1FF, b = (i >> 23) & 0x1FF, bx = (i >> 14) & 0x3FFFF;
			switch (op)
			{
			case 0:   // MOVE
				registers[a] = registers[b & 0xFF];
				break;
			case 1:   // LOADK
				if (bx >= int(main.constants.size()))
				{
					error = "bad constant index";
					return false;
				}
				registers[a] = main.constants[bx];
				break;
			case 2:   // LOADBOOL
				registers[a] = b != 0;
				if (c != 0)
				{
					error = "a conditional jump: not a data file";
					return false;
				}
				break;
			case 3:   // LOADNIL
				for (int k = a; k <= (b & 0xFF); k++)
					registers[k] = std::monostate{};
				break;
			case 5: { // GETGLOBAL
				std::string name;
				if (!constantString(bx, name))
				{
					error = "bad global name";
					return false;
				}
				auto it = globals.find(name);
				registers[a] = it == globals.end() ? Value{} : it->second;
				break;
			}
			case 7: { // SETGLOBAL
				std::string name;
				if (!constantString(bx, name))
				{
					error = "bad global name";
					return false;
				}
				if (!globals.count(name))
					order.push_back(name);
				globals[name] = registers[a];
				break;
			}
			case 9: { // SETTABLE
				auto t = std::get_if<std::shared_ptr<Table>>(&registers[a]);
				if (!t)
				{
					error = "setting a field of something that isn't a table";
					return false;
				}
				Value key = rk(b);
				if (std::holds_alternative<std::monostate>(key))
				{
					error = "a nil key";
					return false;
				}
				(*t)->set(key, rk(c));
				break;
			}
			case 10:  // NEWTABLE
				registers[a] = std::make_shared<Table>();
				break;
			case 30:  // RETURN
				pc = main.code.size();
				break;
			case 34: { // SETLIST
				auto t = std::get_if<std::shared_ptr<Table>>(&registers[a]);
				if (!t || b == 0)
				{
					error = "a list into something that isn't a table, or of unknown length";
					return false;
				}
				int block = c;
				if (block == 0)
				{
					if (++pc >= main.code.size())
					{
						error = "the file is cut off";
						return false;
					}
					block = int(main.code[pc]);
				}
				for (int k = 1; k <= b && a + k < 256; k++)
					(*t)->set(double((block - 1) * 50 + k), registers[a + k]);
				break;
			}
			default:
				error = std::string("instruction ") + opName(op) + " isn't data: not read";
				return false;
			}
		}

		source.clear();
		for (const auto& name : order)
		{
			bool identifier = !name.empty() && !std::isdigit((unsigned char)name[0]);
			for (unsigned char ch : name)
				identifier = identifier && (std::isalnum(ch) || ch == '_');
			if (identifier)
				source += name;
			else
			{
				source += "_G[";
				writeString(source, name);
				source += "]";
			}
			source += " = ";
			if (!writeValue(source, globals[name], 0))
			{
				error = "tables nested too deep";
				return false;
			}
			source += "\n";
		}
		return true;
	}
}
