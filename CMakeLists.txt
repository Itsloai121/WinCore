cmake_minimum_required(VERSION 3.28)
project(WinCore VERSION 0.1.0 LANGUAGES CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "WinCore needs MSVC and a 64-bit build.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no redistributable needed
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# The public half of the key that signs updates (hex). Empty: this build refuses every update package.
set(WINCORE_UPDATE_KEY "" CACHE STRING "Public key for update packages")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000C
  WINCORE_VERSION="${PROJECT_VERSION}" WINCORE_UPDATE_KEY="${WINCORE_UPDATE_KEY}")
# Warnings are errors. /Brepro leaves out timestamps, so the same source gives the same program.
add_compile_options(/W4 /WX /utf-8 /permissive- /MP /guard:cf /Zc:__cplusplus /Brepro "$<$<CONFIG:Release>:/O2;/Gy;/Gw;/GL>" "$<$<CONFIG:Debug>:/RTC1>")
add_link_options(/guard:cf /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /Brepro "$<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")

set(DEPS ${CMAKE_SOURCE_DIR}/.tools/deps)
include_directories(src)

file(GLOB CORE CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(core STATIC ${CORE})
target_link_libraries(core PUBLIC bcrypt dbghelp shell32 ole32 powrprof advapi32 user32)

file(GLOB_RECURSE ENGINE CONFIGURE_DEPENDS src/engine/*.cpp src/engine/*.h)
add_library(engine STATIC ${ENGINE})
target_link_libraries(engine PUBLIC core psapi)

enable_testing()
file(GLOB TESTS CONFIGURE_DEPENDS tests/*.cpp tests/*.h)
add_executable(tests ${TESTS})
target_link_libraries(tests PRIVATE engine)
add_test(NAME all COMMAND tests)
