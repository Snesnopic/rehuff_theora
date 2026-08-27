cmake_minimum_required(VERSION 3.16...4.10)
project(rehuff_theora VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
# we use no c++20 modules, and the scanning cmake turns on for them makes gcc
# pass -fmodules-ts, under which the macos sdk's <string.h> stops compiling
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    # force static msvc runtime linkage (/mt for release, /mtd for debug)
    if(POLICY CMP0091)
        cmake_policy(SET CMP0091 NEW)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
endif()

# everything links statically, chisel requires it
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)

# a parent project may already vendor libogg, and adding a second copy of it
# would collide on the target names. chisel does exactly that.
if(NOT TARGET Ogg::ogg)
    if(TARGET ogg)
        add_library(Ogg::ogg ALIAS ogg)
    else()
        add_subdirectory(third_party/ogg EXCLUDE_FROM_ALL)
    endif()
endif()

if(MSVC)
    set(REHUFF_WARNINGS /W4)
    set(REHUFF_CODEC_WARNINGS /W0)
    # fopen and friends are the portable spelling; the _s variants are not
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    set(REHUFF_WARNINGS -Wall -Wextra)
    # the codec is vendored from theora-exp and kept frozen, see README
    set(REHUFF_CODEC_WARNINGS -Wall -Wno-parentheses -Wno-unused-parameter)
endif()

# core: the theora decode/recode machinery rehuff links directly against,
# because these symbols are not exported by the upstream libraries
add_library(rehuff_theora_core STATIC
    src/decinfo.cpp
    src/decode.cpp
    src/dequant.cpp
    src/encinfo.cpp
    src/enquant.cpp
    src/fragment.cpp
    src/huffdec.cpp
    src/huffenc.cpp
    src/idct.cpp
    src/info.cpp
    src/internal.cpp
    src/quant.cpp
    src/recode.cpp
    src/rehuff_theora.cpp
    src/state.cpp
    src/verify.cpp
)
target_include_directories(rehuff_theora_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(rehuff_theora_core PUBLIC Ogg::ogg)
target_compile_options(rehuff_theora_core PRIVATE ${REHUFF_CODEC_WARNINGS})
target_compile_definitions(rehuff_theora_core PRIVATE
    REHUFF_THEORA_VERSION="${PROJECT_VERSION}"
)

# cli
add_executable(rehuff_theora src/main.cpp)
target_link_libraries(rehuff_theora PRIVATE rehuff_theora_core)
target_compile_options(rehuff_theora PRIVATE ${REHUFF_WARNINGS})
target_compile_definitions(rehuff_theora PRIVATE
    REHUFF_THEORA_VERSION="${PROJECT_VERSION}"
)

if(NOT MSVC)
    target_link_libraries(rehuff_theora PRIVATE m)
endif()

# api contract test, plain executable, no test framework needed
option(REHUFF_THEORA_BUILD_TESTS "Build the api test" ON)
if(REHUFF_THEORA_BUILD_TESTS)
    add_executable(rehuff_theora_api_test tests/api_test.cpp)
    target_link_libraries(rehuff_theora_api_test PRIVATE rehuff_theora_core)
    target_compile_options(rehuff_theora_api_test PRIVATE ${REHUFF_WARNINGS})
endif()

install(TARGETS rehuff_theora DESTINATION bin)
