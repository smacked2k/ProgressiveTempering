cmake_minimum_required(VERSION 3.25)

project(
    ProgressiveTempering
    VERSION 0.1.0
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  CommonLibSSE
  GIT_REPOSITORY https://github.com/alandtse/CommonLibSSE-NG.git
  GIT_TAG 2893e6b72fb5682dd462582dfdbdba4b832e8156
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(CommonLibSSE)
include("${commonlibsse_SOURCE_DIR}/cmake/CommonLibSSE.cmake")

find_path(SIMPLEINI_INCLUDE_DIRS "SimpleIni.h" REQUIRED)

add_commonlibsse_plugin(
    ${PROJECT_NAME}
    SOURCES
        src/PCH.h
        src/Config.h
        src/Config.cpp
        src/TemperGate.h
        src/TemperGate.cpp
        src/PTUI.h
        src/PTUI.cpp
        src/PreviewFix.h
        src/PreviewFix.cpp
        src/Hooks.h
        src/Hooks.cpp
        src/Plugin.cpp)

target_include_directories(${PROJECT_NAME} PRIVATE src include ${SIMPLEINI_INCLUDE_DIRS})
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

# simpleini pulls in <windows.h>, whose min/max macros break std::min / std::max.
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

if(MSVC)
  target_compile_options(${PROJECT_NAME} PRIVATE /permissive- /Zc:preprocessor /utf-8 /W4)
endif()

# Optional: drop a local.cmake next to this file with a POST_BUILD copy into the
# MO2 mod folder so a rebuild deploys straight into the load order.
include("${PROJECT_SOURCE_DIR}/local.cmake" OPTIONAL)
