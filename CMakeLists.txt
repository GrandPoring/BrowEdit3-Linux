# BrowEdit 3: CMake build for Linux (and other non-Visual Studio systems).
#
# The Visual Studio project, BrowEdit3.vcxproj, stays the Windows build. This file
# reads its list of source files from it, so both builds compile the same files
# (docs/adr/0006-cmake-reads-the-visual-studio-project.md).
#
#   cmake -B build
#   cmake --build build -j
#   ctest --test-dir build --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(BrowEdit3 LANGUAGES C CXX)

# The editor uses Microsoft C++ extensions that clang supports and GCC doesn't
# (docs/adr/0011-clang-is-the-linux-compiler.md).
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	message(FATAL_ERROR "BrowEdit 3 builds with clang on Linux, not GCC (see docs/adr/0011). "
		"Use a new build folder and: CC=clang CXX=clang++ cmake -B build")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)   # optimized, with line numbers in crash backtraces
endif()

option(BROWEDIT_BUILD_TESTS "Build the tests (browedit_tests)" ON)

# --- The source list, from BrowEdit3.vcxproj ---------------------------------

set(VCXPROJ "${CMAKE_CURRENT_SOURCE_DIR}/BrowEdit3.vcxproj")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VCXPROJ}")
file(READ "${VCXPROJ}" vcxproj_text)
string(REGEX MATCHALL "<ClCompile Include=\"[^\"]+\"" vcxproj_entries "${vcxproj_text}")
set(VCXPROJ_SOURCES "")
foreach(entry IN LISTS vcxproj_entries)
	string(REGEX REPLACE "^<ClCompile Include=\"([^\"]+)\"$" "\\1" path "${entry}")
	string(REPLACE "\\" "/" path "${path}")
	list(APPEND VCXPROJ_SOURCES "${path}")
endforeach()

# Files the Visual Studio project compiles that only make sense on Windows.
set(WINDOWS_ONLY_SOURCES
	lib/glad/src/wgl.c          # the WGL loader; GLFW creates the context elsewhere
)
if(NOT WIN32)
	list(REMOVE_ITEM VCXPROJ_SOURCES ${WINDOWS_ONLY_SOURCES})
	# The platform layer's Windows implementations (docs/adr/0007-platform-layer.md).
	list(FILTER VCXPROJ_SOURCES EXCLUDE REGEX "^browedit/platform/.*_win32\\.cpp$")
endif()

# vcxproj_sources(<out> <prefix>): the project's sources under <prefix>.
function(vcxproj_sources out prefix)
	set(result "")
	foreach(path IN LISTS VCXPROJ_SOURCES)
		string(FIND "${path}" "${prefix}" at)
		if(at EQUAL 0)
			list(APPEND result "${path}")
		endif()
	endforeach()
	if(NOT result)
		message(FATAL_ERROR "BrowEdit3.vcxproj lists no sources under ${prefix}")
	endif()
	set(${out} "${result}" PARENT_SCOPE)
endfunction()

# --- System libraries ---------------------------------------------------------

find_package(OpenGL REQUIRED)
if(WIN32)
	# The Visual Studio project links lib/glfw-3.3.8/lib/glfw3.lib.
	add_library(glfw STATIC IMPORTED)
	set_target_properties(glfw PROPERTIES
		IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/lib/glfw-3.3.8/lib/glfw3.lib"
		INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/lib/glfw-3.3.8/include")
else()
	find_package(glfw3 3.3 REQUIRED)
endif()

# --- Bundled libraries --------------------------------------------------------
# Third-party code: built as it is, warnings off.

# Header-only libraries.
add_library(be_headers INTERFACE)
target_include_directories(be_headers INTERFACE lib/glm lib/magic_enum/include lib/sfl)

function(bundled_library name prefix)
	vcxproj_sources(sources "${prefix}")
	add_library(${name} STATIC ${sources})
	target_compile_options(${name} PRIVATE $<$<C_COMPILER_ID:GNU,Clang>:-w> $<$<CXX_COMPILER_ID:GNU,Clang>:-w>)
endfunction()

if(WIN32)
	bundled_library(be_zlib lib/zlib/)
	target_include_directories(be_zlib PUBLIC lib/zlib)
else()
	# The bundled copy calls Windows-only functions (docs/adr/0010-system-zlib-on-linux.md).
	find_package(ZLIB REQUIRED)
	add_library(be_zlib INTERFACE)
	target_link_libraries(be_zlib INTERFACE ZLIB::ZLIB)
endif()

bundled_library(be_lzma lib/lzma/)
target_include_directories(be_lzma PUBLIC lib/lzma)

bundled_library(be_lua lib/lua/)
target_include_directories(be_lua PUBLIC lib/lua lib/sol)

bundled_library(be_grf lib/grflib/)
target_include_directories(be_grf PUBLIC lib/grflib)
target_compile_definitions(be_grf PUBLIC GRF_STATIC)
if(NOT MSVC)
	# grflib's headers use MSVC's built-in __int64 for 64-bit offsets.
	target_compile_definitions(be_grf PUBLIC "__int64=long long")
	# ...and MSVC's 64-bit seek functions: the POSIX ones, with 64-bit offsets.
	target_compile_definitions(be_grf PRIVATE _FILE_OFFSET_BITS=64 _fseeki64=fseeko _ftelli64=ftello)
	# grflib marks shared helpers 'inline' for GCC-like compilers; with C99 rules that
	# emits no linkable symbol. GNU89 rules do, as MSVC does.
	target_compile_options(be_grf PRIVATE $<$<COMPILE_LANGUAGE:C>:-fgnu89-inline>)
endif()
target_link_libraries(be_grf PUBLIC be_zlib be_lzma)

bundled_library(be_stb lib/sfl/stb/)
target_include_directories(be_stb PUBLIC lib/sfl lib/sfl/stb)

bundled_library(be_tinygltf lib/tinygltf/)
target_include_directories(be_tinygltf PUBLIC lib/tinygltf)
target_link_libraries(be_tinygltf PUBLIC be_stb)

# imgui's core needs nothing; its backends need GLFW and OpenGL.
vcxproj_sources(imgui_sources lib/imgui/)
set(imgui_core "")
set(imgui_backends "")
foreach(path IN LISTS imgui_sources)
	if(path MATCHES "/backends/")
		list(APPEND imgui_backends "${path}")
	else()
		list(APPEND imgui_core "${path}")
	endif()
endforeach()
add_library(be_imgui STATIC ${imgui_core})
target_include_directories(be_imgui PUBLIC lib/imgui)
target_compile_options(be_imgui PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-w>)
add_library(be_imgui_backends STATIC ${imgui_backends})
target_link_libraries(be_imgui_backends PUBLIC be_imgui glfw OpenGL::GL)
target_compile_options(be_imgui_backends PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-w>)

bundled_library(be_imguizmo lib/imGuIZMO.quat/)
target_include_directories(be_imguizmo PUBLIC lib/imGuIZMO.quat/imGuIZMO.quat)
target_link_libraries(be_imguizmo PUBLIC be_imgui be_headers)

bundled_library(be_glad lib/glad/)
target_include_directories(be_glad PUBLIC lib/glad/include)
target_link_libraries(be_glad PUBLIC OpenGL::GL ${CMAKE_DL_LIBS})

# --- The editor ---------------------------------------------------------------

# Include paths and libraries every editor file needs (the .vcxproj's settings).
add_library(browedit_settings INTERFACE)
target_include_directories(browedit_settings INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(browedit_settings INTERFACE
	be_imgui_backends be_imguizmo be_glad be_grf be_lzma be_lua be_tinygltf be_stb be_headers
	glfw OpenGL::GL)
if(WIN32)
	target_compile_definitions(browedit_settings INTERFACE WIN32_LEAN_AND_MEAN VC_EXTRALEAN NOMINMAX _CONSOLE)
	target_include_directories(browedit_settings INTERFACE lib/bugtrap)
endif()

vcxproj_sources(editor_sources browedit/)

# The platform layer's Linux side: the *_linux.cpp files, which the Visual Studio
# project doesn't list (docs/adr/0007-platform-layer.md).
if(NOT WIN32)
	file(GLOB platform_sources CONFIGURE_DEPENDS browedit/platform/*_linux.cpp)
	find_package(Threads REQUIRED)
	add_library(browedit_platform STATIC ${platform_sources})
	target_include_directories(browedit_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
	target_include_directories(browedit_platform PRIVATE lib/portable-file-dialogs lib/miniaudio)
	target_link_libraries(browedit_platform PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
	target_link_libraries(browedit_settings INTERFACE browedit_platform)
endif()

# The editor's code, compiled once for the executable and the tests (they test loading
# and saving maps with it): everything but main.cpp (docs/adr/0017-editor-library.md).
# An object library, so every file is linked in, as in the executable before.
list(REMOVE_ITEM editor_sources browedit/main.cpp)
add_library(browedit_editor OBJECT ${editor_sources})
target_link_libraries(browedit_editor PUBLIC browedit_settings)

# The editor itself. The executable lands in the build folder; BrowEdit 3 still expects to
# run from a folder that holds its data/ (docs/LinuxPort.md, Phase 4).
add_executable(browedit3 browedit/main.cpp)
target_link_libraries(browedit3 PRIVATE browedit_editor)

# ragfx-host.exe: runs RagEffects.dll under Wine for effect previews on Linux
# (docs/adr/0020-rageffects-under-wine.md). Built when MinGW-w64 is installed; the editor
# finds it next to itself.
if(NOT WIN32)
	find_program(MINGW_CXX x86_64-w64-mingw32-g++)
	if(MINGW_CXX)
		add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/ragfx-host.exe"
			COMMAND "${MINGW_CXX}" -O2 -std=c++17 -Wall -Wextra -static
				-o "${CMAKE_BINARY_DIR}/ragfx-host.exe" "${CMAKE_CURRENT_SOURCE_DIR}/tools/ragfx-host/host.cpp"
			DEPENDS tools/ragfx-host/host.cpp browedit/platform/RagfxProtocol.h
			COMMENT "Building ragfx-host.exe with MinGW-w64")
		add_custom_target(ragfx_host ALL DEPENDS "${CMAKE_BINARY_DIR}/ragfx-host.exe")
	else()
		message(STATUS "MinGW-w64 (x86_64-w64-mingw32-g++) not found: ragfx-host.exe isn't built, so no effect previews under Wine")
	endif()
endif()

# effects-capture: what RagEffects.dll draws for one effect, as JSON, through ragfx-host.exe
# under Wine; the yardstick for the editor's own map effects (docs/adr/0021). Dev tool only.
if(NOT WIN32)
	add_executable(browedit_effects_capture EXCLUDE_FROM_ALL tools/effects-capture/capture.cpp)
	target_link_libraries(browedit_effects_capture PRIVATE browedit_editor)
endif()

# --- Tests ----------------------------------------------------------------------

if(BROWEDIT_BUILD_TESTS)
	enable_testing()
	add_executable(browedit_tests
		tests/test_main.cpp
		tests/test_libraries.cpp
		tests/test_util.cpp
		tests/test_sources.cpp
		tests/test_mapfiles.cpp
		tests/test_text.cpp
		tests/test_remote.cpp
		tests/test_cinematic.cpp
		tests/test_mapresize.cpp
		tests/test_modelimport.cpp
		tests/test_sprite.cpp
		tests/test_native_effects.cpp
		tests/test_luabytecode.cpp
		tests/test_rsweffects.cpp)
	target_include_directories(browedit_tests PRIVATE lib/doctest)
	# The editor's code, for the map loading and saving tests (docs/adr/0017-editor-library.md).
	target_link_libraries(browedit_tests PRIVATE browedit_editor)
	if(NOT WIN32)
		# Tests the Linux side of the platform layer (fork, pipes, dlopen).
		target_sources(browedit_tests PRIVATE tests/test_platform.cpp tests/test_paths.cpp tests/test_ragfx.cpp)
	endif()
	target_compile_definitions(browedit_tests PRIVATE
		BROWEDIT_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
		BROWEDIT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
		BROWEDIT_BINARY_DIR="${CMAKE_BINARY_DIR}")
	target_compile_options(browedit_tests PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
	add_test(NAME browedit_tests COMMAND browedit_tests)
endif()
