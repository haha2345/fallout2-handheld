# Re-run CMake configure automatically whenever HEAD, the active branch ref, or
# packed-refs change so generated/platform/git_version.h never embeds a stale hash.
execute_process(
    COMMAND git rev-parse --git-path HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE _GIT_HEAD_PATH
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(_GIT_HEAD_PATH)
    get_filename_component(_GIT_HEAD_ABS "${_GIT_HEAD_PATH}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(EXISTS "${_GIT_HEAD_ABS}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_GIT_HEAD_ABS}")
    endif()
    execute_process(
        COMMAND git rev-parse --symbolic-full-name HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE _GIT_SYM_REF
        ERROR_QUIET
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(_GIT_SYM_REF AND NOT _GIT_SYM_REF STREQUAL "HEAD")
        execute_process(
            COMMAND git rev-parse --git-path "${_GIT_SYM_REF}"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            OUTPUT_VARIABLE _GIT_REF_PATH
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(_GIT_REF_PATH)
            get_filename_component(_GIT_REF_ABS "${_GIT_REF_PATH}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            if(EXISTS "${_GIT_REF_ABS}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_GIT_REF_ABS}")
            endif()
        endif()
    endif()
    execute_process(
        COMMAND git rev-parse --git-path packed-refs
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE _GIT_PACKED_REFS
        ERROR_QUIET
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(_GIT_PACKED_REFS)
        get_filename_component(_GIT_PACKED_REFS_ABS "${_GIT_PACKED_REFS}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(EXISTS "${_GIT_PACKED_REFS_ABS}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_GIT_PACKED_REFS_ABS}")
        endif()
    endif()
endif()

# Get author name
execute_process(
    COMMAND git log -1 --pretty=format:%an
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE AUTHOR
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Get current branch
execute_process(
    COMMAND git branch --show-current
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE BRANCH
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Get hash of the latest commit
execute_process(
    COMMAND git log --pretty=format:%h -n 1
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Get last tag
execute_process(
    COMMAND git describe --tags --abbrev=0
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE LATEST_TAG
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Get date of the latest commit
execute_process(
    COMMAND git log -1 --date=format:"%b %d %Y %H:%M:%S" --pretty=format:%cd
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE DATE
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Source tree without git history (e.g. downloaded as a ZIP archive)
if(NOT DATE)
    string(TIMESTAMP DATE "\"%b %d %Y %H:%M:%S\"")
endif()

# Define a variable for CI_BUILD
set(CI_BUILD 0)

# Create git_version.h file in the build tree (avoid dirtying the source tree)
set(FALLOUT_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/git_version.h")
    message(WARNING "Stale source-tree ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/git_version.h detected; remove it so builds use ${FALLOUT_GENERATED_INCLUDE_DIR}/platform/git_version.h")
endif()
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/git_version.h.in
    "${FALLOUT_GENERATED_INCLUDE_DIR}/platform/git_version.h"
)
