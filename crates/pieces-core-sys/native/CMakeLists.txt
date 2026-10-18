cmake_minimum_required(VERSION 3.20)
project(pieces_core LANGUAGES CXX)

option(PIECES_BUILD_TESTS "Build the native C++ tests" OFF)
option(PIECES_BUILD_WASM "Build the Emscripten module" OFF)
option(PIECES_RUST_MSVCRT "Use the MSVC runtime selected by Rust" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Rust's MSVC targets use the dynamic release CRT in both debug and release
# profiles. Native-only builds keep CMake's normal debug/release selection.
if(MSVC AND PIECES_RUST_MSVCRT)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

find_path(STDUUID_INCLUDE_DIR stduuid/uuid.h REQUIRED)

add_library(pieces_core STATIC
    src/text.cpp
    src/ffi/pieces.cpp
)

target_include_directories(pieces_core
    PUBLIC include
    PRIVATE src "${STDUUID_INCLUDE_DIR}"
)

set_target_properties(pieces_core PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

install(TARGETS pieces_core ARCHIVE DESTINATION lib)
install(FILES include/pieces.h DESTINATION include)

if(PIECES_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(PIECES_BUILD_WASM)
    add_subdirectory(wasm)
endif()
