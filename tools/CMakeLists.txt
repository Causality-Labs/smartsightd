add_executable(pan-tilt-cli cli.cpp Traces.cpp)
target_link_libraries(pan-tilt-cli PRIVATE pantiltmount)
