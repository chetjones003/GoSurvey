cmake_minimum_required(VERSION 3.20)
cmake_policy(SET CMP0091 NEW)  # CMAKE_MSVC_RUNTIME_LIBRARY controls /MD

# sccache (CI) needs embedded /Z7 debug info, which CMP0141 must select before project().
if(POLICY CMP0141 AND (CMAKE_C_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_LAUNCHER))
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
endif()

# Prefer official LLVM lld-link / llvm-lib with Ninja when installed; avoid MinGW's older
# lld-link (e.g. chocolatey winlibs) which lacks MSVC 14.51 __guard_eh_cont_table support.
option(GOSURVEY_USE_LLD "Use lld-link and llvm-lib when available on Ninja builds" ON)
if(GOSURVEY_USE_LLD AND CMAKE_GENERATOR STREQUAL "Ninja")
  find_program(GOSURVEY_LLD_LINK NAMES lld-link HINTS "C:/Program Files/LLVM/bin" NO_DEFAULT_PATH)
  if(GOSURVEY_LLD_LINK)
    set(CMAKE_LINKER "${GOSURVEY_LLD_LINK}" CACHE FILEPATH "Linker" FORCE)
  endif()
  find_program(GOSURVEY_LLVM_LIB NAMES llvm-lib HINTS "C:/Program Files/LLVM/bin" NO_DEFAULT_PATH)
  if(GOSURVEY_LLVM_LIB)
    set(CMAKE_AR "${GOSURVEY_LLVM_LIB}" CACHE FILEPATH "Archiver" FORCE)
  endif()
endif()

# Stable releases use this version; CI passes GOSURVEY_BETA_VERSION for beta builds (ADR-074).
set(GOSURVEY_STABLE_VERSION "0.8.84")
set(_gosurvey_version "${GOSURVEY_STABLE_VERSION}")
if(NOT "${GOSURVEY_BETA_VERSION}" STREQUAL "")
  set(_gosurvey_version "${GOSURVEY_BETA_VERSION}")
endif()
project(GoSurvey VERSION "${_gosurvey_version}" LANGUAGES CXX RC)

# Skip redundant MSVC try_compile probes inside Qt6's Threads / WrapAtomic find modules.
set(CMAKE_HAVE_LIBC_PTHREAD FALSE CACHE INTERNAL "")
set(CMAKE_HAVE_PTHREADS_CREATE FALSE CACHE INTERNAL "")
set(CMAKE_HAVE_PTHREAD_CREATE FALSE CACHE INTERNAL "")
set(CMAKE_HAVE_THREADS_LIBRARY FALSE CACHE INTERNAL "")
set(CMAKE_USE_WIN32_THREADS_INIT TRUE CACHE INTERNAL "")
set(HAVE_STDATOMIC TRUE CACHE INTERNAL "")

if(NOT MSVC)
  message(FATAL_ERROR "GoSurvey builds with MSVC only. Run build.bat or configure from an MSVC developer shell.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_OPTIMIZE_DEPENDENCIES ON)
# The vendored xerces-c_3.lib exists only for the Release DLL CRT, so every configuration uses /MD.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

# A -DCMAKE_CXX_FLAGS=... first configure replaces CMake's default flags and drops /EHsc and /GR
# (issue #375). Restore them.
if(NOT CMAKE_CXX_FLAGS MATCHES "/EH")
  string(APPEND CMAKE_CXX_FLAGS " /EHsc")
endif()
if(NOT CMAKE_CXX_FLAGS MATCHES "/GR")
  string(APPEND CMAKE_CXX_FLAGS " /GR")
endif()

# Opt-in unoptimised Release builds (/Od /Ob0) for faster local cold compiles.
# Release defaults to /O2 /Ob2 so shipped installers and benchmarks run optimised code (issue #1859).
option(GOSURVEY_FAST_DEV_BUILD "Compile Release builds with /Od /Ob0 for faster local cold builds (never use for shipped releases)" OFF)
if(GOSURVEY_FAST_DEV_BUILD)
  string(REPLACE "/O2" "/Od" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
  string(REPLACE "/Ob2" "/Ob0" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
endif()

# Layout: applications in build/ (build/debug/ for Debug); everything else in the binary dir.
set(GOSURVEY_RUNTIME_DIR "${CMAKE_SOURCE_DIR}/build" CACHE PATH "Application output directory")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  string(APPEND GOSURVEY_RUNTIME_DIR "/debug")
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GOSURVEY_RUNTIME_DIR}")
foreach(_config IN LISTS CMAKE_CONFIGURATION_TYPES)
  string(TOUPPER "${_config}" _upper)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_upper} "${CMAKE_SOURCE_DIR}/build/${_config}")
endforeach()
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols")
set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols")
# Put a helper executable in <binary dir>/tools/<name>/ (per configuration for Visual Studio).
function(gosurvey_tool_output_dir target)
  set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/${target}")
  foreach(_config IN LISTS CMAKE_CONFIGURATION_TYPES)
    string(TOUPPER "${_config}" _upper)
    set_target_properties(${target} PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY_${_upper} "${CMAKE_BINARY_DIR}/tools/${_config}/${target}")
  endforeach()
endfunction()
set(GOSURVEY_ARTIFACT_DIR "${CMAKE_BINARY_DIR}/../../artifacts/${CMAKE_BUILD_TYPE}")
file(MAKE_DIRECTORY "${GOSURVEY_ARTIFACT_DIR}")

option(GOSURVEY_BUILD_APP "Build the Qt GUI application (GoSurvey.exe)" ON)
option(GOSURVEY_PREBUILT_APP_LIBS "Use the prebuilt app libs while they match the source (cmake/PrebuiltAppLibs.cmake)" ON)
option(GOSURVEY_RELEASE_SYMBOLS "Link a PDB for GoSurvey.exe (used by release.yml symbol archiving)" OFF)
option(GOSURVEY_BUILD_HEADLESS "Build the headless transcript driver and fixture tool" OFF)
option(GOSURVEY_BUILD_TESTS "Build the test suites" ON)

include(cmake/Version.cmake)      # Version.hpp, BuildCommit.hpp, version.iss
include(cmake/Compiler.cmake)     # warnings, /analyze, precompiled header
include(cmake/ThirdParty.cmake)   # vendored libraries under third_party/
include(cmake/PrebuiltAppLibs.cmake) # when the prebuilt app libraries match the source
include(cmake/Engine.cmake)       # the GoSurvey system libraries
if(GOSURVEY_BUILD_APP)
  include(cmake/GoSurveyQt.cmake) # GoSurvey.exe, its resources and Qt deployment
  if(GOSURVEY_BUILD_HEADLESS)
    include(cmake/Tools.cmake)    # gosurvey_headless, GsJsonDwgFixture
  endif()
endif()
if(GOSURVEY_BUILD_TESTS)
  include(cmake/Tests.cmake)
endif()
