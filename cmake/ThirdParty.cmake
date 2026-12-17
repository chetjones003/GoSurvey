# Vendored dependencies (third_party/). Prebuilt static libraries for fast cold builds.
set(GOSURVEY_TP "${CMAKE_SOURCE_DIR}/third_party")
set(GOSURVEY_PREBUILT "${GOSURVEY_TP}/prebuilt/win-x64")
set(PUGIXML_INCLUDE "${GOSURVEY_TP}/pugixml/src")
find_package(OpenGL REQUIRED)

function(gosurvey_prebuilt_library name lib)
  cmake_parse_arguments(P "" "INCLUDE" "LINK" ${ARGN})
  if(NOT EXISTS "${lib}")
    message(FATAL_ERROR "Missing vendored library ${lib}.")
  endif()
  add_library(${name} STATIC IMPORTED GLOBAL)
  set_target_properties(${name} PROPERTIES IMPORTED_LOCATION "${lib}")
  if(P_INCLUDE)
    set_target_properties(${name} PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${P_INCLUDE}")
  endif()
  if(P_LINK)
    set_property(TARGET ${name} APPEND PROPERTY INTERFACE_LINK_LIBRARIES ${P_LINK})
  endif()
endfunction()

# LibreDWG 0.14
set(GOSURVEY_LIBREDWG_DIR "${GOSURVEY_TP}/libredwg")
gosurvey_prebuilt_library(libredwg "${GOSURVEY_PREBUILT}/libredwg.lib"
  INCLUDE "${GOSURVEY_LIBREDWG_DIR}/include" LINK ws2_32)
set_target_properties(libredwg PROPERTIES INTERFACE_COMPILE_DEFINITIONS "GOSURVEY_LIBREDWG_VERSION=\"0.14\"")
add_library(LibreDWG::libredwg ALIAS libredwg)

# LASzip 3.5.0
gosurvey_prebuilt_library(laszip "${GOSURVEY_PREBUILT}/laszip.lib")
set_target_properties(laszip PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES "${GOSURVEY_TP}/laszip/include;${GOSURVEY_TP}/laszip/dll"
  INTERFACE_COMPILE_DEFINITIONS "LASZIP_API_VERSION;GOSURVEY_LASZIP_VERSION=\"3.5.0\"")
add_library(Laszip::laszip ALIAS laszip)

# CS-MAP r3078
set(GOSURVEY_CSMAP_DIR "${GOSURVEY_TP}/csmap")
gosurvey_prebuilt_library(csmap "${GOSURVEY_CSMAP_DIR}/lib/win-x64/csmap.lib")
add_library(CsMap::csmap ALIAS csmap)

# Xerces-C 3.3.0 and libE57Format 3.4.0
gosurvey_prebuilt_library(xerces_c "${GOSURVEY_TP}/xerces-c/lib/win-x64/xerces-c_3.lib"
  INCLUDE "${GOSURVEY_TP}/xerces-c/include" LINK ws2_32)
gosurvey_prebuilt_library(e57format "${GOSURVEY_TP}/libe57format/lib/win-x64/E57Format.lib"
  INCLUDE "${GOSURVEY_TP}/libe57format/include" LINK xerces_c)
add_library(E57Format::E57Format ALIAS e57format)

# PDFium
add_library(pdfium SHARED IMPORTED)
set_target_properties(pdfium PROPERTIES
  IMPORTED_LOCATION "${GOSURVEY_TP}/pdfium/bin/pdfium.dll"
  IMPORTED_IMPLIB "${GOSURVEY_TP}/pdfium/lib/pdfium.dll.lib"
  INTERFACE_INCLUDE_DIRECTORIES "${GOSURVEY_TP}/pdfium/include")

function(gosurvey_copy_pdfium target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:pdfium>" "$<TARGET_FILE_DIR:${target}>")
endfunction()

# GLEW, md4c, miniz, pugixml, OpenXLSX
gosurvey_prebuilt_library(glew_static "${GOSURVEY_PREBUILT}/glew_static.lib"
  INCLUDE "${GOSURVEY_TP}/glew/include" LINK OpenGL::GL)
set_target_properties(glew_static PROPERTIES INTERFACE_COMPILE_DEFINITIONS "GLEW_STATIC")

gosurvey_prebuilt_library(md4c "${GOSURVEY_PREBUILT}/md4c.lib" INCLUDE "${GOSURVEY_TP}/md4c")
gosurvey_prebuilt_library(miniz "${GOSURVEY_PREBUILT}/miniz.lib" INCLUDE "${GOSURVEY_TP}/miniz")
gosurvey_prebuilt_library(gosurvey_pugixml "${GOSURVEY_PREBUILT}/gosurvey_pugixml.lib" INCLUDE "${PUGIXML_INCLUDE}")

set(GOSURVEY_OPENXLSX_INCLUDES
  "${GOSURVEY_TP}/OpenXLSX" "${GOSURVEY_TP}/OpenXLSX/headers"
  "${GOSURVEY_TP}/OpenXLSX/generated" "${GOSURVEY_TP}/OpenXLSX/shims")
gosurvey_prebuilt_library(gosurvey_openxlsx "${GOSURVEY_PREBUILT}/gosurvey_openxlsx.lib"
  LINK gosurvey_pugixml miniz)
