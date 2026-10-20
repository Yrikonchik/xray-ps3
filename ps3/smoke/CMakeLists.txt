cmake_minimum_required(VERSION 3.23)
project(ps3_smoke LANGUAGES C CXX)

# Proves that cmake/ps3-toolchain.cmake produces working PPU code:
# a static library, an executable, and the platform assumptions we rely on.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(smoke_lib STATIC smoke_lib.cpp)
target_include_directories(smoke_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(ps3_smoke main.cpp)
target_link_libraries(ps3_smoke PRIVATE smoke_lib)

message(STATUS "smoke: system=${CMAKE_SYSTEM_NAME} processor=${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "smoke: compiler=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
