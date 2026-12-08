cmake_minimum_required(VERSION 3.16)
project(ParallelImgOS VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The remote client is portable; the OS mechanisms in the server require Linux.
if(WIN32)
    add_executable(imgclient src/client/main.cpp src/common/json.cpp)
    target_include_directories(imgclient PRIVATE include)
    target_link_libraries(imgclient PRIVATE ws2_32)
    if(MINGW)
        target_link_options(imgclient PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    return()
endif()

add_compile_options(-Wall -Wextra -Wpedantic -pthread)

include_directories(
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/third_party
)

add_library(os_core STATIC
    src/common/crc32.cpp
    src/common/json.cpp
    src/osfs/block_cache.cpp
    src/osfs/fs.cpp
    src/img/image_codec.cpp
    src/img/filters.cpp
    src/ipc/protocol.cpp
    src/ipc/worker.cpp
)
target_link_libraries(os_core PUBLIC pthread)

add_executable(imgserver
    src/server/main.cpp
    src/server/scheduler.cpp
    src/server/auth.cpp
    src/server/http_server.cpp
    src/server/tcp_server.cpp
    src/server/benchmark.cpp
)
target_link_libraries(imgserver PRIVATE os_core pthread)

add_executable(imgclient
    src/client/main.cpp
)
target_link_libraries(imgclient PRIVATE os_core pthread)

add_executable(test_osfs
    tests/test_osfs.cpp
)
target_link_libraries(test_osfs PRIVATE os_core pthread)

add_executable(test_filters
    tests/test_filters.cpp
)
target_link_libraries(test_filters PRIVATE os_core pthread)

add_executable(image_reference tests/image_reference.cpp)
target_link_libraries(image_reference PRIVATE os_core pthread)

add_executable(test_scheduler_storage tests/test_scheduler_storage.cpp src/server/scheduler.cpp)
target_link_libraries(test_scheduler_storage PRIVATE os_core pthread)

add_executable(imgbenchmark src/benchmark/main.cpp src/server/scheduler.cpp)
target_link_libraries(imgbenchmark PRIVATE os_core pthread)
