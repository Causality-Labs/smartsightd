cmake_minimum_required(VERSION 3.21)
project(smartsightd LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SMARTSIGHT_BUILD_TOOLS "Build the test tools" ON)

find_package(Threads REQUIRED)

add_library(pantiltmount STATIC PanTiltMount.cpp)
target_include_directories(pantiltmount PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pantiltmount PUBLIC Threads::Threads)

add_library(camera STATIC Camera.cpp)
target_include_directories(camera PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(camera PUBLIC Threads::Threads)

add_executable(smartsightd main.cpp)
target_link_libraries(smartsightd PRIVATE pantiltmount camera)

if(SMARTSIGHT_BUILD_TOOLS)
    add_subdirectory(tools)
endif()
