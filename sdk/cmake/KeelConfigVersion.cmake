# SPDX-License-Identifier: MIT-0
# The version is the one of the headers, so there is nothing to forget here.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../../include/keel/version.h" _keel_line REGEX "#define KEEL_VERSION \"")
string(REGEX MATCH "\"([0-9]+\\.[0-9]+\\.[0-9]+)" _keel_match "${_keel_line}")
set(PACKAGE_VERSION "${CMAKE_MATCH_1}")
# A newer SDK builds everything made for an older one with the same first number.
if(PACKAGE_VERSION VERSION_LESS PACKAGE_FIND_VERSION)
    set(PACKAGE_VERSION_COMPATIBLE FALSE)
else()
    string(REGEX MATCH "^[0-9]+" _keel_major "${PACKAGE_VERSION}")
    if(PACKAGE_FIND_VERSION_MAJOR STREQUAL "" OR _keel_major EQUAL PACKAGE_FIND_VERSION_MAJOR)
        set(PACKAGE_VERSION_COMPATIBLE TRUE)
    else()
        set(PACKAGE_VERSION_COMPATIBLE FALSE)
    endif()
    if(PACKAGE_VERSION VERSION_EQUAL PACKAGE_FIND_VERSION)
        set(PACKAGE_VERSION_EXACT TRUE)
    endif()
endif()
