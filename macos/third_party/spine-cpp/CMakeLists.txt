cmake_minimum_required(VERSION 3.16)
project(spine-cpp LANGUAGES CXX)

file(GLOB SPINE_SOURCES CONFIGURE_DEPENDS "src/spine/*.cpp")

add_library(spine-cpp STATIC ${SPINE_SOURCES})
target_include_directories(spine-cpp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(spine-cpp PUBLIC cxx_std_17)
set_target_properties(spine-cpp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
