# RouletteBM - a Requiem mod for Hitman: Blood Money: contracts drawn at random.
#
# One 32-bit DLL, RouletteBM.dll, loaded by Requiem from <game>\Requiem\mods. It talks to the
# game only through Requiem's SDK (sdk/RequiemMod.h); its sheet is a page (ui/) shown by WebView2,
# whose SDK tools/get_webview2.ps1 fetches once. Build with Visual Studio's x86
# environment: tools\build.cmd takes care of it.
cmake_minimum_required(VERSION 3.20)
project(RouletteBM C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "RouletteBM must be built as 32-bit (vcvars32.bat): the game is an x86 executable.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded") # nothing to install alongside

set(GAME_INSTALL_PATH "C:/Program Files (x86)/Steam/steamapps/common/Hitman Blood Money" CACHE PATH "Game folder")

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" ROULETTE_VERSION LIMIT_COUNT 1)
string(STRIP "${ROULETTE_VERSION}" ROULETTE_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/sdk/webview2/include/WebView2.h")
    message(FATAL_ERROR "The WebView2 SDK is missing: run tools/get_webview2.ps1 once.")
endif()

# miniz (MIT): reads the archive of an update (src/Update.cpp).
include(FetchContent)
FetchContent_Declare(miniz URL https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip)
FetchContent_MakeAvailable(miniz) # the amalgamated sources only: nothing to build of its own

# The Nexus Mods build never goes online: no update (src/UpdateOffline.cpp), and a missing WebView2
# runtime is not downloaded: its page opens in the browser instead.
option(ROULETTE_NEXUS "Build without anything that goes online (Nexus Mods)" OFF)
if(ROULETTE_NEXUS)
    add_library(RouletteBM SHARED src/RouletteBM.cpp src/Window.cpp src/UpdateOffline.cpp)
    target_compile_definitions(RouletteBM PRIVATE ROULETTE_NEXUS)
else()
    add_library(RouletteBM SHARED src/RouletteBM.cpp src/Window.cpp src/Update.cpp "${miniz_SOURCE_DIR}/miniz.c")
endif()
set_source_files_properties("${miniz_SOURCE_DIR}/miniz.c" PROPERTIES COMPILE_OPTIONS "/W0")
target_compile_definitions(RouletteBM PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS
                           ROULETTE_VERSION="${ROULETTE_VERSION}")
target_compile_options(RouletteBM PRIVATE /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/permissive-> $<$<COMPILE_LANGUAGE:CXX>:/W3>)
target_include_directories(RouletteBM PRIVATE sdk sdk/webview2/include "${miniz_SOURCE_DIR}")
target_link_libraries(RouletteBM PRIVATE "${CMAKE_SOURCE_DIR}/sdk/webview2/x86/WebView2LoaderStatic.lib"
                      dcomp shell32 user32 ole32 advapi32 version bcrypt)
if(NOT ROULETTE_NEXUS)
    target_link_libraries(RouletteBM PRIVATE urlmon winhttp)
endif()

install(TARGETS RouletteBM RUNTIME DESTINATION "${GAME_INSTALL_PATH}/Requiem/mods")
# The sheet's page, beside the mod's own files (settings, contract, recordings).
install(DIRECTORY ui/ DESTINATION "${GAME_INSTALL_PATH}/Requiem/mods/RouletteBM/ui")
