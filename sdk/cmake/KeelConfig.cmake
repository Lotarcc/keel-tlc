# SPDX-License-Identifier: MIT-0
# Builds mods for Keel with CMake.
#
#   find_package(Keel 0.9 CONFIG REQUIRED PATHS "<unpacked SDK>/sdk" NO_DEFAULT_PATH)
#   keel_add_mod(MyMod SOURCES src/MyMod.cpp ASSETS model sounds LIBS user32)
#
# keel_add_mod makes three targets:
#   MyMod           builds <build folder>/mods/MyMod, a folder that is ready to install
#   MyMod-install   and installs it into the game, with keelctl if there is one, else by copying it
#   MyMod-zip       packs <build folder>/MyMod-<version>.zip, laid out from the game folder, for other people
# and takes these files along by itself if they are there: mod.ini settings.ini config.ini content textures paks.
# Everything else a player needs goes into ASSETS: files and folders next to CMakeLists.txt.
#
# Variables, all optional:
#   KEEL_GAME       the game's folder, .../steamapps/common/Voyage. Also read from the environment.
#   KEELCTL         the command line, keelctl.exe
include_guard(GLOBAL)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Keel mods are built with Visual C++ for 64-bit Windows. Add -A x64, and use the C++ build tools of Visual Studio 2022 or newer.")
endif()
get_property(_keel_many GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _keel_many AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release or RelWithDebInfo" FORCE)
endif()

get_filename_component(KEEL_SDK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT EXISTS "${KEEL_SDK_ROOT}/include/keel/keel.hpp")
    message(FATAL_ERROR "The Keel SDK is not complete: ${KEEL_SDK_ROOT}/include/keel/keel.hpp is missing.")
endif()
set(_KEEL_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

set(KEEL_GAME "$ENV{KEEL_GAME}" CACHE PATH "The game's folder, .../steamapps/common/Voyage. Empty: Steam's own library")
find_program(KEELCTL keelctl HINTS "${KEEL_GAME}/Voyage/Binaries/Win64/keel" DOC "Keel's command line, optional")

# The headers and what they need, for anybody who does not want keel_add_mod.
if(NOT TARGET Keel::sdk)
    add_library(Keel::sdk INTERFACE IMPORTED GLOBAL)
    target_include_directories(Keel::sdk INTERFACE "${KEEL_SDK_ROOT}/include")
    target_compile_features(Keel::sdk INTERFACE cxx_std_20)
    target_compile_options(Keel::sdk INTERFACE /utf-8 /permissive- /Zc:preprocessor /EHsc)
endif()

function(keel_add_mod name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;ASSETS;LIBS")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "keel_add_mod(${name}): '${arg_UNPARSED_ARGUMENTS}' does not belong here. Expected SOURCES, ASSETS or LIBS first.")
    endif()
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "keel_add_mod(${name}): SOURCES is missing.")
    endif()
    # the name becomes the DLL, the folder in keel\mods and the id
    if(NOT name MATCHES "^[A-Za-z][A-Za-z0-9_]*$")
        message(FATAL_ERROR "keel_add_mod: '${name}' does not work as the id of a mod. Use English letters, digits and _, starting with a letter.")
    endif()

    # ------------------------------------------------ what goes along
    set(source "${CMAKE_CURRENT_SOURCE_DIR}")
    set(items)
    foreach(item mod.ini settings.ini config.ini content textures paks)
        if(EXISTS "${source}/${item}")
            list(APPEND items "${item}")
        endif()
    endforeach()
    foreach(item IN LISTS arg_ASSETS)
        if(IS_ABSOLUTE "${item}" OR item MATCHES "(^|/)\\.\\.(/|$)")
            message(FATAL_ERROR "keel_add_mod(${name}): the asset ${item} must lie next to CMakeLists.txt or below it.")
        elseif(NOT EXISTS "${source}/${item}")
            message(FATAL_ERROR "keel_add_mod(${name}): there is no asset ${source}/${item}")
        endif()
        list(APPEND items "${item}")
    endforeach()
    list(REMOVE_DUPLICATES items)

    set(version "0.0.0")
    if(EXISTS "${source}/mod.ini")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}/mod.ini")
        file(STRINGS "${source}/mod.ini" lines REGEX "^[ \t]*(version|id)[ \t]*=")
        foreach(line IN LISTS lines)
            string(REGEX MATCH "^[ \t]*(version|id)[ \t]*=[ \t]*(.*)$" _ "${line}")
            string(STRIP "${CMAKE_MATCH_2}" value)
            if(CMAKE_MATCH_1 STREQUAL "version" AND value)
                set(version "${value}")
            elseif(CMAKE_MATCH_1 STREQUAL "id" AND value AND NOT value STREQUAL name)
                message(FATAL_ERROR "mod.ini says id = ${value}, but keel_add_mod is called for ${name}. They must be equal.")
            endif()
        endforeach()
    else()
        message(WARNING "keel_add_mod(${name}): there is no mod.ini, so players see neither a version nor an author.")
    endif()

    # ------------------------------------------------ the DLL
    set(mod_dir "${CMAKE_BINARY_DIR}/mods/${name}")
    add_library(${name} MODULE ${arg_SOURCES})
    target_link_libraries(${name} PRIVATE Keel::sdk user32 ${arg_LIBS})
    target_compile_definitions(${name} PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    # /Zi and /DEBUG: symbols, to read crash reports. They stay out of the mod's folder.
    target_compile_options(${name} PRIVATE /W4 /MP /Zi)
    # PDBALTPATH: only the name of the .pdb goes into the DLL, not the folder on your PC it was built in
    target_link_options(${name} PRIVATE /DEBUG /INCREMENTAL:NO /OPT:REF /OPT:ICF "/PDBALTPATH:${name}.pdb")
    set_target_properties(${name} PROPERTIES
        OUTPUT_NAME "${name}"
        PREFIX ""
        SUFFIX ".dll"
        CXX_EXTENSIONS OFF
        # the C++ library goes into the DLL: players need nothing extra
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        LIBRARY_OUTPUT_DIRECTORY "$<1:${mod_dir}>"
        ARCHIVE_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/symbols>"
        PDB_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/symbols>")

    # ------------------------------------------------ the folder, the install and the archive
    # The steps read their values from a file, so that no path has to survive a command line.
    set(plan "${CMAKE_BINARY_DIR}/keel/${name}.cmake")
    file(CONFIGURE OUTPUT "${plan}" @ONLY CONTENT [[
set(NAME [==[@name@]==])
set(VERSION [==[@version@]==])
set(SOURCE [==[@source@]==])
set(ITEMS [==[@items@]==])
set(MOD_DIR [==[@mod_dir@]==])
set(BUILD [==[@CMAKE_BINARY_DIR@]==])
set(KEELCTL [==[@KEELCTL@]==])
set(GAME [==[@KEEL_GAME@]==])
]])
    set(step "${CMAKE_COMMAND}" "-DPLAN=${plan}")
    set(script -P "${_KEEL_CMAKE_DIR}/KeelSteps.cmake")
    # every time, not only after a change of the code: the files next to it may have changed
    add_custom_target(${name}-files COMMAND ${step} -DSTEP=files ${script} VERBATIM)
    add_dependencies(${name} ${name}-files)
    add_custom_target(${name}-install COMMAND ${step} -DSTEP=install ${script} VERBATIM)
    add_custom_target(${name}-zip COMMAND ${step} -DSTEP=zip ${script} VERBATIM)
    add_dependencies(${name}-install ${name})
    add_dependencies(${name}-zip ${name})
    set_target_properties(${name}-files ${name}-install ${name}-zip PROPERTIES FOLDER "Keel")
endfunction()
