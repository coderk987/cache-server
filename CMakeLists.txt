cmake_minimum_required(VERSION 3.20)
project(epoll_cache LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON) #export compile commands.json file

# Bundle models into reusable library
add_library(cache_models INTERFACE)

target_include_directories(cache_models INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_options(cache_models INTERFACE
    -Wall -Wextra -Wpedantic -Werror
    $<$<CONFIG:Debug>:-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined>
)
target_link_options(cache_models INTERFACE
    $<$<CONFIG:Debug>:-fsanitize=address,undefined>
)

include(FetchContent)
FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
)
FetchContent_MakeAvailable(Catch2)

enable_testing()

add_executable(cache_tests
    tests/test_store.cpp
    tests/test_policy.cpp
    tests/test_snapshot.cpp
)
target_link_libraries(cache_tests PRIVATE cache_models Catch2::Catch2WithMain)

include(CTest)
include(Catch)
catch_discover_tests(cache_tests)

add_executable(cache_server main.cpp)
target_link_libraries(cache_server PRIVATE cache_models)

# Debug run commands
# cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
# cmake --build build -j
# ./build/cache_server

#To test
#ctest --test-dir build --output-on-failure

# Release run commands
# cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
# cmake --build build-release -j