cmake_minimum_required(VERSION 3.20)
project(dm-reader CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static CRT so the binary has no MSVC runtime dependency
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(dm-reader
    src/main.cpp
)

target_include_directories(dm-reader PRIVATE
    src
    vendor/zstd
    vendor/json
)

# Link against the pre-built zstd static library
target_link_libraries(dm-reader PRIVATE
    wininet
    psapi
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/zstd/zstd_static.lib"
)

target_compile_options(dm-reader PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX- /permissive->
)
