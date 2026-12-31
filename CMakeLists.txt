cmake_minimum_required(VERSION 3.28)
project(openciv4 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Keep symbols in optimised builds: crash traces from the game core need them.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo,Release>:ProgramDatabase>")
if(MSVC)
	add_link_options($<$<CONFIG:Release>:/DEBUG:FULL> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT EMSCRIPTEN)
	message(FATAL_ERROR "openciv4 is 64-bit only")
endif()

if(EMSCRIPTEN)
	# WebAssembly: threads (TurnWorker, Net) and wasm's own exceptions everywhere; the game core is linked in statically.
	add_compile_options(-pthread -fwasm-exceptions)
	add_link_options(-pthread -fwasm-exceptions)
	add_compile_definitions(_XM_NO_INTRINSICS_)
	option(OC4_SIDE_CORE "WebAssembly: also oc4core_dyn, whose game core is a file of its own, loaded at start (trial)" OFF)
	if(OC4_SIDE_CORE)
		add_compile_options(-fPIC)
	endif()
	set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE) # (Emscripten would build SHARED ones with some versions of CMake)
endif()

# Whole-program optimisation: the game core spends much of a turn in small accessors
# defined in other translation units, which only link-time code generation can inline.
option(OC4_LTO "Link-time code generation for optimised builds" ON)
if(OC4_LTO)
	include(CheckIPOSupported)
	check_ipo_supported(RESULT OC4_IPO_SUPPORTED LANGUAGES C CXX)
	if(OC4_IPO_SUPPORTED)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
		set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
	endif()
endif()

# Settings for openciv4's own code; the game core (Firaxis SDK) has its own in gamecore/.
add_library(oc4_options INTERFACE)
if(MSVC)
	target_compile_options(oc4_options INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus /Zc:preprocessor /MP)
	target_compile_definitions(oc4_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
elseif(NOT APPLE AND NOT EMSCRIPTEN)
	# Linux on ARM has a plain char without a sign, and the SDK's headers keep enums with -1 for none in one (CvPlot::m_eOwner): as the game core.
	target_compile_options(oc4_options INTERFACE -fsigned-char)
endif()

if(NOT WIN32)
	# The small part of Win32 the engine's tools and the renderer use, and the wmain entry point.
	add_library(oc4_posix STATIC gamecore/compat/posix/oc4_posix.cpp src/posix/oc4_wmain.cpp)
	target_include_directories(oc4_posix PUBLIC gamecore/compat/posix)
	target_compile_features(oc4_posix PUBLIC cxx_std_20)
	target_link_libraries(oc4_posix PUBLIC ${CMAKE_DL_LIBS})
	target_link_libraries(oc4_options INTERFACE oc4_posix)
	set(OC4_DIRECTXMATH_DIR "${PROJECT_SOURCE_DIR}/external/DirectXMath" CACHE PATH "DirectXMath (MIT), part of the Windows SDK on Windows")
	target_include_directories(oc4_options SYSTEM INTERFACE "${OC4_DIRECTXMATH_DIR}/Inc")
endif()

# Visual Studio solution layout
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(OC4_CIV4_DIR "" CACHE PATH "Civilization IV: Beyond the Sword install root (the folder with Assets, Warlords, Beyond the Sword); used for debugger arguments")

# ---------------------------------------------------------------- game core (x64 port of the BtS SDK)
set(OC4_GAMECORE_DIR "${PROJECT_SOURCE_DIR}/gamecore")
include(gamecore/GameCore.cmake)
if(EMSCRIPTEN)
	# Python 2.7 from its sources; its headers staged where the game core's build looks for them.
	add_subdirectory(tools/wasm/python27)
	set(OC4_PYTHON27_DIR "${CMAKE_BINARY_DIR}/python27")
	file(COPY "${OC4_CPYTHON27_SOURCE_DIR}/Include/" "${PROJECT_SOURCE_DIR}/tools/wasm/python27/pyconfig.h" DESTINATION "${OC4_PYTHON27_DIR}/include")
endif()
add_subdirectory(gamecore)
if(EMSCRIPTEN)
	set_property(TARGET oc4_python27 PROPERTY INTERFACE_LINK_LIBRARIES oc4_python27_wasm)
	# Trial: a mod's own game core, linked into a second program (oc4core_mod) in place of the vanilla one.
	set(OC4_LINKED_CORE_DIR "" CACHE PATH "WebAssembly: a mod's game core sources (x64 port), linked into oc4core_mod")
	set(OC4_LINKED_CORE_DEFINITIONS "" CACHE STRING "Its preprocessor definitions, ;-separated")
	if(OC4_LINKED_CORE_DIR)
		oc4_add_game_core(CvGameCoreDLL_linked SOURCE_DIR "${OC4_LINKED_CORE_DIR}" EXCLUDE CvTextScreens.cpp
			DEFINITIONS ${OC4_LINKED_CORE_DEFINITIONS} OUTPUT_DIR "${CMAKE_BINARY_DIR}/linked-core")
	endif()
	# Another mod's, for a third program (AdvCiv's beside BULL's).
	set(OC4_LINKED_CORE2_DIR "" CACHE PATH "WebAssembly: a second mod's game core sources, linked into openciv4_mod2")
	if(OC4_LINKED_CORE2_DIR)
		oc4_add_game_core(CvGameCoreDLL_linked2 SOURCE_DIR "${OC4_LINKED_CORE2_DIR}" EXCLUDE CvTextScreens.cpp
			OUTPUT_DIR "${CMAKE_BINARY_DIR}/linked-core2")
	endif()
endif()

# Mod game cores ported to x64, built when their sources are there (they are not part of this
# repository). Each lands in build/<preset>/mods/<name>, for the mod's Assets folder.
set(OC4_AND2_SOURCE_DIR "${PROJECT_SOURCE_DIR}/mods/and2/CvGameCoreDLL" CACHE PATH "Rise of Mankind: A New Dawn 2 game core sources, ported to x64")
if(EXISTS "${OC4_AND2_SOURCE_DIR}/CvGameCoreDLL.h")
	oc4_add_game_core(CvGameCoreDLL_and2 SOURCE_DIR "${OC4_AND2_SOURCE_DIR}" EXCLUDE CvTextScreens.cpp
		DEFINITIONS _MOD_SENTRY _MOD_FRACTRADE _MOD_GOVWORKERS QC_MASTERY_VICTORY LOG_AI _MOD_GWARM _MOD_SHAM_SPOILER C2C_BUILD USE_RAPID_XML
		DEF_FILE "${OC4_AND2_SOURCE_DIR}/CvGameCoreDLL64.def"
		OUTPUT_DIR "${CMAKE_BINARY_DIR}/mods/and2")
endif()
set(OC4_COM_SOURCE_DIR "${PROJECT_SOURCE_DIR}/external/mods/com-port" CACHE PATH "Chronicles of Mankind game core sources, ported to x64")
if(EXISTS "${OC4_COM_SOURCE_DIR}/CvGameCoreDLL.h")
	# CoM's interface modes have no GO_TO_SENTRY: AND2's flags without _MOD_SENTRY
	oc4_add_game_core(CvGameCoreDLL_com SOURCE_DIR "${OC4_COM_SOURCE_DIR}" EXCLUDE CvTextScreens.cpp
		DEFINITIONS _MOD_FRACTRADE _MOD_GOVWORKERS QC_MASTERY_VICTORY LOG_AI _MOD_GWARM _MOD_SHAM_SPOILER C2C_BUILD USE_RAPID_XML
		DEF_FILE "${OC4_COM_SOURCE_DIR}/CvGameCoreDLL64.def"
		OUTPUT_DIR "${CMAKE_BINARY_DIR}/mods/com")
endif()

# ---------------------------------------------------------------- core
add_library(oc4_core STATIC
	src/core/AssetResolver.cpp
	src/core/BinaryReader.cpp
	src/core/FileUtil.cpp
	src/core/FpkArchive.cpp
)
target_include_directories(oc4_core PUBLIC src)
target_link_libraries(oc4_core PRIVATE oc4_options)

# ---------------------------------------------------------------- nif
add_library(oc4_nif STATIC
	src/nif/KfmFile.cpp
	src/nif/NifFile.cpp
	src/nif/NifBlocks.cpp
)
target_link_libraries(oc4_nif PUBLIC oc4_core PRIVATE oc4_options)

# ---------------------------------------------------------------- gfx / scene
add_library(oc4_gfx STATIC
	src/gfx/DdsImage.cpp
	src/gfx/TgaImage.cpp
)
target_link_libraries(oc4_gfx PUBLIC oc4_core PRIVATE oc4_options)

add_library(oc4_scene STATIC
	src/scene/NifScene.cpp
)
target_link_libraries(oc4_scene PUBLIC oc4_nif PRIVATE oc4_options)

add_library(oc4_anim STATIC
	src/anim/Animation.cpp
)
target_link_libraries(oc4_anim PUBLIC oc4_scene PRIVATE oc4_options)

# Movies (Bink) through FFmpeg's shared libraries (LGPL), delay-loaded: without them beside the
# program, movies are not played.
set(OC4_FFMPEG_DIR "${PROJECT_SOURCE_DIR}/external/ffmpeg-8.1" CACHE PATH "FFmpeg shared build (include, lib, bin) for the movies")
set(OC4_FFMPEG_DLLS avutil-60.dll avcodec-62.dll avformat-62.dll)
add_library(oc4_media STATIC src/media/Movie.cpp)
target_include_directories(oc4_media PUBLIC src)
target_link_libraries(oc4_media PRIVATE oc4_options)
if(NOT WIN32 AND EXISTS "${OC4_FFMPEG_DIR}/include/libavcodec/avcodec.h")
	target_include_directories(oc4_media SYSTEM PRIVATE "${OC4_FFMPEG_DIR}/include")
	target_compile_definitions(oc4_media PRIVATE OC4_HAVE_FFMPEG)
	target_link_directories(oc4_media PUBLIC "${OC4_FFMPEG_DIR}/lib")
	target_link_libraries(oc4_media PUBLIC avutil avcodec avformat swscale swresample)
	set(OC4_FFMPEG_DLLS)
elseif(EXISTS "${OC4_FFMPEG_DIR}/include/libavcodec/avcodec.h")
	target_include_directories(oc4_media SYSTEM PRIVATE "${OC4_FFMPEG_DIR}/include")
	target_compile_definitions(oc4_media PRIVATE OC4_HAVE_FFMPEG)
	# (the build's import libraries are MinGW's, which MSVC cannot delay-load: made again from the .def files)
	foreach(dll IN LISTS OC4_FFMPEG_DLLS)
		get_filename_component(name "${dll}" NAME_WE)
		set(lib "${CMAKE_BINARY_DIR}/ffmpeg/${name}.lib")
		if(NOT EXISTS "${lib}")
			file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/ffmpeg")
			execute_process(COMMAND "${CMAKE_AR}" /nologo /machine:x64 "/def:${OC4_FFMPEG_DIR}/lib/${name}.def" "/name:${dll}" "/out:${lib}"
				COMMAND_ERROR_IS_FATAL ANY)
		endif()
		target_link_libraries(oc4_media PUBLIC "${lib}")
		target_link_options(oc4_media INTERFACE "/DELAYLOAD:${dll}")
	endforeach()
	target_link_libraries(oc4_media PUBLIC delayimp)
	list(APPEND OC4_FFMPEG_DLLS swresample-6.dll) # (avcodec's own)
else()
	message(STATUS "FFmpeg not found (OC4_FFMPEG_DIR): movies will not play")
	set(OC4_FFMPEG_DLLS)
endif()

# Window, input and sound through SDL3, built from its sources and linked statically.
set(OC4_SDL3_DIR "${PROJECT_SOURCE_DIR}/external/SDL3-3.4.18" CACHE PATH "SDL3 source tree")
if(NOT EXISTS "${OC4_SDL3_DIR}/include/SDL3/SDL.h")
	message(FATAL_ERROR "SDL3 not found: set OC4_SDL3_DIR (see README)")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
	set(SDL_GPU_PRIVATE 1) # SDL's GPU API on WebGPU: src/render/webgpu is SDL's private driver
endif()
add_subdirectory("${OC4_SDL3_DIR}" "${CMAKE_BINARY_DIR}/SDL3" EXCLUDE_FROM_ALL)
if(EMSCRIPTEN)
	target_sources(SDL3-static PRIVATE src/render/webgpu/SDL_gpu_webgpu.c)
	target_include_directories(SDL3-static PRIVATE "${OC4_SDL3_DIR}/src")
	set_source_files_properties(src/render/webgpu/SDL_gpu_webgpu.c TARGET_DIRECTORY SDL3-static PROPERTIES COMPILE_OPTIONS --use-port=emdawnwebgpu)
	target_link_options(SDL3-static INTERFACE --use-port=emdawnwebgpu)
endif()

# Glyphs: DirectWrite's on Windows, FreeType's elsewhere (and in its test on Windows).
set(OC4_FREETYPE_DIR "${PROJECT_SOURCE_DIR}/external/freetype-2.13.3" CACHE PATH "FreeType source tree")
if(WIN32)
	option(OC4_FREETYPE "Glyphs through FreeType instead of DirectWrite" OFF)
else()
	set(OC4_FREETYPE ON)
endif()
if(EXISTS "${OC4_FREETYPE_DIR}/include/ft2build.h")
	foreach(dep ZLIB BZIP2 PNG HARFBUZZ BROTLI)
		set(FT_DISABLE_${dep} ON CACHE BOOL "" FORCE)
	endforeach()
	set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
	add_subdirectory("${OC4_FREETYPE_DIR}" "${CMAKE_BINARY_DIR}/freetype" EXCLUDE_FROM_ALL)
elseif(OC4_FREETYPE)
	message(FATAL_ERROR "FreeType not found: set OC4_FREETYPE_DIR (see README)")
endif()

# Rendering of models, the map view and the overlay through SDL's GPU API, shared by nifview and oc4core.
add_library(oc4_render STATIC
	src/render/ButtonArt.cpp
	src/render/Cursor.cpp
	$<IF:$<BOOL:${OC4_FREETYPE}>,src/render/FontFreeType.cpp,src/render/Font.cpp>
	src/render/FontSmoothing.cpp
	src/render/FontVdmx.cpp
	src/render/Input.cpp
	src/render/Leaderhead.cpp
	src/render/ModelView.cpp
	src/render/MapView.cpp
	src/render/MapWindow.cpp
	src/render/Overlay.cpp
	src/render/Particles.cpp
	src/render/PopupPanel.cpp
	src/render/UiLayer.cpp
	src/render/PngWriter.cpp
	src/render/Renderer.cpp
	src/render/TextLayout.cpp
	src/render/Theme.cpp
)
target_link_libraries(oc4_render PUBLIC oc4_anim oc4_gfx oc4_media SDL3::SDL3-static PRIVATE oc4_options)
# SPIR-V versions of the shaders (src/render/SpirvShaders.inc, from tools/shaders/gen_spirv.py): with them,
# OC4_GPU=vulkan draws through SDL's Vulkan backend (MoltenVK on macOS). A start for Linux.
option(OC4_SPIRV_SHADERS "Also build the SPIR-V shaders (OC4_GPU=vulkan selects SDL's Vulkan backend)" OFF)
if(OC4_SPIRV_SHADERS)
	target_compile_definitions(oc4_render PRIVATE OC4_SPIRV_SHADERS)
endif()
if(WIN32)
	target_link_libraries(oc4_render PUBLIC d3dcompiler dwrite windowscodecs ole32)
endif()
if(OC4_FREETYPE)
	target_link_libraries(oc4_render PRIVATE freetype)
endif()

# Sound: the game's WAV and MP3 files (dr_mp3) mixed and played through SDL3.
set(OC4_DR_LIBS_DIR "${PROJECT_SOURCE_DIR}/external/dr_libs" CACHE PATH "dr_libs (dr_mp3.h)")
if(NOT EXISTS "${OC4_DR_LIBS_DIR}/dr_mp3.h")
	message(FATAL_ERROR "dr_mp3.h not found: set OC4_DR_LIBS_DIR (see README)")
endif()
add_library(oc4_audio STATIC
	src/audio/Device.cpp
	src/audio/Media.cpp
	src/audio/Wav.cpp
)
if(EMSCRIPTEN)
	target_sources(oc4_audio PRIVATE src/audio/WebOutput.cpp)
endif()
target_include_directories(oc4_audio PUBLIC src)
target_include_directories(oc4_audio SYSTEM PRIVATE "${OC4_DR_LIBS_DIR}")
target_link_libraries(oc4_audio PUBLIC SDL3::SDL3-static PRIVATE oc4_options)

# ---------------------------------------------------------------- tools
add_executable(nifscan tools/nifscan/main.cpp)
target_link_libraries(nifscan PRIVATE oc4_options oc4_nif)

add_executable(nifdump tools/nifdump/main.cpp)
target_link_libraries(nifdump PRIVATE oc4_options oc4_nif)

add_executable(themedump tools/themedump/main.cpp)
target_link_libraries(themedump PRIVATE oc4_options oc4_render)

add_executable(animscan tools/animscan/main.cpp)
target_link_libraries(animscan PRIVATE oc4_options oc4_anim)

add_executable(soundscan tools/soundscan/main.cpp)
target_link_libraries(soundscan PRIVATE oc4_options oc4_audio)

# ---------------------------------------------------------------- apps
add_executable(nifview apps/nifview/main.cpp)
target_link_libraries(nifview PRIVATE oc4_options oc4_render)
if(EMSCRIPTEN)
	# The browser (tools/wasm/shell.html); OC4_WASM_PRELOAD packs files into it, e.g. "<folder>@/civ4".
	set(OC4_WASM_PRELOAD "" CACHE STRING "Files packed into the browser builds (emcc --preload-file)")
	target_link_options(nifview PRIVATE -sENVIRONMENT=web,worker -sJSPI -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB
		"--shell-file=${PROJECT_SOURCE_DIR}/tools/wasm/shell.html" $<$<BOOL:${OC4_WASM_PRELOAD}>:--preload-file=${OC4_WASM_PRELOAD}>)
	set_target_properties(nifview PROPERTIES SUFFIX ".html")
	set_property(TARGET nifview APPEND PROPERTY LINK_DEPENDS "${PROJECT_SOURCE_DIR}/tools/wasm/shell.html")
endif()

set_target_properties(oc4_core oc4_nif oc4_gfx oc4_scene oc4_anim oc4_media oc4_render oc4_audio PROPERTIES FOLDER "libs")
set_target_properties(nifscan nifdump themedump animscan soundscan PROPERTIES FOLDER "tools")
# ---------------------------------------------------------------- zlib (saves)
set(OC4_ZLIB_DIR "${PROJECT_SOURCE_DIR}/external/zlib-1.3.1" CACHE PATH "zlib source tree (saves are zlib streams)")
if(NOT EXISTS "${OC4_ZLIB_DIR}/zlib.h")
	message(FATAL_ERROR "zlib not found: set OC4_ZLIB_DIR (see README)")
endif()
add_library(oc4_zlib STATIC)
foreach(f adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil)
	target_sources(oc4_zlib PRIVATE "${OC4_ZLIB_DIR}/${f}.c")
endforeach()
target_include_directories(oc4_zlib SYSTEM PUBLIC "${OC4_ZLIB_DIR}")
target_compile_definitions(oc4_zlib PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
if(MSVC)
	target_compile_options(oc4_zlib PRIVATE /W0)
endif()
set_target_properties(oc4_zlib PROPERTIES FOLDER "libs")

# ---------------------------------------------------------------- engine
# (multiplayer: the same rules on both sides, see the script)
file(GLOB OC4_RULES_SOURCES CONFIGURE_DEPENDS gamecore/CvGameCoreDLL/*.cpp gamecore/CvGameCoreDLL/*.h)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/generated/RulesMark.h"
	COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}" "-DOUT=${CMAKE_BINARY_DIR}/generated/RulesMark.h" -P "${PROJECT_SOURCE_DIR}/tools/rules-mark.cmake"
	DEPENDS tools/rules-mark.cmake ${OC4_RULES_SOURCES} apps/oc4core/FAStar.cpp apps/oc4core/GameSession.cpp apps/oc4core/Net.cpp
		apps/oc4core/LostPlayers.h apps/oc4core/OrderCheck.h apps/oc4core/OrderRules.h apps/oc4core/PlayedBefore.h apps/oc4core/SaveFile.cpp apps/oc4core/StatePiece.cpp apps/oc4core/TurnWorker.cpp apps/oc4core/Utility.cpp
	COMMENT "Marking the rules" VERBATIM)
add_executable(oc4core
	"${CMAKE_BINARY_DIR}/generated/RulesMark.h"
	apps/oc4core/main.cpp
	apps/oc4core/Audio.cpp
	apps/oc4core/PackRead.cpp
	apps/oc4core/Sounds.cpp
	apps/oc4core/PlayerView.cpp
	apps/oc4core/Told.cpp
	apps/oc4core/Asked.cpp
	apps/oc4core/StatePiece.cpp
	apps/oc4core/CrashHandler.cpp
	apps/oc4core/DataStream.cpp
	apps/oc4core/Diplomacy.cpp
	apps/oc4core/Net.cpp
	apps/oc4core/PortMap.cpp
	apps/oc4core/TailLink.cpp
	apps/oc4core/EngineClasses.cpp
	apps/oc4core/FAStar.cpp
	apps/oc4core/GameCoreImports.cpp
	apps/oc4core/GameFont.cpp
	apps/oc4core/GameSession.cpp
	apps/oc4core/GreatWall.cpp
	apps/oc4core/Interface.cpp
	apps/oc4core/MapCapture.cpp
	apps/oc4core/Profiler.cpp
	apps/oc4core/PythonHost.cpp
	apps/oc4core/SaveFile.cpp
	apps/oc4core/Screens.cpp
	apps/oc4core/Server.cpp
	apps/oc4core/Text.cpp
	apps/oc4core/TurnWorker.cpp
	apps/oc4core/Unimplemented.cpp
	apps/oc4core/WebLink.cpp
	apps/oc4core/Updates.cpp
	apps/oc4core/Utility.cpp
	apps/oc4core/Xml.cpp
	$<$<PLATFORM_ID:Windows>:apps/oc4core/oc4core.rc>
)
# What Windows shows as a program's details (its name, maker and version): apps/oc4core/label.rc.in.
set(OC4_VERSION "" CACHE STRING "The release's version, for the programs' details (Windows)")
if(WIN32)
	set(_version "${OC4_VERSION}")
	if(NOT _version)
		set(_version "0.0.0 (built from source)")
	endif()
	set(LABEL_VERSION "${_version}")
	string(REGEX MATCHALL "[0-9]+" _n "${_version}")
	list(APPEND _n 0 0 0 0)
	list(SUBLIST _n 0 4 _n)
	list(JOIN _n "," LABEL_NUMBERS)
	configure_file("${PROJECT_SOURCE_DIR}/apps/oc4core/label.rc.in" "${CMAKE_BINARY_DIR}/label.rc" @ONLY)
	target_sources(oc4core PRIVATE "${CMAKE_BINARY_DIR}/label.rc")
endif()
# The scripts in python/ are compiled into the engine as byte arrays.
foreach(_py IN ITEMS oc4letters:kOc4LettersPy oc4engine:kOc4EnginePy oc4screens:kOc4ScreensPy oc4words:kOc4WordsPy oc4menu:kOc4MenuPy oc4turnlog:kOc4TurnLogPy oc4options:kOc4OptionsPy oc4net:kOc4NetPy oc4lobby:kOc4LobbyPy oc4safe:kOc4SafePy oc4grant:kOc4GrantPy oc4wb:kOc4WbPy oc4rivers:kOc4RiversPy oc4wbsave:kOc4WbSavePy oc4flyout:kOc4FlyoutPy oc4debug:kOc4DebugPy oc4watch:kOc4WatchPy oc4winreg:kOc4WinregPy oc4referee:kOc4RefereePy)
	string(REPLACE ":" ";" _py "${_py}")
	list(GET _py 0 _py_name)
	list(GET _py 1 _py_symbol)
	set(_py_file "${PROJECT_SOURCE_DIR}/apps/oc4core/python/${_py_name}.py")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_py_file}")
	file(READ "${_py_file}" _py_hex HEX)
	string(REGEX REPLACE "(..)" "0x\\1," _py_hex "${_py_hex}")
	file(WRITE "${CMAKE_BINARY_DIR}/generated/${_py_name}_py.h.tmp" "static const unsigned char ${_py_symbol}[] = {${_py_hex}0x00};\n")
	configure_file("${CMAKE_BINARY_DIR}/generated/${_py_name}_py.h.tmp" "${CMAKE_BINARY_DIR}/generated/${_py_name}_py.h" COPYONLY)
endforeach()
# ... and the list of mods the menu can install (a mods.ini beside the program replaces it).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/apps/oc4core/mods.ini")
file(READ "${PROJECT_SOURCE_DIR}/apps/oc4core/mods.ini" _ini_hex HEX)
string(REGEX REPLACE "(..)" "0x\\1," _ini_hex "${_ini_hex}")
file(WRITE "${CMAKE_BINARY_DIR}/generated/mods_ini.h.tmp" "static const unsigned char kOc4ModsIni[] = {${_ini_hex}0x00};\n")
configure_file("${CMAKE_BINARY_DIR}/generated/mods_ini.h.tmp" "${CMAKE_BINARY_DIR}/generated/mods_ini.h" COPYONLY)
target_include_directories(oc4core PRIVATE apps/oc4core "${CMAKE_BINARY_DIR}/generated")
if(APPLE)
	# Weakly, as /DELAYLOAD on Windows: a mod's own game core may lack functions that are only asked of the standard one (Utility.cpp, the orders' rules).
	target_link_libraries(oc4core PRIVATE "$<LINK_LIBRARY:WEAK_LIBRARY,CvGameCoreDLL>" oc4_core oc4_render oc4_audio oc4_zlib)
else()
	target_link_libraries(oc4core PRIVATE CvGameCoreDLL oc4_core oc4_render oc4_audio oc4_zlib)
endif()
if(EMSCRIPTEN)
	target_include_directories(oc4core PRIVATE "${OC4_CPYTHON27_SOURCE_DIR}/Modules")
	set(OC4_WASM_NODE_MEMORY 4GB CACHE STRING "The most memory the program for Node may take (a server's games: 1GB)")
	set(OC4_WASM_NODE_THREADS 4 CACHE STRING "Threads the program for Node has ready (a server's games: one for each player and four more)")
	# Node: the install, the Python library and the working folder mounted from the host (tools/wasm/node-mounts.js).
	target_link_options(oc4core PRIVATE -lnodefs.js "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/node-mounts.js" --profiling-funcs
		-sENVIRONMENT=node -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=${OC4_WASM_NODE_MEMORY} -sSTACK_SIZE=8MB -sPTHREAD_POOL_SIZE=${OC4_WASM_NODE_THREADS} -sPROXY_TO_PTHREAD=1 -sDEFAULT_PTHREAD_STACK_SIZE=2MB -sEXIT_RUNTIME=1
		-sFORCE_FILESYSTEM=1)
	# (and the Python library beside it, bin/python: without it the referee's program starts no game)
	add_custom_command(TARGET oc4core POST_BUILD COMMAND ${CMAKE_COMMAND} "-DSOURCE=${OC4_CPYTHON27_SOURCE_DIR}"
		"-DSOCKET=${PROJECT_SOURCE_DIR}/tools/wasm/python27/lib/_socket.py" "-DTO=$<TARGET_FILE_DIR:oc4core>/python"
		-P "${PROJECT_SOURCE_DIR}/tools/wasm/python27/copy-lib.cmake")
	if(TARGET CvGameCoreDLL_linked)
		# (the engine's objects are the same; only the core differs)
		add_executable(oc4core_mod $<TARGET_OBJECTS:oc4core>)
		target_link_libraries(oc4core_mod PRIVATE CvGameCoreDLL_linked oc4_core oc4_render oc4_audio oc4_zlib oc4_mods oc4_options)
		target_link_options(oc4core_mod PRIVATE $<TARGET_PROPERTY:oc4core,LINK_OPTIONS>)
	endif()
	if(OC4_SIDE_CORE)
		# Trial: the core as a side module, bin/CvGameCoreDLL.wasm (and a mod's as bin/<mod>/CvGameCoreDLL.wasm), loaded by
		# the main module before main() and again in each thread (tools/wasm/side-core.js names the file: OC4_CORE).
		function(oc4_side_core name lib dir)
			add_custom_command(OUTPUT "${dir}/CvGameCoreDLL.wasm"
				COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}"
				COMMAND ${CMAKE_CXX_COMPILER} -O3 -pthread -fwasm-exceptions -fPIC -sSIDE_MODULE=1 -Wl,--whole-archive "$<TARGET_FILE:${lib}>" -Wl,--no-whole-archive -o "${dir}/CvGameCoreDLL.wasm"
				DEPENDS ${lib} VERBATIM)
			add_custom_target(${name} DEPENDS "${dir}/CvGameCoreDLL.wasm")
		endfunction()
		set(_bin "${CMAKE_BINARY_DIR}/bin")
		oc4_side_core(side_core CvGameCoreDLL "${_bin}")
		set(_cores "${_bin}/CvGameCoreDLL.wasm")
		if(TARGET CvGameCoreDLL_linked)
			oc4_side_core(side_core_mod CvGameCoreDLL_linked "${_bin}/mod")
			list(APPEND _cores "${_bin}/mod/CvGameCoreDLL.wasm")
		endif()
		add_executable(oc4core_dyn $<TARGET_OBJECTS:oc4core>)
		add_dependencies(oc4core_dyn side_core)
		if(TARGET side_core_mod)
			add_dependencies(oc4core_dyn side_core_mod)
		endif()
		target_link_libraries(oc4core_dyn PRIVATE oc4_core oc4_render oc4_audio oc4_zlib oc4_mods oc4_options oc4_python27)
		# (the cores on the command line: what they need of the engine, Python and libc++ stays in the main module)
		target_link_options(oc4core_dyn PRIVATE $<TARGET_PROPERTY:oc4core,LINK_OPTIONS> -sMAIN_MODULE=2 -sAUTOLOAD_DYLIBS=0
			"--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/side-core.js" ${_cores})
	endif()
	# The browser: the same program, the install copied into the browser's storage (tools/wasm/civ4-files.js).
	add_executable(openciv4 $<TARGET_OBJECTS:oc4core> apps/oc4core/WebWaits.cpp)
	target_link_libraries(openciv4 PRIVATE CvGameCoreDLL oc4_core oc4_render oc4_audio oc4_zlib oc4_mods oc4_options)
	set(OC4_WASM_PAGE "${PROJECT_SOURCE_DIR}/tools/wasm/civ4-files.js" "${PROJECT_SOURCE_DIR}/tools/wasm/civ4-files-worker.js"
		"${PROJECT_SOURCE_DIR}/tools/wasm/isolation.js" "${PROJECT_SOURCE_DIR}/tools/wasm/shell.html" "${PROJECT_SOURCE_DIR}/tools/wasm/saves.js"
		"${PROJECT_SOURCE_DIR}/tools/wasm/mods.js" "${PROJECT_SOURCE_DIR}/tools/wasm/saves-folder.js" "${PROJECT_SOURCE_DIR}/tools/wasm/saves-server.js" "${PROJECT_SOURCE_DIR}/tools/wasm/servers.js")
	target_link_options(openciv4 PRIVATE -Wl,--wrap=emscripten_futex_wait -lidbfs.js "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/civ4-files.js" "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/saves-server.js" "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/saves.js" "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/servers.js" "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/mods.js" "--pre-js=${PROJECT_SOURCE_DIR}/tools/wasm/saves-folder.js" "--shell-file=${PROJECT_SOURCE_DIR}/tools/wasm/shell.html"
		-sENVIRONMENT=web,worker -sJSPI -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB -sPTHREAD_POOL_SIZE=16 -sFORCE_FILESYSTEM=1
		"--preload-file=${OC4_CPYTHON27_SOURCE_DIR}/Lib@/python/lib/python2.7"
		"--preload-file=${PROJECT_SOURCE_DIR}/tools/wasm/python27/lib/_socket.py@/python/lib/python2.7/_socket.py")
	foreach(_skip IN ITEMS */test/* */tests/* */lib2to3/* */idlelib/* */lib-tk/* */plat-* */distutils/* */ensurepip/* *.pyc)
		target_link_options(openciv4 PRIVATE "SHELL:--exclude-file ${_skip}")
	endforeach()
	set_target_properties(openciv4 PROPERTIES SUFFIX ".html" LINK_DEPENDS "${OC4_WASM_PAGE}")
	# The page itself, a greeting with the player's folders and the game in a frame of it: index.html.
	add_custom_target(openciv4_page ALL
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/tools/wasm/start.html" "$<TARGET_FILE_DIR:openciv4>/index.html"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/tools/wasm/start.js" "${PROJECT_SOURCE_DIR}/tools/wasm/front.js" "${PROJECT_SOURCE_DIR}/tools/wasm/notice.js" "${PROJECT_SOURCE_DIR}/tools/wasm/words.js" "${PROJECT_SOURCE_DIR}/tools/wasm/saves-folder.js" "$<TARGET_FILE_DIR:openciv4>"
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/tools/wasm/app" "$<TARGET_FILE_DIR:openciv4>/app") # (the manifest and icons of the app)
	add_dependencies(openciv4 openciv4_page)
	add_custom_command(TARGET openciv4 POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/tools/wasm/civ4-files-worker.js" "${PROJECT_SOURCE_DIR}/tools/wasm/isolation.js" "$<TARGET_FILE_DIR:openciv4>")
	# A second page, bin/mod/openciv4.html, with a mod's game core (OC4_LINKED_CORE_DIR) linked in; the mods' files are packed
	# beside the pages (tools/wasm/pack_mods.py). bin/mod2/ is a third, with OC4_LINKED_CORE2_DIR's.
	foreach(_nr IN ITEMS "" 2)
		if(NOT TARGET CvGameCoreDLL_linked${_nr})
			continue()
		endif()
		file(WRITE "${CMAKE_BINARY_DIR}/generated/mod${_nr}-page.js" "Module['oc4Page'] = 'mod${_nr}/';\n")
		set(_objects "$<TARGET_OBJECTS:oc4core>")
		if(_nr) # (AdvCiv's core has not all that PlayerView.cpp asks of the standard one)
			set(_objects "$<FILTER:${_objects},EXCLUDE,/PlayerView\\.cpp>" apps/oc4core/PlayerViewNone.cpp)
		endif()
		add_executable(openciv4_mod${_nr} ${_objects} apps/oc4core/WebWaits.cpp)
		target_link_libraries(openciv4_mod${_nr} PRIVATE CvGameCoreDLL_linked${_nr} oc4_core oc4_render oc4_audio oc4_zlib oc4_mods oc4_options)
		target_link_options(openciv4_mod${_nr} PRIVATE "--pre-js=${CMAKE_BINARY_DIR}/generated/mod${_nr}-page.js" $<TARGET_PROPERTY:openciv4,LINK_OPTIONS>)
		set_target_properties(openciv4_mod${_nr} PROPERTIES OUTPUT_NAME openciv4 SUFFIX ".html" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/mod${_nr}"
			LINK_DEPENDS "${OC4_WASM_PAGE}")
		add_custom_command(TARGET openciv4_mod${_nr} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/tools/wasm/civ4-files-worker.js" "${PROJECT_SOURCE_DIR}/tools/wasm/isolation.js" "$<TARGET_FILE_DIR:openciv4_mod${_nr}>")
	endforeach()
elseif(NOT WIN32 AND NOT APPLE)
	# Linux: MD5 of saves through OpenSSL's libcrypto (BCrypt on Windows, CommonCrypto on macOS)
	find_package(OpenSSL REQUIRED COMPONENTS Crypto)
	target_link_libraries(oc4core PRIVATE OpenSSL::Crypto)
endif()
if(NOT MSVC)
	# (only the POSIX layer and DirectXMath: on MSVC oc4core keeps the SDK's own dialect)
	target_link_libraries(oc4core PRIVATE oc4_options)
endif()
if(WIN32)
	target_link_libraries(oc4core PRIVATE dbghelp bcrypt winmm shell32 ole32 advapi32 ws2_32)
endif()
if(APPLE)
	# (the user's time format for the interface clock: CFDateFormatter)
	target_link_libraries(oc4core PRIVATE "-framework CoreFoundation")
endif()
# Includes the SDK headers, so it shares the game core's dialect (no UNICODE, lenient conformance).
target_compile_definitions(oc4core PRIVATE OC4_GAMECORE_IMPORT _USRDLL _CRT_SECURE_NO_WARNINGS "OC4_DEFAULT_PYTHON_HOME=\"${OC4_PYTHON27_DIR}\""
	"OC4_GAME_CORE_DLL=\"${OC4_GAME_CORE_NAME}.dll\"" "OC4_GAME_CORE_NAME_STR=\"${OC4_GAME_CORE_NAME}\"")
if(WIN32)
	target_link_options(oc4core PRIVATE "/DELAYLOAD:${OC4_GAME_CORE_NAME}.dll")
	target_link_libraries(oc4core PRIVATE delayimp)
endif()
set_target_properties(oc4core PROPERTIES CXX_STANDARD 20 CXX_SCAN_FOR_MODULES OFF)
if(NOT MSVC)
	target_compile_options(oc4core PRIVATE -fms-extensions -ferror-limit=0 -Wno-everything -ffp-contract=off)
endif()
if(MSVC)
	target_compile_options(oc4core PRIVATE /permissive /W3 /EHsc /MP /source-charset:windows-1252 /execution-charset:windows-1252
		/wd4244 /wd4267 /wd4996 /wd4251 /wd4018 /wd4800)
endif()
if(WIN32)
list(TRANSFORM OC4_FFMPEG_DLLS PREPEND "${OC4_FFMPEG_DIR}/bin/" OUTPUT_VARIABLE OC4_FFMPEG_DLL_FILES)
add_custom_command(TARGET oc4core POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OC4_PYTHON27_DIR}/python27.dll" ${OC4_FFMPEG_DLL_FILES} "$<TARGET_FILE_DIR:oc4core>")
else()
	# A mod's own game core built elsewhere (BULL-x64's releases) asks for @rpath/libpython2.7:
	# the build's oc4core finds it in this Python's lib folder (a packaged app carries its own).
	set_property(TARGET oc4core APPEND PROPERTY BUILD_RPATH "${OC4_PYTHON27_DIR}/lib")
endif()
# The list of mods that can be installed (apps/oc4core/mods.ini): src/mods. (apps/oc4start installs them)
add_library(oc4_mods STATIC src/mods/ModList.cpp src/mods/ModMark.cpp src/mods/Sha256.cpp)
target_include_directories(oc4_mods PUBLIC src)
set_target_properties(oc4_mods PROPERTIES CXX_STANDARD 20 CXX_SCAN_FOR_MODULES OFF)
target_link_libraries(oc4core PRIVATE oc4_mods)
# The starter, which locks the game in (apps/oc4start, Go, nothing but its standard library): beside the game.
# Without Go only windowless runs and tests (OC4_UNLOCKED=1) play.
find_program(OC4_GO go DOC "Go, for the starter (apps/oc4start)")
if(OC4_GO)
	set(OC4_START "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/oc4start${CMAKE_EXECUTABLE_SUFFIX}")
	file(GLOB OC4_START_SOURCES CONFIGURE_DEPENDS apps/oc4start/*.go apps/oc4start/go.mod)
	# (Go takes a program's details, on Windows, from a .syso beside its sources: apps/oc4start/label writes it.
	# The helper has a version of its own, not the release's: the same helper stays the same file, and is not
	# downloaded again for each OpenCiv4.)
	set(OC4_START_LABEL "")
	set(OC4_LINK_LABEL "")
	if(WIN32)
		set(OC4_START_LABEL "${PROJECT_SOURCE_DIR}/apps/oc4start/label_windows_amd64.syso")
		set(OC4_LINK_LABEL "${PROJECT_SOURCE_DIR}/apps/oc4link/label_windows_amd64.syso")
		add_custom_command(OUTPUT "${OC4_START_LABEL}" "${OC4_LINK_LABEL}"
			COMMAND ${CMAKE_COMMAND} -E env CGO_ENABLED=0 GOTOOLCHAIN=local "${OC4_GO}" run ./label "${OC4_START_LABEL}" oc4start "OpenCiv4" "${_version}"
			COMMAND ${CMAKE_COMMAND} -E env CGO_ENABLED=0 GOTOOLCHAIN=local "${OC4_GO}" run ./label "${OC4_LINK_LABEL}" oc4link "OpenCiv4: friends over Tailscale" 1.0
			WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/apps/oc4start" DEPENDS apps/oc4start/label/main.go VERBATIM)
	endif()
	# The helper for friends over Tailscale (apps/oc4link), beside them, with its libraries' licences. Off: Go
	# fetches those libraries (checked against go.sum) and needs some GB for the build.
	# With OC4_LINK_URL the helper is not beside the game but in a zip of that address's name in the build's
	# "tailscale" folder, for a release: the starter downloads it from there when the player wants it, and
	# takes only the one built here (build.cmake, getlink.go).
	option(OC4_TAILSCALE "Build oc4link: multiplayer with friends over Tailscale" OFF)
	set(OC4_LINK_URL "" CACHE STRING "Where a release's players download the Tailscale helper (https://...zip)")
	set(OC4_LINK_ZIP "")
	set(OC4_LINK "")
	if(OC4_TAILSCALE)
		set(_at "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
		if(OC4_LINK_URL)
			set(_at "${CMAKE_BINARY_DIR}/tailscale")
			file(MAKE_DIRECTORY "${_at}")
			get_filename_component(_zip "${OC4_LINK_URL}" NAME)
			set(OC4_LINK_ZIP "${_at}/${_zip}")
		endif()
		set(OC4_LINK "${_at}/oc4link${CMAKE_EXECUTABLE_SUFFIX}")
		set(OC4_LINK_LICENCES "${_at}/oc4link-LICENSES.txt")
		get_filename_component(OC4_GO_DIR "${OC4_GO}" DIRECTORY)
		add_custom_command(OUTPUT "${OC4_LINK}" "${OC4_LINK_LICENCES}"
			COMMAND ${CMAKE_COMMAND} -E env CGO_ENABLED=0 GOTOOLCHAIN=local "${OC4_GO}" build -trimpath -buildvcs=false -ldflags "-s -w" -o "${OC4_LINK}" .
			COMMAND ${CMAKE_COMMAND} -E env --modify PATH=path_list_prepend:${OC4_GO_DIR} CGO_ENABLED=0 GOTOOLCHAIN=local "${OC4_GO}" run ./licences "${OC4_LINK_LICENCES}"
			WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/apps/oc4link"
			DEPENDS apps/oc4link/main.go apps/oc4link/lock_unix.go apps/oc4link/lock_windows.go apps/oc4link/licences/main.go apps/oc4link/go.mod apps/oc4link/go.sum ${OC4_LINK_LABEL} VERBATIM)
		add_custom_target(oc4link ALL DEPENDS "${OC4_LINK}" "${OC4_LINK_LICENCES}")
		if(OC4_LINK_ZIP)
			add_custom_command(OUTPUT "${OC4_LINK_ZIP}"
				COMMAND ${CMAKE_COMMAND} -E tar cf "${OC4_LINK_ZIP}" --format=zip "oc4link${CMAKE_EXECUTABLE_SUFFIX}" oc4link-LICENSES.txt
				WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/tailscale" DEPENDS "${OC4_LINK}" "${OC4_LINK_LICENCES}" VERBATIM)
		endif()
	endif()
	add_custom_command(OUTPUT "${OC4_START}"
		COMMAND ${CMAKE_COMMAND} "-DGO=${OC4_GO}" "-DOUT=${OC4_START}" "-DWINDOWS=$<BOOL:${WIN32}>" "-DLINK_URL=${OC4_LINK_URL}" "-DLINK_ZIP=${OC4_LINK_ZIP}" "-DLINK=${OC4_LINK}" -P "${PROJECT_SOURCE_DIR}/apps/oc4start/build.cmake"
		WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/apps/oc4start" DEPENDS ${OC4_START_SOURCES} apps/oc4start/build.cmake ${OC4_START_LABEL} ${OC4_LINK_ZIP} VERBATIM)
	add_custom_target(oc4start ALL DEPENDS "${OC4_START}")
else()
	message(WARNING "Go not found (OC4_GO): no starter, so the game will not open a window")
endif()
# Self-update (release builds): Velopack's C library, from its release's velopack_libc_<version>.zip
# unpacked. The update feed is a GitHub repository's releases (pre-releases included).
set(OC4_VELOPACK_DIR "" CACHE PATH "Velopack's C library (include/, lib/, lib-static/): release builds update themselves")
set(OC4_UPDATE_REPO "https://github.com/bssth/openciv4" CACHE STRING "The GitHub repository whose releases installed copies update from")
if(OC4_VELOPACK_DIR)
	if(NOT EXISTS "${OC4_VELOPACK_DIR}/include/Velopack.hpp")
		message(FATAL_ERROR "Velopack.hpp not found in OC4_VELOPACK_DIR")
	endif()
	target_include_directories(oc4core SYSTEM PRIVATE "${OC4_VELOPACK_DIR}/include")
	target_compile_definitions(oc4core PRIVATE OC4_HAVE_VELOPACK "OC4_UPDATE_REPO=\"${OC4_UPDATE_REPO}\"")
	if(WIN32)
		# (the DLL: the static library would bring the Rust runtime's system libraries along)
		target_link_libraries(oc4core PRIVATE "${OC4_VELOPACK_DIR}/lib/velopack_libc_win_x64_msvc.dll.lib")
		add_custom_command(TARGET oc4core POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OC4_VELOPACK_DIR}/lib/velopack_libc_win_x64_msvc.dll" "$<TARGET_FILE_DIR:oc4core>/velopack_libc.dll")
		# (under the name its import library gives: velopack_libc.dll; the release zip calls the file
		# velopack_libc_win_x64_msvc.dll, and an installed oc4core.exe did not start without it)
	elseif(APPLE)
		target_link_libraries(oc4core PRIVATE "${OC4_VELOPACK_DIR}/lib-static/velopack_libc_osx_${OC4_ARCH}_gnu.a"
			"-framework CoreFoundation" "-framework Security" "-framework SystemConfiguration" "-framework IOKit")
	else()
		target_link_libraries(oc4core PRIVATE "${OC4_VELOPACK_DIR}/lib-static/velopack_libc_linux_${OC4_ARCH}_gnu.a" pthread dl m)
	endif()
endif()

# ---------------------------------------------------------------- tests
enable_testing()
add_executable(asset_paths_test tests/asset_paths_test.cpp)
target_link_libraries(asset_paths_test PRIVATE oc4_options oc4_core)
add_test(NAME asset_paths COMMAND asset_paths_test)
set_target_properties(asset_paths_test PROPERTIES FOLDER "tests")

add_executable(save_container_test tests/save_container_test.cpp apps/oc4core/SaveFile.cpp) # (#40's; play's save_file_test is below)
target_include_directories(save_container_test PRIVATE apps/oc4core)
target_link_libraries(save_container_test PRIVATE oc4_options oc4_core oc4_zlib)
if(WIN32)
	target_link_libraries(save_container_test PRIVATE bcrypt)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_link_libraries(save_container_test PRIVATE OpenSSL::Crypto)
endif()
add_test(NAME save_container COMMAND save_container_test)
set_target_properties(save_container_test PROPERTIES FOLDER "tests")

add_executable(hash_map_test tests/hash_map_test.cpp)
target_include_directories(hash_map_test PRIVATE gamecore/compat)
target_link_libraries(hash_map_test PRIVATE oc4_options)
add_test(NAME hash_map COMMAND hash_map_test)
set_target_properties(hash_map_test PROPERTIES FOLDER "tests")

add_executable(ui_scale_test tests/ui_scale_test.cpp)
target_include_directories(ui_scale_test PRIVATE src)
target_link_libraries(ui_scale_test PRIVATE oc4_options)
add_test(NAME ui_scale COMMAND ui_scale_test)
set_target_properties(ui_scale_test PROPERTIES FOLDER "tests")

add_executable(frame_stats_test tests/frame_stats_test.cpp)
target_include_directories(frame_stats_test PRIVATE src)
target_link_libraries(frame_stats_test PRIVATE oc4_options)
add_test(NAME frame_stats COMMAND frame_stats_test)
set_target_properties(frame_stats_test PROPERTIES FOLDER "tests")

add_executable(key_nav_test tests/key_nav_test.cpp)
target_include_directories(key_nav_test PRIVATE src)
target_link_libraries(key_nav_test PRIVATE oc4_options)
add_test(NAME key_nav COMMAND key_nav_test)
set_target_properties(key_nav_test PROPERTIES FOLDER "tests")

add_executable(state_piece_test tests/state_piece_test.cpp apps/oc4core/StatePiece.cpp)
target_include_directories(state_piece_test PRIVATE apps/oc4core)
target_link_libraries(state_piece_test PRIVATE oc4_options)
add_test(NAME state_piece COMMAND state_piece_test)
set_target_properties(state_piece_test PROPERTIES FOLDER "tests")

add_executable(lost_players_test tests/lost_players_test.cpp)
target_include_directories(lost_players_test PRIVATE apps/oc4core)
target_link_libraries(lost_players_test PRIVATE oc4_options)
add_test(NAME lost_players COMMAND lost_players_test)
set_target_properties(lost_players_test PROPERTIES FOLDER "tests")

add_executable(order_check_test tests/order_check_test.cpp)
target_compile_definitions(order_check_test PRIVATE _USRDLL)
target_include_directories(order_check_test PRIVATE apps/oc4core gamecore/CvGameCoreDLL)
target_link_libraries(order_check_test PRIVATE oc4_options)
add_test(NAME order_check COMMAND order_check_test)
find_program(OC4_NODE node)
if(OC4_NODE)
	add_test(NAME saves_folder COMMAND "${OC4_NODE}" "${PROJECT_SOURCE_DIR}/tests/saves_folder_test.mjs")
endif()
add_executable(safe_words_test tests/safe_words_test.cpp)
target_include_directories(safe_words_test PRIVATE apps/oc4core)
target_link_libraries(safe_words_test PRIVATE oc4_options)
add_test(NAME safe_words COMMAND safe_words_test)
set_target_properties(safe_words_test PROPERTIES FOLDER "tests")
add_executable(order_rules_test tests/order_rules_test.cpp)
target_include_directories(order_rules_test PRIVATE apps/oc4core)
target_link_libraries(order_rules_test PRIVATE oc4_options)
add_test(NAME order_rules COMMAND order_rules_test)
set_target_properties(order_rules_test PROPERTIES FOLDER "tests")

# Saved Python data, read without running what it says (needs a Python 2.7 program beside the library).
find_program(OC4_PYTHON27_EXE NAMES python2.7 python PATHS "${OC4_PYTHON27_DIR}" "${OC4_PYTHON27_DIR}/bin" NO_DEFAULT_PATH)
if(OC4_PYTHON27_EXE)
	add_test(NAME safe_pickle COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/safe_pickle_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python/oc4safe.py")
	# Locked in, a mod's settings in its own folder.
	add_test(NAME own_settings COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/own_settings_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python/oc4grant.py")
	# A check box's text that turns the box when clicked (setLabelFor, as HTML's <label for>).
	add_test(NAME label_for COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/label_for_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python")
endif()
set_target_properties(order_check_test PROPERTIES FOLDER "tests")

add_executable(upnp_text_test tests/upnp_text_test.cpp)
target_include_directories(upnp_text_test PRIVATE apps/oc4core)
target_link_libraries(upnp_text_test PRIVATE oc4_options)
add_test(NAME upnp_text COMMAND upnp_text_test)
set_target_properties(upnp_text_test PROPERTIES FOLDER "tests")

add_executable(new_game_settings_test tests/new_game_settings_test.cpp)
target_include_directories(new_game_settings_test PRIVATE apps/oc4core)
target_link_libraries(new_game_settings_test PRIVATE oc4_options)
add_test(NAME new_game_settings COMMAND new_game_settings_test)
set_target_properties(new_game_settings_test PROPERTIES FOLDER "tests")

add_executable(wasd_pan_test tests/wasd_pan_test.cpp)
target_include_directories(wasd_pan_test PRIVATE src)
target_link_libraries(wasd_pan_test PRIVATE oc4_options)
add_test(NAME wasd_pan COMMAND wasd_pan_test)
set_target_properties(wasd_pan_test PROPERTIES FOLDER "tests")

add_executable(key_map_test tests/key_map_test.cpp)
target_include_directories(key_map_test PRIVATE src)
target_link_libraries(key_map_test PRIVATE oc4_options)
add_test(NAME key_map COMMAND key_map_test)
set_target_properties(key_map_test PROPERTIES FOLDER "tests")

add_executable(edge_scroll_test tests/edge_scroll_test.cpp)
target_include_directories(edge_scroll_test PRIVATE src)
add_test(NAME edge_scroll COMMAND edge_scroll_test)
set_target_properties(edge_scroll_test PROPERTIES FOLDER "tests")

add_executable(double_click_test tests/double_click_test.cpp)
target_include_directories(double_click_test PRIVATE src)
add_test(NAME double_click COMMAND double_click_test)
set_target_properties(double_click_test PROPERTIES FOLDER "tests")

add_executable(auto_end_turn_test tests/auto_end_turn_test.cpp)
target_include_directories(auto_end_turn_test PRIVATE apps/oc4core)
target_link_libraries(auto_end_turn_test PRIVATE oc4_options)
add_test(NAME auto_end_turn COMMAND auto_end_turn_test)
set_target_properties(auto_end_turn_test PROPERTIES FOLDER "tests")

add_executable(watch_test tests/watch_test.cpp)
target_include_directories(watch_test PRIVATE apps/oc4core)
target_link_libraries(watch_test PRIVATE oc4_options)
add_test(NAME watch COMMAND watch_test)
set_target_properties(watch_test PROPERTIES FOLDER "tests")

add_executable(auto_saves_test tests/auto_saves_test.cpp)
target_include_directories(auto_saves_test PRIVATE apps/oc4core)
target_link_libraries(auto_saves_test PRIVATE oc4_options)
add_test(NAME auto_saves COMMAND auto_saves_test)
set_target_properties(auto_saves_test PROPERTIES FOLDER "tests")

# Letters the game's scripts have no room for (needs a Python 2.7 program beside the library).
if(OC4_PYTHON27_EXE)
	add_test(NAME letters COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/letters_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python")
	add_test(NAME wb_rivers COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/wb_rivers_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python")
	add_test(NAME wb_save_names COMMAND "${OC4_PYTHON27_EXE}" "${PROJECT_SOURCE_DIR}/tests/wb_save_names_test.py" "${PROJECT_SOURCE_DIR}/apps/oc4core/python")
endif()

# The player options kept in the player's profile, and the options screen's OpenCiv4 tab
# (oc4options.py, with a stand-in host).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
	add_test(NAME player_options COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/player_options_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	# CivilizationIV.ini's settings on the OpenCiv4 tab, kept in the profile.
	add_test(NAME ini_options COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/ini_options_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	# The options' check of the computer: the graphics card's kind, the settings recommended, the first start.
	add_test(NAME computer_check COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/computer_check_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	# The Blue Marble tab, there only while that art pack is installed.
	add_test(NAME art_options COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/art_options_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	# Globe Quality on the Graphics tab: to the host at once, kept in the profile.
	add_test(NAME globe_quality COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/globe_quality_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	add_test(NAME options_other COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/options_other_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
	# High Detail Terrain on the Graphics tab: on by default, not greyed, Graphics Level Low turns it off.
	add_test(NAME terrain_option COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/terrain_option_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
endif()

add_executable(xml_decode_test tests/xml_decode_test.cpp)
target_include_directories(xml_decode_test PRIVATE apps/oc4core)
target_link_libraries(xml_decode_test PRIVATE oc4_options)
add_test(NAME xml_decode COMMAND xml_decode_test)
set_target_properties(xml_decode_test PROPERTIES FOLDER "tests")

add_executable(asset_layers_test tests/asset_layers_test.cpp)
target_include_directories(asset_layers_test PRIVATE src)
target_link_libraries(asset_layers_test PRIVATE oc4_options oc4_core)
add_test(NAME asset_layers COMMAND asset_layers_test)
set_target_properties(asset_layers_test PROPERTIES FOLDER "tests")

add_executable(mods_test tests/mods_test.cpp)
target_link_libraries(mods_test PRIVATE oc4_mods)
target_compile_definitions(mods_test PRIVATE "OC4_SOURCE_DIR=\"${PROJECT_SOURCE_DIR}\"")
set_target_properties(mods_test PROPERTIES CXX_STANDARD 20 CXX_SCAN_FOR_MODULES OFF FOLDER "tests")
add_test(NAME mods COMMAND mods_test)

add_executable(pad_map_test tests/pad_map_test.cpp)
target_include_directories(pad_map_test PRIVATE src)
add_test(NAME pad_map COMMAND pad_map_test)
set_target_properties(pad_map_test PROPERTIES FOLDER "tests")

add_executable(globe_bend_test tests/globe_bend_test.cpp)
target_include_directories(globe_bend_test PRIVATE src)
target_link_libraries(globe_bend_test PRIVATE oc4_options)
add_test(NAME globe_bend COMMAND globe_bend_test)
set_target_properties(globe_bend_test PROPERTIES FOLDER "tests")

# (the pathfinder alone: tests/fastar stands in for the game core's big header)
add_executable(path_reuse_test tests/path_reuse_test.cpp apps/oc4core/FAStar.cpp)
target_include_directories(path_reuse_test PRIVATE tests/fastar apps/oc4core gamecore/CvGameCoreDLL)
target_link_libraries(path_reuse_test PRIVATE oc4_options)
add_test(NAME path_reuse COMMAND path_reuse_test)
set_target_properties(path_reuse_test PROPERTIES FOLDER "tests")

add_executable(particle_gravity_test tests/particle_gravity_test.cpp src/render/Particles.cpp)
target_include_directories(particle_gravity_test PRIVATE src)
target_link_libraries(particle_gravity_test PRIVATE oc4_options)
add_test(NAME particle_gravity COMMAND particle_gravity_test)
set_target_properties(particle_gravity_test PROPERTIES FOLDER "tests")

add_executable(save_file_test tests/save_file_test.cpp apps/oc4core/SaveFile.cpp)
target_include_directories(save_file_test PRIVATE apps/oc4core src)
target_link_libraries(save_file_test PRIVATE oc4_core oc4_zlib oc4_options)
if(WIN32)
	target_link_libraries(save_file_test PRIVATE bcrypt)
elseif(NOT APPLE AND NOT EMSCRIPTEN)
	target_link_libraries(save_file_test PRIVATE OpenSSL::Crypto)
endif()
set_target_properties(save_file_test PROPERTIES CXX_STANDARD 20)
add_test(NAME save_file COMMAND save_file_test)
set_target_properties(save_file_test PROPERTIES FOLDER "tests")

add_executable(theme_combine_test tests/theme_combine_test.cpp)
target_include_directories(theme_combine_test PRIVATE src)
target_link_libraries(theme_combine_test PRIVATE oc4_options oc4_render)
add_test(NAME theme_combine COMMAND theme_combine_test)
set_target_properties(theme_combine_test PROPERTIES FOLDER "tests")

add_executable(flag_art_test tests/flag_art_test.cpp)
target_include_directories(flag_art_test PRIVATE src)
target_link_libraries(flag_art_test PRIVATE oc4_options oc4_render)
add_test(NAME flag_art COMMAND flag_art_test)
set_target_properties(flag_art_test PROPERTIES FOLDER "tests")

add_executable(font_icons_test tests/font_icons_test.cpp)
target_include_directories(font_icons_test PRIVATE src)
target_link_libraries(font_icons_test PRIVATE oc4_options oc4_render)
add_test(NAME font_icons COMMAND font_icons_test)
set_target_properties(font_icons_test PROPERTIES FOLDER "tests")
# The minimap's toggles kept in the player's profile (oc4options.py, with a stand-in host).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
	add_test(NAME minimap_toggles COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/minimap_toggles_test.py
		${CMAKE_CURRENT_SOURCE_DIR}/apps/oc4core/python)
endif()
add_executable(game_fonts_test tests/game_fonts_test.cpp)
target_include_directories(game_fonts_test PRIVATE src)
target_link_libraries(game_fonts_test PRIVATE oc4_options oc4_render)
add_test(NAME game_fonts COMMAND game_fonts_test)
set_target_properties(game_fonts_test PROPERTIES FOLDER "tests")
add_executable(theme_table_test tests/theme_table_test.cpp)
target_include_directories(theme_table_test PRIVATE src)
target_link_libraries(theme_table_test PRIVATE oc4_options oc4_render)
add_test(NAME theme_table COMMAND theme_table_test)
set_target_properties(theme_table_test PROPERTIES FOLDER "tests")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	option(OC4_VULKAN_TEST "Run the Vulkan smoke test (requires a display and Vulkan driver)" OFF)
	if(OC4_VULKAN_TEST)
		add_executable(vulkan_smoke_test tests/vulkan_smoke_test.cpp)
		target_link_libraries(vulkan_smoke_test PRIVATE oc4_options oc4_render)
		set_target_properties(vulkan_smoke_test PROPERTIES FOLDER "tests")
		add_test(NAME vulkan_smoke COMMAND vulkan_smoke_test)
		set_tests_properties(vulkan_smoke PROPERTIES TIMEOUT 30
			ENVIRONMENT "OC4_GPU_DEBUG=1"
			FAIL_REGULAR_EXPRESSION "Validation Error:")
	endif()
endif()

add_executable(text_args_test tests/text_args_test.cpp apps/oc4core/Text.cpp)
target_include_directories(text_args_test PRIVATE apps/oc4core)
target_link_libraries(text_args_test PRIVATE oc4_options)
add_test(NAME text_args COMMAND text_args_test)
set_target_properties(text_args_test PROPERTIES FOLDER "tests")

if(WIN32 AND TARGET freetype)
	add_executable(text_layout_freetype_test tests/text_layout_test.cpp src/render/TextLayout.cpp src/render/FontFreeType.cpp src/render/FontSmoothing.cpp src/render/FontVdmx.cpp)
	target_include_directories(text_layout_freetype_test PRIVATE src)
	target_link_libraries(text_layout_freetype_test PRIVATE oc4_options freetype dwrite)
	add_test(NAME text_layout_freetype COMMAND text_layout_freetype_test)
	set_target_properties(text_layout_freetype_test PROPERTIES FOLDER "tests")
endif()

if(NOT WIN32)
	add_executable(posix_compat_test gamecore/tests/posix_compat_test.cpp)
	target_link_libraries(posix_compat_test PRIVATE oc4_posix)
	add_test(NAME posix_compat COMMAND posix_compat_test)
	set_target_properties(posix_compat_test PROPERTIES FOLDER "tests")
endif()

if(WIN32)
	add_executable(text_layout_test tests/text_layout_test.cpp)
	target_link_libraries(text_layout_test PRIVATE oc4_options oc4_render)
	add_test(NAME text_layout COMMAND text_layout_test)
	set_target_properties(text_layout_test PROPERTIES FOLDER "tests")

	add_executable(shader_compile_test tests/shader_compile_test.cpp)
	target_compile_definitions(shader_compile_test PRIVATE OC4_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
	target_link_libraries(shader_compile_test PRIVATE oc4_options d3dcompiler)
	add_test(NAME shader_compile COMMAND shader_compile_test)
	set_target_properties(shader_compile_test PROPERTIES FOLDER "tests")
endif()

set_target_properties(nifview oc4core PROPERTIES FOLDER "apps")
get_property(OC4_CORE_DIRS GLOBAL PROPERTY OC4_GAME_CORE_DIRS)
if(WIN32)
foreach(dir IN LISTS OC4_CORE_DIRS)
	add_custom_command(TARGET oc4core POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:oc4core>" "$<TARGET_PDB_FILE:oc4core>" "${OC4_PYTHON27_DIR}/python27.dll" ${OC4_FFMPEG_DLL_FILES} "${dir}")
endforeach()
endif()
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT oc4core)
if(OC4_CIV4_DIR)
	set_target_properties(nifview PROPERTIES VS_DEBUGGER_ENVIRONMENT "OC4_CIV4_DIR=${OC4_CIV4_DIR}"
		VS_DEBUGGER_COMMAND_ARGUMENTS "--filter art/units/")
	set_target_properties(nifscan PROPERTIES VS_DEBUGGER_COMMAND_ARGUMENTS
		"\"${OC4_CIV4_DIR}/Beyond the Sword/Assets/Art\" \"${OC4_CIV4_DIR}/Warlords/Assets/Art\" \"${OC4_CIV4_DIR}/Assets\"")
endif()
