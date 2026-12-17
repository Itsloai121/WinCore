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
string(LENGTH "${WINCORE_UPDATE_KEY}" KEY_LENGTH)
if(WINCORE_UPDATE_KEY AND NOT (KEY_LENGTH EQUAL 144 AND WINCORE_UPDATE_KEY MATCHES "^[0-9a-f]+$"))
  message(FATAL_ERROR "WINCORE_UPDATE_KEY is not a public key. It has 144 characters, 0-9 and a-f, as wincore-cli keygen prints it.")
endif()

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000C
  WINCORE_VERSION="${PROJECT_VERSION}" WINCORE_UPDATE_KEY="${WINCORE_UPDATE_KEY}")
# Warnings are errors. The same source gives the same program, byte for byte: /Brepro leaves out the time, and /pathmap the folder,
# which the compiler otherwise mixes into the hidden names of everything in an unnamed namespace.
file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}" NATIVE_ROOT)
add_compile_options(/W4 /WX /utf-8 /permissive- /MP /guard:cf /Zc:__cplusplus /Brepro /experimental:deterministic "/pathmap:${NATIVE_ROOT}=." "$<$<CONFIG:Release>:/O2;/Gy;/Gw;/GL>" "$<$<CONFIG:Debug>:/RTC1>")
# DEPENDENTLOADFLAG: Windows' libraries only from System32, also before the program's first line runs.
add_link_options(/DEPENDENTLOADFLAG:0x800 /guard:cf /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /Brepro "$<$<CONFIG:Release>:/LTCG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")

set(DEPS ${CMAKE_SOURCE_DIR}/.tools/deps)
include_directories(src)

file(GLOB CORE CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(core STATIC ${CORE})
target_link_libraries(core PUBLIC bcrypt dbghelp shell32 ole32 powrprof advapi32 user32)

file(GLOB_RECURSE ENGINE CONFIGURE_DEPENDS src/engine/*.cpp src/engine/*.h)
add_library(engine STATIC ${ENGINE})
target_compile_definitions(engine PRIVATE LIBARCHIVE_STATIC LZMA_API_STATIC)
target_include_directories(engine SYSTEM PRIVATE "${DEPS}/$<CONFIG>/include")
target_link_libraries(engine PUBLIC core psapi "${DEPS}/$<CONFIG>/lib/archive.lib" "${DEPS}/$<CONFIG>/lib/lzma.lib" "${DEPS}/$<CONFIG>/lib/libzs$<$<CONFIG:Debug>:d>.lib" bcrypt propsys pdh iphlpapi wtsapi32 dwmapi)

file(GLOB UI CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.h)
add_library(ui STATIC ${UI})
target_link_libraries(ui PUBLIC engine d2d1 dwrite windowscodecs dwmapi uxtheme comctl32 gdi32)

string(REPLACE "." "," VERSION_NUMBERS "${PROJECT_VERSION}.0")
function(wincore_app name title icon)   # extra arguments: source folder, then WIN32 or CONSOLE
  set(folder ${ARGV3})
  file(GLOB SRC CONFIGURE_DEPENDS src/apps/${folder}/*.cpp src/apps/${folder}/*.h)
  set(kind ${ARGV4})
  if(kind STREQUAL "CONSOLE")
    set(kind "")
  endif()
  add_executable(${name} ${kind} ${SRC} src/apps/app.rc src/apps/app.manifest)
  set_source_files_properties(src/apps/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/${icon}.ico")
  target_compile_definitions(${name} PRIVATE APP_ICON="${CMAKE_SOURCE_DIR}/assets/${icon}.ico" APP_TITLE="${title}" APP_FILE="${name}.exe" APP_VERSION_NUMBERS=${VERSION_NUMBERS})
  target_link_libraries(${name} PRIVATE ui)
endfunction()
wincore_app(wincore-search "WinCore Search" search search WIN32)
wincore_app(wincore-disk "WinCore Disk Space" disk disk WIN32)
wincore_app(wincore-files "WinCore Files" files files WIN32)
wincore_app(wincore-monitor "WinCore Monitor" monitor monitor WIN32)
wincore_app(wincore-bar "WinCore Bar" bar bar WIN32)
wincore_app(wincore "WinCore" wincore hub WIN32)
target_link_libraries(wincore PRIVATE comdlg32)
wincore_app(wincore-cli "WinCore command line" wincore cli CONSOLE)

enable_testing()
file(GLOB TESTS CONFIGURE_DEPENDS tests/*.cpp tests/*.h)
add_executable(tests ${TESTS} src/apps/files/exchange.cpp src/apps/app.manifest)   # the parts of the windows that can be tested without one
target_link_libraries(tests PRIVATE ui)
add_test(NAME all COMMAND tests)

add_executable(bench EXCLUDE_FROM_ALL bench/main.cpp src/apps/app.manifest)   # cmake --build build --target bench
target_link_libraries(bench PRIVATE ui)
