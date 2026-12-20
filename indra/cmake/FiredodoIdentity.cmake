# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
# Firedodo's build number identifies source contents, including local edits.
# Keep it within 60 bits so it is safe in the viewer's U64 and CMake arithmetic.
set(FIREDODO_SOURCE_ID_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../../scripts/firedodo_source_id.py")
function(firedodo_build_id output root flavor)
    if(CMAKE_SCRIPT_MODE_FILE)
        file(GLOB_RECURSE inputs LIST_DIRECTORIES FALSE
            "${root}/indra/*" "${root}/scripts/*" "${root}/third_party/*")
    else()
        file(GLOB_RECURSE inputs CONFIGURE_DEPENDS LIST_DIRECTORIES FALSE
            "${root}/indra/*" "${root}/scripts/*" "${root}/third_party/*")
    endif()
    foreach(name autobuild.xml build.sh build_firedodo.ps1)
        if(EXISTS "${root}/${name}")
            list(APPEND inputs "${root}/${name}")
        endif()
    endforeach()
    # Python bytecode and compiler diagnostics are not source inputs.
    list(FILTER inputs EXCLUDE REGEX "(/\\.git/|/__pycache__/|\\.pyc$|\\.log$|\\.obj$|\\.exe$|\\.pdb$|\\.shaderbin$|-compiled\\.glsl$)")
    list(SORT inputs)
    if(DEFINED ENV{PYTHON})
        set(identity_python "$ENV{PYTHON}")
    elseif(PYTHON_EXECUTABLE)
        set(identity_python "${PYTHON_EXECUTABLE}")
    else()
        find_program(identity_python NAMES python python3 REQUIRED)
    endif()
    if(NOT FIREDODO_IDENTITY_INPUT_DIR)
        set(FIREDODO_IDENTITY_INPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/firedodo-identity")
    endif()
    file(MAKE_DIRECTORY "${FIREDODO_IDENTITY_INPUT_DIR}")
    string(REPLACE ";" "\n" input_list "${inputs}")
    file(WRITE "${FIREDODO_IDENTITY_INPUT_DIR}/inputs.txt" "${input_list}\n")
    execute_process(COMMAND "${identity_python}"
        "${FIREDODO_SOURCE_ID_SCRIPT}"
        --root "${root}" --inputs "${FIREDODO_IDENTITY_INPUT_DIR}/inputs.txt" --flavor "${flavor}"
        RESULT_VARIABLE status OUTPUT_VARIABLE number ERROR_VARIABLE error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status EQUAL 0 OR NOT number MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Cannot derive Firedodo source identity: ${error}")
    endif()
    # The VS compiler tracker can lose transitive header reads behind a PCH.
    # An independent header-only compile definition makes those edits change
    # every viewer/PCH command, without rebuilding all TUs for cpp/asset edits.
    execute_process(COMMAND "${identity_python}"
        "${FIREDODO_SOURCE_ID_SCRIPT}"
        --root "${root}" --inputs "${FIREDODO_IDENTITY_INPUT_DIR}/inputs.txt"
        --flavor "${flavor}" --headers-only
        RESULT_VARIABLE header_status OUTPUT_VARIABLE header_number ERROR_VARIABLE header_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT header_status EQUAL 0 OR NOT header_number MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Cannot derive Firedodo viewer header identity: ${header_error}")
    endif()
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        # MSBuild decodes percent escapes in inherited resource filenames,
        # turning e.g. '%3A' into an invalid ':'. The build check covers these.
        set(dependencies "${inputs}")
        if(WIN32)
            list(FILTER dependencies EXCLUDE REGEX "(%|^[A-Za-z]:.*:)")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${dependencies})
        add_custom_target(firedodo_check_identity
            COMMAND "${identity_python}" "${FIREDODO_SOURCE_ID_SCRIPT}"
                --root "${root}" --inputs "${FIREDODO_IDENTITY_INPUT_DIR}/inputs.txt"
                --flavor "${flavor}" --expected "${number}"
            COMMENT "Checking Firedodo source identity" VERBATIM)
    endif()
    set(${output} "${number}" PARENT_SCOPE)
    set(FIREDODO_VIEWER_HEADER_ABI_ID "${header_number}" PARENT_SCOPE)
endfunction()
