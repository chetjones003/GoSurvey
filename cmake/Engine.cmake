# The GoSurvey system libraries. Ownership and allowed dependencies: docs/architecture/system-map.md.
#
# gosurvey_library(<target> <alias> [INTERFACE] [INCLUDE <public include dir>]
#                  [SOURCES ...] [PRIVATE_INCLUDES ...] [DEPS ...] [PRIVATE_DEPS ...])
function(gosurvey_library target alias)
  cmake_parse_arguments(L "INTERFACE" "INCLUDE" "SOURCES;PRIVATE_INCLUDES;DEPS;PRIVATE_DEPS" ${ARGN})
  if(L_INTERFACE)
    add_library(${target} INTERFACE)
    set(scope INTERFACE)
  else()
    add_library(${target} STATIC ${L_SOURCES})
    set(scope PUBLIC)
    gosurvey_target_warnings(${target})
  endif()
  add_library(${alias} ALIAS ${target})
  if(L_INCLUDE)
    target_include_directories(${target} ${scope} "$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/${L_INCLUDE}>")
  endif()
  if(L_PRIVATE_INCLUDES)
    target_include_directories(${target} PRIVATE ${L_PRIVATE_INCLUDES})
  endif()
  if(L_DEPS)
    target_link_libraries(${target} ${scope} ${L_DEPS})
  endif()
  if(L_PRIVATE_DEPS)
    target_link_libraries(${target} PRIVATE ${L_PRIVATE_DEPS})
  endif()
endfunction()

# --- Foundation ---------------------------------------------------------------------------------
gosurvey_library(gosurvey_core GoSurvey::Core INCLUDE src/core/include
  SOURCES src/core/src/Core.cpp src/core/src/Units.cpp)
target_compile_definitions(gosurvey_core PRIVATE GOSURVEY_CORE_IMPLEMENTATION=1)

gosurvey_library(gosurvey_math GoSurvey::Math INTERFACE INCLUDE src/math/include DEPS GoSurvey::Core)

gosurvey_library(gosurvey_events GoSurvey::Events INCLUDE src/events/include
  SOURCES src/events/src/Events.cpp
  DEPS GoSurvey::Core GoSurvey::Math)

gosurvey_library(gosurvey_ui GoSurvey::UI INTERFACE INCLUDE src/ui/include DEPS GoSurvey::Core GoSurvey::Events)

gosurvey_library(gosurvey_debug GoSurvey::Debug INCLUDE src/debug/include
  SOURCES src/debug/src/BenchScene.cpp src/debug/src/DocumentInvariants.cpp
  DEPS GoSurvey::Core)

# The SHX font provider is Core-owned; Pdf uses it without depending on IO.
gosurvey_library(gosurvey_core_shx_font GoSurvey::CoreShxFont INCLUDE src/core/include
  SOURCES src/font/ShxFont.cpp
  PRIVATE_INCLUDES src
  DEPS GoSurvey::Core)

# --- Kernel -------------------------------------------------------------------------------------
gosurvey_library(gosurvey_geometry GoSurvey::Geometry INCLUDE src/geometry/include
  SOURCES
    src/geometry/src/geom2d.cpp
    src/geometry/src/TriangleGridIndex.cpp
    src/geometry/src/TriangleTree.cpp
    src/geometry/src/spline.cpp
    src/geometry/src/ClothoidIntegration.cpp
    src/geometry/src/curveintersect.cpp
    src/geometry/src/meshgeom.cpp
    src/geometry/src/brep.cpp
    src/geometry/src/nurbs.cpp
  DEPS GoSurvey::Math GoSurvey::Core)
target_sources(gosurvey_geometry PRIVATE
    src/geometry/src/brep_face_edit.cpp
    src/geometry/src/brep_fillet.cpp
    src/geometry/src/brep_chamfer.cpp
    src/geometry/src/brep_query.cpp
    src/geometry/src/brep_primitives.cpp
    src/geometry/src/brep_pipe_fittings.cpp
    src/geometry/src/brep_sweep.cpp
    src/geometry/src/brep_slice.cpp
    src/geometry/src/brep_section.cpp
    src/geometry/src/brep_boolean.cpp
    src/geometry/src/brep_boolean_cylinder.cpp
    src/geometry/src/brep_boolean_sphere.cpp
    src/geometry/src/brep_boolean_pipe.cpp
    src/geometry/src/brep_polysolid.cpp
    src/geometry/src/brep_validate.cpp
    src/geometry/src/brep_mass.cpp
    src/geometry/src/brep_tessellate.cpp
)
gosurvey_enable_unity(gosurvey_geometry BATCH_SIZE 8)

# --- Domain -------------------------------------------------------------------------------------
gosurvey_library(gosurvey_document GoSurvey::Document INCLUDE src/document/include
  SOURCES src/document/src/MtextRichFormat.cpp src/document/src/MtextStrokeLayout.cpp
          src/document/src/StandardSteelShapes.cpp
  DEPS GoSurvey::Geometry GoSurvey::Math GoSurvey::Core GoSurvey::Events)

gosurvey_library(gosurvey_survey GoSurvey::Survey INCLUDE src/survey/include
  SOURCES
    src/survey/src/Alignment.cpp
    src/survey/src/Clothoid.cpp
    src/survey/src/AlignmentLabels.cpp
    src/survey/src/AlignmentReport.cpp
    src/survey/src/AlignmentEdit.cpp
    src/survey/src/AlignmentLayout.cpp
    src/survey/src/AlignmentGround.cpp
    src/survey/src/AlignmentSampleLines.cpp
    src/survey/src/AlignmentViewFrames.cpp
    src/survey/src/AlignmentProfile.cpp
    src/survey/src/AlignmentDesign.cpp
    src/survey/src/AlignmentTables.cpp
    src/survey/src/CoordinateSystems.cpp
    src/survey/src/DrawingConversion.cpp
    src/survey/src/LocalGridTransform.cpp
    src/survey/src/EcefTransform.cpp
    src/survey/src/NetworkApproximation.cpp
    src/survey/src/TraverseCalc.cpp
    src/survey/src/TraverseLeastSquares.cpp
    src/survey/src/TraverseReport.cpp
    src/survey/src/TraverseReview.cpp
    src/survey/src/PointGroupRule.cpp
    src/survey/src/FieldArcFit.cpp
    src/survey/src/FieldBuildingSquare.cpp
    src/survey/src/FieldLegend.cpp
    src/survey/src/FieldTrees.cpp
    src/survey/src/FieldPhotos.cpp
    src/survey/src/FieldReplay.cpp
    src/survey/src/FieldUtilityNetwork.cpp
    src/survey/src/FieldToFinish.cpp
    src/survey/src/FieldReview.cpp
    src/survey/src/RawObservations.cpp
    src/survey/src/SurveyPoints.cpp
    src/survey/src/SurveyPointStyleEdit.cpp
    src/survey/src/TransparentMath.cpp
    src/survey/src/SurveyCalc.cpp
  PRIVATE_INCLUDES src src/alignment src/util
  DEPS GoSurvey::Document GoSurvey::Geometry GoSurvey::Math GoSurvey::Core
  PRIVATE_DEPS CsMap::csmap)
# Only CoordinateSystems.cpp may see the CS-MAP headers (ADR-063), so it skips the shared PCH and unity.
set_source_files_properties(src/survey/src/CoordinateSystems.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${GOSURVEY_CSMAP_DIR}/include"
  COMPILE_DEFINITIONS "WIN32;_WINDOWS"
  SKIP_PRECOMPILE_HEADERS ON
  SKIP_UNITY_BUILD_INCLUSION ON)
set_source_files_properties(
  src/survey/src/AlignmentTables.cpp src/survey/src/AlignmentDesign.cpp
  src/survey/src/AlignmentLabels.cpp src/survey/src/AlignmentReport.cpp
  src/survey/src/AlignmentEdit.cpp src/survey/src/AlignmentLayout.cpp
  src/survey/src/TraverseLeastSquares.cpp src/survey/src/NetworkApproximation.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(gosurvey_survey BATCH_SIZE 16)

gosurvey_library(gosurvey_renderer GoSurvey::Renderer INCLUDE src/renderer/include
  SOURCES src/renderer/src/AlignmentDisplayCache.cpp
  PRIVATE_INCLUDES src/renderer/src
  DEPS GoSurvey::Document GoSurvey::Geometry GoSurvey::Survey)

gosurvey_library(gosurvey_terrain GoSurvey::Terrain INCLUDE src/terrain/include
  SOURCES
    src/terrain/src/AlignmentFeatureLine.cpp
    src/terrain/src/contourgen.cpp
    src/terrain/src/daylight.cpp
    src/terrain/src/gradingdrainage.cpp
    src/terrain/src/gradingoptimize.cpp
    src/terrain/src/gradingrules.cpp
    src/terrain/src/gridsurface.cpp
    src/terrain/src/surfaceanalysis.cpp
    src/terrain/src/surfacecoverage.cpp
    src/terrain/src/surfacequery.cpp
    src/terrain/src/surfacestats.cpp
    src/terrain/src/surfacevolume.cpp
    src/terrain/src/tinbuild.cpp
    src/terrain/src/tinthin.cpp
    src/terrain/src/tinvolume.cpp
    src/terrain/src/waterflow.cpp
    src/terrain/src/watershed.cpp
  DEPS GoSurvey::Core GoSurvey::Math GoSurvey::Geometry GoSurvey::Survey)
set_source_files_properties(src/terrain/src/surfacestats.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(gosurvey_terrain BATCH_SIZE 16)

# Select the platform raster implementation at the build boundary. Pdf
# consumes only the Core contract, and the Windows target owns the GDI link.
gosurvey_library(gosurvey_ocr_font_raster GoSurvey::OcrFontRaster
  SOURCES src/platform/WinPdfOcrFonts.cpp
  PRIVATE_DEPS GoSurvey::Core GoSurvey::CoreShxFont)
if(WIN32)
  target_link_libraries(gosurvey_ocr_font_raster PRIVATE gdi32)
endif()

set(GOSURVEY_PDF_SOURCES
    src/pdf/src/PdfDocument.cpp
    src/pdf/src/PdfSplit.cpp
    src/pdf/src/PdfAnnotate.cpp
    src/pdf/src/PdfRaw.cpp
    src/pdf/src/PdfMeasure.cpp
    src/pdf/src/PdfScaleCheck.cpp
    src/pdf/src/PdfDimAudit.cpp
    src/pdf/src/PdfCoordExtract.cpp
    src/pdf/src/PdfShxText.cpp
    src/pdf/src/PdfOcr.cpp
    src/pdf/src/PdfAlign.cpp
    src/pdf/src/PdfDiff.cpp
    src/pdf/src/PdfViewerCore.cpp
    src/pdf/src/PdfSnap.cpp)
gosurvey_prebuilt_current(_pdf_prebuilt gosurvey_pdf SOURCES ${GOSURVEY_PDF_SOURCES} BUILD_FILES cmake/Engine.cmake)
if(_pdf_prebuilt)
  gosurvey_import_prebuilt_app_lib(gosurvey_pdf
    INCLUDE "${CMAKE_SOURCE_DIR}/src/pdf/include"
    LINK GoSurvey::Core GoSurvey::Math GoSurvey::Geometry pdfium GoSurvey::CoreShxFont)
  add_library(GoSurvey::Pdf ALIAS gosurvey_pdf)
else()
gosurvey_library(gosurvey_pdf GoSurvey::Pdf INCLUDE src/pdf/include
  SOURCES ${GOSURVEY_PDF_SOURCES}
  PRIVATE_INCLUDES src src/pdf
  DEPS GoSurvey::Core GoSurvey::Math GoSurvey::Geometry pdfium
  PRIVATE_DEPS GoSurvey::CoreShxFont)
target_compile_definitions(gosurvey_pdf PRIVATE NOMINMAX)
set_source_files_properties(
  src/pdf/src/PdfOcr.cpp src/pdf/src/PdfCoordExtract.cpp
  src/pdf/src/PdfDimAudit.cpp src/pdf/src/PdfScaleCheck.cpp
  src/pdf/src/PdfAlign.cpp src/pdf/src/PdfMeasure.cpp src/pdf/src/PdfSnap.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(gosurvey_pdf BATCH_SIZE 16)
endif()

gosurvey_library(gosurvey_pointcloud GoSurvey::PointCloud INCLUDE src/pointcloud/include
  SOURCES src/pointcloud/src/Octree.cpp src/pointcloud/src/Cache.cpp src/pointcloud/src/CylinderFit.cpp src/pointcloud/src/PipeTrace.cpp src/pointcloud/src/Slice.cpp
          src/pointcloud/src/PipeSquare.cpp
    src/pointcloud/src/Deviation.cpp
    src/pointcloud/src/PlaneFit.cpp
    src/pointcloud/src/CircleFit.cpp
    src/pointcloud/src/PoleFinder.cpp
    src/pointcloud/src/ScanFit.cpp
    src/pointcloud/src/FlatFace.cpp
    src/pointcloud/src/SteelFinder.cpp
    src/pointcloud/src/EdgeFinder.cpp
    src/pointcloud/src/TankFinder.cpp
    src/pointcloud/src/GroundFinder.cpp
    src/pointcloud/src/ScanView.cpp
    src/pointcloud/src/StrayPoints.cpp
  PRIVATE_INCLUDES src
  DEPS GoSurvey::Math GoSurvey::Core)

# --- IO -----------------------------------------------------------------------------------------
gosurvey_library(gosurvey_io_traverse_report GoSurvey::IOTraverseReport INCLUDE src/io/include
  SOURCES src/io/src/TraverseReportExport.cpp src/io/src/ContentsPagePdf.cpp
  PRIVATE_INCLUDES src
  PRIVATE_DEPS GoSurvey::Pdf)
target_compile_definitions(gosurvey_io_traverse_report PRIVATE NOMINMAX)

gosurvey_library(gosurvey_io_pointcloud GoSurvey::IOPointCloud INCLUDE src/io/include
  SOURCES
    src/io/src/PointCloudCacheImport.cpp
    src/io/src/CadPointCloudE57.cpp
    src/io/src/CadPointCloudPts.cpp
    src/io/src/CadPointCloudPtx.cpp
    src/io/src/CadPointCloudLas.cpp
    src/io/src/CadPointCloudLaz.cpp
  PRIVATE_INCLUDES src
  DEPS GoSurvey::PointCloud
  PRIVATE_DEPS E57Format::E57Format Laszip::laszip)
gosurvey_enable_unity(gosurvey_io_pointcloud BATCH_SIZE 8)

# File formats and persistence (only built when GOSURVEY_BUILD_APP=ON).
if(GOSURVEY_BUILD_APP)
set(GOSURVEY_IO_SOURCES
    src/io/src/FbkImport.cpp
    src/io/src/TraverseIo.cpp
    src/io/src/TraverseCommandLang.cpp
    src/io/src/StarNetImport.cpp
    src/io/src/Rw5Import.cpp
    src/io/src/JobXmlImport.cpp
    src/io/src/SpreadsheetIo.cpp
    src/io/src/GsIo.cpp
    src/io/src/RasterImage.cpp
    src/io/src/UserPrefs.cpp
    src/io/src/RecentDrawings.cpp
    src/io/src/Autosave.cpp
    src/io/src/Project.cpp
    src/io/src/ProjectPointDb.cpp
    src/io/src/ProjectPointRules.cpp
    src/io/src/ProjectAddDrawing.cpp
    src/io/src/ProjectFiles.cpp
    src/io/src/ProjectPack.cpp
    src/io/src/ProjectTurnover.cpp
    src/io/src/WhatsNewContent.cpp
    src/io/src/WikiContent.cpp
    src/io/src/WikiHelp.cpp
    src/io/src/SurveyCsv.cpp
    src/io/src/FieldCodeLibraryIo.cpp
    src/io/src/FieldCodeLibraryImport.cpp
    src/io/src/Rw5RawObsImport.cpp
    src/io/src/LandXmlIo.cpp
    src/io/src/AcadMtextCodes.cpp
    src/io/src/DxfIo.cpp
    src/io/src/DwgIo.cpp
    src/io/src/DwgLossNames.cpp
    src/io/src/DwgProbe.cpp
    src/io/src/FileLockInfo.cpp
    src/io/src/LibreDwg.cpp
    src/io/src/LibreDwgCad.cpp
    src/io/src/LibreDwgCivil.cpp
    src/io/src/LibreDwgCivilWriter.cpp
    src/io/src/LibreDwgField.cpp
    src/io/src/LibreDwgDynamicBlock.cpp
    src/io/src/LibreDwgMaterial.cpp
    src/io/src/LibreDwgAnnotContext.cpp
    src/io/src/LibreDwgVisualStyle.cpp
    src/io/src/LinetypeIo.cpp
    src/io/src/LibreDwgLights.cpp
    src/io/src/LibreDwgPlant.cpp
    src/io/src/DxfColors.cpp
    src/io/src/DwgMeshConvert.cpp
    src/io/src/GsMigrate.cpp
    src/io/src/gltfimport.cpp
    src/io/src/stlimport.cpp
    src/io/src/AcisSatParser.cpp
    src/io/src/AcisSatWriter.cpp
    src/io/src/AcisSatRecords.cpp)
set(GOSURVEY_DOMAIN_SOURCES
  # Commands
  src/commands/CadDocumentState.cpp
  src/commands/CadPickingHelpers.cpp
  src/commands/engine/CommandRegistry.cpp
  src/commands/engine/StepEngine.cpp
  src/commands/engine/TransparentCommand.cpp
  src/commands/modify/CadModifyPilotModule.cpp
  src/commands/modify/CadModifyRestModule.cpp
  src/commands/modify/CadSelectionTransform.cpp
  src/commands/draw/CadDrawModule.cpp
  src/commands/solid/CadSolidModule.cpp
  src/commands/pipe/CadPipeSiteModule.cpp
  src/commands/surface/CadSurfaceModule.cpp
  src/commands/surface/CadSurfacePickCommands.cpp
  src/commands/alignment/CadAlignmentModule.cpp
  src/commands/ucs/CadUcsViewModule.cpp
  src/commands/gizmo/CadGizmoGeoPropModule.cpp
  src/commands/blocks/CadBlocksModule.cpp
  src/commands/misc/CadMiscModule.cpp
  src/commands/pipe/CadPipeCommands.cpp
  src/commands/pipe/CadPipeFittedRun.cpp
  src/commands/surface/CadSurfaceCommands.cpp
  src/commands/connect/CadBlockConnectCommands.cpp
  src/commands/blocks/CadBlockCreateCommands.cpp
  src/commands/blocks/CadPointMarkerLibrary.cpp
  src/commands/report/CadVolumeReportCommands.cpp
  src/commands/drainage/CadDrainageCommands.cpp
  src/commands/revcloud/CadRevcloudCommands.cpp
  src/commands/featureline/CadFeatureLineCommands.cpp
  src/commands/solid/CadSolidEditCommands.cpp
  src/commands/solid/CadSolidFeatureCommands.cpp
  src/commands/solid/CadSolidPrimitiveCommands.cpp
  src/commands/solid/CadSolidSectionCommands.cpp
  src/commands/properties/CadPropertyCommands.cpp
  src/commands/surface/CadSurfaceDisplay.cpp
  src/commands/surface/CadSurfaceCoverageCommands.cpp
  src/commands/surface/CadSurfaceAutoSpots.cpp
  src/commands/surface/CadSurfaceBuildCommands.cpp
  src/commands/surface/CadSurfaceManageCommands.cpp
  src/commands/surface/CadSurfaceDrapeCommands.cpp
  src/commands/grading/CadGradingCommands.cpp
  src/commands/grading/CadGradingDaylight.cpp
  src/commands/grading/CadGradingDrain.cpp
  src/commands/grading/CadGradingDrainage.cpp
  src/commands/grading/CadGradingOptimize.cpp
  src/commands/grading/CadGradingOptimizePlan.cpp
  src/commands/grading/CadGradingRules.cpp
  src/commands/grading/CadGradingSearch.cpp
  src/commands/solid/CadSolidDisplay.cpp
  src/commands/pointcloud/CadPointCloudClash.cpp
  src/commands/pointcloud/CadPointCloudCommands.cpp
  src/commands/pointcloud/CadPointCloudCompare.cpp
  src/commands/pointcloud/CadPointCloudFaces.cpp
  src/commands/pointcloud/CadPointCloudFit.cpp
  src/commands/pointcloud/CadPointCloudPipes.cpp
  src/commands/pointcloud/CadPointCloudPoles.cpp
  src/commands/pointcloud/CadPointCloudSteel.cpp
  src/commands/pointcloud/CadPointCloudTanks.cpp
  src/commands/pointcloud/CadScanDesign.cpp
  src/commands/pointcloud/CadScanShapes.cpp
  src/commands/pointcloud/CadPointCloudSlice.cpp
  src/commands/pointcloud/CadPointCloudPoints.cpp
  src/commands/pointcloud/CadPointCloudRefresh.cpp
  src/commands/pointcloud/CadPointCloudSurface.cpp
  src/commands/pointcloud/CadPointCloudClassify.cpp
  src/commands/pointcloud/CadPointCloudView.cpp
  src/commands/pdf/CadPdfAttachCommands.cpp
  src/commands/layers/CadLayerStyleCommands.cpp
  src/commands/view/CadViewCommands.cpp
  src/commands/input/CadInputParsing.cpp
  src/commands/paperspace/CadPaperSpaceCommands.cpp
  src/commands/selection/CadSelectionCommands.cpp
  src/commands/clipboard/CadClipboardCommands.cpp
  src/commands/gizmo/CadGizmoCommands.cpp
  src/commands/annotation/CadAnnotationCommands.cpp
  src/commands/annotation/CadLineLabels.cpp
  src/commands/draw/CadDrawCommands.cpp
  src/commands/inquiry/CadInquiryCommands.cpp
  src/commands/modify/CadMoveRotateCommands.cpp
  src/commands/modify/CadScalePreviewCommands.cpp
  src/commands/modify/CadMirrorArrayDeleteCommands.cpp
  src/commands/modify/CadOffsetCommands.cpp
  src/commands/modify/CadCurveEditCommands.cpp
  src/commands/modify/CadFilletChamferCommands.cpp
  src/commands/modify/CadQuickTrim.cpp
  src/commands/modify/CadTrimCommands.cpp
  src/commands/modify/CadJoinOverkillCommands.cpp
  src/commands/CadCommands_Align.cpp
  src/commands/CadCommands_Alignment.cpp
  src/commands/alignment/CadAlignmentProfileCommands.cpp
  src/commands/alignment/CadAlignmentEditCommands.cpp
  src/commands/alignment/CadAlignmentStyleCommands.cpp
  src/commands/alignment/CadAlignmentLayoutCommands.cpp
  src/commands/CadCommands_Bench.cpp
  src/commands/CadCommands_DrawInquiry.cpp
  src/commands/CadCommands_Geo.cpp
  src/commands/CadCommands_Mleader.cpp
  src/commands/CadCommands_Ucs.cpp
  src/commands/CadBlocks.cpp
  src/commands/blocks/CadBlockEditorCommands.cpp
  # Document code, built here until block definitions stop needing CadEntities.hpp.
  src/document/src/StandardPipeParts.cpp
  src/commands/pipe/CadPipeCatalogCommands.cpp
  src/commands/CadColor.cpp
  src/commands/CadCoordinateFrame.cpp
  src/commands/CadDynInput.cpp
  src/commands/CadField.cpp
  src/commands/CadLinetype.cpp
  src/commands/CadOnlineMap.cpp
  src/commands/CadPropertyEdit.cpp
  src/commands/CadSurfaceEdit.cpp
  src/commands/ConvertDrawing.cpp
  src/commands/EntityId.cpp
  src/commands/ProjectAddFlow.cpp
  src/commands/ProjectCreate.cpp
  src/commands/ProjectFiles.cpp
  src/commands/ProjectPoints.cpp
  src/commands/ProjectSettings.cpp
  src/commands/ProjectTurnoverFlow.cpp
  src/commands/ProjectWarnings.cpp
  src/commands/SurveyPointActions.cpp
  src/commands/TraverseActions.cpp
  src/commands/TraverseFileActions.cpp
  src/commands/TraverseReportActions.cpp
  src/commands/ViewportZoomScale.cpp
  # Snapping and preview geometry (no GL despite the folder name)
  src/viewport/CadSnap.cpp
  src/viewport/TransformPreview.cpp
  src/viewport/CadRubberPreview.cpp
  src/alignment/AlignmentGrips.cpp
  src/util/solidpick.cpp
  src/util/WhatsNewLogic.cpp
  # PDF plot output (needs the command layer's drawing state)
  src/io/src/PdfPlot.cpp
  src/io/src/PlotStyleTable.cpp
  # Online map tiles (ADR-064); the app injects the network fetch and texture upload
  src/geo/WebMercator.cpp
  src/platform/MapTileService.cpp
  src/platform/StbImage.cpp
  # Platform pieces with no window
  src/platform/AppPaths.cpp
  src/platform/ProcessRun.cpp
  src/platform/CrashBuildInfo.cpp
  src/platform/CrashReporterWireReason.cpp
  src/update/UpdateCheck.cpp
  src/commands/f2f/CadFieldToFinishCommands.cpp
  src/commands/f2f/CadFieldToFinishCurveLabels.cpp
  src/commands/f2f/CadFieldLegendCommands.cpp
  src/commands/f2f/CadFieldToFinishTrees.cpp
  src/commands/f2f/CadFieldPhotosCommands.cpp
  src/commands/f2f/CadFieldToFinishUtilities.cpp
  src/commands/f2f/CadRawObsCommands.cpp)
set_source_files_properties(src/commands/f2f/CadFieldToFinishCommands.cpp src/commands/f2f/CadRawObsCommands.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
set_source_files_properties(src/document/src/StandardPipeParts.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_prebuilt_current(_io_prebuilt gosurvey_io SOURCES ${GOSURVEY_IO_SOURCES}
  BUILD_FILES cmake/Engine.cmake cmake/EmbedCivilSeed.cmake resources/templates/civil3d-r2018-seed.dwg)
gosurvey_prebuilt_current(_domain_prebuilt gosurvey_domain SOURCES ${GOSURVEY_DOMAIN_SOURCES} BUILD_FILES cmake/Engine.cmake)
# Each library is taken prebuilt on its own fingerprint: they link like any two static libraries, and
# a header change that could break that link changes both fingerprints.
if(_io_prebuilt)
  gosurvey_import_prebuilt_app_lib(gosurvey_io
    INCLUDE "${CMAKE_SOURCE_DIR}/src/io/include"
    LINK
      GoSurvey::Core GoSurvey::Math GoSurvey::Geometry GoSurvey::Document GoSurvey::Survey
      GoSurvey::Terrain GoSurvey::PointCloud GoSurvey::Pdf GoSurvey::IOPointCloud GoSurvey::IOTraverseReport
      LibreDWG::libredwg E57Format::E57Format miniz Laszip::laszip GoSurvey::CoreShxFont
      gosurvey_openxlsx gosurvey_pugixml)
  add_library(GoSurvey::IO ALIAS gosurvey_io)
else()
gosurvey_library(gosurvey_io GoSurvey::IO INCLUDE src/io/include
  SOURCES ${GOSURVEY_IO_SOURCES}
  PRIVATE_INCLUDES
    src src/app src/commands src/viewport src/ui src/util src/io src/io/src src/debug/include
    src/survey src/survey/include src/network/include src/renderer/include src/platform src/pdf
    src/font src/update third_party "${PUGIXML_INCLUDE}" ${GOSURVEY_OPENXLSX_INCLUDES}
    "${CMAKE_BINARY_DIR}/generated"
  DEPS
    GoSurvey::Core GoSurvey::Math GoSurvey::Geometry GoSurvey::Document GoSurvey::Survey
    GoSurvey::Terrain GoSurvey::PointCloud GoSurvey::Pdf GoSurvey::IOPointCloud GoSurvey::IOTraverseReport
  PRIVATE_DEPS
    LibreDWG::libredwg E57Format::E57Format miniz Laszip::laszip GoSurvey::CoreShxFont
    gosurvey_openxlsx gosurvey_pugixml)
# The LibreDWG bridges use its private headers.
set_source_files_properties(
  src/io/src/LibreDwg.cpp src/io/src/LibreDwgCad.cpp src/io/src/LibreDwgCivilWriter.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${GOSURVEY_LIBREDWG_DIR}/src"
  SKIP_UNITY_BUILD_INCLUSION ON)

set(_civil_seed_src "${CMAKE_SOURCE_DIR}/resources/templates/civil3d-r2018-seed.dwg")
set(_civil_seed_cpp "${CMAKE_BINARY_DIR}/generated/LibreDwgCivilSeedData.cpp")
add_custom_command(
  OUTPUT "${_civil_seed_cpp}"
  COMMAND "${CMAKE_COMMAND}"
          "-DINPUT=${_civil_seed_src}"
          "-DOUTPUT=${_civil_seed_cpp}"
          "-DSYMBOL=kCivil3dR2018SeedBytes"
          -P "${CMAKE_SOURCE_DIR}/cmake/EmbedCivilSeed.cmake"
  DEPENDS "${_civil_seed_src}" "${CMAKE_SOURCE_DIR}/cmake/EmbedCivilSeed.cmake"
  COMMENT "Embedding Civil 3D R2018 seed DWG")
target_sources(gosurvey_io PRIVATE "${_civil_seed_cpp}")
set_source_files_properties("${_civil_seed_cpp}" PROPERTIES
  SKIP_PRECOMPILE_HEADERS ON
  SKIP_UNITY_BUILD_INCLUSION ON)

set_source_files_properties(
  src/io/src/AcisSatRecords.cpp src/io/src/AcisSatParser.cpp src/io/src/AcisSatWriter.cpp
  src/io/src/JobXmlImport.cpp src/io/src/Rw5Import.cpp src/io/src/StarNetImport.cpp
  src/io/src/SurveyCsv.cpp src/io/src/gltfimport.cpp
  src/io/src/DwgProbe.cpp src/io/src/DxfIo.cpp
  src/io/src/LibreDwgAnnotContext.cpp src/io/src/LibreDwgCivil.cpp
  src/io/src/LibreDwgDynamicBlock.cpp src/io/src/LibreDwgField.cpp
  src/io/src/LibreDwgLights.cpp src/io/src/LibreDwgMaterial.cpp
  src/io/src/LibreDwgPlant.cpp src/io/src/LibreDwgVisualStyle.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
target_compile_definitions(gosurvey_io PRIVATE NOMINMAX)
gosurvey_enable_unity(gosurvey_io BATCH_SIZE 8)

endif()

if(_domain_prebuilt)
  gosurvey_import_prebuilt_app_lib(gosurvey_domain)
  target_link_libraries(gosurvey_domain INTERFACE
      GoSurvey::IO GoSurvey::Core GoSurvey::Math GoSurvey::Geometry GoSurvey::Survey GoSurvey::Debug
      GoSurvey::Terrain GoSurvey::PointCloud GoSurvey::IOPointCloud GoSurvey::Pdf GoSurvey::IOTraverseReport
      GoSurvey::Renderer GoSurvey::UI
      LibreDWG::libredwg E57Format::E57Format CsMap::csmap miniz Laszip::laszip
      comdlg32 ole32 shell32)
  set_target_properties(gosurvey_domain PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
    "${CMAKE_SOURCE_DIR}/src;${CMAKE_SOURCE_DIR}/src/app;${CMAKE_SOURCE_DIR}/src/commands;${CMAKE_SOURCE_DIR}/src/viewport;${CMAKE_SOURCE_DIR}/src/ui;${CMAKE_SOURCE_DIR}/src/util;${CMAKE_SOURCE_DIR}/src/io/src;${CMAKE_SOURCE_DIR}/src/survey;${CMAKE_SOURCE_DIR}/src/survey/include;${CMAKE_SOURCE_DIR}/src/network/include;${CMAKE_SOURCE_DIR}/src/renderer/include;${CMAKE_SOURCE_DIR}/src/platform;${CMAKE_SOURCE_DIR}/src/pdf;${CMAKE_SOURCE_DIR}/src/font;${CMAKE_SOURCE_DIR}/src/update;${CMAKE_SOURCE_DIR}/third_party;${CMAKE_BINARY_DIR}/generated")
else()
# --- Application domain -------------------------------------------------------------------------
# The command layer and everything else the app, the headless driver and the tests share. Nothing
# here opens a window or needs a GPU. Each executable supplies the platform seams: file dialogs
# (QtFileDialogs.cpp or HeadlessFileDialogs.cpp) and PDF attach (PdfAttach.cpp or HeadlessPdfAttach.cpp).
add_library(gosurvey_domain STATIC ${GOSURVEY_DOMAIN_SOURCES})
target_include_directories(gosurvey_domain PUBLIC
  src src/app src/commands src/viewport src/ui src/util src/io/src src/survey src/survey/include
  src/network/include src/renderer/include src/platform src/pdf src/font src/update third_party
  "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(gosurvey_domain PUBLIC
  GoSurvey::IO GoSurvey::Core GoSurvey::Math GoSurvey::Geometry GoSurvey::Survey GoSurvey::Debug
  GoSurvey::Terrain GoSurvey::PointCloud GoSurvey::IOPointCloud GoSurvey::Pdf GoSurvey::IOTraverseReport
  GoSurvey::Renderer GoSurvey::UI
  LibreDWG::libredwg E57Format::E57Format CsMap::csmap miniz Laszip::laszip
  comdlg32 ole32 shell32)
gosurvey_target_warnings(gosurvey_domain)
set_source_files_properties(
  src/platform/StbImage.cpp
  src/commands/engine/TransparentCommand.cpp
  src/commands/CadCommands_Geo.cpp src/commands/ProjectFiles.cpp
  src/commands/ProjectTurnoverFlow.cpp
  src/commands/alignment/CadAlignmentEditCommands.cpp
  src/commands/alignment/CadAlignmentLayoutCommands.cpp
  src/commands/alignment/CadAlignmentProfileCommands.cpp
  src/commands/alignment/CadAlignmentStyleCommands.cpp
  src/commands/blocks/CadBlockEditorCommands.cpp
  src/commands/grading/CadGradingCommands.cpp
  src/commands/grading/CadGradingDrain.cpp
  src/commands/grading/CadGradingDrainage.cpp
  src/commands/grading/CadGradingOptimize.cpp
  src/commands/grading/CadGradingOptimizePlan.cpp
  src/commands/layers/CadLayerStyleCommands.cpp
  src/commands/misc/CadMiscModule.cpp
  src/commands/modify/CadCurveEditCommands.cpp
  src/commands/modify/CadJoinOverkillCommands.cpp
  src/commands/modify/CadMirrorArrayDeleteCommands.cpp
  src/commands/modify/CadModifyRestModule.cpp
  src/commands/modify/CadSelectionTransform.cpp
  src/commands/surface/CadSurfaceBuildCommands.cpp
  src/commands/surface/CadSurfaceDrapeCommands.cpp
  src/commands/surface/CadSurfaceManageCommands.cpp
  src/commands/surface/CadSurfaceModule.cpp
  src/commands/surface/CadSurfacePickCommands.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
gosurvey_enable_unity(gosurvey_domain BATCH_SIZE 16)
target_compile_definitions(gosurvey_domain PRIVATE NOMINMAX)
if(GOSURVEY_ENABLE_ANALYZE)
  set_source_files_properties(src/platform/StbImage.cpp PROPERTIES COMPILE_OPTIONS /analyze-)
endif()
endif()

# Windowless implementations of the platform seams (file dialogs, PDF attach). Built from source whether
# gosurvey_domain is prebuilt or not: the headless tools link it either way.
add_library(gosurvey_headless_seams STATIC
  src/platform/HeadlessFileDialogs.cpp
  src/platform/HeadlessPdfAttach.cpp)
target_link_libraries(gosurvey_headless_seams PUBLIC gosurvey_domain)
gosurvey_target_warnings(gosurvey_headless_seams)

# Umbrella for application consumers. Each system stays linkable on its own.
add_library(gosurvey_engine INTERFACE)
add_library(GoSurvey::Engine ALIAS gosurvey_engine)
target_link_libraries(gosurvey_engine INTERFACE gosurvey_domain GoSurvey::Document GoSurvey::Events)
endif()
