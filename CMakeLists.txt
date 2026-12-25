cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
project(GDArchipelago VERSION 0.1.0)

add_library(${PROJECT_NAME} SHARED src/main.cpp src/socket.cpp src/client.cpp src/tracker.cpp)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "GEODE_SDK is not set")
endif()
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
target_link_libraries(${PROJECT_NAME} winhttp)
setup_geode_mod(${PROJECT_NAME})
