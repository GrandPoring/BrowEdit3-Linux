// browedit/platform: the parts that can be tested without a desktop, a sound device or a user.
// Dialogs, opening files and URLs, and hearing sounds are on the manual checklist (docs/LinuxPort.md).
#include <doctest.h>

#include <browedit/platform/Dialogs.h>
#include <browedit/platform/Library.h>
#include <browedit/platform/Process.h>
#include <browedit/platform/Sound.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

TEST_CASE("filterToList turns a Win32 filter into description/pattern pairs")
{
	const char* filter = "All Map Files\0*.rsw;*.gnd\0Gat files\0*.gat\0";
	auto list = platform::filterToList(filter);
	REQUIRE(list.size() == 4);
	CHECK(list[0] == "All Map Files");
	CHECK(list[1] == "*.rsw *.gnd");
	CHECK(list[2] == "Gat files");
	CHECK(list[3] == "*.gat");

	CHECK(platform::filterToList(nullptr).empty());
	CHECK(platform::filterToList("").empty());
}

TEST_CASE("filterToList puts the second filter first, as the Win32 dialogs select it")
{
	// The Win32 code sets nFilterIndex = 2, so "GRF files" is what the user sees first.
	auto list = platform::filterToList("All\0*.*\0GRF files\0*.grf\0", 2);
	REQUIRE(list.size() == 4);
	CHECK(list[0] == "GRF files");
	CHECK(list[1] == "*.grf");
	CHECK(list[2] == "All");
	// "*.*" means every file on Windows; on Linux it would skip files without a dot.
	CHECK(list[3] == "*");

	// With only one filter, there's nothing to move.
	CHECK(platform::filterToList("Rsw\0*.rsw\0", 2) == std::vector<std::string>{ "Rsw", "*.rsw" });
}

TEST_CASE("runAndWait returns the program's exit code")
{
	CHECK(platform::runAndWait("true") == 0);
	CHECK(platform::runAndWait("exit 3") == 3);
	CHECK(platform::runAndWait("a-program-that-does-not-exist-browedit") != 0);
}

TEST_CASE("PipedProcess writes to a program and reads what it prints")
{
	std::string output;
	platform::PipedProcess cat;
	REQUIRE(cat.start("cat", [&](const char* data, size_t size) { output.append(data, size); }));
	CHECK(cat.write("hello ", 6));
	CHECK(cat.write("pipe", 4));
	CHECK(cat.finish() == 0);
	CHECK(output == "hello pipe");
}

TEST_CASE("PipedProcess also passes on what the program prints to stderr")
{
	std::string output;
	platform::PipedProcess p;
	REQUIRE(p.start("echo oops >&2; exit 2", [&](const char* data, size_t size) { output.append(data, size); }));
	CHECK(p.finish() == 2);
	CHECK(output == "oops\n");
}

TEST_CASE("Library loads a shared library and finds a function")
{
	platform::Library libm;
	REQUIRE_MESSAGE(libm.open("libm.so.6"), libm.error());
	auto cosine = reinterpret_cast<double (*)(double)>(libm.symbol("cos"));
	REQUIRE(cosine != nullptr);
	CHECK((*cosine)(0.0) == 1.0);
	CHECK(libm.symbol("not_a_symbol_in_libm") == nullptr);
}

TEST_CASE("Library::get fills in a function pointer, or nullptr if it's missing")
{
	platform::Library libm;
	REQUIRE_MESSAGE(libm.open("libm.so.6"), libm.error());
	double (*sine)(double) = nullptr;
	CHECK(libm.get("sin", sine));
	REQUIRE(sine != nullptr);
	CHECK((*sine)(0.0) == 0.0);

	int (*missing)(int) = reinterpret_cast<int (*)(int)>(&libm);   // anything but nullptr
	CHECK_FALSE(libm.get("not_a_symbol_in_libm", missing));
	CHECK(missing == nullptr);
}

TEST_CASE("Library reports a library it can't load")
{
	platform::Library missing;
	CHECK_FALSE(missing.open("libRagEffects-does-not-exist.so"));
	CHECK_FALSE(missing.isOpen());
	CHECK_FALSE(missing.error().empty());
	CHECK(missing.symbol("anything") == nullptr);
}

// A minimal 16-bit mono PCM .wav file with the given number of silent samples.
static std::vector<uint8_t> silentWav(uint32_t samples)
{
	const uint32_t rate = 22050, dataSize = samples * 2;
	std::vector<uint8_t> wav(44 + dataSize, 0);
	auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&wav[at], &v, 4); };
	auto put16 = [&](size_t at, uint16_t v) { std::memcpy(&wav[at], &v, 2); };
	std::memcpy(&wav[0], "RIFF", 4); put32(4, 36 + dataSize);
	std::memcpy(&wav[8], "WAVEfmt ", 8); put32(16, 16);
	put16(20, 1); put16(22, 1); put32(24, rate); put32(28, rate * 2); put16(32, 2); put16(34, 16);
	std::memcpy(&wav[36], "data", 4); put32(40, dataSize);
	return wav;
}

TEST_CASE("canDecodeSound accepts a .wav and rejects other data")
{
	auto wav = silentWav(100);
	CHECK(platform::canDecodeSound(wav.data(), wav.size()));
	const char junk[] = "this is not a sound file at all";
	CHECK_FALSE(platform::canDecodeSound(junk, sizeof(junk)));
	CHECK_FALSE(platform::canDecodeSound(nullptr, 0));
}

TEST_CASE("playSound refuses data it can't decode")
{
	const char junk[] = "not a sound";
	CHECK_FALSE(platform::playSound(junk, sizeof(junk)));
}

#include <browedit/platform/CrashHandler.h>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

TEST_CASE("the crash handler prints a backtrace and the crash still happens")
{
	int out[2];
	REQUIRE(pipe(out) == 0);
	pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0)
	{
		dup2(out[1], STDERR_FILENO);
		platform::installCrashHandler("V3.test");
		std::raise(SIGSEGV);
		_exit(0);   // not reached
	}
	close(out[1]);
	std::string printed;
	char buf[4096];
	ssize_t n;
	while ((n = read(out[0], buf, sizeof(buf))) > 0)
		printed.append(buf, static_cast<size_t>(n));
	close(out[0]);
	int status = 0;
	waitpid(child, &status, 0);

	CHECK(WIFSIGNALED(status));
	CHECK(WTERMSIG(status) == SIGSEGV);
	CHECK(printed.find("BrowEdit V3.test crashed: Segmentation fault") != std::string::npos);
	CHECK(printed.find("Backtrace:") != std::string::npos);
}
