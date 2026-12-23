# Builds the C++ examples with the SDK next to them:  cmake -B build -A x64 && cmake --build build --config Release
cmake_minimum_required(VERSION 3.21...3.31)
project(KeelExamples LANGUAGES CXX)
find_package(Keel 0.9 CONFIG REQUIRED PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../sdk" NO_DEFAULT_PATH)
foreach(example HelloKeel SettingsDemo WhatIsThat Lantern)
    add_subdirectory(${example})
endforeach()
