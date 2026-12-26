# Fast resource copier using multithreaded robocopy (mirrors resources/ and csmap/).
# Usage: cmake -DRES_SRC=<dir> -DCSMAP_SRC=<dir> -DOUT=<dir> -P cmake/StageResourcesFast.cmake
file(MAKE_DIRECTORY "${OUT}/layouts")

foreach(_f default-template.gst whats-new.md whats-new-bg.png splash-bg.png qt-splash-bg.png qt-splash-glow.png qt-splash-station.png)
  if(EXISTS "${RES_SRC}/${_f}")
    configure_file("${RES_SRC}/${_f}" "${OUT}/${_f}" COPYONLY)
  endif()
endforeach()

function(_mirror_dir src_dir dst_dir)
  if(WIN32)
    file(TO_NATIVE_PATH "${src_dir}" _sn)
    file(TO_NATIVE_PATH "${dst_dir}" _dn)
    # Remove legacy NTFS junction if present before mirroring real files.
    execute_process(COMMAND cmd /c "if exist \"${_dn}\" fsutil reparsepoint query \"${_dn}\" >nul 2>&1 && rmdir \"${_dn}\""
      OUTPUT_QUIET ERROR_QUIET)
    execute_process(
      COMMAND robocopy "${_sn}" "${_dn}" /MIR /MT:16 /NFL /NDL /NJH /NJS /NP /R:2 /W:1
      RESULT_VARIABLE _rc
      OUTPUT_QUIET
      ERROR_VARIABLE _err)
    if(_rc GREATER_EQUAL 8)
      message(FATAL_ERROR "robocopy failed (exit ${_rc}) mirroring '${src_dir}' -> '${dst_dir}': ${_err}")
    endif()
  else()
    file(REMOVE_RECURSE "${dst_dir}")
    file(COPY "${src_dir}/" DESTINATION "${dst_dir}")
  endif()
endfunction()

foreach(_d icons hatches linetypes blocks fonts drawing-templates field-code-templates wiki whats-new)
  if(EXISTS "${RES_SRC}/${_d}")
    _mirror_dir("${RES_SRC}/${_d}" "${OUT}/${_d}")
  endif()
endforeach()
if(DEFINED CSMAP_SRC AND EXISTS "${CSMAP_SRC}")
  _mirror_dir("${CSMAP_SRC}" "${OUT}/csmap")
endif()
