cmake_minimum_required(VERSION 3.10)
project(smartsightd LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_executable(pan-tilt-cli cli.cpp PanTiltMount.cpp Traces.cpp)
target_link_libraries(pan-tilt-cli PRIVATE Threads::Threads)
