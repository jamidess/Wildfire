# -*- cmake -*-
# Construct the viewer version number based on the indra/VIEWER_VERSION file

if (NOT DEFINED VIEWER_SHORT_VERSION) # will be true in indra/, false in indra/newview/
    set(VIEWER_CHANNEL "Wildfire Beta" CACHE STRING "Viewer Channel Name")
    if(NOT VIEWER_CHANNEL MATCHES "^Wildfire( [A-Za-z0-9_-]+)*$")
        message(FATAL_ERROR "Use a Wildfire channel, for example 'Wildfire Beta'.")
    endif()
    # Wildfire uses its own semantic version file (VIEWER_VERSION_WILDFIRE.txt)
    # while preserving upstream Firestorm (VIEWER_VERSION_FS.txt) and Linden Lab
    # (VIEWER_VERSION.txt) versions for About parity display and UI generation labels.
    set(VIEWER_VERSION_BASE_FILE "${CMAKE_CURRENT_SOURCE_DIR}/newview/VIEWER_VERSION_WILDFIRE.txt")

    if ( EXISTS ${VIEWER_VERSION_BASE_FILE} )
        file(STRINGS ${VIEWER_VERSION_BASE_FILE} VIEWER_SHORT_VERSION REGEX "^[0-9]+\\.[0-9]+\\.[0-9]+")
        string(REGEX REPLACE "^([0-9]+)\\.[0-9]+\\.[0-9]+" "\\1" VIEWER_VERSION_MAJOR ${VIEWER_SHORT_VERSION})
        string(REGEX REPLACE "^[0-9]+\\.([0-9]+)\\.[0-9]+" "\\1" VIEWER_VERSION_MINOR ${VIEWER_SHORT_VERSION})
        string(REGEX REPLACE "^[0-9]+\\.[0-9]+\\.([0-9]+)" "\\1" VIEWER_VERSION_PATCH ${VIEWER_SHORT_VERSION})
        include(FiredodoIdentity)
        firedodo_build_id(VIEWER_VERSION_REVISION "${CMAKE_CURRENT_SOURCE_DIR}/.."
            "${VIEWER_CHANNEL}|${CMAKE_BUILD_TYPE}|${ADDRESS_SIZE}|${OPENSIM}|${HAVOK_TPV}|${USE_AVX_OPTIMIZATION}|${USE_AVX2_OPTIMIZATION}|${TESTBUILD}|${TESTBUILDPERIOD}")
        # Windows' fixed VERSIONINFO fields are 16-bit. The string fields,
        # login protocol and About window retain the complete build number.
        math(EXPR VIEWER_VERSION_RESOURCE_BUILD "${VIEWER_VERSION_REVISION} % 65536")
        message(STATUS "Building '${VIEWER_CHANNEL}' Version ${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION}")
    else ( EXISTS ${VIEWER_VERSION_BASE_FILE} )
        message(SEND_ERROR "Cannot get viewer version from '${VIEWER_VERSION_BASE_FILE}'") 
    endif ( EXISTS ${VIEWER_VERSION_BASE_FILE} )

    # Upstream Firestorm base version and viewer generation (for About & UI mode labels)
    set(VIEWER_VERSION_FS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/newview/VIEWER_VERSION_FS.txt")
    set(VIEWER_VERSION_FS "unknown")
    set(VIEWER_VERSION_FS_MAJOR 7)
    if (EXISTS ${VIEWER_VERSION_FS_FILE})
        file(STRINGS ${VIEWER_VERSION_FS_FILE} VIEWER_VERSION_FS LIMIT_COUNT 1)
        string(STRIP "${VIEWER_VERSION_FS}" VIEWER_VERSION_FS)
        if (VIEWER_VERSION_FS MATCHES "^([0-9]+)\\.[0-9]+\\.[0-9]+")
            set(VIEWER_VERSION_FS_MAJOR "${CMAKE_MATCH_1}")
        endif ()
        message(STATUS "Upstream Firestorm base version: ${VIEWER_VERSION_FS} (generation ${VIEWER_VERSION_FS_MAJOR})")
    endif ()

    # <FS:PP>
    set(VIEWER_VERSION_LL_FILE "${CMAKE_CURRENT_SOURCE_DIR}/newview/VIEWER_VERSION.txt")
    if (EXISTS ${VIEWER_VERSION_LL_FILE})
        file(STRINGS ${VIEWER_VERSION_LL_FILE} VIEWER_VERSION_LL LIMIT_COUNT 1)
        string(STRIP "${VIEWER_VERSION_LL}" VIEWER_VERSION_LL)
        message(STATUS "Upstream viewer version: ${VIEWER_VERSION_LL}")
    endif ()
    # </FS:PP>

    # Wildfire: refresh git commit hash dynamically so binary About/version strings match current HEAD.
    find_package(Git QUIET)
    if (Git_FOUND)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" rev-parse --short=10 HEAD
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
            RESULT_VARIABLE _wildfire_git_status
            OUTPUT_VARIABLE _wildfire_git_hash
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if (_wildfire_git_status EQUAL 0 AND _wildfire_git_hash MATCHES "^[0-9a-fA-F]+$")
            set(VIEWER_VERSION_GITHASH "\"${_wildfire_git_hash}\"" CACHE STRING "Git commit hash" FORCE)
            message(STATUS "Wildfire git commit hash: ${_wildfire_git_hash}")
        endif ()
    endif ()
    if (NOT DEFINED VIEWER_VERSION_GITHASH OR "${VIEWER_VERSION_GITHASH}" STREQUAL "")
        set(VIEWER_VERSION_GITHASH "\"unknown\"")
    endif ()

    set(VIEWER_CHANNEL_VERSION_DEFINES
        "LL_VIEWER_CHANNEL=${VIEWER_CHANNEL}"
        "LL_VIEWER_VERSION_MAJOR=${VIEWER_VERSION_MAJOR}"
        "LL_VIEWER_VERSION_MINOR=${VIEWER_VERSION_MINOR}"
        "LL_VIEWER_VERSION_PATCH=${VIEWER_VERSION_PATCH}"
        "LL_VIEWER_VERSION_BUILD=${VIEWER_VERSION_REVISION}"
        "FS_VIEWER_VERSION_GITHASH=${VIEWER_VERSION_GITHASH}"
        "LLBUILD_CONFIG=\"${CMAKE_BUILD_TYPE}\""
        )
endif (NOT DEFINED VIEWER_SHORT_VERSION)
