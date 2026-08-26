cmake_minimum_required(VERSION 3.16...4.10)
project(rehuff_theora VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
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

add_subdirectory(third_party/ogg EXCLUDE_FROM_ALL)
add_subdirectory(third_party/vorbis EXCLUDE_FROM_ALL)

if(MSVC)
    set(REHUFF_WARNINGS /W4)
    set(REHUFF_CODEC_WARNINGS /W0)
else()
    set(REHUFF_WARNINGS -Wall -Wextra)
    # the codec is vendored from theora-exp and kept frozen, see README
    set(REHUFF_CODEC_WARNINGS -Wall -Wno-parentheses -Wno-unused-parameter)
endif()

# core: the theora decode/recode machinery rehuff links directly against,
# because these symbols are not exported by the upstream libraries
add_library(rehuff_theora_core STATIC
    src/decinfo.c
    src/decode.c
    src/dequant.c
    src/encinfo.c
    src/enquant.c
    src/fragment.c
    src/huffdec.c
    src/huffenc.c
    src/idct.c
    src/info.c
    src/internal.c
    src/quant.c
    src/recode.c
    src/state.c
)
target_include_directories(rehuff_theora_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(rehuff_theora_core PUBLIC Ogg::ogg)
target_compile_options(rehuff_theora_core PRIVATE ${REHUFF_CODEC_WARNINGS})

# cli
add_executable(rehuff_theora src/rehuff.c)
target_link_libraries(rehuff_theora PRIVATE
    rehuff_theora_core
    Vorbis::vorbis
    Vorbis::vorbisenc
)
target_compile_options(rehuff_theora PRIVATE ${REHUFF_CODEC_WARNINGS})
target_compile_definitions(rehuff_theora PRIVATE
    REHUFF_THEORA_VERSION="${PROJECT_VERSION}"
)

if(NOT MSVC)
    target_link_libraries(rehuff_theora PRIVATE m)
endif()

install(TARGETS rehuff_theora DESTINATION bin)
