cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The firmware's version, which the device compares with the one the hub offers.
# A release build passes it from its tag: vX.Y.Z builds with -DPROJECT_VER=X.Y.Z.
# Any other build takes `git describe` as ESP-IDF would, with the tag's v dropped
# so a local build of a release tag reports that release. safe.directory lets git
# read the checkout from the docker image, which runs as another user; without it
# ESP-IDF falls back to the version "1".
if(NOT DEFINED PROJECT_VER)
    execute_process(
        COMMAND git -c safe.directory=* describe --always --tags --dirty --match "v[0-9]*"
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
        OUTPUT_VARIABLE _describe
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _describe_rc
        ERROR_QUIET)
    if(_describe_rc EQUAL 0 AND _describe)
        string(REGEX REPLACE "^v" "" PROJECT_VER "${_describe}")
    endif()
    # A commit or checkout changes these, and must change the version without a
    # manual reconfigure. A new tag does not: run `idf.py reconfigure` after one.
    foreach(_git_file .git/HEAD .git/logs/HEAD)
        if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/${_git_file}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/${_git_file}")
        endif()
    endforeach()
endif()

project(pihome-sensor-node)
