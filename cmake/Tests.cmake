# Fast consolidated test suite for sub-10s cold build + test.
gosurvey_prebuilt_library(Catch2_amalgamated "${GOSURVEY_PREBUILT}/Catch2_amalgamated.lib"
  INCLUDE "${GOSURVEY_TP}/catch2")
add_library(Catch2::Catch2WithMain ALIAS Catch2_amalgamated)
enable_testing()

add_executable(GoSurveyFastTests
  tests/Core/CoreTests.cpp
  tests/Core/NumFormatTests.cpp
  tests/Core/AngleFormatTests.cpp
  tests/Core/UnitsTests.cpp
  tests/Events/EventBusTests.cpp
  tests/Math/Ray3dTests.cpp
  tests/Math/UcsTests.cpp
  tests/Document/MtextTextOpsTests.cpp
  tests/Document/EntityRefTests.cpp
  tests/Renderer/CameraTests.cpp
  tests/Renderer/SectionClipTests.cpp
  tests/Geometry/SteppedBoreTests.cpp
  tests/Geometry/BulgeArcTests.cpp
  tests/Geometry/CurveIntersectTests.cpp
  tests/Geometry/MeshGeomTests.cpp
  tests/Geometry/RevisionCloudTests.cpp
  tests/Survey/TransparentMathTests.cpp
  tests/Survey/FieldToFinishTests.cpp
  tests/CommandLineTests.cpp
  tests/MtextToolbarTests.cpp
  tests/RichTextLayoutTests.cpp)
set_target_properties(GoSurveyFastTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
target_link_libraries(GoSurveyFastTests PRIVATE
  GoSurvey::Core GoSurvey::Events GoSurvey::Math GoSurvey::Geometry
  GoSurvey::Document GoSurvey::Renderer GoSurvey::UI
  Catch2::Catch2WithMain)
gosurvey_target_warnings(GoSurveyFastTests TEST)
set_source_files_properties(tests/Geometry/BulgeArcTests.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(GoSurveyFastTests BATCH_SIZE 20)

add_test(NAME unit.fast COMMAND GoSurveyFastTests)
if(GOSURVEY_BUILD_APP)
  target_sources(GoSurveyFastTests PRIVATE
    tests/CoordinatePrecisionTests.cpp
    tests/FieldToFinishWorkflowTests.cpp
    tests/Survey/RawObservationsTests.cpp
    tests/DraftingPrecisionTests.cpp
    tests/SnapKindTests.cpp
    tests/TestSoundGuard.cpp
    tests/TransparentCommandTests.cpp
    tests/ZoomCommandTests.cpp
    tests/IO/PointTableTests.cpp
    tests/IO/DxfEntityEmitTests.cpp
    tests/IO/DxfPrecisionTests.cpp
    tests/IO/DxfStyleTests.cpp
    tests/IO/SheetObjectsTests.cpp
    tests/IO/LibreDwgDxfAuditTests.cpp)
  target_link_libraries(GoSurveyFastTests PRIVATE gosurvey_headless_seams LibreDWG::libredwg)
  target_compile_definitions(GoSurveyFastTests PRIVATE NOMINMAX)
  set_source_files_properties(tests/SnapKindTests.cpp tests/TestSoundGuard.cpp tests/IO/LibreDwgDxfAuditTests.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
  gosurvey_copy_pdfium(GoSurveyFastTests)
  add_test(NAME build.output-layout COMMAND "${CMAKE_COMMAND}"
    "-DRUNTIME_DIR=$<TARGET_FILE_DIR:GoSurveyQt>" -P "${CMAKE_SOURCE_DIR}/tests/cmake/BuildOutputLayout.cmake")
endif()

if(TARGET gosurvey_headless)
  target_sources(GoSurveyFastTests PRIVATE tests/Terrain/GradingRuleTests.cpp tests/Terrain/GradingRunoffTests.cpp tests/Terrain/GradingDrainageTests.cpp
    tests/Terrain/SurfaceVolumeTests.cpp)
  target_link_libraries(GoSurveyFastTests PRIVATE GoSurvey::Terrain GoSurvey::Debug)
  foreach(_name grading-optimize grading-optimize-redaylight grading-drain grading-rules grading-search grading-spots
                grading-outlets grading-drainage grading-drainage-net req371-grading-daylight)
    add_test(NAME headless.${_name} COMMAND gosurvey_headless run
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/headless/transcripts/${_name}.txt"
      --out "${GOSURVEY_ARTIFACT_DIR}/headless/${_name}")
    set_tests_properties(headless.${_name} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  endforeach()
endif()

if(CMAKE_GENERATOR STREQUAL "Ninja" AND CMAKE_BUILD_TYPE STREQUAL "Release")
  add_test(NAME build.release-optimization COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILE_COMMANDS=${CMAKE_BINARY_DIR}/compile_commands.json"
    "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
    "-DFAST_DEV_BUILD=${GOSURVEY_FAST_DEV_BUILD}"
    -P "${CMAKE_SOURCE_DIR}/tests/cmake/ReleaseOptimizationFlags.cmake")
endif()

# Every test file, not only the fast set above. Opt in with -DGOSURVEY_BUILD_FULL_TESTS=ON for a change
# that reaches across systems; add -DGOSURVEY_BUILD_HEADLESS=ON to run every transcript too.
option(GOSURVEY_BUILD_FULL_TESTS "Build and run every Catch2 test file and headless transcript" OFF)
if(GOSURVEY_BUILD_FULL_TESTS AND GOSURVEY_BUILD_APP)
  file(GLOB_RECURSE _full_tests CONFIGURE_DEPENDS RELATIVE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/tests/*.cpp")
  list(FILTER _full_tests EXCLUDE REGEX "^tests/(headless|qt)/|PublicConsumer[.]cpp$")
  add_executable(GoSurveyFullTests ${_full_tests})
  target_include_directories(GoSurveyFullTests PRIVATE
    src src/commands src/io/src src/network/include src/pdf src/platform src/qt src/survey src/telemetry src/util
    tests third_party "${PUGIXML_INCLUDE}")
  target_link_libraries(GoSurveyFullTests PRIVATE gosurvey_domain gosurvey_headless_seams GoSurvey::Debug
    GoSurvey::Terrain GoSurvey::OcrFontRaster GoSurvey::IOPointCloud E57Format::E57Format LibreDWG::libredwg Catch2::Catch2WithMain)
  target_compile_definitions(GoSurveyFullTests PRIVATE
    NOMINMAX
    GOSURVEY_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
    GOSURVEY_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
    GOSURVEY_CSMAP_DICTIONARY_DIR="$<TARGET_FILE_DIR:GoSurveyQt>/resources/csmap")
  set_source_files_properties(tests/IO/LibreDwgCadTests.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
  gosurvey_target_warnings(GoSurveyFullTests TEST)
  gosurvey_enable_pch(GoSurveyFullTests)
  gosurvey_copy_pdfium(GoSurveyFullTests)
  gosurvey_tool_output_dir(GoSurveyFullTests)
  add_dependencies(GoSurveyFullTests GoSurveyQt)
  # The real editor window, off screen, for what only the window shows.
  add_executable(GoSurveyQtTests
    tests/qt/PropertiesPanelMeasurementTests.cpp
    tests/qt/FieldReviewPanelTests.cpp
    tests/qt/PointCloudSetupTests.cpp
    tests/qt/CustomToolbarTests.cpp
    tests/qt/FilePickerTests.cpp)
  target_include_directories(GoSurveyQtTests PRIVATE src src/commands src/qt src/qt/include)
  target_link_libraries(GoSurveyQtTests PRIVATE gosurvey_qt_frontend GoSurvey::Engine GoSurvey::OcrFontRaster
    E57Format::E57Format Catch2::Catch2WithMain)
  target_compile_definitions(GoSurveyQtTests PRIVATE
    GOSURVEY_DEFAULT_TEMPLATE="${CMAKE_SOURCE_DIR}/resources/default-template.gst"
    GOSURVEY_CSMAP_DICTIONARY_DIR="$<TARGET_FILE_DIR:GoSurveyQt>/resources/csmap")
  target_compile_options(GoSurveyQtTests PRIVATE /utf-8)
  gosurvey_target_warnings(GoSurveyQtTests TEST)
  gosurvey_tool_output_dir(GoSurveyQtTests)
  add_test(NAME qt.properties-panel COMMAND GoSurveyQtTests)
  set_tests_properties(qt.properties-panel PROPERTIES TIMEOUT 600
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${GOSURVEY_QT_ROOT_DIR}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${GOSURVEY_QT_BIN};PATH=path_list_prepend:$<TARGET_FILE_DIR:GoSurveyQt>")
  add_test(NAME unit.full
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass
      -File "${CMAKE_SOURCE_DIR}/tools/run-catch-test-shard.ps1"
      -Exe "$<TARGET_FILE:GoSurveyFullTests>" -ShardIndex 0 -ShardCount 1
      -WorkingDirectory "$<TARGET_FILE_DIR:GoSurveyQt>"
      -OutputDirectory "${GOSURVEY_ARTIFACT_DIR}/catch")
  set_tests_properties(unit.full PROPERTIES TIMEOUT 1800)
  if(TARGET gosurvey_headless)
    file(GLOB _transcripts CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/headless/transcripts/*.txt")
    foreach(_t IN LISTS _transcripts)
      get_filename_component(_name "${_t}" NAME_WE)
      if(NOT TEST headless.${_name})
        add_test(NAME headless.${_name}
          COMMAND gosurvey_headless run "${_t}" --out "${GOSURVEY_ARTIFACT_DIR}/headless/${_name}")
        set_tests_properties(headless.${_name} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
      endif()
    endforeach()
  endif()
endif()
