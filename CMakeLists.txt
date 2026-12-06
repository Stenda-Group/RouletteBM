# RouletteBM - a Requiem mod for Hitman: Blood Money: contracts drawn at random.
#
# One 32-bit DLL, RouletteBM.dll, loaded by Requiem from <game>\Requiem\mods. It talks to the
# game only through Requiem's SDK (sdk/RequiemMod.h). Build with Visual Studio's x86
# environment: tools\build.cmd takes care of it.
cmake_minimum_required(VERSION 3.20)
project(RouletteBM CXX)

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

add_library(RouletteBM SHARED src/RouletteBM.cpp)
target_compile_definitions(RouletteBM PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS
                           ROULETTE_VERSION="${ROULETTE_VERSION}")
target_compile_options(RouletteBM PRIVATE /utf-8 /permissive- /W3)
target_include_directories(RouletteBM PRIVATE sdk)

install(TARGETS RouletteBM RUNTIME DESTINATION "${GAME_INSTALL_PATH}/Requiem/mods")
