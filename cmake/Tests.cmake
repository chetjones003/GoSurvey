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
    tests/SnapKindTests.cpp
    tests/TestSoundGuard.cpp
    tests/ZoomCommandTests.cpp
    tests/IO/PointTableTests.cpp
    tests/IO/DxfEntityEmitTests.cpp
    tests/IO/DxfPrecisionTests.cpp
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
