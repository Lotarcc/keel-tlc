cmake_minimum_required(VERSION 3.21...3.31)
project(@NAME@ LANGUAGES CXX)

# The folder of the unpacked Keel SDK. Empty: this version of it is downloaded into the build folder.
set(KEEL_SDK "$ENV{KEEL_SDK}" CACHE PATH "Folder of the Keel SDK")
set(KEEL_SDK_VERSION 0.9.1)
if(NOT KEEL_SDK)
    include(FetchContent)
    set(KEEL_SDK_URL "https://github.com/Lotarcc/keel-tlc/releases/download/v${KEEL_SDK_VERSION}/keel-sdk-${KEEL_SDK_VERSION}.zip"
        CACHE STRING "Where the SDK is downloaded from")
    FetchContent_Declare(keel_sdk URL "${KEEL_SDK_URL}")
    FetchContent_MakeAvailable(keel_sdk)
    set(keel_from "${keel_sdk_SOURCE_DIR}")
else()
    set(keel_from "${KEEL_SDK}")
endif()
find_package(Keel ${KEEL_SDK_VERSION} CONFIG REQUIRED PATHS "${keel_from}/sdk" NO_DEFAULT_PATH)

# mod.ini, settings.ini, content, textures and paks go along by themselves. Add ASSETS for other files and folders.
keel_add_mod(@NAME@ SOURCES src/@NAME@.cpp)
