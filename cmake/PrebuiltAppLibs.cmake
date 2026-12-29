# Prebuilt app libraries (issues #1832, #1836).
#
# Release builds of gosurvey_pdf, gosurvey_io, gosurvey_domain and gosurvey_qt_frontend make a cold build
# take seconds. Only their fingerprints are in the repository: third_party/prebuilt/win-x64/<name>.inputs.
# The libraries themselves are files on the rolling `prebuilt-app-libs` GitHub release, which every refresh
# replaces, so only the newest copy is kept (a cached copy no checkout uses is dropped after a week). A library is used only while the current tree gives
# the fingerprint its .inputs records; it is then downloaded once into a per-user cache, checked against
# the SHA-256 recorded next to each file, and linked. Otherwise (source changed, file gone from the
# release, offline, checksum mismatch) it is built from source, so a stale copy can never stand in for
# the code.
#
# The fingerprint covers the library's own sources, every header under src/, cmake/ and third_party/, the
# build files that set its flags, the generated Version.hpp, the exact compiler version, the release flags
# and runtime, and the options that change its objects. Files are hashed with `git hash-object`, which
# normalizes line endings, so every checkout agrees. While a library is taken prebuilt, its inputs are
# configure dependencies: editing one re-runs this check on the next build.
#
# <name>.inputs: the fingerprint on the first line, then one "<sha256> <file>" line per .lib file.
# Refresh the libraries, the release and the fingerprints with tools/update-prebuilt-libs.ps1.

get_property(_gosurvey_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(GOSURVEY_PREBUILT_FINGERPRINTS "${CMAKE_BINARY_DIR}/prebuilt-fingerprints")
file(MAKE_DIRECTORY "${GOSURVEY_PREBUILT_FINGERPRINTS}")
find_package(Git QUIET)

set(GOSURVEY_PREBUILT_URL "https://github.com/chetjones003/GoSurvey/releases/download/prebuilt-app-libs"
  CACHE STRING "Where the prebuilt app libraries named in third_party/prebuilt/win-x64/*.inputs are downloaded from")
if(DEFINED ENV{LOCALAPPDATA})
  set(_gosurvey_prebuilt_cache_default "$ENV{LOCALAPPDATA}/GoSurvey/prebuilt-app-libs")
else()
  set(_gosurvey_prebuilt_cache_default "${CMAKE_BINARY_DIR}/prebuilt-app-libs")
endif()
set(GOSURVEY_PREBUILT_CACHE "${_gosurvey_prebuilt_cache_default}"
  CACHE PATH "Per-user cache of downloaded prebuilt app libraries, shared by every worktree")

# Sets <out> to the fingerprint of library <name>, or to "" when it cannot be computed (no git), and
# <out>_FILES to the files it covers. Always writes it to ${GOSURVEY_PREBUILT_FINGERPRINTS}/<name>.inputs
# for the refresh script.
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
  set(${out}_FILES "${files}" PARENT_SCOPE)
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
  if(GOSURVEY_FAST_DEV_BUILD)
    set(_fast_dev_build "ON")
  else()
    set(_fast_dev_build "OFF")
  endif()
  set(text "compiler=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}\n")
  string(APPEND text "flags=${CMAKE_CXX_FLAGS}|${CMAKE_CXX_FLAGS_RELEASE}|${CMAKE_C_FLAGS}|${CMAKE_C_FLAGS_RELEASE}\n")
  string(APPEND text "runtime=${CMAKE_MSVC_RUNTIME_LIBRARY}\nanalyze=${GOSURVEY_ENABLE_ANALYZE}\n")
  string(APPEND text "symbols=${GOSURVEY_RELEASE_SYMBOLS}\nfast_dev_build=${_fast_dev_build}\n${P_EXTRA}\n${version}\n")
  foreach(file blob IN ZIP_LISTS files blobs)
    string(APPEND text "${blob} ${file}\n")
  endforeach()
  string(SHA256 fingerprint "${text}")
  file(WRITE "${GOSURVEY_PREBUILT_FINGERPRINTS}/${name}.inputs" "${fingerprint}\n")
  set(${out} "${fingerprint}" PARENT_SCOPE)
endfunction()

# Runs `cmake -E <args>` and sets <ok> to whether it succeeded, and <ok>_OUTPUT to what it printed. The
# file() commands stop configure when the cache cannot be written; this lets it build from source instead.
function(_gosurvey_prebuilt_fs ok)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output
    ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(result EQUAL 0)
    set(${ok} TRUE PARENT_SCOPE)
  else()
    set(${ok} FALSE PARENT_SCOPE)
  endif()
  set(${ok}_OUTPUT "${output}" PARENT_SCOPE)
endfunction()

# Sets <out> to the SHA-256 of <path>, or to "" when it cannot be read.
function(_gosurvey_prebuilt_sha256 out path)
  set(${out} "" PARENT_SCOPE)
  _gosurvey_prebuilt_fs(read sha256sum "${path}")
  if(read AND read_OUTPUT MATCHES "^([0-9a-f]+) ")
    set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  endif()
endfunction()

# Makes <file> with SHA-256 <sha> of library <name> available in the cache, downloading it when needed.
# Sets <out> to its path, or to "" with <out>_ERROR set when it cannot be had.
function(_gosurvey_prebuilt_fetch out name sha file)
  set(${out} "" PARENT_SCOPE)
  set(path "${GOSURVEY_PREBUILT_CACHE}/${name}/${file}")
  # <file>.<sha256>.ok, newer than <file>, records that <file> was checked against that very checksum, so a
  # reconfigure does not re-hash ~450 MB. Touching it on every use tells the pruning the file is still wanted.
  set(checked "${path}.${sha}.ok")
  if(EXISTS "${path}")
    if(EXISTS "${checked}" AND NOT "${path}" IS_NEWER_THAN "${checked}")
      _gosurvey_prebuilt_fs(touched touch "${checked}")
      set(${out} "${path}" PARENT_SCOPE)
      return()
    endif()
    _gosurvey_prebuilt_sha256(have "${path}")
    if(have STREQUAL sha)
      _gosurvey_prebuilt_fs(touched touch "${checked}")
      set(${out} "${path}" PARENT_SCOPE)
      return()
    endif()
    _gosurvey_prebuilt_fs(removed rm -f "${path}" "${checked}")
    if(NOT removed)
      set(${out}_ERROR "the cached ${file} does not match its checksum and cannot be removed" PARENT_SCOPE)
      return()
    endif()
  endif()
  message(STATUS "Prebuilt ${name}: downloading ${file}")
  # A name of its own, so worktrees configuring at once never write the same partial file.
  string(RANDOM LENGTH 8 tag)
  set(partial "${path}.${tag}.download")
  # No EXPECTED_HASH: with it a failed download is a configure error instead of a fallback to source.
  file(DOWNLOAD "${GOSURVEY_PREBUILT_URL}/${file}" "${partial}"
    TLS_VERIFY ON STATUS status INACTIVITY_TIMEOUT 60)
  list(GET status 0 code)
  if(NOT code EQUAL 0)
    _gosurvey_prebuilt_fs(removed rm -f "${partial}")
    list(GET status 1 text)
    set(${out}_ERROR "${file} could not be downloaded (${text})" PARENT_SCOPE)
    return()
  endif()
  _gosurvey_prebuilt_sha256(got "${partial}")
  if(NOT got STREQUAL sha)
    _gosurvey_prebuilt_fs(removed rm -f "${partial}")
    set(${out}_ERROR "${file} downloaded with the wrong checksum" PARENT_SCOPE)
    return()
  endif()
  # Another configure may have stored the same file first; it was checked the same way.
  if(NOT EXISTS "${path}")
    _gosurvey_prebuilt_fs(renamed rename "${partial}" "${path}")
  endif()
  _gosurvey_prebuilt_fs(removed rm -f "${partial}")
  if(NOT EXISTS "${path}")
    set(${out}_ERROR "${file} could not be stored in ${GOSURVEY_PREBUILT_CACHE}" PARENT_SCOPE)
    return()
  endif()
  _gosurvey_prebuilt_fs(touched touch "${checked}")
  set(${out} "${path}" PARENT_SCOPE)
endfunction()

# Sets <out> to TRUE when GOSURVEY_PREBUILT_APP_LIBS is on, the build is a single-config Release build,
# the fingerprint <name>.inputs records matches the current tree, and every file it lists is in the cache
# with its recorded checksum (downloaded if needed). Removes cached files of <name> that the current
# <name>.inputs does not list once no checkout has used them for a week. Arguments after <name> are passed
# to gosurvey_prebuilt_fingerprint.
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
  set(stored "")
  set(files "")
  set(shas "")
  set(malformed FALSE)
  set(reason "")
  if(EXISTS "${stamp}")
    # Re-run configure when a refresh changes the fingerprint or the files.
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${stamp}")
    file(STRINGS "${stamp}" lines)
    list(TRANSFORM lines STRIP)  # a CRLF checkout must compare equal
    list(FILTER lines EXCLUDE REGEX "^$")
    if(lines)
      list(POP_FRONT lines stored)
      foreach(line IN LISTS lines)
        if(line MATCHES "^([0-9a-f]+) +([A-Za-z0-9_.-]+\\.lib)$")
          list(APPEND shas "${CMAKE_MATCH_1}")
          list(APPEND files "${CMAKE_MATCH_2}")
        else()
          set(malformed TRUE)
        endif()
      endforeach()
    endif()
  endif()
  if(NOT EXISTS "${stamp}")
    set(reason "it has no ${name}.inputs fingerprint")
  elseif(malformed OR NOT files)
    set(reason "${name}.inputs does not list its files as \"<sha256> <file>.lib\"")
  elseif(NOT fingerprint)
    set(reason "git is not available to fingerprint the source")
  elseif(NOT stored STREQUAL fingerprint)
    set(reason "its source, flags or compiler changed since it was built")
  endif()

  # Drop old copies: cached files this checkout does not name and that no checkout used for a week. The
  # cache is shared by every worktree, so a copy another branch still links is kept until it goes unused
  # (owner's decision on #1836). A file's last use is the newest time of it and its markers.
  set(dir "${GOSURVEY_PREBUILT_CACHE}/${name}")
  _gosurvey_prebuilt_fs(made make_directory "${dir}")
  if(NOT made AND NOT reason)
    set(reason "the download cache ${dir} cannot be created")
  endif()
  string(TIMESTAMP now "%s" UTC)
  file(GLOB cached RELATIVE "${dir}" "${dir}/*")
  set(unlisted "")
  foreach(entry IN LISTS cached)
    string(REGEX REPLACE "(\\.[0-9a-f]+\\.ok|\\.[A-Za-z0-9]+\\.download)$" "" base "${entry}")
    if(base IN_LIST files)
      continue()
    endif()
    file(TIMESTAMP "${dir}/${entry}" used "%s" UTC)
    string(MAKE_C_IDENTIFIER "${base}" key)
    if(used AND (NOT DEFINED last_${key} OR used GREATER last_${key}))
      set(last_${key} "${used}")
    endif()
    list(APPEND unlisted "${entry}")
  endforeach()
  foreach(entry IN LISTS unlisted)
    string(REGEX REPLACE "(\\.[0-9a-f]+\\.ok|\\.[A-Za-z0-9]+\\.download)$" "" base "${entry}")
    string(MAKE_C_IDENTIFIER "${base}" key)
    if(DEFINED last_${key} AND now GREATER last_${key})
      math(EXPR age "${now} - ${last_${key}}")
      if(age GREATER 604800)
        _gosurvey_prebuilt_fs(removed rm -f "${dir}/${entry}")
      endif()
    endif()
  endforeach()

  if(NOT reason)
    set(paths "")
    foreach(sha file IN ZIP_LISTS shas files)
      _gosurvey_prebuilt_fetch(path ${name} ${sha} ${file})
      if(NOT path)
        set(reason "${path_ERROR}")
        break()
      endif()
      list(APPEND paths "${path}")
    endforeach()
  endif()
  if(reason)
    message(STATUS "Prebuilt ${name}: ${reason}; building from source. "
                   "Refresh with tools/update-prebuilt-libs.ps1.")
    return()
  endif()
  # Taken prebuilt: an edit to any input must re-run this check, even under a bare `cmake --build`.
  list(TRANSFORM fingerprint_FILES PREPEND "${CMAKE_SOURCE_DIR}/")
  # A cached file that disappears re-runs it too, to download it again or build from source.
  set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${fingerprint_FILES} ${paths})
  set_property(GLOBAL PROPERTY GOSURVEY_PREBUILT_PARTS_${name} "${paths}")
  set(${out} TRUE PARENT_SCOPE)
endfunction()

# Imports prebuilt library <name>, accepted by gosurvey_prebuilt_current, as target <name>: one .lib, or
# an interface target over the parts tools/update-prebuilt-libs.ps1 makes of a library too large for GitHub.
function(gosurvey_import_prebuilt_app_lib name)
  cmake_parse_arguments(P "" "" "INCLUDE;LINK;DEFINITIONS" ${ARGN})
  get_property(paths GLOBAL PROPERTY GOSURVEY_PREBUILT_PARTS_${name})
  if(NOT paths)
    message(FATAL_ERROR "gosurvey_import_prebuilt_app_lib(${name}) needs gosurvey_prebuilt_current to accept it first.")
  endif()
  list(LENGTH paths count)
  if(count EQUAL 1)
    gosurvey_prebuilt_library(${name} "${paths}")
  else()
    add_library(${name} INTERFACE)
    set(index 0)
    foreach(path IN LISTS paths)
      math(EXPR index "${index} + 1")
      gosurvey_prebuilt_library(${name}_part${index} "${path}")
      target_link_libraries(${name} INTERFACE ${name}_part${index})
    endforeach()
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
