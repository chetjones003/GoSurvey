// CadCommands_Bench.cpp — REQ-100 frame-budget benchmark (BENCH command),
// split out of CadCommands.cpp (TASK-150 Phase 2, GitHub issue #142).
//
// StartFrameBudgetBench installs the bench scene + scripted orbit; the frame
// loop drives it and calls FinishFrameBudgetBench, which restores the drawing
// and writes the report. Both declared in CadCommands.hpp.

#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"
#include <GoSurvey/Debug/BenchScene.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>
#include "SurfaceStyle.hpp"
#include "AppPaths.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

/// REQ-495 acceptance 4 scene: `count` alignments on a square grid, each `entities` long, alternating 50-unit tangents
/// and gentle curves so every alignment has true curves to sample. Ids start at `firstId`.
std::vector<alignment::Alignment> BenchAlignmentScene(int count, int entities, std::uint64_t firstId) {
  assert(count > 0 && entities > 0);
  assert(count <= 100000 && entities <= 100000);
  const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
  std::vector<alignment::Alignment> out;
  out.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    alignment::Alignment a;
    a.id = firstId + static_cast<std::uint64_t>(i);
    a.name = "BENCH " + std::to_string(i + 1);
    if (!a.AppendTangent({200.0 * (i % side), 5000.0 * (i / side)}, 0.0, 50.0)) continue;
    for (int k = 1; k < entities; ++k) {
      const bool ok = k % 2 == 0 ? a.AppendTangent(50.0) : a.AppendCurve(400.0, 30.0, (k / 2) % 2 == 0);
      if (!ok) break;
    }
    out.push_back(std::move(a));
  }
  return out;
}

}  // namespace

/// Install the bench scene, saving the user's polylines so the run cannot cost them their drawing.
///
/// The camera is saved too and forced to a fixed starting orientation: a benchmark that began from
/// whatever the user was looking at would measure a different amount of geometry every run, and the
/// number would not be comparable to the one in the requirement.
bool StartFrameBudgetBench(AppCommandState& st, int segments, int frames, std::vector<std::string>& log) {
  if (st.bench.active) {
    log.push_back("BENCH — a run is already in progress.");
    return false;
  }
  if (st.activeSpaceIndex != kModelSpaceIndex) {
    log.push_back("BENCH — switch to model space first (REQ-100 measures the model viewport).");
    return false;
  }
  if (segments < 1 || frames < 1) {
    log.push_back("BENCH — segment count and frame count must both be positive.");
    return false;
  }

  AppCommandState::BenchRun& b = st.bench;
  b.savedPolyVerts = st.drawing.userPolylineVerts;
  b.savedPolyOffsets = st.drawing.userPolylineOffsets;
  b.savedPolyClosed = st.drawing.userPolylineClosed;
  b.savedPolyAttrs = st.drawing.userPolylineAttrs;
  b.savedSurfaces = st.drawing.cadSurfaces;
  b.savedSurfaceAttrs = st.drawing.cadSurfaceAttrs;
  b.savedMeshes = st.drawing.cadMeshes;
  b.savedMeshAttrs = st.drawing.cadMeshAttrs;
  b.savedSolids = st.drawing.cadSolids;
  b.savedSolidAttrs = st.drawing.cadSolidAttrs;
  b.savedAlignments = st.drawing.alignments;
  b.savedSampleLines = st.drawing.sampleLines;  // REQ-519
  b.savedVisualStyle = st.drawing.display.viewportVisualStyle;
  b.savedAzimuthDeg = st.viewportAzimuthDeg;
  b.savedElevationDeg = st.viewportElevationDeg;
  b.savedRollDeg = st.viewportRollDeg;  // #153
  b.savedZoom = st.viewportZoom;
  b.savedPanX = st.viewportPanX;
  b.savedPanY = st.viewportPanY;
  b.savedPanZ = st.viewportPanZ;

  if (b.solidCount > 0) {
    // B-rep solid profile (REQ-313 / REQ-100). The line, surface and mesh stores are emptied for the
    // same reason the other large profiles empty them: the number has to be the solids' cost and
    // nothing else.
    //
    // The scene is MANY solids rather than one big one, and that is the measurement's whole point. A
    // solid's per-frame cost is not one large indexed upload — it is a cache lookup, a stream upload
    // and a draw call per solid for the faces, and another for the edges. Ten thousand triangles in
    // one solid and in a hundred solids are completely different frames, and the second is what a
    // real model looks like. This is also the profile that can catch the failure #120 names
    // directly: if the tessellation were being regenerated per frame, it would show up here and
    // nowhere else.
    st.drawing.userPolylineVerts.clear();
    st.drawing.userPolylineOffsets.clear();  // empty, not {0} — see ErasePolylineByIndex / issue #60
    st.drawing.userPolylineClosed.clear();
    st.drawing.userPolylineAttrs.clear();
    st.drawing.cadSurfaces.clear();
    st.drawing.cadSurfaceAttrs.clear();
    st.drawing.cadMeshes.clear();
    st.drawing.cadMeshAttrs.clear();
    st.drawing.cadSolids.clear();
    st.drawing.cadSolidAttrs.clear();
    st.solidDisplayCache.clear();
    st.solidDisplayIndex.clear();
    st.solidDisplayGeometry.solids.clear();

    // A grid of alternating cylinders and spheres — the two curved primitives, so the tessellation
    // is real work rather than a box's twelve triangles.
    const int side = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(b.solidCount)))));
    int made = 0;
    for (int gy = 0; gy < side && made < b.solidCount; ++gy) {
      for (int gx = 0; gx < side && made < b.solidCount; ++gx) {
        ucs::Ucs frame;
        frame.origin = {static_cast<double>(gx) * 30.0, static_cast<double>(gy) * 30.0, 0.0};
        brep::Solid s;
        brep::Problem why = brep::Problem::Ok;
        const bool ok = (made % 2 == 0) ? brep::MakeCylinder(frame, 8.0, 20.0, &s, &why)
                                        : brep::MakeSphere(frame, 9.0, &s, &why);
        if (!ok) {
          log.push_back(std::string("BENCH — solid scene failed to build: ") + brep::ProblemText(why));
          return false;
        }
        st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
        st.drawing.cadSolidAttrs.push_back(MakeNewEntityAttrs(st));
        ++made;
      }
    }
    b.solidCount = made;

    // Count the triangles the profile will actually draw, so the report states a DENSITY rather than
    // an object count nobody can compare against REQ-100's other profiles.
    b.solidTriangleCount = 0;
    for (const CadSolidPtr& sp : st.drawing.cadSolids) {
      brep::Tessellation t;
      brep::Problem tw = brep::Problem::Ok;
      if (brep::Tessellate(*sp, kSolidChordToleranceFt, &t, &tw))
        b.solidTriangleCount += t.triangleCount();
    }

    // Shaded, for the reason the mesh profile forces it: that is the style REQ-064's budget
    // condition is stated in, and it is the only style in which a solid's FACES are drawn at all.
    st.drawing.display.viewportVisualStyle = VisualStyle::Shaded;
    b.segmentCount = 0;
  } else if (b.meshTriangleCount > 0) {
    // Shaded-mesh profile (REQ-100 (b), density decided 2026-08-15). The line stores are emptied
    // for the same reason the surface profile empties them: the number has to be the mesh's cost
    // and nothing else. Surfaces are cleared too, so the two large profiles can never overlap.
    st.drawing.userPolylineVerts.clear();
    st.drawing.userPolylineOffsets.clear();  // empty, not {0} — see ErasePolylineByIndex / issue #60
    st.drawing.userPolylineClosed.clear();
    st.drawing.userPolylineAttrs.clear();
    st.drawing.cadSurfaces.clear();
    st.drawing.cadSurfaceAttrs.clear();

    auto mesh = std::make_shared<CadMesh>();
    b.meshTriangleCount =
        benchscene::BuildMeshScene(b.meshTriangleCount, &mesh->vertsXyz, &mesh->normalsXyz, &mesh->indices);
    mesh->sourceName = "BENCH mesh";
    // One part, deliberately: this is the shape TASK-041 measured the mesh path against, so the two
    // numbers are comparable. A real import has hundreds of parts and therefore hundreds of draw
    // calls — that per-part cost is NOT in this profile, and saying so is better than inventing a
    // part count nobody chose.
    CadMeshPart part;
    part.name = "terrain";
    part.indexBegin = 0;
    part.indexCount = static_cast<int>(mesh->indices.size());
    mesh->parts.push_back(part);
    st.drawing.cadMeshes.assign(1, std::move(mesh));
    st.drawing.cadMeshAttrs.assign(1, MakeNewEntityAttrs(st));

    // The profile is *shaded* meshes. In 2D Wireframe the mesh is not drawn at all (TASK-041 §9),
    // so measuring in the user's current style would measure whatever they happened to be in.
    st.drawing.display.viewportVisualStyle = VisualStyle::Shaded;
    b.segmentCount = 0;  // no line segments in this profile; the report prints triangles instead
  } else if (b.surfacePointCount > 0) {
    // Surface profile (REQ-100 as amended / ADR-028): the scene is ONE surface, and the line stores
    // are emptied so the measurement is the surface's cost and nothing else. Triangle edges are
    // regenerated display geometry, which is exactly why this profile is not implied by the other
    // two and has to be measured on its own.
    st.drawing.userPolylineVerts.clear();
    st.drawing.userPolylineOffsets.clear();  // empty, not {0} — see ErasePolylineByIndex / issue #60
    st.drawing.userPolylineClosed.clear();
    st.drawing.userPolylineAttrs.clear();

    std::vector<float> ptsXyz;
    const int n = benchscene::BuildSurfacePointScene(b.surfacePointCount, &ptsXyz);
    std::vector<TinInputPoint> pts;
    pts.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
      pts.push_back({static_cast<double>(ptsXyz[static_cast<size_t>(i) * 3 + 0]),
                     static_cast<double>(ptsXyz[static_cast<size_t>(i) * 3 + 1]),
                     ptsXyz[static_cast<size_t>(i) * 3 + 2]});
    const TinBuildResult tr = BuildTin(pts);
    if (!tr.ok()) {
      log.push_back(std::string("BENCH — surface scene failed to triangulate: ") + tr.message);
      return false;
    }
    auto tin = std::make_shared<CadTin>();
    tin->vertsXyz = tr.vertsXyz;
    tin->indices = tr.indices;
    CadSurface bs;
    bs.name = "BENCH surface";
    bs.tin = std::move(tin);
    b.surfaceTriangleCount = bs.triangleCount();
    st.drawing.cadSurfaces.assign(1, std::move(bs));
    st.drawing.cadSurfaceAttrs.assign(1, MakeNewEntityAttrs(st));
    b.segmentCount = b.surfaceTriangleCount * 3;  // triangulation edges, for the report

    // REQ-100 profile (c) is defined as a **contoured** surface, and until REQ-070 landed this case
    // measured an uncontoured one because contours did not exist. The bench surface carries no
    // styleName, so it resolves to "Standard" — which draws contours and the border — and the record
    // below states the interval, because a contour count is meaningless without it.
    SurfaceStyles::EnsureStandard(st.drawing.surfaceStyles);
    if (const SurfaceStyle* bstyle = SurfaceStyles::Resolve(st.drawing.surfaceStyles, std::string())) {
      b.surfaceMinorIntervalFt = bstyle->minorIntervalFt;
      b.surfaceMajorIntervalFt = bstyle->majorIntervalFt;
    }
  } else if (b.alignmentCount > 0) {
    // REQ-495 acceptance 4: the alignments alone, so the number is their display cost and nothing else.
    st.drawing.userPolylineVerts.clear();
    st.drawing.userPolylineOffsets.clear();
    st.drawing.userPolylineClosed.clear();
    st.drawing.userPolylineAttrs.clear();
    st.drawing.alignments = BenchAlignmentScene(b.alignmentCount, b.alignmentEntityCount, st.nextEntityId);
    st.drawing.sampleLines.clear();  // REQ-519: the bench scene has no sample lines; the saved ones come back after the run
    st.nextEntityId += static_cast<std::uint64_t>(b.alignmentCount);
    b.segmentCount = 0;
  } else {
    b.segmentCount = benchscene::BuildContourScene(segments, &st.drawing.userPolylineVerts, &st.drawing.userPolylineOffsets,
                                                   &st.drawing.userPolylineClosed);
    st.drawing.userPolylineAttrs.assign(st.drawing.userPolylineClosed.size(), MakeNewEntityAttrs(st));
  }

  // Frame the whole scene from a tilted view. The framing is computed from the geometry rather than
  // hard-coded: if any of the scene falls outside the viewport the GPU stops rasterising it and the
  // benchmark measures less than the density the requirement names. Sizing to the scene's bounding
  // SPHERE means that stays true through the whole orbit, at every azimuth.
  double mnX = 1e300, mxX = -1e300, mnY = 1e300, mxY = -1e300, mnZ = 1e300, mxZ = -1e300;
  // Whichever store the profile filled: the contour scene lives in the polylines, the surface
  // profile in the TIN, the mesh profile in the mesh. Framing from the wrong one would put the
  // scene off screen and measure a viewport with nothing in it.
  // Whichever store the profile filled — held as a pointer pair (data + size) so a float mesh/TIN
  // store and the double polyline store can both feed the same bounds walk below.
  const float* frameF = nullptr;
  const double* frameD = nullptr;
  size_t frameN = 0;
  if (b.meshTriangleCount > 0 && !st.drawing.cadMeshes.empty() && st.drawing.cadMeshes[0]) {
    frameF = st.drawing.cadMeshes[0]->vertsXyz.data();
    frameN = st.drawing.cadMeshes[0]->vertsXyz.size();
  } else if (b.surfacePointCount > 0 && !st.drawing.cadSurfaces.empty() && st.drawing.cadSurfaces[0].tin) {
    frameD = st.drawing.cadSurfaces[0].tin->vertsXyz.data();
    frameN = st.drawing.cadSurfaces[0].tin->vertsXyz.size();
  } else {
    frameD = st.drawing.userPolylineVerts.data();
    frameN = st.drawing.userPolylineVerts.size();
  }
  const auto frameVertAt = [&](size_t i) -> double {
    return frameD ? frameD[i] : static_cast<double>(frameF[i]);
  };
  // The solid profile frames from the solids' ANALYTIC bounds instead — there is no vertex array to
  // walk, and a sphere's two stored vertices would frame a line segment rather than a scene, putting
  // most of the geometry off screen and measuring a viewport with nothing in it.
  if (b.alignmentCount > 0) {
    for (const alignment::Alignment& al : st.drawing.alignments) {
      alignment::Point2 lo, hi;
      if (!al.Bounds(&lo, &hi)) continue;
      mnX = std::min(mnX, lo.x);
      mxX = std::max(mxX, hi.x);
      mnY = std::min(mnY, lo.y);
      mxY = std::max(mxY, hi.y);
    }
    mnZ = std::min(mnZ, 0.0);
    mxZ = std::max(mxZ, 0.0);
  }
  if (b.solidCount > 0) {
    for (const CadSolidPtr& sp : st.drawing.cadSolids) {
      if (!sp)
        continue;
      const brep::Bounds bb = brep::ComputeBounds(*sp);
      if (!bb.valid)
        continue;
      mnX = std::min(mnX, bb.mn.x);
      mxX = std::max(mxX, bb.mx.x);
      mnY = std::min(mnY, bb.mn.y);
      mxY = std::max(mxY, bb.mx.y);
      mnZ = std::min(mnZ, bb.mn.z);
      mxZ = std::max(mxZ, bb.mx.z);
    }
  }
  for (size_t i = 0; i + 2 < frameN; i += 3) {
    mnX = std::min(mnX, frameVertAt(i));
    mxX = std::max(mxX, frameVertAt(i));
    mnY = std::min(mnY, frameVertAt(i + 1));
    mxY = std::max(mxY, frameVertAt(i + 1));
    mnZ = std::min(mnZ, frameVertAt(i + 2));
    mxZ = std::max(mxZ, frameVertAt(i + 2));
  }
  const double cx = 0.5 * (mnX + mxX);
  const double cy = 0.5 * (mnY + mxY);
  const double cz = 0.5 * (mnZ + mxZ);
  const double radius =
      0.5 * std::sqrt((mxX - mnX) * (mxX - mnX) + (mxY - mnY) * (mxY - mnY) + (mxZ - mnZ) * (mxZ - mnZ));
  st.viewportPanX = cx;
  st.viewportPanY = cy;
  st.viewportPanZ = cz;
  const double halfH = std::max(radius * 1.05, 1.0);  // 5% margin so nothing clips at the edge
  st.viewportZoom = static_cast<float>(50.0 / halfH);
  st.viewportAzimuthDeg = 0.f;
  st.viewportElevationDeg = 55.f;
  st.viewportRollDeg = 0.f;  // #153

  b.frameMs.clear();
  b.frameMs.reserve(static_cast<size_t>(frames));
  b.framesTotal = frames;
  b.warmupFrames = 60;
  b.frameIndex = 0;
  // Reset the cache-regeneration baseline for EVERY profile, not just the surface one. `frameIndex`
  // is zeroed just above, so a second `BENCH` in the same session re-enters warmup — but
  // `regenBaselineTaken` / `regenAtStart` persist on `AppCommandState::bench`, and
  // `solidDisplayRegenCount` (like `surfaceDisplayRegenCount`) is cumulative across the session. Left
  // stale, the second run's baseline is the FIRST run's, so its own scene-build tessellation is
  // counted as "regenerated during the run" and the report cries NOT HELD on a cache that held fine.
  // (GitHub issue #194: this was the whole of the apparent 400/1200-regen failure.)
  b.regenBaselineTaken = false;
  b.regenAtStart = 0;
  b.regenDuringRun = 0;
  b.orbitDegPerFrame = 0.5;  // a full turn every 720 frames — continuous, and never repeats a frame
  b.sceneInstalled = true;
  b.active = true;
  BumpCadGpuCache(st);

  char scene[64];
  if (b.meshTriangleCount > 0)
    std::snprintf(scene, sizeof(scene), "%d triangles, Shaded", b.meshTriangleCount);
  else if (b.surfacePointCount > 0)
    std::snprintf(scene, sizeof(scene), "%d points", b.surfacePointCount);
  else if (b.alignmentCount > 0)
    std::snprintf(scene, sizeof(scene), "%d alignments x %d entities", b.alignmentCount, b.alignmentEntityCount);
  else
    std::snprintf(scene, sizeof(scene), "%d segments", b.segmentCount);

  char msg[256];
  std::snprintf(msg, sizeof(msg),
                "BENCH — REQ-100: %s, %d frames (%d warm-up), continuous orbit. Vsync is disabled for the "
                "run; the drawing%s restored when it finishes.",
                scene, frames, b.warmupFrames,
                b.meshTriangleCount > 0 ? " and the visual style are" : " is");
  log.push_back(msg);
  return true;
}

/// REQ-100 profile (e) (TASK-270 §14). Unlike every other profile, there is no synthetic scene to
/// build here — REQ-100 names the reference scene as "the user's own driving E57." This clears the
/// other entity stores (so the run measures the cloud alone, same as every other profile), saves
/// camera state, and starts the real async import; \ref InstallPointCloudBenchScene finishes the
/// job once `TickPointCloudImport` reaps it.
bool StartPointCloudBench(AppCommandState& st, const std::string& path, std::vector<std::string>& log) {
  if (st.bench.active || st.bench.pointCloudImportPending) {
    log.push_back("BENCH — a run is already in progress.");
    return false;
  }
  if (st.activeSpaceIndex != kModelSpaceIndex) {
    log.push_back("BENCH — switch to model space first (REQ-100 measures the model viewport).");
    return false;
  }
  if (path.empty()) {
    log.push_back("BENCH POINTCLOUD — usage: BENCH POINTCLOUD <path to .e57>.");
    return false;
  }

  AppCommandState::BenchRun& b = st.bench;
  b.savedPolyVerts = st.drawing.userPolylineVerts;
  b.savedPolyOffsets = st.drawing.userPolylineOffsets;
  b.savedPolyClosed = st.drawing.userPolylineClosed;
  b.savedPolyAttrs = st.drawing.userPolylineAttrs;
  b.savedSurfaces = st.drawing.cadSurfaces;
  b.savedSurfaceAttrs = st.drawing.cadSurfaceAttrs;
  b.savedMeshes = st.drawing.cadMeshes;
  b.savedMeshAttrs = st.drawing.cadMeshAttrs;
  b.savedSolids = st.drawing.cadSolids;
  b.savedSolidAttrs = st.drawing.cadSolidAttrs;
  b.savedAlignments = st.drawing.alignments;
  b.savedSampleLines = st.drawing.sampleLines;  // REQ-519
  b.savedVisualStyle = st.drawing.display.viewportVisualStyle;
  b.savedAzimuthDeg = st.viewportAzimuthDeg;
  b.savedElevationDeg = st.viewportElevationDeg;
  b.savedRollDeg = st.viewportRollDeg;
  b.savedZoom = st.viewportZoom;
  b.savedPanX = st.viewportPanX;
  b.savedPanY = st.viewportPanY;
  b.savedPanZ = st.viewportPanZ;

  // Cleared so the profile measures the point cloud alone — the point cloud itself is NOT cleared
  // or restored (TASK-270 §14 ASSUMPTION): it is a real import of a real file the user pointed at
  // by path, kept in the drawing afterward like any `POINTCLOUDATTACH`, not synthetic geometry that
  // only exists for the measurement.
  st.drawing.userPolylineVerts.clear();
  st.drawing.userPolylineOffsets.clear();  // empty, not {0} — see ErasePolylineByIndex / issue #60
  st.drawing.userPolylineClosed.clear();
  st.drawing.userPolylineAttrs.clear();
  st.drawing.cadSurfaces.clear();
  st.drawing.cadSurfaceAttrs.clear();
  st.drawing.cadMeshes.clear();
  st.drawing.cadMeshAttrs.clear();
  st.drawing.cadSolids.clear();
  st.drawing.cadSolidAttrs.clear();
  st.solidDisplayCache.clear();
  st.solidDisplayIndex.clear();
  st.solidDisplayGeometry.solids.clear();

  b.surfacePointCount = 0;
  b.meshTriangleCount = 0;
  b.solidCount = 0;
  b.segmentCount = 0;
  b.pointCloudPath = path;
  b.pointCloudImportPending = true;
  b.pointCloudDiskStallFrames = 0;
  b.pointCloudPeakResidentLeafBytes = 0;
  b.pointCloudLodTargetPoints = 0;

  log.push_back("BENCH — REQ-100 profile (e): importing the point cloud before starting the timed "
                "orbit (this can take a while for a multi-GB file)...");
  if (!StartPointCloudImportAsync(st, path, log)) {
    // Import refused to start (e.g. an unrelated import already running) — undo the clear so the
    // user's drawing is not left empty for a run that never happened.
    st.drawing.userPolylineVerts = std::move(b.savedPolyVerts);
    st.drawing.userPolylineOffsets = std::move(b.savedPolyOffsets);
    st.drawing.userPolylineClosed = std::move(b.savedPolyClosed);
    st.drawing.userPolylineAttrs = std::move(b.savedPolyAttrs);
    st.drawing.cadSurfaces = std::move(b.savedSurfaces);
    st.drawing.cadSurfaceAttrs = std::move(b.savedSurfaceAttrs);
    st.drawing.cadMeshes = std::move(b.savedMeshes);
    st.drawing.cadMeshAttrs = std::move(b.savedMeshAttrs);
    st.drawing.cadSolids = std::move(b.savedSolids);
    st.drawing.cadSolidAttrs = std::move(b.savedSolidAttrs);
    b.pointCloudImportPending = false;
    b.pointCloudPath.clear();
    return false;
  }
  return true;
}

/// Called from `TickPointCloudImport` once the deferred import lands. On success, installs the
/// scripted orbit exactly as `StartFrameBudgetBench`'s tail does, framed from the cloud's octree
/// ROOT bounds (in-memory, no disk read — mirrors the solid profile's analytic-bounds framing,
/// since there is no flat vertex array cheap enough to walk for a multi-hundred-million-point
/// cloud). On failure, restores the cleared stores so the user's drawing is not left empty.
void InstallPointCloudBenchScene(AppCommandState& st, std::vector<std::string>& log) {
  AppCommandState::BenchRun& b = st.bench;
  if (!b.pointCloudImportPending)
    return;
  b.pointCloudImportPending = false;

  if (st.drawing.cadPointClouds.empty()) {
    // The import failed — TickPointCloudImport already logged why. Restore what was cleared.
    log.push_back("BENCH — point-cloud import failed; run aborted, drawing restored.");
    st.drawing.userPolylineVerts = std::move(b.savedPolyVerts);
    st.drawing.userPolylineOffsets = std::move(b.savedPolyOffsets);
    st.drawing.userPolylineClosed = std::move(b.savedPolyClosed);
    st.drawing.userPolylineAttrs = std::move(b.savedPolyAttrs);
    st.drawing.cadSurfaces = std::move(b.savedSurfaces);
    st.drawing.cadSurfaceAttrs = std::move(b.savedSurfaceAttrs);
    st.drawing.cadMeshes = std::move(b.savedMeshes);
    st.drawing.cadMeshAttrs = std::move(b.savedMeshAttrs);
    st.drawing.cadSolids = std::move(b.savedSolids);
    st.drawing.cadSolidAttrs = std::move(b.savedSolidAttrs);
    b.pointCloudPath.clear();
    BumpCadGpuCache(st);
    return;
  }

  const std::shared_ptr<const CadPointCloud>& cloud = st.drawing.cadPointClouds.back();
  const pointcloud::Bounds& bb =
      cloud->octree.nodes.empty() ? pointcloud::Bounds{} : cloud->octree.nodes[0].bounds;
  double middle[3];
  cloud->placement.toDrawing(0.5 * (bb.minX + bb.maxX), 0.5 * (bb.minY + bb.maxY), 0.5 * (bb.minZ + bb.maxZ), middle);
  const auto [cx, cy, cz] = middle;
  const double radius = 0.5 * cloud->placement.scale() * std::sqrt((bb.maxX - bb.minX) * (bb.maxX - bb.minX) +
                                        (bb.maxY - bb.minY) * (bb.maxY - bb.minY) +
                                        (bb.maxZ - bb.minZ) * (bb.maxZ - bb.minZ));
  st.viewportPanX = cx;
  st.viewportPanY = cy;
  st.viewportPanZ = cz;
  const double halfH = std::max(radius * 1.05, 1.0);
  st.viewportZoom = static_cast<float>(50.0 / halfH);
  st.viewportAzimuthDeg = 0.f;
  st.viewportElevationDeg = 55.f;
  st.viewportRollDeg = 0.f;
  // Every visual style draws point clouds (unlike meshes), so the user's own style is left alone.

  b.frameMs.clear();
  b.frameMs.reserve(900);
  b.framesTotal = 900;  // REQ-100's own default; BENCH POINTCLOUD <path> has no inline override
  b.warmupFrames = 60;
  b.frameIndex = 0;
  b.regenBaselineTaken = false;
  b.regenAtStart = 0;
  b.regenDuringRun = 0;
  b.orbitDegPerFrame = 0.5;
  b.pointCloudLodTargetPoints = st.pointCloudDisplay.lodTargetPoints;
  b.pointCloudDiskStallFrames = 0;
  b.pointCloudPeakResidentLeafBytes = 0;
  b.sceneInstalled = true;
  b.active = true;
  BumpCadGpuCache(st);

  char msg[256];
  std::snprintf(msg, sizeof(msg),
                "BENCH — REQ-100 profile (e): point cloud loaded, %d frames (%d warm-up), continuous "
                "orbit. Vsync is disabled for the run; the drawing is restored when it finishes.",
                b.framesTotal, b.warmupFrames);
  log.push_back(msg);
}

/// Restore the drawing and camera, and report. Called from the frame loop when the run completes.
void FinishFrameBudgetBench(AppCommandState& st, std::vector<std::string>& log) {
  AppCommandState::BenchRun& b = st.bench;
  if (!b.active)
    return;
  if (b.sceneInstalled) {
    st.drawing.userPolylineVerts = std::move(b.savedPolyVerts);
    st.drawing.userPolylineOffsets = std::move(b.savedPolyOffsets);
    st.drawing.userPolylineClosed = std::move(b.savedPolyClosed);
    st.drawing.userPolylineAttrs = std::move(b.savedPolyAttrs);
    st.drawing.cadSurfaces = std::move(b.savedSurfaces);
    st.drawing.cadSurfaceAttrs = std::move(b.savedSurfaceAttrs);
    st.drawing.cadMeshes = std::move(b.savedMeshes);
    st.drawing.cadMeshAttrs = std::move(b.savedMeshAttrs);
    st.drawing.cadSolids = std::move(b.savedSolids);
    st.drawing.cadSolidAttrs = std::move(b.savedSolidAttrs);
    st.drawing.alignments = std::move(b.savedAlignments);
    st.drawing.sampleLines = std::move(b.savedSampleLines);  // REQ-519
    b.savedSampleLines.clear();
    b.savedAlignments.clear();
    st.drawing.display.viewportVisualStyle = b.savedVisualStyle;
    b.savedMeshes.clear();
    b.savedMeshAttrs.clear();
    b.savedSolids.clear();
    b.savedSolidAttrs.clear();
    b.savedPolyVerts.clear();
    b.savedPolyOffsets.clear();
    b.savedPolyClosed.clear();
    b.savedPolyAttrs.clear();
    b.savedSurfaces.clear();
    b.savedSurfaceAttrs.clear();
    st.viewportAzimuthDeg = b.savedAzimuthDeg;
    st.viewportElevationDeg = b.savedElevationDeg;
    st.viewportRollDeg = b.savedRollDeg;  // #153
    st.viewportZoom = b.savedZoom;
    st.viewportPanX = b.savedPanX;
    st.viewportPanY = b.savedPanY;
    st.viewportPanZ = b.savedPanZ;
    b.sceneInstalled = false;
    BumpCadGpuCache(st);
  }
  b.active = false;

  const benchscene::FrameStats s = benchscene::Summarize(b.frameMs);
  if (s.frames < 1) {
    log.push_back("BENCH — no frames were timed; nothing to report.");
    return;
  }
  constexpr double kBudgetMs = 16.0;  // REQ-100
  const bool pass = s.p95Ms <= kBudgetMs;
  // Name the profile, and describe the scene that produced the number: REQ-100 has three profiles,
  // and a p95 quoted without saying which one it measured is as unreproducible as one quoted
  // without the reference machine. Built once and used by BOTH the console line and the file
  // record below — the record is the half that outlives the session, and it is the half that used
  // to omit this (a surface run was preserved as "segments 599898", indistinguishable from a
  // 600k-segment line scene).
  const char* profileName = "line segments";
  char scene[128];
  std::snprintf(scene, sizeof(scene), "%d segments", b.segmentCount);
  if (b.solidCount > 0) {
    profileName = "B-rep solids";
    // Both numbers, deliberately: the triangle count is what makes this comparable with the mesh
    // profile, and the SOLID count is what the per-object cost scales with. A p95 quoted for
    // "40,000 triangles" alone would not say whether it came from one solid or four hundred.
    std::snprintf(scene, sizeof(scene), "%d solids, %d triangles, Shaded", b.solidCount,
                  b.solidTriangleCount);
  } else if (b.meshTriangleCount > 0) {
    profileName = "shaded meshes";
    std::snprintf(scene, sizeof(scene), "%d triangles, Shaded", b.meshTriangleCount);
  } else if (b.surfacePointCount > 0) {
    profileName = "surface (contoured)";
    std::snprintf(scene, sizeof(scene), "%d points, %d triangles, contoured at %s/%s ft (%d contour segs)",
                  b.surfacePointCount, b.surfaceTriangleCount,
                  SurfaceStyles::FormatFt(b.surfaceMinorIntervalFt).c_str(),
                  SurfaceStyles::FormatFt(b.surfaceMajorIntervalFt).c_str(), b.surfaceContourSegs);
  } else if (b.alignmentCount > 0) {
    profileName = "alignments";
    std::snprintf(scene, sizeof(scene), "%d alignments x %d entities", b.alignmentCount, b.alignmentEntityCount);
  } else if (!b.pointCloudPath.empty()) {
    profileName = "point cloud";
    std::snprintf(scene, sizeof(scene), "%s, LOD target %lld points/frame",
                  std::filesystem::u8path(b.pointCloudPath).filename().u8string().c_str(),
                  static_cast<long long>(b.pointCloudLodTargetPoints));
  }

  char msg[320];
  std::snprintf(msg, sizeof(msg), "BENCH (%s) — %s, %d timed frames: p95 %.2f ms (budget %.0f ms) — %s.",
                profileName, scene, s.frames, s.p95Ms, kBudgetMs, pass ? "PASS" : "FAIL");
  log.push_back(msg);
  std::snprintf(msg, sizeof(msg), "BENCH — min %.2f  median %.2f  mean %.2f  p95 %.2f  p99 %.2f  max %.2f ms.",
                s.minMs, s.medianMs, s.meanMs, s.p95Ms, s.p99Ms, s.maxMs);
  log.push_back(msg);

  // ADR-036 (e)'s separate obligation, reported separately: the timing above would look identical
  // whether the cache held or not on a fast enough machine, so "held" has to be its own claim.
  const bool cacheHeld = b.regenDuringRun == 0;
  if (b.surfacePointCount > 0) {
    std::snprintf(msg, sizeof(msg),
                  "BENCH — surface display cache regenerated %llu time(s) across %d timed frames "
                  "(expected 0) — %s.",
                  static_cast<unsigned long long>(b.regenDuringRun), s.frames,
                  cacheHeld ? "HELD" : "NOT HELD, contours are being regenerated per frame");
    log.push_back(msg);
  } else if (b.solidCount > 0) {
    // ADR-036 (e)'s obligation for the solid profile: #120 asks that a solid's render mesh not be
    // regenerated every frame, and on a fast machine the p95 above cannot tell a held cache from one
    // silently rebuilding. Reported as its own claim, exactly as the surface line is.
    std::snprintf(msg, sizeof(msg),
                  "BENCH — solid tessellation cache regenerated %llu time(s) across %d timed frames "
                  "(expected 0) — %s.",
                  static_cast<unsigned long long>(b.regenDuringRun), s.frames,
                  cacheHeld ? "HELD" : "NOT HELD, solids are being retessellated per frame");
    log.push_back(msg);
  } else if (!b.pointCloudPath.empty()) {
    // REQ-100 (e)'s two obligations beyond p95, each its own claim for the same reason the surface
    // and solid cache lines are: a fast machine can pass p95 while still doing work the requirement
    // says it shouldn't.
    std::snprintf(msg, sizeof(msg),
                  "BENCH — peak resident LOD node-cache: %.1f MB.",
                  static_cast<double>(b.pointCloudPeakResidentLeafBytes) / (1024.0 * 1024.0));
    log.push_back(msg);
    std::snprintf(msg, sizeof(msg),
                  "BENCH — disk stalls: %d/%d timed frames blocked on a leaf disk read (expected 0) "
                  "— %s.",
                  b.pointCloudDiskStallFrames, s.frames,
                  b.pointCloudDiskStallFrames == 0 ? "NONE" : "STALLED, a frame paged in a node synchronously");
    log.push_back(msg);
  }

  // Also written to a file: a benchmark's value is in the record, and reading six figures off a
  // fading command line is how a number gets transcribed wrong into a completion report.
  const std::filesystem::path dir = UserDataDirectory();
  if (!dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream f(dir / "bench-req100.txt", std::ios::app);
    if (f) {
      const std::time_t t = std::time(nullptr);
      char timeBuf[32];
      struct tm tmInfo{};
#ifdef _WIN32
      localtime_s(&tmInfo, &t);
#else
      localtime_r(&t, &tmInfo);
#endif
      std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", &tmInfo);
      f << timeBuf << "  REQ-100 frame budget\n"
        << "  profile       " << profileName << "\n"
        << "  scene         " << scene << "\n"
        << "  timed frames  " << s.frames << " (after " << b.warmupFrames << " warm-up)\n"
        << "  orbit         " << b.orbitDegPerFrame << " deg/frame, vsync off\n"
        << "  min           " << s.minMs << " ms\n"
        << "  median        " << s.medianMs << " ms\n"
        << "  mean          " << s.meanMs << " ms\n"
        << "  p95           " << s.p95Ms << " ms   <-- REQ-100 is judged on this\n"
        << "  p99           " << s.p99Ms << " ms\n"
        << "  max           " << s.maxMs << " ms\n"
        << "  budget        " << kBudgetMs << " ms  => " << (pass ? "PASS" : "FAIL") << "\n";
      if (b.surfacePointCount > 0) {
        // The record's own half of ADR-036 (e). TASK-053's fix (b) applies here too: the permanent
        // record is the half that gets missed, and a p95 with no statement of whether the cache held
        // cannot be told apart from one measured with the defect present.
        f << "  contour interval  minor " << SurfaceStyles::FormatFt(b.surfaceMinorIntervalFt)
          << " ft, major " << SurfaceStyles::FormatFt(b.surfaceMajorIntervalFt) << " ft\n"
          << "  contour segs      " << b.surfaceContourSegs << "\n"
          << "  cache regens      " << b.regenDuringRun << " during the timed frames (expected 0)  => "
          << (cacheHeld ? "HELD" : "NOT HELD") << "\n";
      }
      if (b.solidCount > 0) {
        f << "  cache regens      " << b.regenDuringRun << " during the timed frames (expected 0)  => "
          << (cacheHeld ? "HELD" : "NOT HELD") << "\n";
      }
      if (!b.pointCloudPath.empty()) {
        f << "  source file       " << b.pointCloudPath << "\n"
          << "  peak LOD cache    "
          << (static_cast<double>(b.pointCloudPeakResidentLeafBytes) / (1024.0 * 1024.0)) << " MB\n"
          << "  disk stalls       " << b.pointCloudDiskStallFrames << "/" << s.frames
          << " timed frames (expected 0)\n";
      }
      f << "\n";
    }
  }
  b.frameMs.clear();
  b.pointCloudPath.clear();
}

void WriteUndoHistoryLogLine(const std::string& msg) {
  const std::filesystem::path dir = UserDataDirectory();
  if (dir.empty())
    return;
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::filesystem::path logPath = dir / "history.log";
  std::ofstream f(logPath, std::ios::app);
  if (!f)
    return;
  std::time_t t = std::time(nullptr);
  char timeBuf[32];
  struct tm tmInfo{};
#ifdef _WIN32
  localtime_s(&tmInfo, &t);
#else
  localtime_r(&t, &tmInfo);
#endif
  std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", &tmInfo);
  f << timeBuf << "  " << msg << "\n";
}

void ExecutePipePerfCommand(AppCommandState& st, std::vector<std::string>& log) {
  const AppCommandState::PipeRunPerf& p = st.pipeRunPerf;
  char line[256];
  std::vector<std::string> out;
  out.push_back("PIPEPERF - live pipe routing profile (ms)");
  std::snprintf(line, sizeof(line), "  route            : %d vertices at last rebuild, %d click(s)",
                p.lastRunVerts, p.clicks);
  out.push_back(line);
  const auto row = [&](const char* name, const AppCommandState::PipeRunPerfStat& s, const char* unit) {
    std::snprintf(line, sizeof(line), "  %-17s: %6d %s  total %9.1f  avg %7.2f  max %7.2f", name,
                  s.calls, unit, s.totalMs, s.AvgMs(), s.maxMs);
    out.push_back(line);
  };
  row("sweep (tube)", p.sweep, "call(s) ");
  row("tessellate", p.tessellate, "solid(s)");
  row("rebuild pass", p.rebuild, "pass(es)");
  row("  .. faces", p.tessFaces, "solid(s)");
  row("  .. edges", p.tessEdges, "solid(s)");
  row("  .. isolines", p.tessIso, "solid(s)");
  row("ghost preview", p.ghost, "frame(s)");
  std::snprintf(line, sizeof(line), "  cache            : %d run(s) re-swept, %d reused",
                p.runsSwept, p.runsReused);
  out.push_back(line);
  std::snprintf(line, sizeof(line), "  triangles        : %lld produced by display tessellation",
                p.tessTriangles);
  out.push_back(line);
  const double perClick = p.clicks > 0 ? (p.sweep.totalMs + p.tessellate.totalMs) /
                                             static_cast<double>(p.clicks)
                                       : 0.0;
  std::snprintf(line, sizeof(line), "  per click        : %.1f ms of sweep + tessellation", perClick);
  out.push_back(line);
  std::snprintf(line, sizeof(line), "  per ghost frame  : %.2f ms average", p.ghost.AvgMs());
  out.push_back(line);

  namespace fs = std::filesystem;
  fs::path outPath = UserDataDirectory();
  if (outPath.empty())
    outPath = fs::current_path();
  outPath /= "gosurvey-pipeperf.txt";
  std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
  if (f) {
    for (const std::string& l : out)
      f << l << "\n";
    f.close();
    out.push_back("  written to       : " + outPath.u8string());
  }
  for (const std::string& l : out)
    log.push_back(l);
}
