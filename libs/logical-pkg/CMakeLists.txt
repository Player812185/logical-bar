cmake_minimum_required(VERSION 3.20)
project(logical-pkg LANGUAGES CXX)

add_library(logical_pkg STATIC
    src/DnfOutputParser.cpp
    src/PackageManager.cpp
)
add_library(logical-pkg::logical-pkg ALIAS logical_pkg)

target_compile_features(logical_pkg PUBLIC cxx_std_20)
target_include_directories(logical_pkg PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_options(logical_pkg PRIVATE
    -Wall -Wextra -Wno-unused-parameter -O2
)
target_link_libraries(logical_pkg PUBLIC pthread)
