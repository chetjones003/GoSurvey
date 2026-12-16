# Fast directory mirror for staging resources and CS-MAP dictionaries.
# Usage: cmake -DSRC=<dir> -DDST=<dir> -P cmake/FastCopyDir.cmake
if(NOT DEFINED SRC OR NOT DEFINED DST)
  message(FATAL_ERROR "FastCopyDir.cmake requires -DSRC=<dir> and -DDST=<dir>.")
endif()

if(WIN32)
  file(TO_NATIVE_PATH "${SRC}" _src_native)
  file(TO_NATIVE_PATH "${DST}" _dst_native)
  execute_process(
    COMMAND robocopy "${_src_native}" "${_dst_native}" /MIR /MT:8 /NFL /NDL /NJH /NJS /NP /R:2 /W:1
    RESULT_VARIABLE _rc
    OUTPUT_QUIET
    ERROR_VARIABLE _err)
  # Robocopy exit codes 0-7 indicate success (copied/extra/mismatched); >=8 is an error.
  if(_rc GREATER_EQUAL 8)
    message(FATAL_ERROR "robocopy failed (exit ${_rc}) mirroring '${SRC}' -> '${DST}': ${_err}")
  endif()
else()
  file(REMOVE_RECURSE "${DST}")
  file(COPY "${SRC}/" DESTINATION "${DST}")
endif()
