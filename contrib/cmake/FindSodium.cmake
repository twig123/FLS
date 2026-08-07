# - Find Sodium (libsodium)
# This module defines
# sodium_LIBRARIES, sodium_LIBRARY_RELEASE, sodium_INCLUDE_DIRS
# sodium_FOUND, If false, do not try to use sodium

if($ENV{target} MATCHES "Windows")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/depends/$ENV{triple}")
        set(sodium_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/depends/$ENV{triple}/include")
        set(sodium_LIBRARY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/depends/$ENV{triple}/lib/libsodium.a")
    endif()
else()
    set(sodium_EXTRA_PREFIXES /usr/local /opt/local "$ENV{HOME}")
    foreach(prefix ${sodium_EXTRA_PREFIXES})
        list(APPEND sodium_INCLUDE_PATHS "${prefix}/include")
        list(APPEND sodium_LIB_PATHS "${prefix}/lib")
    endforeach()

    find_path(sodium_INCLUDE_DIRS sodium.h PATHS ${sodium_INCLUDE_PATHS})
    find_library(sodium_LIBRARY_RELEASE NAMES sodium PATHS ${sodium_LIB_PATHS})
endif()

if (sodium_LIBRARY_RELEASE AND sodium_INCLUDE_DIRS)
    set(sodium_FOUND TRUE)
    set(sodium_LIBRARIES ${sodium_LIBRARY_RELEASE})
else ()
    set(sodium_FOUND FALSE)
endif ()

if (sodium_FOUND)
    if (NOT sodium_FIND_QUIETLY)
        message(STATUS "Found sodium: ${sodium_LIBRARY_RELEASE}")
    endif ()
else ()
    if (sodium_FIND_REQUIRED)
        message(FATAL_ERROR "Could NOT find sodium.")
    endif ()
    message(STATUS "sodium NOT found.")
endif ()

mark_as_advanced(
        sodium_LIBRARY_RELEASE
        sodium_INCLUDE_DIRS
)
