# Prebuilt app libraries (issue #1832).
#
# third_party/prebuilt/win-x64/ holds release builds of gosurvey_pdf, gosurvey_io, gosurvey_domain and
# gosurvey_qt_frontend so a cold build takes seconds. Each is stored with <name>.inputs: a fingerprint of
# everything that went into it. A library is used only while the current tree gives the same
# fingerprint; otherwise it is built from source, so a stale snapshot can never stand in for the code.
#
# The fingerprint covers the library's own sources, every header under src/, cmake/ and third_party/, the
# build files that set its flags, the generated Version.hpp, the toolset and the options that change its
# objects.
# Files are hashed with `git hash-object`, which normalizes line endings, so every checkout agrees.
# Refresh the libraries and their fingerprints with tools/update-prebuilt-libs.ps1.

get_property(_gosurvey_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(GOSURVEY_PREBUILT_FINGERPRINTS "${CMAKE_BINARY_DIR}/prebuilt-fingerprints")
file(MAKE_DIRECTORY "${GOSURVEY_PREBUILT_FINGERPRINTS}")
find_package(Git QUIET)

# Sets <out> to the fingerprint of library <name>, or to "" when it cannot be computed (no git).
# Always writes it to ${GOSURVEY_PREBUILT_FINGERPRINTS}/<name>.inputs for the refresh script.
function(gosurvey_prebuilt_fingerprint out name)
  cmake_parse_arguments(P "" "" "SOURCES;BUILD_FILES;EXTRA" ${ARGN})
  set(${out} "" PARENT_SCOPE)
  file(REMOVE "${GOSURVEY_PREBUILT_FINGERPRINTS}/${name}.inputs")
  if(NOT GIT_FOUND)
    return()
  endif()
  get_property(headers GLOBAL PROPERTY GOSURVEY_PREBUILT_HEADERS)
  if(NOT headers)
    file(GLOB_RECURSE headers RELATIVE "${CMAKE_SOURCE_DIR}"
      "${CMAKE_SOURCE_DIR}/src/*.h" "${CMAKE_SOURCE_DIR}/src/*.hpp" "${CMAKE_SOURCE_DIR}/src/*.inl"
      "${CMAKE_SOURCE_DIR}/src/*.in" "${CMAKE_SOURCE_DIR}/cmake/*.hpp"
      "${CMAKE_SOURCE_DIR}/third_party/*.h" "${CMAKE_SOURCE_DIR}/third_party/*.hpp"
      "${CMAKE_SOURCE_DIR}/third_party/*.hh" "${CMAKE_SOURCE_DIR}/third_party/*.inl")
    set_property(GLOBAL PROPERTY GOSURVEY_PREBUILT_HEADERS "${headers}")
  endif()
  set(files ${P_SOURCES} ${headers} ${P_BUILD_FILES}
    CMakeLists.txt cmake/Compiler.cmake cmake/ThirdParty.cmake cmake/PrebuiltAppLibs.cmake)
  list(REMOVE_DUPLICATES files)
  list(SORT files)
  list(JOIN files "\n" paths)
  set(paths_file "${GOSURVEY_PREBUILT_FINGERPRINTS}/${name}.paths")
  file(WRITE "${paths_file}" "${paths}\n")
  execute_process(COMMAND "${GIT_EXECUTABLE}" hash-object --stdin-paths
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" INPUT_FILE "${paths_file}"
    OUTPUT_VARIABLE blobs RESULT_VARIABLE rc ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  string(REPLACE "\n" ";" blobs "${blobs}")
  list(LENGTH files file_count)
  list(LENGTH blobs blob_count)
  if(NOT rc EQUAL 0 OR NOT file_count EQUAL blob_count)
    return()
  endif()
  file(READ "${CMAKE_BINARY_DIR}/generated/Version.hpp" version)
  string(REPLACE "\r" "" version "${version}")
  set(text "toolset=${MSVC_TOOLSET_VERSION}\nanalyze=${GOSURVEY_ENABLE_ANALYZE}\n")
  string(APPEND text "symbols=${GOSURVEY_RELEASE_SYMBOLS}\n${P_EXTRA}\n${version}\n")
  foreach(file blob IN ZIP_LISTS files blobs)
    string(APPEND text "${blob} ${file}\n")
  endforeach()
  string(SHA256 fingerprint "${text}")
  file(WRITE "${GOSURVEY_PREBUILT_FINGERPRINTS}/${name}.inputs" "${fingerprint}\n")
  set(${out} "${fingerprint}" PARENT_SCOPE)
endfunction()

# Sets <out> to TRUE when GOSURVEY_PREBUILT_APP_LIBS is on, the build is a single-config Release
# build, library <name> is present (as <name>.lib or <name>_1.lib, <name>_2.lib, ...) and its stored
# fingerprint matches the current tree. Arguments after <name> are passed to gosurvey_prebuilt_fingerprint.
function(gosurvey_prebuilt_current out name)
  set(${out} FALSE PARENT_SCOPE)
  gosurvey_prebuilt_fingerprint(fingerprint ${name} ${ARGN})
  if(NOT GOSURVEY_PREBUILT_APP_LIBS)
    return()
  endif()
  if(_gosurvey_multi_config OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    message(STATUS "Prebuilt ${name}: not used for a ${CMAKE_BUILD_TYPE} build; building from source.")
    return()
  endif()
  set(stamp "${GOSURVEY_PREBUILT}/${name}.inputs")
  if(NOT EXISTS "${GOSURVEY_PREBUILT}/${name}.lib" AND NOT EXISTS "${GOSURVEY_PREBUILT}/${name}_1.lib")
    set(reason "the library is missing")
  elseif(NOT EXISTS "${stamp}")
    set(reason "it has no ${name}.inputs fingerprint")
  elseif(NOT fingerprint)
    set(reason "git is not available to fingerprint the source")
  else()
    file(READ "${stamp}" stored)
    string(STRIP "${stored}" stored)  # a CRLF checkout must compare equal
    if(stored STREQUAL fingerprint)
      set(${out} TRUE PARENT_SCOPE)
      return()
    endif()
    set(reason "the source has changed since it was built")
  endif()
  message(STATUS "Prebuilt ${name}: ${reason}; building from source. "
                 "Refresh with tools/update-prebuilt-libs.ps1.")
endfunction()

# Imports prebuilt library <name> as target <name>: one .lib, or the parts <name>_1.lib, <name>_2.lib, ...
# that tools/update-prebuilt-libs.ps1 writes for a library too large for GitHub.
function(gosurvey_import_prebuilt_app_lib name)
  cmake_parse_arguments(P "" "" "INCLUDE;LINK;DEFINITIONS" ${ARGN})
  if(EXISTS "${GOSURVEY_PREBUILT}/${name}.lib")
    gosurvey_prebuilt_library(${name} "${GOSURVEY_PREBUILT}/${name}.lib")
  else()
    add_library(${name} INTERFACE)
    set(part 1)
    while(EXISTS "${GOSURVEY_PREBUILT}/${name}_${part}.lib")
      gosurvey_prebuilt_library(${name}_${part} "${GOSURVEY_PREBUILT}/${name}_${part}.lib")
      target_link_libraries(${name} INTERFACE ${name}_${part})
      math(EXPR part "${part} + 1")
    endwhile()
  endif()
  if(P_INCLUDE)
    set_property(TARGET ${name} APPEND PROPERTY INTERFACE_INCLUDE_DIRECTORIES ${P_INCLUDE})
  endif()
  if(P_LINK)
    set_property(TARGET ${name} APPEND PROPERTY INTERFACE_LINK_LIBRARIES ${P_LINK})
  endif()
  if(P_DEFINITIONS)
    set_property(TARGET ${name} APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS ${P_DEFINITIONS})
  endif()
endfunction()
