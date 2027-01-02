# GoSurvey.exe: the Qt frontend, its bundled resources and its Qt runtime.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets OpenGLWidgets Svg)

# Qt text layout, shared by the app and the headless tools.
add_library(gosurvey_qt_text STATIC src/qt/QtText.cpp)
target_include_directories(gosurvey_qt_text PUBLIC src/qt)
target_link_libraries(gosurvey_qt_text PUBLIC GoSurvey::Document Qt6::Gui)
target_compile_options(gosurvey_qt_text PRIVATE /utf-8)
gosurvey_target_warnings(gosurvey_qt_text)

# The commit this build came from, compiled every build so a prebuilt gosurvey_qt_frontend never
# reports the commit it was built at, and a new commit does not invalidate it (issue #1832).
add_library(gosurvey_build_commit STATIC src/platform/CrashBuildCommit.cpp)
target_include_directories(gosurvey_build_commit PRIVATE src/platform "${CMAKE_BINARY_DIR}/generated")
gosurvey_target_warnings(gosurvey_build_commit)

set(GOSURVEY_QT_FRONTEND_SOURCES
  src/qt/DrawingDocumentTabBar.cpp
  src/qt/EditorWindow.cpp
  src/qt/EditorWindowWorkspace.cpp
  src/qt/EditorCustomToolbars.cpp
  src/qt/EditorStartPage.cpp
  src/qt/EditorWindowCommandActions.cpp
  src/qt/EditorToolspace.cpp
  src/qt/EditorInput.cpp
  src/qt/EditorHelp.cpp
  src/qt/EditorRibbon.cpp
  src/qt/EditorChrome.cpp
  src/qt/CompactStyle.cpp
  src/qt/WindowChrome.cpp
  src/qt/WindowPlacement.cpp
  src/qt/QtAppearance.cpp
  src/qt/SvgIconEngine.cpp
  src/qt/QtSplash.cpp
  src/qt/QtViewCube.cpp
  src/qt/QtAnnotations.cpp
  src/qt/EditorViewport.cpp
  src/qt/EditorViewportSelection.cpp
  src/qt/EditorViewportTracking.cpp
  src/qt/EditorViewportAnnotationLayer.cpp
  src/qt/EditorViewportControls.cpp
  src/qt/EditorViewportCursor.cpp
  src/qt/EditorViewportTransparent.cpp
  src/qt/EditorCalcDialog.cpp
  src/qt/EditorProjects.cpp
  src/qt/ProjectHomePage.cpp
  src/qt/NewProjectDialog.cpp
  src/qt/TurnoverDialog.cpp
  src/qt/ProjectFormParts.cpp
  src/qt/ShareProjectDialog.cpp
  src/qt/OpenPackDialog.cpp
  src/qt/CompanyLogo.cpp
  src/qt/EditorProjectSettings.cpp
  src/qt/EditorProjectAttach.cpp
  src/qt/EditorPointClouds.cpp
  src/qt/EditorPointCloudSetups.cpp
  src/qt/EditorUpdate.cpp
  src/qt/EditorAutosave.cpp
  src/qt/EditorDialogs.cpp
  src/qt/StyleEditors.cpp
  src/qt/EditorPoints.cpp
  src/qt/EditorPointGroups.cpp
  src/qt/EditorFieldToFinish.cpp
  src/qt/EditorFieldToFinishTemplate.cpp
  src/qt/EditorFieldReview.cpp
  src/qt/EditorFieldPhotos.cpp
  src/qt/EditorFieldReplay.cpp
  src/qt/EditorRawObs.cpp
  src/qt/EditorClientStandard.cpp
  src/qt/EditorPointLabelStyleComposer.cpp
  src/qt/EditorPointStyleDialog.cpp
  src/qt/EditorStyleDialogKit.cpp
  src/qt/EditorAlignmentLayout.cpp
  src/qt/EditorAlignmentCreate.cpp
  src/qt/EditorViewFrameDialog.cpp
  src/qt/EditorSheetsDialog.cpp
  src/qt/EditorSampleLinesDialog.cpp
  src/qt/EditorGradingOptimizer.cpp
  src/qt/EditorGradingOptimizer3D.cpp
  src/qt/EditorGradingOptimizerViews.cpp
  src/qt/EditorGradingRuleDialog.cpp
  src/qt/EditorSectionSheetsDialog.cpp
  src/qt/EditorAlignmentStyle.cpp
  src/qt/EditorPointTableDialog.cpp
  src/qt/EditorLayerManager.cpp
  src/qt/EditorColorDialog.cpp
  src/qt/EditorTextEditor.cpp
  src/qt/EditorTextEditorTools.cpp
  src/qt/TextEditorIcons.cpp
  src/qt/EditorProperties.cpp
  src/qt/EditorSurfaces.cpp
  src/qt/EditorPointCloudTools.cpp
  src/qt/EditorPointCloudChecks.cpp
  src/qt/EditorPointCloudFit.cpp
  src/qt/EditorPointCloudShapes.cpp
  src/qt/EditorSurfaceManager.cpp
  src/qt/EditorQuickProfile.cpp
  src/qt/EditorSurfaceVolumes.cpp
  src/qt/EditorSurfaceCrossings.cpp
  src/qt/EditorFieldLegend.cpp
  src/qt/EditorSurfaceCoverage.cpp
  src/qt/EditorSurfaceStyles.cpp
  src/qt/EditorContextMenu.cpp
  src/qt/EditorOutlierInspector.cpp
  src/qt/EditorPointTransfer.cpp
  src/qt/EditorBlockAuthoring.cpp
  src/qt/EditorPipePalette.cpp
  src/qt/EditorPipeProperties.cpp
  src/qt/EditorAddLabelsDialog.cpp
  src/qt/EditorGradingPalette.cpp
  src/qt/AdjustmentWindow.cpp
  src/qt/AdjustmentEditor.cpp
  src/qt/AdjustmentPlan.cpp
  src/qt/AdjustmentReview.cpp
  src/qt/LsaWidgets.cpp
  src/qt/PdfWindow.cpp
  src/qt/PdfWindowExtract.cpp
  src/qt/PdfWindowCompare.cpp
  src/qt/PdfScaleUi.cpp
  src/qt/PdfWindowDimensions.cpp
  src/qt/FailureReport.cpp
  src/renderer/src/ViewportRenderer.cpp
  src/renderer/src/ViewportDevice.cpp
  src/renderer/src/ViewportHatchPass.cpp
  src/renderer/src/ViewportThumbnailCapture.cpp
  src/pdf/src/PdfAttach.cpp
  src/qt/QtFileDialogs.cpp
  src/platform/MapTilePlatform.cpp
  src/platform/HttpFetch.cpp
  src/update/UpdateService.cpp
  src/telemetry/TelemetryPing.cpp
  src/telemetry/TelemetryService.cpp
  src/platform/CrashReporter.cpp
  src/platform/StartupFailure.cpp
  src/platform/FailureReportUi.cpp
  src/qt/ReleaseNotes.cpp)
gosurvey_prebuilt_current(_qt_frontend_prebuilt gosurvey_qt_frontend SOURCES ${GOSURVEY_QT_FRONTEND_SOURCES}
  BUILD_FILES cmake/GoSurveyQt.cmake EXTRA "qt=${Qt6_VERSION}")
if(_qt_frontend_prebuilt)
  gosurvey_import_prebuilt_app_lib(gosurvey_qt_frontend
    LINK
      gosurvey_domain gosurvey_qt_text gosurvey_build_commit Qt6::Widgets Qt6::OpenGLWidgets Qt6::Svg OpenGL::GL
      glew_static pdfium Windowscodecs dwmapi winhttp bcrypt ws2_32 advapi32
    DEFINITIONS NOMINMAX QT_NO_KEYWORDS)
else()
add_library(gosurvey_qt_frontend STATIC ${GOSURVEY_QT_FRONTEND_SOURCES})
target_include_directories(gosurvey_qt_frontend PRIVATE src/qt/include src/telemetry)
target_link_libraries(gosurvey_qt_frontend PUBLIC
  gosurvey_domain gosurvey_qt_text gosurvey_build_commit Qt6::Widgets Qt6::OpenGLWidgets Qt6::Svg OpenGL::GL
  glew_static pdfium Windowscodecs dwmapi winhttp bcrypt ws2_32 advapi32)
target_compile_definitions(gosurvey_qt_frontend PUBLIC NOMINMAX QT_NO_KEYWORDS)
target_compile_options(gosurvey_qt_frontend PRIVATE /utf-8)
gosurvey_target_warnings(gosurvey_qt_frontend)
set_source_files_properties(
  src/qt/EditorViewport.cpp src/qt/EditorViewportSelection.cpp
  src/qt/EditorViewportTracking.cpp src/qt/EditorViewportControls.cpp
  src/qt/EditorViewportAnnotationLayer.cpp src/qt/EditorViewportCursor.cpp
  src/qt/EditorViewportTransparent.cpp src/qt/EditorCalcDialog.cpp
  src/qt/EditorStartPage.cpp src/qt/ProjectHomePage.cpp src/qt/NewProjectDialog.cpp
  src/qt/EditorCustomToolbars.cpp  # The first MSVC unity batch is near its object section limit.
  src/qt/TurnoverDialog.cpp src/qt/ProjectFormParts.cpp src/qt/ShareProjectDialog.cpp src/qt/OpenPackDialog.cpp
  src/qt/CompanyLogo.cpp
  src/qt/EditorGradingOptimizer3D.cpp  # GLEW must be included before any Qt OpenGL headers.
  src/qt/EditorAlignmentCreate.cpp src/qt/EditorAlignmentStyle.cpp
  src/qt/EditorContextMenu.cpp src/qt/EditorLayerManager.cpp
  # Their file-local helpers (Utf8, StdUtf8, BoolLabel, FromUtf8, ...) share names with other files'.
  src/qt/EditorPointStyleDialog.cpp src/qt/EditorPointTableDialog.cpp
  src/qt/EditorFieldToFinish.cpp src/qt/EditorFieldToFinishTemplate.cpp src/qt/EditorFieldReview.cpp
  src/qt/EditorFieldPhotos.cpp
  src/qt/EditorFieldReplay.cpp src/qt/EditorFieldLegend.cpp src/qt/EditorSurfaceCoverage.cpp src/qt/EditorRawObs.cpp src/qt/EditorClientStandard.cpp
  src/qt/EditorPointCloudChecks.cpp
  src/qt/EditorPointCloudFit.cpp
  src/qt/EditorPointCloudSetups.cpp
  src/qt/SvgIconEngine.cpp
  src/qt/QtFileDialogs.cpp  # The Windows Shell headers must stay out of the unity batch.
  src/qt/ReleaseNotes.cpp  # Batched after files that include windows.h, whose macros break EditorWindow.hpp.
  src/renderer/src/ViewportRenderer.cpp src/renderer/src/ViewportDevice.cpp
  src/renderer/src/ViewportHatchPass.cpp src/renderer/src/ViewportThumbnailCapture.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(gosurvey_qt_frontend BATCH_SIZE 12)
endif()

add_executable(GoSurveyQt WIN32 src/qt/main.cpp resources/icons/app.rc)
set_target_properties(GoSurveyQt PROPERTIES OUTPUT_NAME GoSurvey)
target_link_libraries(GoSurveyQt PRIVATE gosurvey_qt_frontend GoSurvey::Engine GoSurvey::OcrFontRaster)
target_compile_options(GoSurveyQt PRIVATE /utf-8)
if(GOSURVEY_RELEASE_SYMBOLS)
  target_link_options(GoSurveyQt PRIVATE /DEBUG)
endif()
gosurvey_target_warnings(GoSurveyQt)

# Fast Qt runtime deployment: copy only the required Qt6 DLLs and platform/style/image plugins directly.
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(GOSURVEY_QT_BIN "${_qmake}" DIRECTORY)
get_filename_component(GOSURVEY_QT_ROOT_DIR "${GOSURVEY_QT_BIN}/.." ABSOLUTE)
set(_qt_suffix "$<$<CONFIG:Debug>:d>")
add_custom_command(TARGET GoSurveyQt POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/platforms"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/styles"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/imageformats"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/iconengines"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_FILE:pdfium>"
    "$<TARGET_FILE:Qt6::Core>"
    "$<TARGET_FILE:Qt6::Gui>"
    "$<TARGET_FILE:Qt6::Widgets>"
    "$<TARGET_FILE:Qt6::OpenGL>"
    "$<TARGET_FILE:Qt6::OpenGLWidgets>"
    "${GOSURVEY_QT_BIN}/Qt6Svg${_qt_suffix}.dll"
    "$<TARGET_FILE_DIR:GoSurveyQt>"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GOSURVEY_QT_ROOT_DIR}/plugins/platforms/qwindows${_qt_suffix}.dll"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/platforms/qwindows${_qt_suffix}.dll"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GOSURVEY_QT_ROOT_DIR}/plugins/styles/qmodernwindowsstyle${_qt_suffix}.dll"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/styles/qmodernwindowsstyle${_qt_suffix}.dll"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GOSURVEY_QT_ROOT_DIR}/plugins/imageformats/qgif${_qt_suffix}.dll"
    "${GOSURVEY_QT_ROOT_DIR}/plugins/imageformats/qico${_qt_suffix}.dll"
    "${GOSURVEY_QT_ROOT_DIR}/plugins/imageformats/qjpeg${_qt_suffix}.dll"
    "${GOSURVEY_QT_ROOT_DIR}/plugins/imageformats/qsvg${_qt_suffix}.dll"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/imageformats"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GOSURVEY_QT_ROOT_DIR}/plugins/iconengines/qsvgicon${_qt_suffix}.dll"
    "$<TARGET_FILE_DIR:GoSurveyQt>/qt-plugins/iconengines/qsvgicon${_qt_suffix}.dll"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${CMAKE_SOURCE_DIR}/cmake/qt.conf" "$<TARGET_FILE_DIR:GoSurveyQt>/qt.conf"
  COMMAND "${CMAKE_COMMAND}"
    "-DRES_SRC=${CMAKE_SOURCE_DIR}/resources"
    "-DCSMAP_SRC=${GOSURVEY_CSMAP_DIR}/dictionaries"
    "-DOUT=$<TARGET_FILE_DIR:GoSurveyQt>/resources"
    -P "${CMAKE_SOURCE_DIR}/cmake/StageResourcesFast.cmake"
  VERBATIM)
