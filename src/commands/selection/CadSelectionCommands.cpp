#include "CadCommandsInternal.hpp"
#include "CadDimStroke.hpp"
#include "CadBlocks.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Document/HatchGeom.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include <algorithm>
#include <initializer_list>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

double PointToSegmentDistSq2D(double px, double py, double ax, double ay, double bx, double by) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 <= 1e-24) {
    const double dx = px - ax;
    const double dy = py - ay;
    return dx * dx + dy * dy;
  }
  const double u = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0, 1.0);
  const double qx = ax + u * vx;
  const double qy = ay + u * vy;
  const double dx = px - qx;
  const double dy = py - qy;
  return dx * dx + dy * dy;
}

bool SurveyLayerVisible(const AppCommandState& st, const std::string& layerName) {
  const CadLayerRow* row = FindDrawingLayerRowCi(st, layerName);
  return row == nullptr || (row->on && !row->frozen);
}

struct SurveyMarkerPickInfo {
  const SurveyPointStyleDefinition* style = nullptr;
  const SurveyPointStyleComponent* component = nullptr;
  bool explicitGeometry = false;
  bool markerVisible = false;
  double arm = 0.0;
};

// Mirrors DrawQtSurveyPoints visibility and marker sizing so hover, click, and crossing-box picks
// agree 1-to-1 with the marker geometry drawn in the viewport.
SurveyMarkerPickInfo ResolveSurveyMarkerPickInfo(const AppCommandState& st, const SurveyPoint& point,
                                                 bool planView, float orthoHalfH) {
  SurveyMarkerPickInfo info{};
  if (!SurveyLayerVisible(st, point.layer))
    return info;
  info.style = FindSurveyPointStyle(st.drawing.surveyPointStyles, point.styleName);
  info.explicitGeometry = info.style != nullptr && info.style->hasExplicitMarkerGeometry;
  const std::size_t componentIndex = planView ? 0u : 2u;
  info.component = info.explicitGeometry ? &info.style->displayComponents[componentIndex] : nullptr;
  const std::string markerLayer =
      info.component != nullptr && !info.component->layer.empty() && info.component->layer != "0"
          ? info.component->layer
          : point.layer;
  if (!SurveyLayerVisible(st, markerLayer))
    return info;
  info.markerVisible = (info.component != nullptr && componentIndex != 0u)
                           ? info.component->visible
                           : SurveyPointMarkerVisible(point, st.drawing.surveyPointStyles);
  if (!info.markerVisible)
    return info;
  const double pointMup = ModelObjectUnitsPerPlottedInch(
      info.style == nullptr || info.style->annotative, st.activeSpaceIndex == kModelSpaceIndex,
      st.drawing.modelUnitsPerPlottedInch, st.drawing.annotationScales, st.currentAnnotationScaleIndex);
  info.arm = SurveyPointMarkerHalfWorld(info.style, st.drawing.display.surveyPointCrossSpanPlottedInches, static_cast<float>(pointMup),
                                        orthoHalfH);
  return info;
}

CadBlockRef BuildSurveyMarkerBlockRef(const AppCommandState& st, const SurveyPointStyleDefinition& style, double span) {
  CadBlockRef reference;
  reference.defName = style.markerBlockName;
  double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
  CadBlockWorldAabb(st.drawing.blockDefs, reference, &minX, &minY, &maxX, &maxY);
  const double extent = std::max(static_cast<double>(maxX - minX), static_cast<double>(maxY - minY));
  const double scale = style.markerSizeType == 3u ? 1.0 : (extent > 1e-12 ? span / extent : 1.0);
  reference.xf.rotZ = style.markerRotationRad;
  reference.xf.sx = scale * (style.markerSizeType == 3u ? style.markerFixedScale[0] : 1.0);
  reference.xf.sy = scale * (style.markerSizeType == 3u ? style.markerFixedScale[1] : 1.0);
  reference.xf.sz = scale * (style.markerSizeType == 3u ? style.markerFixedScale[2] : 1.0);
  return reference;
}

void PositionSurveyMarkerBlock(CadBlockRef& ref, const SurveyPoint& point, const SurveyPointStyleDefinition& style) {
  ref.xf.x = point.easting;
  ref.xf.y = point.northing;
  ref.xf.z = style.markerDisplay3dType == 1u ? style.markerElevation : point.elevation;
}

struct SurveyMarkerBlockPickGeometry {
  CadBlockRef reference;
  double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
};

double SurveyPointMarkerDistSq(const AppCommandState& st, const SurveyPoint& point,
                               const SurveyMarkerPickInfo& info, double rawX, double rawY, double tolWorld,
                               const ray3d::Ray* orbitRay, const Camera* cam,
                               std::unordered_map<const SurveyPointStyleDefinition*, SurveyMarkerBlockPickGeometry>& blocks) {
  constexpr double kInf = std::numeric_limits<double>::infinity();
  if (!info.markerVisible)
    return kInf;
  const bool useRay = orbitRay != nullptr && orbitRay->valid() && cam != nullptr;
  const double tol = static_cast<double>(std::max(tolWorld, 0.0));

  if (info.explicitGeometry && info.style->markerType == 2u && !info.style->markerBlockName.empty()) {
    // Marker scale and rotation are constant for a style within this pick request.
    auto [it, inserted] = blocks.try_emplace(info.style);
    auto& block = it->second;
    if (inserted) {
      block.reference = BuildSurveyMarkerBlockRef(st, *info.style, info.arm * 2.0);
      CadBlockWorldAabb(st.drawing.blockDefs, block.reference, &block.minX, &block.minY, &block.maxX, &block.maxY);
    }
    if (!useRay) {
      const double x = point.easting;
      const double y = point.northing;
      // Allow for rounding when the block's local bounds are translated to drawing coordinates.
      const double pad = tol + 4.0 * std::numeric_limits<double>::epsilon() *
          std::max({std::fabs(x), std::fabs(y), std::fabs(static_cast<double>(block.minX)),
                    std::fabs(static_cast<double>(block.maxX)), std::fabs(static_cast<double>(block.minY)),
                    std::fabs(static_cast<double>(block.maxY))});
      if (rawX - x < block.minX - pad || rawX - x > block.maxX + pad ||
          rawY - y < block.minY - pad || rawY - y > block.maxY + pad)
        return kInf;
    }
    CadBlockRef ref = block.reference;
    PositionSurveyMarkerBlock(ref, point, *info.style);
    EntityAttributes insert;
    insert.layer = info.component != nullptr && !info.component->layer.empty() && info.component->layer != "0"
                       ? info.component->layer
                       : point.layer;
    insert.color = info.component != nullptr ? info.component->color : info.style->color;
    std::vector<CadBlockWorldSeg> segments;
    CadBlockCollectWorldLines(st.drawing.blockDefs, ref, insert, &segments);
    double best = kInf;
    for (const CadBlockWorldSeg& seg : segments) {
      if (!SurveyLayerVisible(st, seg.attr.layer))
        continue;
      double d2 = kInf;
      if (useRay) {
        const double d = ray3d::RaySegmentDistance(
            *orbitRay, ray3d::Vec3{seg.x0, seg.y0, seg.z0}, ray3d::Vec3{seg.x1, seg.y1, seg.z1});
        d2 = d * d;
      } else {
        d2 = PointToSegmentDistSq2D(rawX, rawY, seg.x0, seg.y0, seg.x1, seg.y1);
      }
      if (d2 < best)
        best = d2;
    }
    if (std::isfinite(best))
      return best;
    // Empty/annotation-only block fallback: allow picking near the insertion point.
    if (useRay) {
      const double d = ray3d::RayPointDistance(*orbitRay, ray3d::Vec3{point.easting, point.northing, point.elevation});
      return d * d;
    }
    const double dx = rawX - point.easting;
    const double dy = rawY - point.northing;
    return dx * dx + dy * dy;
  }

  double dx = 0.0;
  double dy = 0.0;
  if (useRay) {
    const ray3d::Vec3 p{point.easting, point.northing, point.elevation};
    ray3d::Vec3 hit{};
    if (!ray3d::RayPlaneIntersect(*orbitRay, {p, cam->ForwardWorld()}, &hit))
      return kInf;
    const ray3d::Vec3 diff = ray3d::Sub(hit, p);
    dx = ray3d::Dot(diff, cam->RightWorld());
    dy = ray3d::Dot(diff, cam->UpWorld());
  } else {
    dx = rawX - point.easting;
    dy = rawY - point.northing;
  }

  const double arm = info.arm;
  const double bound = arm * 1.4142135623730951 + tol;
  if (dx * dx + dy * dy > bound * bound)
    return kInf;

  double lx = dx;
  double ly = dy;
  const double rot = info.explicitGeometry ? info.style->markerRotationRad : 0.0;
  if (rot != 0.0) {
    const double c = std::cos(rot);
    const double s = std::sin(rot);
    lx = dx * c + dy * s;
    ly = -dx * s + dy * c;
  }

  // An AutoCAD POINT marker (markerType 0) is a dot without the custom-marker overlays.
  const bool pointMarker = info.explicitGeometry && info.style->markerType == 0u;
  const unsigned shape = pointMarker ? 0u : info.explicitGeometry ? info.style->customMarker : 3u;
  const unsigned overlay = info.explicitGeometry && !pointMarker ? info.style->markerOverlay : 0u;
  double best = kInf;
  if (shape == 0u) {
    best = std::min(best, lx * lx + ly * ly);
  } else if (shape == 2u) {
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, -arm, 0.0, arm, 0.0));
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, 0.0, -arm, 0.0, arm));
  } else if (shape == 3u) {
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, -arm, -arm, arm, arm));
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, -arm, arm, arm, -arm));
  } else if (shape == 4u) {
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, 0.0, -arm, 0.0, arm));
  }
  if ((overlay & 1u) != 0u) {
    const double dr = std::hypot(lx, ly) - arm;
    best = std::min(best, dr * dr);
  }
  if ((overlay & 2u) != 0u) {
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, -arm, -arm, arm, -arm));
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, arm, -arm, arm, arm));
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, arm, arm, -arm, arm));
    best = std::min(best, PointToSegmentDistSq2D(lx, ly, -arm, arm, -arm, -arm));
  }
  return best;
}

}  // namespace

int PickClosestSurveyPoint(const AppCommandState& st, double rawX, double rawY, double tolWorld,
                           const ray3d::Ray* orbitRay, float orthoHalfH, double* outDistSq,
                           std::vector<int>* outCandidates, std::vector<double>* outCandidateDistances) {
  if (outCandidateDistances) outCandidateDistances->clear();
  if (outCandidates)
    outCandidates->clear();
  if (st.drawing.surveyPoints.empty() || !(tolWorld > 0.0) || !std::isfinite(tolWorld))
    return -1;
  const bool useRay = orbitRay != nullptr && orbitRay->valid();
  const Camera cam = CadViewCamera(st);
  const bool planView = !useRay || std::fabs(cam.ForwardWorld().z) > 0.999;
  const double tolSq = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);

  std::vector<std::pair<int, double>> matches;
  std::unordered_map<const SurveyPointStyleDefinition*, SurveyMarkerBlockPickGeometry> blocks;
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    const SurveyPoint& sp = st.drawing.surveyPoints[i];
    const SurveyMarkerPickInfo info = ResolveSurveyMarkerPickInfo(st, sp, planView, orthoHalfH);
    if (!info.markerVisible)
      continue;
    const double d2 = SurveyPointMarkerDistSq(st, sp, info, rawX, rawY, tolWorld, useRay ? orbitRay : nullptr,
                                              useRay ? &cam : nullptr, blocks);
    if (std::isfinite(d2) && d2 <= tolSq)
      matches.emplace_back(static_cast<int>(i), d2);
  }
  if (matches.empty())
    return -1;
  std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
    if (std::fabs(a.second - b.second) > 1e-12)
      return a.second < b.second;
    return a.first < b.first;
  });
  if (outDistSq)
    *outDistSq = matches.front().second;
  if (outCandidates) {
    outCandidates->reserve(matches.size());
    for (const auto& m : matches)
      outCandidates->push_back(m.first);
  }
  if (outCandidateDistances) {
    outCandidateDistances->reserve(matches.size());
    for (const auto& m : matches) outCandidateDistances->push_back(m.second);
  }
  return matches.front().first;
}

bool CadEntityGripEditLocked(const AppCommandState& st, const SelectedEntity& e, std::vector<std::string>* log,
                             const char* action) {
  std::string layerName;
  if (e.type == SelectedEntity::Type::Alignment) {
    if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.alignments.size())
      return false;
    layerName = st.drawing.alignments[static_cast<size_t>(e.index)].layer;
  } else {
    const std::optional<EntityKind> kind = EntityKindForSelection(e.type);
    const std::vector<EntityAttributes>* attrs = kind ? GoSurvey::Document::EntityAttrsForKind(st.drawing, *kind) : nullptr;
    if (!attrs || e.index < 0 || static_cast<size_t>(e.index) >= attrs->size())
      return false;
    const EntityAttributes& attr = (*attrs)[static_cast<size_t>(e.index)];
    if (!attr.fieldToFinishKey.empty()) {
      if (log)
        log->push_back(std::string(action) + " — managed by Field-to-Finish (\"" + attr.fieldToFinishKey +
                       "\"). Edit the survey point codes, or run F2FDETACH to detach it first.");
      return true;
    }
    layerName = attr.layer;
  }
  if (layerName.empty())
    layerName = "0";  // the storage default
  const CadLayerRow* layer = FindDrawingLayerRowCi(st, layerName);
  if (!layer || !layer->locked)
    return false;
  if (log)
    log->push_back(std::string(action) + " — the object is on locked layer \"" + layer->name + "\"; unlock the layer to edit it.");
  return true;
}

namespace {

/// Remembers the arcs that end at vertex \p local of polyline \p pi, so the drag keeps each through its middle.
void HoldArcsBeside(AppCommandState& st, int pi, int local) {
  const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
  const int n = st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1] - v0;
  CadForEachPolylineArcMidGrip(st, pi, [&](int seg, double x, double y, double z) {
    const int from = v0 + seg, to = v0 + (seg + 1) % n;
    if (from != v0 + local && to != v0 + local)
      return;
    for (const auto& arc : st.entityGripArcs)
      if (arc.from == from) return;
    st.entityGripArcs.push_back({from, to, st.drawing.userPolylineVertsBulge[static_cast<size_t>(from)], {x, y, z}});
  });
}

void KeepArcsThroughTheirMiddles(AppCommandState& st) {
  for (const auto& arc : st.entityGripArcs)
    st.drawing.userPolylineVertsBulge[static_cast<size_t>(arc.from)] =
        CadPolylineBulgeThrough(st.drawing, static_cast<size_t>(arc.from), static_cast<size_t>(arc.to), arc.middle);
}

}  // namespace

bool TryBeginEntityGripAtLocal(AppCommandState& cmd, double lx, double ly, double tolWorld, std::vector<std::string>* log) {
  // REQ-036: grab the nearest grip of a selected entity within tolWorld of (lx,ly) in LOCAL coords. Mirrors
  // the model-space grab but with a world-distance hit test (the model path uses a screen-space test, which
  // does not work through the floating viewport transform). On a hit, arms the grip drag + stores originals.
  if (cmd.selection.empty())
    return false;
  double bestD2 = tolWorld * tolWorld;
  int bestWhich = -1;
  SelectedEntity bestSel{};
  double bestGripX = 0.0, bestGripY = 0.0, bestGripZ = 0.0;
  // Issue #1805: a grip of an object on a locked layer is never grabbed, so Stretch and Lengthen (and every
  // other grip drag) leave it alone. The nearest such grip is remembered only to say why nothing happened.
  bool selLocked = false;
  double lockedD2 = bestD2;
  SelectedEntity lockedSel{};
  bool lockedHit = false;
  auto tryGrip = [&](const SelectedEntity& sel, double gx, double gy, int which, double gz = 0.0) {
    const double dx = lx - gx, dy = ly - gy;
    const double d2 = dx * dx + dy * dy;
    if (selLocked) {
      if (d2 < lockedD2) {
        lockedD2 = d2;
        lockedSel = sel;
        lockedHit = true;
      }
      return;
    }
    if (d2 < bestD2) {
      bestD2 = d2;
      bestWhich = which;
      bestSel = sel;
      bestGripX = gx;  // ORTHO / typed-distance anchor for the drag (REQ-047)
      bestGripY = gy;
      bestGripZ = gz;
    }
  };
  for (const SelectedEntity& sel : cmd.selection) {
    selLocked = CadEntityGripEditLocked(cmd, sel, nullptr);
    switch (sel.type) {
    case SelectedEntity::Type::LineSeg: {
      const size_t li = static_cast<size_t>(sel.index);
      if (li < cmd.drawing.lineCount()) {
        const CadLineRecord ln = cmd.drawing.line(li);
        tryGrip(sel, ln.x0, ln.y0, 0);
        tryGrip(sel, ln.x1, ln.y1, 1);
      }
      break;
    }
    case SelectedEntity::Type::Circle: {
      const size_t ci = static_cast<size_t>(sel.index);
      if (ci < cmd.drawing.circleCount()) {
        const CadCircleRecord c = cmd.drawing.circle(ci);
        const double cx = c.cx, cy = c.cy, r = c.r;
        tryGrip(sel, cx, cy, 0);
        if (CircleHasRadiusGrip(cmd, ci)) {
          for (int q = 1; q <= 4; ++q) {  // issue #1624: the four quadrant grips, as AutoCAD shows them
            double gx = 0.0, gy = 0.0;
            CadCircleGripPoint(cx, cy, r, q, &gx, &gy);
            tryGrip(sel, gx, gy, q);
          }
        }
      }
      break;
    }
    case SelectedEntity::Type::Polyline: {
      const int np = cmd.drawing.userPolylineOffsets.size() > 0 ? static_cast<int>(cmd.drawing.userPolylineOffsets.size() - 1) : 0;
      if (sel.index >= 0 && sel.index < np) {
        const int startV = cmd.drawing.userPolylineOffsets[static_cast<size_t>(sel.index)];
        const int endV = cmd.drawing.userPolylineOffsets[(static_cast<size_t>(sel.index)+ 1)];
        for (int vi = 0; vi < endV - startV; ++vi) {
          const size_t xIdx = (static_cast<size_t>(startV)+ vi);
          if (xIdx >= cmd.drawing.vertexCount())
            break;
          tryGrip(sel, cmd.drawing.vertex(xIdx).x, cmd.drawing.vertex(xIdx).y, vi);
        }
        CadForEachPolylineArcMidGrip(cmd, sel.index, [&](int seg, double mx, double my, double mz) {
          tryGrip(sel, mx, my, kPolyBulgeGripBase + seg, mz);  // REQ-316 / ADR-047
        });
        CadForEachPolylineEdgeMidGrip(cmd, sel.index, [&](int seg, double mx, double my, double) {
          tryGrip(sel, mx, my, kPolyEdgeGripBase + seg);  // issue #1624: stretch the edge
        });
      }
      break;
    }
    case SelectedEntity::Type::Arc: {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.userArcs.size()) {
        const CadArc& a = cmd.drawing.userArcs[static_cast<size_t>(sel.index)];
        ray3d::Vec3 g[3];
        ArcGripPoints(a, g);
        for (int gi = 0; gi < 3; ++gi)
          tryGrip(sel, g[gi].x, g[gi].y, gi, g[gi].z);
      }
      break;
    }
    case SelectedEntity::Type::Ellipse: {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.userEllipses.size()) {
        const CadEllipse& el = cmd.drawing.userEllipses[static_cast<size_t>(sel.index)];
        // Centre, major end, minor end — through the shared helper, so this asks the same question
        // src/ui/CadUi.cpp asks when it DRAWS them (GitHub #531). They disagreed before: a tilted
        // ellipse drew no grips and still offered them here, which is an invisible handle sitting
        // where a flat ellipse's would be, deforming the section when grabbed.
        if (EllipseHasGrips(el)) {
          ray3d::Vec3 g[3];
          EllipseGripPoints(el, g);
          for (int gi = 0; gi < 3; ++gi)
            tryGrip(sel, g[gi].x, g[gi].y, gi, g[gi].z);
        }
      }
      break;
    }
    case SelectedEntity::Type::BlockRef: {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.cadBlockRefs.size()) {
        const CadBlockRef& r = cmd.drawing.cadBlockRefs[static_cast<size_t>(sel.index)];
        const int di = CadBlockFindDef(cmd.drawing.blockDefs, r.defName);
        if (di >= 0) {
          const CadBlockDefinition& def = cmd.drawing.blockDefs[static_cast<size_t>(di)];
          const int nG = CadBlockDynGripCount(def);
          for (int g = 0; g < nG; ++g) {
            if (!CadBlockDynGripShownOnInsert(g))
              continue;
            double gx = 0.0, gy = 0.0, gz = 0.0;
            if (CadBlockDynGripWorld(def, r, g, &gx, &gy, &gz))
              tryGrip(sel, gx, gy, g);
          }
        }
      }
      break;
    }
    case SelectedEntity::Type::Spline: {  // REQ-443: fit points, or control vertices for a CV spline
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.cadSplines.size()) {
        const CadSpline& sp = cmd.drawing.cadSplines[static_cast<size_t>(sel.index)];
        for (size_t i = 0; i < spline::EditablePointCount(sp); ++i) {
          const spline::Vec3 v = spline::EditablePoint(sp, i);
          tryGrip(sel, v.x, v.y, static_cast<int>(i));
        }
      }
      break;
    }
    case SelectedEntity::Type::Point: {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.cadPoints.size()) {
        const CadPoint& p = cmd.drawing.cadPoints[static_cast<size_t>(sel.index)];
        tryGrip(sel, p.x, p.y, 0);
      }
      break;
    }
    case SelectedEntity::Type::Alignment: {  // REQ-487.1: start, tangent ends, curve radius grips
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.alignments.size()) {
        for (const alignment::Grip& g : alignment::GripPoints(cmd.drawing.alignments[static_cast<size_t>(sel.index)]))
          tryGrip(sel, g.point.x, g.point.y, g.which);
      }
      break;
    }
    default:
      break;
    }
  }
  if (bestWhich < 0) {
    if (lockedHit)
      (void)CadEntityGripEditLocked(cmd, lockedSel, log);  // says why the grip did not move
    return false;
  }
  PushUndoSnapshot(cmd, "Grip edit");
  cmd.entityGripCompanions.clear();
  cmd.entityGripArcs.clear();
  cmd.entityGripInsertedPolyVertex = -1;
  if (bestSel.type == SelectedEntity::Type::BlockRef) {
    if (!CadBlockArmDynGrip(cmd, bestSel.index, bestWhich)) {
      BumpCadGpuCache(cmd);
      return true;
    }
    cmd.entityGripMoveActive = true;
    cmd.entityGripType = bestSel.type;
    cmd.entityGripEntityIndex = bestSel.index;
    cmd.entityGripWhich = bestWhich;
    cmd.entityGripAnchorX = bestGripX;
    cmd.entityGripAnchorY = bestGripY;
    cmd.entityGripTypedDistanceValid = false;
    return true;
  }
  cmd.entityGripMoveActive = true;
  cmd.entityGripType = bestSel.type;
  cmd.entityGripEntityIndex = bestSel.index;
  cmd.entityGripWhich = bestWhich;
  cmd.entityGripAnchorX = bestGripX;
  cmd.entityGripAnchorY = bestGripY;
  cmd.entityGripAnchorZ = bestGripZ;
  cmd.entityGripArcTurned = false;
  cmd.entityGripTypedDistanceValid = false;
  switch (bestSel.type) {  // store originals for RMB / Esc cancel
  case SelectedEntity::Type::LineSeg: {
    const CadLineRecord ln = cmd.drawing.line(static_cast<size_t>(bestSel.index));
    cmd.entityGripOrigX0 = ln.x0;
    cmd.entityGripOrigY0 = ln.y0;
    cmd.entityGripOrigX1 = ln.x1;
    cmd.entityGripOrigY1 = ln.y1;
    break;
  }
  case SelectedEntity::Type::Circle: {
    const CadCircleRecord c = cmd.drawing.circle(static_cast<size_t>(bestSel.index));
    cmd.entityGripOrigCx = c.cx;
    cmd.entityGripOrigCy = c.cy;
    cmd.entityGripOrigR = c.r;
    break;
  }
  case SelectedEntity::Type::Polyline: {
    const int startV = cmd.drawing.userPolylineOffsets[static_cast<size_t>(bestSel.index)];
    cmd.entityGripOrigPolyBulgeVi = -1;
    if (CadPolyGripIsEdge(bestWhich)) {  // issue #1624: both ends of the edge follow the cursor
      const int endV = cmd.drawing.userPolylineOffsets[static_cast<size_t>(bestSel.index) + 1];
      const int seg = bestWhich - kPolyEdgeGripBase;
      const int ends[2] = {seg, seg + 1 < endV - startV ? seg + 1 : 0};
      for (const int local : ends) {
        const CadPolyVertex v = cmd.drawing.vertex(static_cast<size_t>(startV + local));
        cmd.entityGripCompanions.push_back({SelectedEntity::Type::Polyline, bestSel.index, local, v.x, v.y,
                                            v.x - bestGripX, v.y - bestGripY});
      }
      cmd.entityGripOrigPolylineXIdx = -1;
      break;
    }
    if (CadPolyGripIsBulge(bestWhich)) {  // REQ-316 / ADR-047: arc-segment bulge grip
      const int va = startV + (bestWhich - kPolyBulgeGripBase);
      cmd.entityGripOrigPolyBulgeVi = va;
      cmd.entityGripOrigPolyBulge = static_cast<size_t>(va) < cmd.drawing.userPolylineVertsBulge.size()
                                        ? cmd.drawing.userPolylineVertsBulge[static_cast<size_t>(va)] : 0.0;
      cmd.entityGripOrigPolylineXIdx = -1;
      break;
    }
    const size_t xIdx = (static_cast<size_t>(startV)+ bestWhich);
    cmd.entityGripOrigPolylineXIdx = static_cast<int>(xIdx);
    cmd.entityGripOrigPolyVertX = cmd.drawing.vertex(xIdx).x;
    cmd.entityGripOrigPolyVertY = cmd.drawing.vertex(xIdx).y;
    break;
  }
  case SelectedEntity::Type::Arc: {
    cmd.entityGripOrigArc = cmd.drawing.userArcs[static_cast<size_t>(bestSel.index)];
    break;
  }
  case SelectedEntity::Type::Ellipse: {
    cmd.entityGripOrigEllipse = cmd.drawing.userEllipses[static_cast<size_t>(bestSel.index)];
    break;
  }
  case SelectedEntity::Type::Spline:  // REQ-443
    cmd.entityGripOrigSpline = cmd.drawing.cadSplines[static_cast<size_t>(bestSel.index)];
    break;
  case SelectedEntity::Type::Alignment:  // REQ-487.1
    cmd.entityGripOrigAlignment = cmd.drawing.alignments[static_cast<size_t>(bestSel.index)];
    break;
  default:
    break;
  }
  // Issue #1624: joined lines and polylines stretch together. Every other selected line end and polyline
  // vertex lying on a moving point (the grabbed endpoint or vertex, or either end of a grabbed edge)
  // follows it with the same offset, as AutoCAD moves coincident hot grips. Z counts: a 3D polyline's
  // vertical segment has two ends on one plan point that are not joined.
  struct MovingPoint { SelectedEntity::Type type; int index, which; double x, y, z, offsetX, offsetY; };
  std::vector<MovingPoint> moving;
  if (bestSel.type == SelectedEntity::Type::LineSeg && bestWhich <= 1) {
    const CadLineRecord ln = cmd.drawing.line(static_cast<size_t>(bestSel.index));
    moving.push_back(bestWhich == 0 ? MovingPoint{bestSel.type, bestSel.index, 0, ln.x0, ln.y0, ln.z0, 0.0, 0.0}
                                    : MovingPoint{bestSel.type, bestSel.index, 1, ln.x1, ln.y1, ln.z1, 0.0, 0.0});
  } else if (bestSel.type == SelectedEntity::Type::Polyline && !CadPolyGripIsBulge(bestWhich)) {
    const int startV = cmd.drawing.userPolylineOffsets[static_cast<size_t>(bestSel.index)];
    if (CadPolyGripIsEdge(bestWhich)) {
      for (const auto& c : cmd.entityGripCompanions) {
        const CadPolyVertex v = cmd.drawing.vertex(static_cast<size_t>(startV + c.which));
        moving.push_back({c.type, c.index, c.which, v.x, v.y, v.z, c.offsetX, c.offsetY});
      }
    } else {
      const CadPolyVertex v = cmd.drawing.vertex(static_cast<size_t>(startV + bestWhich));
      moving.push_back({bestSel.type, bestSel.index, bestWhich, v.x, v.y, v.z, 0.0, 0.0});
    }
  }
  const auto isMoving = [&](SelectedEntity::Type type, int index, int which) {
    for (const auto& m : moving)
      if (m.type == type && m.index == index && m.which == which) return true;
    return false;
  };
  const auto follow = [&](SelectedEntity::Type type, int index, int which, double x, double y, double z) {
    if (isMoving(type, index, which)) return;
    for (const auto& m : moving) {
      constexpr double eps = 1e-6;  // geometry is stored local to the drawing origin, so an absolute tolerance holds
      if (std::fabs(x - m.x) <= eps && std::fabs(y - m.y) <= eps && std::fabs(z - m.z) <= eps) {
        cmd.entityGripCompanions.push_back({type, index, which, x, y, m.offsetX, m.offsetY});
        return;
      }
    }
  };
  if (!moving.empty()) {
    for (const SelectedEntity& sel : cmd.selection) {
      if (sel.index < 0 || CadEntityGripEditLocked(cmd, sel, nullptr)) continue;  // issue #1805: locked ends stay put
      if (sel.type == SelectedEntity::Type::LineSeg && static_cast<size_t>(sel.index) < cmd.drawing.lineCount()) {
        const CadLineRecord ln = cmd.drawing.line(static_cast<size_t>(sel.index));
        follow(sel.type, sel.index, 0, ln.x0, ln.y0, ln.z0);
        follow(sel.type, sel.index, 1, ln.x1, ln.y1, ln.z1);
      } else if (sel.type == SelectedEntity::Type::Polyline && static_cast<size_t>(sel.index) + 1 < cmd.drawing.userPolylineOffsets.size()) {
        const int v0 = cmd.drawing.userPolylineOffsets[static_cast<size_t>(sel.index)];
        const int v1 = cmd.drawing.userPolylineOffsets[static_cast<size_t>(sel.index) + 1];
        for (int local = 0; local < v1 - v0; ++local) {
          const CadPolyVertex v = cmd.drawing.vertex(static_cast<size_t>(v0 + local));
          follow(sel.type, sel.index, local, v.x, v.y, v.z);
        }
      }
    }
  }
  for (const auto& c : cmd.entityGripCompanions)
    if (c.type == SelectedEntity::Type::Polyline)
      HoldArcsBeside(cmd, c.index, c.which);
  if (bestSel.type == SelectedEntity::Type::Polyline && bestWhich < kPolyBulgeGripBase)
    HoldArcsBeside(cmd, bestSel.index, bestWhich);
  return true;
}


namespace {
bool SelectedEntityEqual(const SelectedEntity& a, const SelectedEntity& b) {
  return a.type == b.type && a.index == b.index;
}

}  // namespace

namespace {
EntityAttributes SelectSimilarAttrsOf(const AppCommandState&, const SelectedEntity&);

/// Whether the entity's own layer is off or frozen. No layer means "no attributes known for this type" (survey points,
/// alignments...), so it counts as shown.
bool EntityLayerInvisible(const AppCommandState& st, const SelectedEntity& e) {
  const auto attrs = SelectSimilarAttrsOf(st, e);
  return !attrs.layer.empty() && !SurveyLayerVisible(st, attrs.layer);
}
}  // namespace

std::optional<SurveyLabelLeader> BuildSurveyLabelLeader(
    const AppCommandState& st, const SurveyPoint& point, const CadAnnotation& label,
    double mup, const Camera* camera, double width, double height) {
  if (!label.surveyLabelHasUserOffset) return std::nullopt;
  const auto& styles = st.drawing.surveyPointLabelStyles;
  const auto style = std::find_if(styles.begin(), styles.end(),
      [&](const auto& candidate) { return candidate.name == point.labelStyleName; });
  if (style != styles.end() && !style->leaderVisible) return std::nullopt;
  const double edgeX = std::clamp(point.easting, static_cast<double>(std::min(label.boxMinX, label.boxMaxX)),
                                               static_cast<double>(std::max(label.boxMinX, label.boxMaxX)));
  const double edgeY = std::clamp(point.northing, static_cast<double>(std::min(label.boxMinY, label.boxMaxY)),
                                                static_cast<double>(std::max(label.boxMinY, label.boxMaxY)));
  if (!(std::hypot(point.easting - edgeX, point.northing - edgeY) > .05 * mup)) return std::nullopt;
  const auto project = [&](double x, double y, double z) -> ray3d::Vec3 {
    if (!camera) return {x, y, 0};
    double sx = 0, sy = 0;
    camera->WorldToScreen(x, y, z, width, height, &sx, &sy);
    return {sx, sy, 0};
  };
  const auto lo = project(label.boxMinX, label.boxMinY, label.insZ);
  const auto hi = project(label.boxMaxX, label.boxMaxY, label.insZ);
  const auto tip = project(point.easting, point.northing, point.elevation);
  if (tip.x >= std::min(lo.x, hi.x) && tip.x <= std::max(lo.x, hi.x) &&
      tip.y >= std::min(lo.y, hi.y) && tip.y <= std::max(lo.y, hi.y)) return std::nullopt;
  const double side = tip.x < (lo.x + hi.x) * .5 ? -1 : 1;
  const ray3d::Vec3 start{side < 0 ? std::min(lo.x, hi.x) : std::max(lo.x, hi.x), (lo.y + hi.y) * .5, 0};
  const double distance = std::hypot(tip.x - start.x, tip.y - start.y);
  const double pixel = camera ? 1.0 : 2.0 * CadViewCamera(st).orthoHalfH / (height > 0 ? height : 700.f);
  if (!std::isfinite(distance) || distance <= pixel) return std::nullopt;
  double halfWidth = st.drawing.display.surveyLabelLeaderArrowPx * pixel;
  if (style != styles.end()) {
    const auto right = camera ? camera->RightWorld() : ray3d::Vec3{1, 0, 0};
    const double size = style->leaderArrowSizeInches * mup;
    const auto edge = project(point.easting + right.x * size, point.northing + right.y * size,
                              point.elevation + right.z * size);
    halfWidth = std::hypot(edge.x - tip.x, edge.y - tip.y) / 2.36;
  }
  const double landing = std::min(std::max(4.0 * pixel, halfWidth * 1.6), distance * .25);
  const ray3d::Vec3 elbow{start.x + side * landing, start.y, 0};
  const double stem = std::hypot(tip.x - elbow.x, tip.y - elbow.y);
  const auto unit = ray3d::Scale(ray3d::Sub(tip, elbow), 1.0 / stem);
  const auto base = ray3d::Sub(tip, ray3d::Scale(unit, std::min(halfWidth * 2.36, stem)));
  const ray3d::Vec3 wing{-unit.y * halfWidth, unit.x * halfWidth, 0};
  return SurveyLabelLeader{start, elbow, tip, ray3d::Add(base, wing), ray3d::Sub(base, wing)};
}

static bool SurveyLeaderLabelVisible(const AppCommandState& st, const SurveyPoint& point, int index, bool plan) {
  if (!SurveyLayerVisible(st, point.layer) ||
      !SurveyPointLabelVisible(point, st.drawing.surveyPointStyles) ||
      !SurveyPointNamedLabelVisible(point, st.drawing.surveyPointLabelStyles)) return false;
  const auto& attrs = st.drawing.cadAnnotationAttrs;
  if (static_cast<size_t>(index) < attrs.size() && CadEntityIdHidden(&st.hiddenEntityIds, attrs[index].id)) return false;
  for (const auto& style : st.drawing.surveyPointLabelStyles) {
    if (style.name != point.labelStyleName || style.civilTextContents.empty()) continue;
    const auto* marker = FindSurveyPointStyle(st.drawing.surveyPointStyles, point.styleName);
    const size_t component = plan ? 1 : 3;
    return (!marker || !marker->hasExplicitMarkerGeometry || marker->displayComponents[component].visible) &&
           SurveyLayerVisible(st, CivilSurveyLabelLayer(point, style, marker, component));
  }
  return static_cast<size_t>(index) >= attrs.size() || SurveyLayerVisible(st, attrs[index].layer);
}

void ComputeSelectionFromRect(AppCommandState& st, double xa, double ya, double za, double xb, double yb,
                              double zb, bool subtract, bool windowMode, bool includeSurveyPoints,
                              const Camera* cam, double vpW, double vpH, const std::vector<ray3d::Vec3>* lasso) {
  // Under an orbited camera a screen rectangle is NOT a world-axis-aligned rectangle — it projects
  // to a rotated quad — so testing world bounds against a world AABB selects the wrong objects
  // (REQ-058). When \p cam is supplied the whole test moves to SCREEN space: the drag corners and
  // every entity's bounds are projected, and the comparisons below are unchanged.
  //
  // Projecting an entity's world bounding box gives a conservative screen box (the bound of the
  // projection, not the projection of the bound), so crossing mode can occasionally include an
  // object whose box grazes the rect. Recorded as a limitation rather than hidden — but it is now
  // a limitation of the BOX-SHAPED entities only (annotations, tables, block references, PDF
  // underlays), whose footprint really is a rectangle. Everything the user draws as an outline is
  // tested against its own geometry: lines endpoint-wise, polylines along their drawn path,
  // and circles / arcs / ellipses along the curve itself (2026-09-03 — a curve inside a box is a
  // bad approximation in both directions, and it was selecting circles a fence never touched).
  const bool proj = cam != nullptr && vpW > 0.f && vpH > 0.f;
  auto SP = [&](double wx, double wy, double wz, double* sx, double* sy) {
    if (!proj) {
      *sx = wx;
      *sy = wy;
      return;
    }
    cam->WorldToScreen(static_cast<double>(wx), static_cast<double>(wy), static_cast<double>(wz), vpW, vpH, sx, sy);
  };
  // A world box -> the screen box that bounds its projected corners.
  auto SPBox = [&](double bx0, double by0, double bx1, double by1, double* o0x, double* o0y, double* o1x, double* o1y) {
    if (!proj) {
      *o0x = bx0; *o0y = by0; *o1x = bx1; *o1y = by1;
      return;
    }
    // Inputs are copied BEFORE anything is written: callers pass the same variables as in and out
    // to transform a box in place, so writing first would clobber the corners still to be read.
    const double cxs[4] = {bx0, bx1, bx0, bx1};
    const double cys[4] = {by0, by0, by1, by1};
    double lo0x = 1e30, lo0y = 1e30, lo1x = -1e30, lo1y = -1e30;
    for (int i = 0; i < 4; ++i) {
      double ax, ay;
      SP(cxs[i], cys[i], 0.0, &ax, &ay);
      lo0x = std::min(lo0x, ax); lo1x = std::max(lo1x, ax);
      lo0y = std::min(lo0y, ay); lo1y = std::max(lo1y, ay);
    }
    *o0x = lo0x; *o0y = lo0y; *o1x = lo1x; *o1y = lo1y;
  };
  if (proj) {  // the drag corners arrive in world coords; move them to screen too
    // At their OWN elevations, not the datum. A fence drawn on a tilted work plane (a UCS) or a
    // raised one (ELEV) does not sit at Z = 0, and projecting it as if it did puts both the drawn
    // rectangle and the region that selects at pixels the mouse never visited.
    SP(xa, ya, za, &xa, &ya);
    SP(xb, yb, zb, &xb, &yb);
  }
  SelectRegion region = SelectRegion::Rect(xa, ya, xb, yb);
  if (lasso && lasso->size() >= 3) {
    std::vector<SelectRegion::Pt> outline(lasso->size());
    for (size_t i = 0; i < lasso->size(); ++i)
      SP((*lasso)[i].x, (*lasso)[i].y, (*lasso)[i].z, &outline[i].x, &outline[i].y);
    region = SelectRegion::Lasso(std::move(outline));
  }

  // A CURVE is tested against the curve it draws, tessellated and projected per vertex — never
  // against a box drawn round it (user report with screenshots, 2026-09-03). A box is wrong in two
  // directions at once: a circle's enclosing world square reaches sqrt(2)*r at its corners, ~41%
  // past the rim, AND the box is solid where the curve is hollow, so a fence in the empty middle
  // hit as well. Polylines with arc segments already test the arc they draw (REQ-316 / ADR-047,
  // ChainHitsRect) — this is the same rule for the entity types that draw a curve on their own.
  //
  // \p pts are world points along the curve in order; a closed curve repeats its first point last,
  // which is what SampleCurveWorld over a full sweep produces. Window mode wants every vertex
  // inside the rect, crossing mode any SEGMENT touching it — the same two questions the line loop
  // below asks, so the rule cannot drift between an entity that curves and one that does not.
  auto CurveHitsRect = [&](const std::vector<ray3d::Vec3>& pts) -> bool {
    if (pts.size() < 2)
      return false;
    double px = 0.0;
    double py = 0.0;
    SP(pts[0].x, pts[0].y, pts[0].z, &px, &py);
    for (size_t i = 1; i < pts.size(); ++i) {
      double qx = 0.0;
      double qy = 0.0;
      SP(pts[i].x, pts[i].y, pts[i].z, &qx, &qy);
      if (windowMode) {
        if (!region.ContainsSegment(px, py, qx, qy))
          return false;
      } else if (region.TouchesSegment(px, py, qx, qy)) {
        return true;
      }
      px = qx;
      py = qy;
    }
    return windowMode;
  };

  std::vector<SelectedEntity> hits;
  std::vector<int> surveyHits;
  std::vector<ray3d::Vec3> curvePts;  // reused by the annotation and alignment walks below
  // Every Document kind is tested against the shape its per-kind operation gives (ADR-0011, issue
  // #1700 phase 5c): its drawn path, an exact plan circle, a box, or a point. Visited in the order
  // this function always used, so the selection keeps its order. Annotations are measured here
  // (their text needs the frontend's font), and so are the kinds other systems own.
  namespace doc = GoSurvey::Document;
  const doc::EntityBoundsContext selCtx = CadEntityBoundsContext(st);
  doc::EntitySelectShape shape;
  const auto shapeHitsRect = [&](const doc::EntitySelectShape& sh) -> bool {
    using Form = doc::EntitySelectShape::Form;
    switch (sh.form) {
    case Form::None:
      return false;
    case Form::Path:
      return CurveHitsRect(sh.path);
    case Form::Point: {
      if (!proj)  // plan: compare the point's own doubles, as a point always was (no float rounding)
        return region.ContainsPoint(sh.a.x, sh.a.y);
      double px = 0.0, py = 0.0;
      SP(sh.a.x, sh.a.y, sh.a.z, &px, &py);
      return region.ContainsPoint(px, py);
    }
    case Form::Box: {
      double bmnX = sh.a.x, bmnY = sh.a.y;
      double bmxX = sh.b.x, bmxY = sh.b.y;
      SPBox(bmnX, bmnY, bmxX, bmxY, &bmnX, &bmnY, &bmxX, &bmxY);  // screen space when orbited
      return windowMode ? region.ContainsBox(bmnX, bmnY, bmxX, bmxY)
                        : region.TouchesBox(bmnX, bmnY, bmxX, bmxY);
    }
    case Form::PlanCircle: {
      const double cx = sh.a.x, cy = sh.a.y;
      const double r = sh.radius;
      return windowMode ? region.ContainsCircle(cx, cy, r) : region.TouchesCircle(cx, cy, r);
    }
    }
    return false;
  };
  // A set of separate strokes: window mode wants every one inside, crossing mode any one touched.
  using Stroke = std::pair<ray3d::Vec3, ray3d::Vec3>;
  std::vector<Stroke> strokes;  // reused
  const auto strokesHitRect = [&](const std::vector<Stroke>& set) -> bool {
    for (const Stroke& s : set) {
      curvePts.assign({s.first, s.second});
      if (CurveHitsRect(curvePts) != windowMode)
        return !windowMode;
    }
    return windowMode && !set.empty();
  };
  const auto appendSolidEdges = [&](const brep::Solid& solid) {
    for (const brep::Edge& ed : solid.edges) {
      const int steps = ed.kind == brep::CurveKind::Line ? 1 : 24;
      ray3d::Vec3 prev = brep::EdgePointAt(solid, ed, 0.0);
      for (int i = 1; i <= steps; ++i) {
        const ray3d::Vec3 next = brep::EdgePointAt(solid, ed, static_cast<double>(i) / steps);
        strokes.emplace_back(prev, next);
        prev = next;
      }
    }
  };
  const auto layerVisible = [&](const std::string& layerName) {
    const CadLayerRow* row = FindDrawingLayerRowCi(st, layerName.empty() ? std::string("0") : layerName);
    return !row || (row->on && !row->frozen);
  };
  // A block, a hatch or a dimension is a box only until something is drawn in it: the empty part of the box
  // selects nothing (issue #1624). True when the kind is judged by its strokes, gathered in `strokes`.
  const auto drawnStrokes = [&](EntityKind kind, size_t i) -> bool {
    strokes.clear();
    if (kind == EntityKind::BlockRef) {
      const CadBlockRef& ref = st.drawing.cadBlockRefs[i];
      const EntityAttributes attr = i < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[i] : EntityAttributes{};
      std::vector<CadBlockWorldSeg> segs;
      CadBlockCollectWorldLines(st.drawing.blockDefs, ref, attr, &segs);
      CadBlockAppendFillEdges(st.drawing.blockDefs, ref, attr, &segs);
      for (const CadBlockWorldSeg& s : segs)
        if (layerVisible(s.attr.layer))
          strokes.emplace_back(ray3d::Vec3{s.x0, s.y0, s.z0}, ray3d::Vec3{s.x1, s.y1, s.z1});
      std::vector<CadBlockWorldSolid> solids;
      CadBlockCollectWorldSolids(st.drawing.blockDefs, ref, attr, &solids);
      for (const CadBlockWorldSolid& s : solids)
        if (s.solid && layerVisible(s.attr.layer))
          appendSolidEdges(*s.solid);
      // If the block has line/solid sub-entities, judge strictly by its visible strokes (even if all are hidden).
      return !segs.empty() || !solids.empty();
    } else if (kind == EntityKind::FilledRegion) {
      const CadFilledRegion& fr = st.drawing.cadFilledRegions[i];
      for (size_t k = 0; k < fr.loopStart.size(); ++k) {
        const int begin = fr.loopStart[k], n = fr.loopCount(k);
        for (int v = 0; v < n; ++v) {
          const size_t a = static_cast<size_t>(begin + v) * 3, b = static_cast<size_t>(begin + (v + 1) % n) * 3;
          strokes.emplace_back(ray3d::Vec3{fr.vertsXyz[a], fr.vertsXyz[a + 1], fr.vertsXyz[a + 2]},
                               ray3d::Vec3{fr.vertsXyz[b], fr.vertsXyz[b + 1], fr.vertsXyz[b + 2]});
        }
      }
    }
    return !strokes.empty();
  };
  const auto textHitsRect = [&](const CadAnnotation& annotation) {
    double xs[4], ys[4];
    // Cheap reject: either selection mode needs the text to overlap the rectangle, and the padded
    // estimate contains the measured quad, so skip the Qt layout for text nowhere near it.
    // The quad's corners where they stand: at insZ in plan, in the text's own plane when tilted
    // (issue #1700).
    double zs[4];
    const auto place = [&]() {
      ray3d::Vec3 q[4];
      CadAnnotationQuadToLocal(annotation, xs, ys, q);
      for (int i = 0; i < 4; ++i) {
        xs[i] = q[i].x;
        ys[i] = q[i].y;
        zs[i] = q[i].z;
      }
    };
    CadAnnotationTextPickQuad(st, annotation, xs, ys, /*measure=*/false);
    place();
    // The padded box is the quad's in 3D, Z included: a text standing up spans Z, not plan.
    const double bx0 = *std::min_element(xs, xs + 4), bx1 = *std::max_element(xs, xs + 4);
    const double by0 = *std::min_element(ys, ys + 4), by1 = *std::max_element(ys, ys + 4);
    const double bz0 = *std::min_element(zs, zs + 4), bz1 = *std::max_element(zs, zs + 4);
    const double pad = std::max({bx1 - bx0, by1 - by0, bz1 - bz0});
    double emnX = 1e30, emnY = 1e30, emxX = -1e30, emxY = -1e30;
    for (int k = 0; k < 8; ++k) {
      double sx = 0.0, sy = 0.0;
      SP((k & 1) ? bx1 + pad : bx0 - pad, (k & 2) ? by1 + pad : by0 - pad, (k & 4) ? bz1 + pad : bz0 - pad, &sx, &sy);
      emnX = std::min(emnX, sx);
      emxX = std::max(emxX, sx);
      emnY = std::min(emnY, sy);
      emxY = std::max(emxY, sy);
    }
    if (emxX < region.mnX || emnX > region.mxX || emxY < region.mnY || emnY > region.mxY) return false;
    CadAnnotationTextPickQuad(st, annotation, xs, ys);
    place();
    curvePts.clear();
    for (int i = 0; i <= 4; ++i) curvePts.push_back({xs[i % 4], ys[i % 4], zs[i % 4]});
    bool hit = CurveHitsRect(curvePts);
    if (!windowMode && !hit) {
      // A crossing rectangle wholly within the text box touches its interior, not its edges.
      const double cx = region.AnyPoint().x, cy = region.AnyPoint().y;
      double sign = 0.0;
      bool inside = true;
      for (int i = 0; i < 4; ++i) SP(xs[i], ys[i], zs[i], &xs[i], &ys[i]);
      for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        const double cross = (xs[j] - xs[i]) * (cy - ys[i]) - (ys[j] - ys[i]) * (cx - xs[i]);
        if (std::fabs(cross) < 1.0e-8) continue;
        if (sign && sign * cross < 0.0) { inside = false; break; }
        sign = cross;
      }
      hit = inside && sign != 0.0;
    }
    return hit;
  };
  const auto selectKinds = [&](std::initializer_list<EntityKind> kinds) {
    for (EntityKind kind : kinds) {
      const size_t n = doc::EntityCountForKind(st.drawing, kind);
      for (size_t i = 0; i < n; ++i) {
        if (kind == EntityKind::Solid && !SolidVisible(st, i))
          continue;
        doc::EntitySelectShapeOf(st.drawing, EntityRef{kind, static_cast<int>(i)}, selCtx, proj, &shape);
        if (!windowMode && kind == EntityKind::BlockRef) {
          const bool hasStrokes = drawnStrokes(kind, i);
          if (!hasStrokes || !strokesHitRect(strokes)) {
            std::vector<CadAnnotation> annotations;
            std::vector<EntityAttributes> attrs;
            const EntityAttributes insert = i < st.drawing.cadBlockRefAttrs.size()
                                                ? st.drawing.cadBlockRefAttrs[i] : EntityAttributes{};
            CadBlockCollectWorldAnnotations(st.drawing.blockDefs, st.drawing.cadBlockRefs[i], &annotations, insert, &attrs);
            bool hitsText = false;
            for (size_t j = 0; j < annotations.size(); ++j) {
              if (layerVisible(attrs[j].layer) && textHitsRect(annotations[j])) {
                hitsText = true;
                break;
              }
            }
            if (!hitsText && (hasStrokes || !annotations.empty() || !shapeHitsRect(shape)))
              continue;
          }
        } else if (!shapeHitsRect(shape)) {
          continue;
        }
        if (!windowMode && kind == EntityKind::FilledRegion && drawnStrokes(kind, i) &&
            !strokesHitRect(strokes) &&
            // A crossing box wholly inside a hatch touches its fill.
            !(!proj &&
              hatchgeom::ContainsPoint(st.drawing.cadFilledRegions[i], region.AnyPoint().x, region.AnyPoint().y)))
          continue;
        SelectedEntity e{};
        e.type = SelectionTypeForEntityKind(kind);
        e.index = static_cast<int>(i);
        hits.push_back(e);
      }
    }
  };
  selectKinds({EntityKind::Line, EntityKind::Circle});
  const size_t nAnn = st.drawing.cadAnnotations.size();
  for (size_t ai = 0; ai < nAnn; ++ai) {
    const auto& annotation = st.drawing.cadAnnotations[ai];
    bool hit = false;
    if (annotation.kind == CadAnnotation::Kind::Text || annotation.kind == CadAnnotation::Kind::Mtext) {
      hit = textHitsRect(annotation);
    } else if (CadDimWorldStrokes dim; CadAnnotationIsDimension(annotation) &&
               CadDimBuildWorldStrokes(annotation,
                                       CadDimStrokeParamsFor(annotation, CadDimensionStyleForAnnotation(st, annotation),
                                                             st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                                                             st.currentAnnotationScaleIndex, nullptr, true,
                                                             st.viewportDimArrowScale),
                                       &dim)) {
      // A dimension's lines and the outline of its text, as they are drawn.
      strokes.clear();
      const auto at = [&](double x, double y) { return CadAnnotationPlaneToLocal(annotation, x, y); };
      for (const CadDimWorldSeg& s : dim.segs)
        strokes.emplace_back(at(s.x0, s.y0), at(s.x1, s.y1));
      double xs[4], ys[4];
      ray3d::Vec3 q[4];
      CadAnnotationTextPickQuad(st, annotation, xs, ys);
      CadAnnotationQuadToLocal(annotation, xs, ys, q);
      for (int i = 0; i < 4; ++i)
        strokes.emplace_back(q[i], q[(i + 1) % 4]);
      hit = strokesHitRect(strokes);
    } else {
      double amnX, amnY, amxX, amxY;
      CadAnnotationRoughBounds(annotation, st.drawing.modelUnitsPerPlottedInch, &amnX, &amnY, &amxX, &amxY);
      SPBox(amnX, amnY, amxX, amxY, &amnX, &amnY, &amxX, &amxY);
      hit = windowMode ? region.ContainsBox(amnX, amnY, amxX, amxY)
                       : region.TouchesBox(amnX, amnY, amxX, amxY);
    }
    if (hit) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::Annotation;
      e.index = static_cast<int>(ai);
      hits.push_back(e);
    }
  }
  selectKinds({EntityKind::Table, EntityKind::PositionMarker, EntityKind::Multileader, EntityKind::BlockRef,
               EntityKind::Arc, EntityKind::Ellipse, EntityKind::Spline});
  // REQ-480: an alignment is tested as the curve it draws (sampled to a hundredth of a unit), by the same rule as
  // the arc and spline above.
  for (size_t ai = 0; ai < st.drawing.alignments.size(); ++ai) {
    if (st.drawing.alignments[ai].Empty())
      continue;
    curvePts.clear();
    for (const alignment::Point2& p : st.drawing.alignments[ai].SampleForDisplay(0.01))
      curvePts.push_back(ray3d::Vec3{p.x, p.y, 0.0});
    if (CurveHitsRect(curvePts)) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::Alignment;
      e.index = static_cast<int>(ai);
      hits.push_back(e);
    }
  }
  selectKinds({EntityKind::Point, EntityKind::Polyline});
  // Feature lines (REQ-087) — the same vertex and segment test as a polyline's straight path, through
  // the same `hits` list. ADR-034 names this and PickClosestCadEntity as the two selection
  // funnels; both now know about feature lines.
  {
    const int nFl =
        static_cast<int>(st.drawing.featureLineOffsets.size() > 0 ? st.drawing.featureLineOffsets.size() - 1 : 0);
    for (int fi = 0; fi < nFl; ++fi) {
      SampleFeatureLinePath(st.drawing, static_cast<size_t>(fi), curvePts);
      if (CurveHitsRect(curvePts)) {
        SelectedEntity e{};
        e.type = SelectedEntity::Type::FeatureLine;
        e.index = fi;
        hits.push_back(e);
      }
    }
  }
  // TIN surfaces (REQ-068 / ADR-036 (b)) — hit-tested by their bounding box, matching filled regions
  // and meshes rather than the per-segment chain test above. A surface is selected as a whole, so
  // there is nothing a per-triangle test would decide differently: window mode requires the whole
  // surface inside the rect and crossing requires it to overlap, and both answers come from the
  // bounds. Walking 200k triangles to reach the same conclusion would only cost the frame.
  for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    if (!SurfaceVisible(st, si))
      continue;
    const CadTin& t = *st.drawing.cadSurfaces[si].tin;
    double smnX = 0.0, smxX = 0.0, smnY = 0.0, smxY = 0.0;
    bool first = true;
    for (size_t v = 0; v + 2 < t.vertsXyz.size(); v += 3) {
      const double vx = t.vertsXyz[v], vy = t.vertsXyz[v + 1];
      if (first) {
        smnX = smxX = vx;
        smnY = smxY = vy;
        first = false;
      } else {
        smnX = std::min(smnX, vx);
        smxX = std::max(smxX, vx);
        smnY = std::min(smnY, vy);
        smxY = std::max(smxY, vy);
      }
    }
    if (first)
      continue;
    SPBox(smnX, smnY, smxX, smxY, &smnX, &smnY, &smxX, &smxY);  // screen space when orbited
    const bool hit = windowMode ? region.ContainsBox(smnX, smnY, smxX, smxY)
                                : region.TouchesBox(smnX, smnY, smxX, smxY);
    if (hit) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::Surface;
      e.index = static_cast<int>(si);
      hits.push_back(e);
    }
  }
  selectKinds({EntityKind::Solid});
  // Pipe runs, by the edges of the pipe each one draws (issue #1624).
  for (size_t ri = 0; ri < st.drawing.cadPipeRuns.size(); ++ri) {
    strokes.clear();
    for (size_t si = 0; si < st.pipeRunWorldSolids.size(); ++si)
      if (si < st.pipeRunWorldSolidOwnerIndex.size() && st.pipeRunWorldSolidOwnerIndex[si] == static_cast<int>(ri) &&
          PipeRunWorldSolidVisible(st, si))
        appendSolidEdges(*st.pipeRunWorldSolids[si]);
    if (strokesHitRect(strokes)) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::PipeRun;
      e.index = static_cast<int>(ri);
      hits.push_back(e);
    }
  }
  // Imported meshes, by their bounding box like a surface.
  for (size_t mi = 0; mi < st.drawing.cadMeshes.size(); ++mi) {
    const auto& mesh = st.drawing.cadMeshes[mi];
    if (!mesh || mesh->vertsXyz.size() < 3)
      continue;
    double bx0 = 1e30, by0 = 1e30, bx1 = -1e30, by1 = -1e30;
    for (size_t v = 0; v + 2 < mesh->vertsXyz.size(); v += 3) {
      double sx = 0.0, sy = 0.0;
      SP(mesh->vertsXyz[v], mesh->vertsXyz[v + 1],
         static_cast<double>(mesh->vertsXyz[v + 2]), &sx, &sy);
      bx0 = std::min(bx0, sx); bx1 = std::max(bx1, sx);
      by0 = std::min(by0, sy); by1 = std::max(by1, sy);
    }
    if (windowMode ? region.ContainsBox(bx0, by0, bx1, by1)
                   : region.TouchesBox(bx0, by0, bx1, by1)) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::Mesh;
      e.index = static_cast<int>(mi);
      hits.push_back(e);
    }
  }

  // Point clouds (REQ-171 part 14): bbox over the bounded PREVIEW sample only, mirroring the
  // zoom-extents box walk (same reasoning — the full out-of-core cache is not resident memory).
  for (size_t pci = 0; pci < st.drawing.cadPointClouds.size(); ++pci) {
    if (!PointCloudVisible(st, pci))
      continue;
    const std::shared_ptr<const CadPointCloud>& pc = st.drawing.cadPointClouds[pci];
    if (!pc || pc->pointsXyz.size() < 3)
      continue;
    const std::vector<double>& P = pc->pointsXyz;
    double pmnX = P[0], pmxX = pmnX, pmnY = P[1], pmxY = pmnY;
    for (size_t v = 0; v + 2 < P.size(); v += 3) {
      pmnX = std::min(pmnX, P[v]);
      pmxX = std::max(pmxX, P[v]);
      pmnY = std::min(pmnY, P[v + 1]);
      pmxY = std::max(pmxY, P[v + 1]);
    }
    SPBox(pmnX, pmnY, pmxX, pmxY, &pmnX, &pmnY, &pmxX, &pmxY);  // screen space when orbited
    const bool hit = windowMode ? region.ContainsBox(pmnX, pmnY, pmxX, pmxY)
                                : region.TouchesBox(pmnX, pmnY, pmxX, pmxY);
    if (hit) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::PointCloud;
      e.index = static_cast<int>(pci);
      hits.push_back(e);
    }
  }

  selectKinds({EntityKind::FilledRegion});
  if (includeSurveyPoints) {
    const float boxOrthoHalfH = proj ? cam->orthoHalfH : CadViewCamera(st).orthoHalfH;
    const bool planView = !proj || std::fabs(cam->ForwardWorld().z) > 0.999;
    const ray3d::Vec3 viewRight = proj ? cam->RightWorld() : ray3d::Vec3{1.0, 0.0, 0.0};
    const ray3d::Vec3 viewUp = proj ? cam->UpWorld() : ray3d::Vec3{0.0, 1.0, 0.0};
    for (size_t si = 0; si < st.drawing.surveyPoints.size(); ++si) {
      const SurveyPoint& sp = st.drawing.surveyPoints[si];
      if (!SurveyLayerVisible(st, sp.layer))
        continue;
      const SurveyMarkerPickInfo info = ResolveSurveyMarkerPickInfo(st, sp, planView, boxOrthoHalfH);
      // The point's elevation IS its Z (REQ-057), so an orbited box-select tests it where it is
      // actually drawn rather than at its plan position.
      double spx, spy;
      SP(sp.easting, sp.northing, sp.elevation, &spx,
         &spy);
      bool hitPoint = info.markerVisible && region.ContainsPoint(spx, spy);
      // Crossing box: also hit when the box touches any drawn marker arm/overlay/block stroke,
      // not only when it encloses the single center coordinate.
      if (!hitPoint && !windowMode && info.markerVisible) {
        auto markerSegHits = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
          double sx0 = 0.0, sy0 = 0.0, sx1 = 0.0, sy1 = 0.0;
          SP(x0, y0, z0, &sx0, &sy0);
          SP(x1, y1, z1, &sx1, &sy1);
          return region.TouchesSegment(sx0, sy0, sx1, sy1);
        };
        if (info.explicitGeometry && info.style->markerType == 2u && !info.style->markerBlockName.empty()) {
          CadBlockRef ref = BuildSurveyMarkerBlockRef(st, *info.style, info.arm * 2.0);
          PositionSurveyMarkerBlock(ref, sp, *info.style);
          EntityAttributes insert;
          insert.layer = info.component != nullptr && !info.component->layer.empty() && info.component->layer != "0"
                             ? info.component->layer
                             : sp.layer;
          insert.color = info.component != nullptr ? info.component->color : info.style->color;
          std::vector<CadBlockWorldSeg> segs;
          CadBlockCollectWorldLines(st.drawing.blockDefs, ref, insert, &segs);
          for (const CadBlockWorldSeg& seg : segs) {
            if (!SurveyLayerVisible(st, seg.attr.layer))
              continue;
            if (markerSegHits(seg.x0, seg.y0, seg.z0, seg.x1, seg.y1, seg.z1)) {
              hitPoint = true;
              break;
            }
          }
        } else {
          const double arm = info.arm;
          const double rot = info.explicitGeometry ? info.style->markerRotationRad : 0.0;
          const double c = std::cos(rot), s = std::sin(rot);
          auto localToWorld = [&](double lx, double ly) {
            const double rx = lx * c - ly * s;
            const double ry = lx * s + ly * c;
            return ray3d::Vec3{sp.easting + viewRight.x * rx + viewUp.x * ry,
                               sp.northing + viewRight.y * rx + viewUp.y * ry,
                               sp.elevation + viewRight.z * rx + viewUp.z * ry};
          };
          auto testLocalSeg = [&](double ax, double ay, double bx, double by) {
            const ray3d::Vec3 a = localToWorld(ax, ay);
            const ray3d::Vec3 b = localToWorld(bx, by);
            return markerSegHits(a.x, a.y, a.z, b.x, b.y, b.z);
          };
          // An AutoCAD POINT marker (markerType 0) is a dot without the custom-marker overlays.
          const bool pointMarker = info.explicitGeometry && info.style->markerType == 0u;
          const unsigned shape = pointMarker ? 0u : info.explicitGeometry ? info.style->customMarker : 3u;
          const unsigned overlay = info.explicitGeometry && !pointMarker ? info.style->markerOverlay : 0u;
          if (shape == 2u)
            hitPoint = testLocalSeg(-arm, 0.0, arm, 0.0) || testLocalSeg(0.0, -arm, 0.0, arm);
          else if (shape == 3u)
            hitPoint = testLocalSeg(-arm, -arm, arm, arm) || testLocalSeg(-arm, arm, arm, -arm);
          else if (shape == 4u)
            hitPoint = testLocalSeg(0.0, -arm, 0.0, arm);
          if (!hitPoint && (overlay & 1u) != 0u) {
            if (!proj) {
              hitPoint = region.TouchesCircle(sp.easting, sp.northing, arm);
            } else {
              constexpr int kSegs = 16;
              constexpr double kTwoPi = 6.28318530717958647692;
              for (int k = 0; k < kSegs && !hitPoint; ++k) {
                const double a0 = kTwoPi * k / kSegs;
                const double a1 = kTwoPi * (k + 1) / kSegs;
                hitPoint = testLocalSeg(arm * std::cos(a0), arm * std::sin(a0), arm * std::cos(a1), arm * std::sin(a1));
              }
            }
          }
          if (!hitPoint && (overlay & 2u) != 0u) {
            hitPoint = testLocalSeg(-arm, -arm, arm, -arm) || testLocalSeg(arm, -arm, arm, arm) ||
                       testLocalSeg(arm, arm, -arm, arm) || testLocalSeg(-arm, arm, -arm, -arm);
          }
        }
      }
      bool hitLabel = false;
      const int lix = FindSurveyLabelAnnIndex(st, sp);
      if (lix >= 0) {
        const CadAnnotation& lab = st.drawing.cadAnnotations[static_cast<size_t>(lix)];
        if (lab.kind == CadAnnotation::Kind::Mtext && lab.surveyPointLabelForId == sp.id) {
          double amnX = 0.0;
          double amnY = 0.0;
          double amxX = 0.0;
          double amxY = 0.0;
          CadAnnotationRoughBounds(lab, st.drawing.modelUnitsPerPlottedInch, &amnX, &amnY, &amxX, &amxY);
          SPBox(amnX, amnY, amxX, amxY, &amnX, &amnY, &amxX, &amxY);  // screen space when orbited
          if (windowMode)
            hitLabel = region.ContainsBox(amnX, amnY, amxX, amxY);
          else
            hitLabel = region.TouchesBox(amnX, amnY, amxX, amxY);
        }
      }
      bool hitLeader = false;
      if (!windowMode && lix >= 0 && SurveyLeaderLabelVisible(st, sp, lix, planView)) {
        const auto& source = st.drawing.cadAnnotations[static_cast<size_t>(lix)];
        const auto label = CadAnnotationAsDrawn(source, nullptr, st.drawing.modelUnitsPerPlottedInch,
            &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
        const double mup = AnnotativeModelUnitsPerPlottedInch(label, nullptr, st.drawing.modelUnitsPerPlottedInch,
            &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
        const auto leader = BuildSurveyLabelLeader(st, sp, label, mup, proj ? cam : nullptr, vpW, vpH);
        if (leader) {
          const auto hits = [&](const auto& a, const auto& b) {
            return region.TouchesSegment(a.x, a.y, b.x, b.y);
          };
          hitLeader = hits(leader->label, leader->elbow) || hits(leader->elbow, leader->tip) ||
                      hits(leader->tip, leader->arrowLeft) || hits(leader->tip, leader->arrowRight) ||
                      hits(leader->arrowLeft, leader->arrowRight);
        }
      }
      if (hitPoint || hitLabel || hitLeader)
        surveyHits.push_back(static_cast<int>(si));
    }
  }

  // PDF underlays: hit if the rotated bounding box intersects/is-contained-by the selection rect.
  for (int pi = 0; pi < static_cast<int>(st.drawing.pdfAttachments.size()); ++pi) {
    const PdfAttachment& patt = st.drawing.pdfAttachments[static_cast<size_t>(pi)];
    if (patt.pageWidthPts <= 0.0 || patt.pageHeightPts <= 0.0)
      continue;
    double cx[4], cy[4];
    const double pgx[4] = {0.0, patt.pageWidthPts, patt.pageWidthPts, 0.0};
    const double pgy[4] = {0.0, 0.0, patt.pageHeightPts, patt.pageHeightPts};
    for (int k = 0; k < 4; ++k) {
      double wx = 0.0, wy = 0.0;
      PdfPageToWorld(patt, pgx[k], pgy[k], &wx, &wy);
      cx[k] = wx;
      cy[k] = wy;
    }
    double pmnX = cx[0], pmxX = cx[0], pmnY = cy[0], pmxY = cy[0];
    for (int k = 1; k < 4; ++k) {
      pmnX = std::min(pmnX, cx[k]); pmxX = std::max(pmxX, cx[k]);
      pmnY = std::min(pmnY, cy[k]); pmxY = std::max(pmxY, cy[k]);
    }
    SPBox(pmnX, pmnY, pmxX, pmxY, &pmnX, &pmnY, &pmxX, &pmxY);
    bool hit = false;
    if (windowMode)
      hit = region.ContainsBox(pmnX, pmnY, pmxX, pmxY);
    else
      hit = region.TouchesBox(pmnX, pmnY, pmxX, pmxY);
    if (hit) {
      SelectedEntity e{};
      e.type  = SelectedEntity::Type::PdfUnderlay;
      e.index = pi;
      hits.push_back(e);
    }
  }

  // REQ-084 (d): drop isolated-out entities before the hits are applied, so a box drag across
  // where they used to be selects nothing. One filter here covers window and crossing, add and
  // subtract alike.
  if (!st.hiddenEntityIds.empty()) {
    hits.erase(std::remove_if(hits.begin(), hits.end(),
                              [&](const SelectedEntity& e) { return CadSelectedEntityHidden(st, e); }),
               hits.end());
  }

  // Invisible layers must not contribute hits, even when their geometry lies inside the fence.
  hits.erase(std::remove_if(hits.begin(), hits.end(), [&](const SelectedEntity& entity) {
    return EntityLayerInvisible(st, entity);
  }), hits.end());
  if (subtract) {
    std::vector<SelectedEntity> kept;
    kept.reserve(st.selection.size());
    for (const auto& e : st.selection) {
      bool remove = false;
      for (const auto& h : hits) {
        if (SelectedEntityEqual(h, e)) {
          remove = true;
          break;
        }
      }
      if (!remove)
        kept.push_back(e);
    }
    st.selection = std::move(kept);
    auto& sv = st.selectedSurveyPointIndices;
    sv.erase(std::remove_if(sv.begin(), sv.end(),
                            [&](int ix) {
                              return std::find(surveyHits.begin(), surveyHits.end(), ix) != surveyHits.end();
                            }),
             sv.end());
  } else {
    for (const auto& h : hits) {
      bool has = false;
      for (const auto& e : st.selection) {
        if (SelectedEntityEqual(h, e)) {
          has = true;
          break;
        }
      }
      if (!has)
        st.selection.push_back(h);
    }
    for (int six : surveyHits) {
      auto& sv = st.selectedSurveyPointIndices;
      if (std::find(sv.begin(), sv.end(), six) == sv.end())
        sv.push_back(six);
    }
  }
}


void ClearCadSelection(AppCommandState& st) {
  st.selection.clear();
  // The sub-object selection goes with it. Every caller of this function means "nothing is selected
  // now" — ESC, a new drawing, a command that consumes the selection — and leaving sub-objects
  // behind would be a selection the user cannot see a reason for (REQ-318 item 9).
  st.subObjectSelection.clear();
  // And any armed gizmo drag (REQ-060): the gizmo hangs off the selection, so a selection that is
  // gone leaves a drag with nothing to move and an anchor pointing at where something used to be.
  CancelGizmoDrag(st);
  st.gizmoHoverAxis = -1;
  // The section plane's handles too (REQ-343). It is not in `selection` — it is a view state, not
  // an entity — but every caller here means "nothing is selected now", and a set of handles left
  // floating after ESC is a selection the user was told they no longer had. The PLANE itself stays
  // exactly where it is: deselecting is not turning the clip off.
  st.sectionPlaneSelected = false;
  CancelSectionPlaneGripDrag(st);
  st.sectionPlaneGripHover = static_cast<int>(SectionPlaneGrip::None);
  st.selBoxWaitingSecond = false;
  AbortMtextGripInteraction(st);
  ClearDimGripInteraction(st);
  CancelTableCellEditor(st);
}


double CadGripDragElevation(const AppCommandState& st, double cursorZ) {
  const ray3d::Vec3& up = st.activeUcs.zAxis;
  return st.viewportSnapPickValid || std::fabs(up.x) + std::fabs(up.y) > 1e-12 ? cursorZ : st.entityGripAnchorZ;
}

void ApplyEntityGripPoint(AppCommandState& st, double x, double y, double z) {
  if (!st.entityGripMoveActive)
    return;
  const int idx = st.entityGripEntityIndex;
  if (idx < 0)
    return;
  if (!st.entityGripLengthenMode) {  // issue #1624: joined ends and a stretched edge follow the cursor
    for (const auto& c : st.entityGripCompanions) {
      const double cx = static_cast<double>(x) + c.offsetX, cy = static_cast<double>(y) + c.offsetY;
      if (c.type == SelectedEntity::Type::LineSeg && c.index >= 0 && static_cast<size_t>(c.index) < st.drawing.lineCount()) {
        const size_t k = static_cast<size_t>(c.index);
        st.drawing.lineComponent(k, c.which == 0 ? CadLineComponent::X0 : CadLineComponent::X1) = cx;
        st.drawing.lineComponent(k, c.which == 0 ? CadLineComponent::Y0 : CadLineComponent::Y1) = cy;
      } else if (c.type == SelectedEntity::Type::Polyline && c.index >= 0 &&
                 static_cast<size_t>(c.index) + 1 < st.drawing.userPolylineOffsets.size()) {
        const size_t v = static_cast<size_t>(st.drawing.userPolylineOffsets[static_cast<size_t>(c.index)] + c.which);
        if (v < st.drawing.vertexCount()) {
          st.drawing.vertexComponent(v, CadVertexComponent::X) = cx;
          st.drawing.vertexComponent(v, CadVertexComponent::Y) = cy;
        }
      }
    }
    KeepArcsThroughTheirMiddles(st);
  }
  switch (st.entityGripType) {
  case SelectedEntity::Type::LineSeg: {
    if (static_cast<size_t>(idx) >= st.drawing.lineCount())
      return;
    const size_t k = static_cast<size_t>(idx);
    if (st.entityGripLengthenMode) {
      const double x0 = st.drawing.line(k).x0;
      const double y0 = st.drawing.line(k).y0;
      const double x1 = st.drawing.line(k).x1;
      const double y1 = st.drawing.line(k).y1;
      const double fixedX = st.entityGripWhich == 0 ? x1 : x0;
      const double fixedY = st.entityGripWhich == 0 ? y1 : y0;
      double along = (x - fixedX) * st.entityGripLengthenDirX + (y - fixedY) * st.entityGripLengthenDirY;
      if (!(along > 1e-6) || !std::isfinite(along))
        along = 1e-6;
      x = fixedX + st.entityGripLengthenDirX * along;
      y = fixedY + st.entityGripLengthenDirY * along;
    }
    if (st.entityGripWhich == 0) {
      st.drawing.lineComponent(k, CadLineComponent::X0) = x;
      st.drawing.lineComponent(k, CadLineComponent::Y0) = y;
    } else if (st.entityGripWhich == 1) {
      st.drawing.lineComponent(k, CadLineComponent::X1) = x;
      st.drawing.lineComponent(k, CadLineComponent::Y1) = y;
    }
    return;
  }
  case SelectedEntity::Type::Alignment: {  // REQ-487.1: re-derive from the grabbed shape every move, through the solver
    if (static_cast<size_t>(idx) >= st.drawing.alignments.size())
      return;
    alignment::Alignment moved;
    (void)alignment::DragGrip(st.entityGripOrigAlignment, st.entityGripWhich, {static_cast<double>(x), static_cast<double>(y)}, &moved);
    st.drawing.alignments[static_cast<size_t>(idx)] = std::move(moved);
    std::vector<std::string> quiet;
    RefreshAlignmentOffsets(st, quiet);
    return;
  }
  case SelectedEntity::Type::Circle: {
    if (static_cast<size_t>(idx) >= st.drawing.circleCount())
      return;
    const size_t ci = static_cast<size_t>(idx);
    double& cx = st.drawing.circleComponent(ci, CadCircleComponent::X);
    double& cy = st.drawing.circleComponent(ci, CadCircleComponent::Y);
    double& r = st.drawing.circleComponent(ci, CadCircleComponent::Radius);
    if (st.entityGripWhich == 0) {
      cx = x;
      cy = y;
    } else if (st.entityGripWhich >= 1 && st.entityGripWhich <= 4) {  // any quadrant grip
      r = std::hypot(x - cx, y - cy);
    }
    return;
  }
  case SelectedEntity::Type::Polyline: {
    const int np = st.drawing.userPolylineOffsets.size() > 0 ? static_cast<int>(st.drawing.userPolylineOffsets.size() - 1) : 0;
    if (idx >= np)
      return;
    const int startV = st.drawing.userPolylineOffsets[static_cast<size_t>(idx)];
    const int endV = st.drawing.userPolylineOffsets[(static_cast<size_t>(idx)+ 1)];
    // REQ-316 / ADR-047: an arc-segment midpoint grip drags the bulge so the arc passes through
    // the cursor. `which` is kPolyBulgeGripBase + segmentIndex.
    if (CadPolyGripIsEdge(st.entityGripWhich))
      return;  // issue #1624: the edge's two vertices moved as companions above
    if (CadPolyGripIsBulge(st.entityGripWhich)) {
      const int seg = st.entityGripWhich - kPolyBulgeGripBase;
      const int va = startV + seg;
      const bool closed = static_cast<size_t>(idx) < st.drawing.userPolylineClosed.size() &&
                          st.drawing.userPolylineClosed[static_cast<size_t>(idx)];
      const int vb = (seg == (endV - startV) - 1 && closed) ? startV : va + 1;
      if (static_cast<size_t>(vb) >= st.drawing.vertexCount())
        return;
      SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
      SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());  // REQ-325 / ADR-053
      st.drawing.userPolylineVertsBulge[static_cast<size_t>(va)] =
          CadPolylineBulgeThrough(st.drawing, static_cast<size_t>(va), static_cast<size_t>(vb), {x, y, z});
      return;
    }
    const int globalV = startV + st.entityGripWhich;
    const size_t xIdx = static_cast<size_t>(globalV);
    if (xIdx >= st.drawing.vertexCount())
      return;
    st.drawing.vertexComponent(xIdx, CadVertexComponent::X) = x;
    st.drawing.vertexComponent(xIdx, CadVertexComponent::Y) = y;
    KeepArcsThroughTheirMiddles(st);
    return;
  }
  case SelectedEntity::Type::Spline: {  // REQ-443: drag one fit point / control vertex; its Z is kept
    if (static_cast<size_t>(idx) >= st.drawing.cadSplines.size() || st.entityGripWhich < 0)
      return;
    CadSpline& sp = st.drawing.cadSplines[static_cast<size_t>(idx)];
    const size_t which = static_cast<size_t>(st.entityGripWhich);
    if (which >= spline::EditablePointCount(sp))
      return;
    const spline::Vec3 old = spline::EditablePoint(sp, which);
    // A drag step that would make the fit points degenerate (two neighbours on top of each other) is
    // simply not applied, so the curve on screen is always a valid one and the last good shape stands.
    std::string why;
    (void)spline::SetEditablePoint(&sp, which, spline::Vec3{static_cast<double>(x), static_cast<double>(y), old.z}, &why);
    return;
  }
  case SelectedEntity::Type::Point: {
    if (static_cast<size_t>(idx) >= st.drawing.cadPoints.size())
      return;
    st.drawing.cadPoints[static_cast<size_t>(idx)].x = x;
    st.drawing.cadPoints[static_cast<size_t>(idx)].y = y;
    return;
  }
  case SelectedEntity::Type::Arc: {
    if (static_cast<size_t>(idx) >= st.drawing.userArcs.size())
      return;
    CadArc& a = st.drawing.userArcs[static_cast<size_t>(idx)];
    const CadArc& was = st.entityGripOrigArc;
    const ucs::Ucs plane = CurvePlane(was);
    if (st.entityGripWhich == 0) {
      a.cx = x;
      a.cy = y;
      if (!IsFlatNormal(a.nx, a.ny, a.nz) && plane.zAxis.z > -1.0)  // tilted: the centre carries the plane, as an ellipse's does
        a.z = z;
    } else if (st.entityGripWhich == 1 || st.entityGripWhich == 2) {
      // The arc goes on through its old middle and its other end, as in AutoCAD (issue #1908).
      const auto at = [&](double angle) { return ucs::Point2D{was.r * std::cos(angle), was.r * std::sin(angle)}; };
      const ucs::Point2D held = at(st.entityGripWhich == 1 ? was.startRad + was.sweepRad : was.startRad);
      const ucs::Point2D middle = at(was.startRad + 0.5 * was.sweepRad), moved = ucs::WorldToPlane(plane, {x, y, z});
      ucs::Point2D from = st.entityGripWhich == 1 ? moved : held, to = st.entityGripWhich == 1 ? held : moved;
      double bulge = ArcBulgeThrough(from.x, from.y, middle.x, middle.y, to.x, to.y);
      if (bulge * was.sweepRad < 0.0) {  // dragged inside out: it runs from its other end
        std::swap(from, to);
        bulge = -bulge;
      }
      const bool turned = from.x == held.x && from.y == held.y ? st.entityGripWhich == 1 : st.entityGripWhich == 2;
      const BulgeArcSpan arc = BulgeArc(from.x, from.y, to.x, to.y, bulge);
      if (bulge == 0.0 || !arc.valid)
        return;  // in line, which is no arc: the last good shape stands
      ray3d::Vec3 centre = ucs::PlaneToWorld(plane, {arc.cx, arc.cy});
      if (!IsFlatNormal(was.nx, was.ny, was.nz) && plane.zAxis.z > -1.0) {  // tilted: its plane slides to the cursor
        const ray3d::Vec3 off{x - plane.origin.x, y - plane.origin.y, z - plane.origin.z};
        const double rise = ray3d::Dot(off, plane.zAxis);
        centre = {centre.x + rise * plane.zAxis.x, centre.y + rise * plane.zAxis.y, centre.z + rise * plane.zAxis.z};
      }
      a.cx = centre.x;
      a.cy = centre.y;
      a.z = centre.z;
      a.r = arc.radius;
      a.startRad = arc.startAngle;
      a.sweepRad = arc.sweep;
      st.entityGripArcTurned = turned;
    }
    return;
  }
  case SelectedEntity::Type::Ellipse: {
    if (static_cast<size_t>(idx) >= st.drawing.userEllipses.size())
      return;
    CadEllipse& el = st.drawing.userEllipses[static_cast<size_t>(idx)];
    if (EllipseIsFlat(el)) {
      if (st.entityGripWhich == 0) {
        el.cx = x;
        el.cy = y;
      } else if (st.entityGripWhich == 1) {
        el.majVx = x - el.cx;
        el.majVy = y - el.cy;
      } else if (st.entityGripWhich == 2) {
        const double majLen2 = el.majVx * el.majVx + el.majVy * el.majVy;
        if (majLen2 < 1e-12)
          return;
        el.ratio = std::clamp<double>(((x - el.cx) * -el.majVy + (y - el.cy) * el.majVx) / majLen2, 0.0, 1.0);
      }
      return;
    }
    // A TILTED ellipse is reshaped IN ITS OWN PLANE (GitHub #531). `majVx`/`majVy` are that plane's
    // 2D frame, never world XY, so the dragged point is carried into the plane first; the three
    // branches below are then the same arithmetic as the flat ones, one frame up.
    {
      const ucs::Ucs plane = CurvePlane(el);
      const ray3d::Vec3 w{static_cast<double>(x), static_cast<double>(y), static_cast<double>(z)};
      const ucs::Point2D p = ucs::WorldToPlane(plane, w);  // the plane's origin IS the centre
      if (st.entityGripWhich == 0) {
        // The centre carries the plane with it; the normal, and so the ellipse's attitude, is
        // unchanged — the same thing moving a flat ellipse's centre grip does.
        el.cx = x;
        el.cy = y;
        el.z = z;
      } else if (st.entityGripWhich == 1) {
        if (std::hypot(p.x, p.y) < 1e-12)
          return;
        el.majVx = p.x;
        el.majVy = p.y;
      } else if (st.entityGripWhich == 2) {
        const double majLen2 = static_cast<double>(el.majVx) * el.majVx + static_cast<double>(el.majVy) * el.majVy;
        if (majLen2 < 1e-12)
          return;
        el.ratio = static_cast<double>(std::clamp(
            (p.x * -static_cast<double>(el.majVy) + p.y * static_cast<double>(el.majVx)) / majLen2, 0.0, 1.0));
      }
    }
    return;
  }
  case SelectedEntity::Type::BlockRef: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.cadBlockRefs.size())
      return;
    CadBlockRef& r = st.drawing.cadBlockRefs[static_cast<size_t>(idx)];
    const int di = CadBlockFindDef(st.drawing.blockDefs, r.defName);
    if (di < 0)
      return;
    CadBlockApplyDynGripDrag(&r, st.drawing.blockDefs[static_cast<size_t>(di)], st.entityGripWhich, x, y);
    return;
  }
  default:
    return;
  }
}


namespace {

int PolylineVertexCount(const AppCommandState& st, int pi) {
  if (pi < 0 || static_cast<size_t>(pi) + 1 >= st.drawing.userPolylineOffsets.size())
    return 0;
  return st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1] - st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
}

bool PolylineClosed(const AppCommandState& st, int pi) {
  return static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[static_cast<size_t>(pi)];
}

/// Insert (x, y, z) as local vertex \p local of polyline \p pi with bulge \p bulge, keeping every
/// per-vertex array (bulge, normal) aligned with the vertices and shifting later polylines' offsets.
void InsertPolylineVertex(AppCommandState& st, int pi, int local, double x, double y, double z, double bulge) {
  auto& d = st.drawing;
  SyncPolylineBulge(d.userPolylineVertsBulge, d.userPolylineVerts.size());
  SyncPolylineNormal(d.userPolylineVertsNormal, d.userPolylineVerts.size());
  const int g = d.userPolylineOffsets[static_cast<size_t>(pi)] + local;
  const int neighbour = std::max(d.userPolylineOffsets[static_cast<size_t>(pi)], g - 1);
  const double n[3] = {d.userPolylineVertsNormal[static_cast<size_t>(neighbour) * 3],
                      d.userPolylineVertsNormal[static_cast<size_t>(neighbour) * 3 + 1],
                      d.userPolylineVertsNormal[static_cast<size_t>(neighbour) * 3 + 2]};
  d.userPolylineVerts.insert(d.userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(g) * 3, {x, y, z});
  d.userPolylineVertsBulge.insert(d.userPolylineVertsBulge.begin() + g, bulge);
  d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.begin() + static_cast<std::ptrdiff_t>(g) * 3, n, n + 3);
  for (size_t i = static_cast<size_t>(pi) + 1; i < d.userPolylineOffsets.size(); ++i)
    ++d.userPolylineOffsets[i];
}

}  // namespace

void CadPolylineEraseVertex(AppCommandState& st, int pi, int local) {
  auto& d = st.drawing;
  if (local < 0 || local >= PolylineVertexCount(st, pi))
    return;
  const int g = d.userPolylineOffsets[static_cast<size_t>(pi)] + local;
  d.userPolylineVerts.erase(d.userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(g) * 3,
                            d.userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(g) * 3 + 3);
  if (static_cast<size_t>(g) < d.userPolylineVertsBulge.size())
    d.userPolylineVertsBulge.erase(d.userPolylineVertsBulge.begin() + g);
  if (static_cast<size_t>(g) * 3 + 3 <= d.userPolylineVertsNormal.size())
    d.userPolylineVertsNormal.erase(d.userPolylineVertsNormal.begin() + static_cast<std::ptrdiff_t>(g) * 3,
                                    d.userPolylineVertsNormal.begin() + static_cast<std::ptrdiff_t>(g) * 3 + 3);
  for (size_t i = static_cast<size_t>(pi) + 1; i < d.userPolylineOffsets.size(); ++i)
    --d.userPolylineOffsets[i];
  BumpCadGpuCache(st);
}

bool CadGripMenuAddPolylineVertex(AppCommandState& st, int pi, int which, std::vector<std::string>* log) {
  const int n = PolylineVertexCount(st, pi);
  if (n < 1 || which < 0) {
    if (log) log->push_back("Add Vertex — the polyline is gone.");
    return false;
  }
  if (CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Polyline, pi}, log, "Add Vertex"))  // issue #1805
    return false;
  const bool closed = PolylineClosed(st, pi);
  const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
  // The segment the new vertex splits: the grip's own segment, or the one leaving a vertex grip. The last
  // vertex of an open polyline has none, so the new vertex extends the polyline from there.
  int seg = CadPolyGripIsEdge(which) ? which - kPolyEdgeGripBase
          : CadPolyGripIsBulge(which) ? which - kPolyBulgeGripBase : which;
  if (seg >= n) {
    if (log) log->push_back("Add Vertex — no such grip.");
    return false;
  }
  const bool extend = !CadPolyGripIsEdge(which) && !CadPolyGripIsBulge(which) && !closed && seg == n - 1;
  PushUndoSnapshot(st, "Add vertex");
  SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
  const int va = v0 + seg;
  const CadPolyVertex a = st.drawing.vertex(static_cast<size_t>(va));
  double x = a.x, y = a.y, z = a.z;
  double newBulge = 0.0;
  const double oldBulge = st.drawing.userPolylineVertsBulge[static_cast<size_t>(va)];
  if (!extend) {
    const CadPolyVertex b = st.drawing.vertex(static_cast<size_t>(seg + 1 < n ? va + 1 : v0));
    x = 0.5 * (a.x + b.x);
    y = 0.5 * (a.y + b.y);
    z = 0.5 * (a.z + b.z);
    if (oldBulge != 0.0) {  // an arc is split at its apex into two arcs of half the sweep
      ray3d::Vec3 apex;
      if (CadPolylineArcMiddle(st.drawing, static_cast<size_t>(va), static_cast<size_t>(seg + 1 < n ? va + 1 : v0), &apex)) {
        x = apex.x;
        y = apex.y;
        z = apex.z;
        newBulge = std::tan(std::atan(static_cast<double>(oldBulge)) * 0.5);
        st.drawing.userPolylineVertsBulge[static_cast<size_t>(va)] = newBulge;
      }
    }
  }
  const int local = seg + 1;
  InsertPolylineVertex(st, pi, local, x, y, z, extend ? 0.0 : newBulge);
  BumpCadGpuCache(st);
  // Arm a drag that places the new vertex, exactly as grabbing its grip would.
  st.entityGripCompanions.clear();
  st.entityGripMoveActive = true;
  st.entityGripType = SelectedEntity::Type::Polyline;
  st.entityGripEntityIndex = pi;
  st.entityGripWhich = local;
  st.entityGripAnchorX = x;
  st.entityGripAnchorY = y;
  st.entityGripTypedDistanceValid = false;
  st.entityGripLengthenMode = false;
  st.entityGripOrigPolylineXIdx = v0 + local;
  st.entityGripOrigPolyVertX = x;
  st.entityGripOrigPolyVertY = y;
  st.entityGripOrigPolyBulgeVi = va;  // restored with the vertex removal on RMB / Esc
  st.entityGripOrigPolyBulge = oldBulge;
  st.entityGripInsertedPolyVertex = v0 + local;
  st.entityGripArcs.clear();
  HoldArcsBeside(st, pi, local);
  return true;
}

bool CadGripMenuRemovePolylineVertex(AppCommandState& st, int pi, int which, std::vector<std::string>* log) {
  const int n = PolylineVertexCount(st, pi);
  if (which < 0 || which >= n) {
    if (log) log->push_back("Remove Vertex — no such vertex.");
    return false;
  }
  if (CadEntityGripEditLocked(st, SelectedEntity{SelectedEntity::Type::Polyline, pi}, log, "Remove Vertex"))  // issue #1805
    return false;
  if (n - 1 < (PolylineClosed(st, pi) ? 3 : 2)) {
    if (log) log->push_back("Remove Vertex — a polyline needs at least two vertices (three when closed).");
    return false;
  }
  PushUndoSnapshot(st, "Remove vertex");
  // The segments either side of the vertex merge into one. Its old arc (if any) spanned only the first
  // half, so the merged segment is drawn straight, as AutoCAD does.
  auto& bulges = st.drawing.userPolylineVertsBulge;
  const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
  const bool closed = PolylineClosed(st, pi);
  const int prev = which > 0 ? which - 1 : (closed ? n - 1 : -1);
  if (prev >= 0 && static_cast<size_t>(v0 + prev) < bulges.size())
    bulges[static_cast<size_t>(v0 + prev)] = 0.0;
  CadPolylineEraseVertex(st, pi, which);
  return true;
}

// "Similar" = same object type AND same layer AND same colour, matching AutoCAD's SELECTSIMILAR with
// layer and colour in SELECTSIMILARMODE. Type alone swept up every line in the drawing, which is not a
// useful selection on a survey plan where layer *is* the classification.
namespace {

/// Layer names are compared case-insensitively and an empty name means layer "0" (the storage default),
/// so entities that differ only in how their layer was spelled still match.
bool SelectSimilarAttrsMatch(const EntityAttributes& a, const EntityAttributes& b) {
  const std::string la = StringUtil::toLowerAsciiCopy(a.layer.empty() ? std::string("0") : a.layer);
  const std::string lb = StringUtil::toLowerAsciiCopy(b.layer.empty() ? std::string("0") : b.layer);
  if (la != lb)
    return false;
  // Colour is a free-form string ("ByLayer", "Red", "#RRGGBB") — compare case-insensitively so
  // "ByLayer" and "BYLAYER" are the same colour, which is how the rest of the code treats them.
  const std::string ca = StringUtil::toLowerAsciiCopy(a.color.empty() ? std::string("ByLayer") : a.color);
  const std::string cb = StringUtil::toLowerAsciiCopy(b.color.empty() ? std::string("ByLayer") : b.color);
  return ca == cb;
}

/// Attributes of one entity, or defaults when the parallel attr array is short (older drawings).
EntityAttributes SelectSimilarAttrsOf(const AppCommandState& st, const SelectedEntity& e) {
  const auto pick = [](const std::vector<EntityAttributes>& v, int i) {
    return (i >= 0 && static_cast<size_t>(i) < v.size()) ? v[static_cast<size_t>(i)] : EntityAttributes{};
  };
  switch (e.type) {
  case SelectedEntity::Type::LineSeg:    return pick(st.drawing.userLineAttrs, e.index);
  case SelectedEntity::Type::Circle:     return pick(st.drawing.userCircleAttrs, e.index);
  case SelectedEntity::Type::Polyline:   return pick(st.drawing.userPolylineAttrs, e.index);
  case SelectedEntity::Type::Arc:        return pick(st.drawing.userArcAttrs, e.index);
  case SelectedEntity::Type::Ellipse:    return pick(st.drawing.userEllAttrs, e.index);
  case SelectedEntity::Type::Spline:     return pick(st.drawing.cadSplineAttrs, e.index);  // REQ-443
  case SelectedEntity::Type::Point:      return pick(st.drawing.cadPointAttrs, e.index);   // REQ-456
  case SelectedEntity::Type::Annotation: return pick(st.drawing.cadAnnotationAttrs, e.index);
  case SelectedEntity::Type::Table:      return pick(st.drawing.cadTableAttrs, e.index);
  case SelectedEntity::Type::BlockRef:   return pick(st.drawing.cadBlockRefAttrs, e.index);
  case SelectedEntity::Type::FilledRegion: return pick(st.drawing.cadFilledRegionAttrs, e.index);
  case SelectedEntity::Type::Solid: return pick(st.drawing.cadSolidAttrs, e.index);
  case SelectedEntity::Type::PipeRun: return pick(st.drawing.cadPipeRunAttrs, e.index);
  case SelectedEntity::Type::FeatureLine: return pick(st.drawing.featureLineAttrs, e.index);
  default:                               return EntityAttributes{};
  }
}

} // namespace

void SelectSimilarToCurrentSelection(AppCommandState& st, std::vector<std::string>* log) {
  AbortMtextGripInteraction(st);
  ClearDimGripInteraction(st);
  ClearEntityGripInteraction(st);

  if (!st.selection.empty()) {
    st.selectedSurveyPointIndices.clear();
    const SelectedEntity& lead = st.selection.front();
    const EntityAttributes want = SelectSimilarAttrsOf(st, lead);
    std::vector<SelectedEntity> next;

    // Candidate of the lead's type; keep it only when its layer and colour match the lead's.
    const auto consider = [&](SelectedEntity::Type type, int index) {
      SelectedEntity e{};
      e.type = type;
      e.index = index;
      if (SelectSimilarAttrsMatch(SelectSimilarAttrsOf(st, e), want))
        next.push_back(e);
    };

    switch (lead.type) {
    case SelectedEntity::Type::LineSeg: {
      const size_t n = st.drawing.lineCount();
      for (size_t i = 0; i < n; ++i)
        consider(SelectedEntity::Type::LineSeg, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Circle: {
      const size_t n = st.drawing.circleCount();
      for (size_t i = 0; i < n; ++i)
        consider(SelectedEntity::Type::Circle, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Polyline: {
      const int np =
          st.drawing.userPolylineOffsets.size() > 1 ? static_cast<int>(st.drawing.userPolylineOffsets.size()) - 1 : 0;
      for (int i = 0; i < np; ++i)
        consider(SelectedEntity::Type::Polyline, i);
      break;
    }
    case SelectedEntity::Type::Arc: {
      for (size_t i = 0; i < st.drawing.userArcs.size(); ++i)
        consider(SelectedEntity::Type::Arc, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Ellipse: {
      for (size_t i = 0; i < st.drawing.userEllipses.size(); ++i)
        consider(SelectedEntity::Type::Ellipse, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Spline: {  // REQ-443
      for (size_t i = 0; i < st.drawing.cadSplines.size(); ++i)
        consider(SelectedEntity::Type::Spline, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Point: {
      for (size_t i = 0; i < st.drawing.cadPoints.size(); ++i)
        consider(SelectedEntity::Type::Point, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Annotation: {
      // Annotations narrow further by annotation kind: TEXT is not similar to a dimension even on
      // one layer in one colour.
      const int lix = lead.index;
      if (lix < 0 || static_cast<size_t>(lix) >= st.drawing.cadAnnotations.size())
        break;
      const CadAnnotation::Kind wantKind = st.drawing.cadAnnotations[static_cast<size_t>(lix)].kind;
      for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
        if (st.drawing.cadAnnotations[ai].kind == wantKind)
          consider(SelectedEntity::Type::Annotation, static_cast<int>(ai));
      }
      break;
    }
    case SelectedEntity::Type::Surface: {
      // REQ-068 / ADR-036 (b). Skips invisible surfaces, so SELECTSIMILAR cannot select something
      // the user cannot see — the same rule the pick funnel applies (REQ-084 (d)).
      for (size_t i = 0; i < st.drawing.cadSurfaces.size(); ++i)
        if (SurfaceVisible(st, i))
          consider(SelectedEntity::Type::Surface, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::Table: {
      for (size_t i = 0; i < st.drawing.cadTables.size(); ++i)
        consider(SelectedEntity::Type::Table, static_cast<int>(i));
      break;
    }
    case SelectedEntity::Type::BlockRef: {
      for (size_t i = 0; i < st.drawing.cadBlockRefs.size(); ++i)
        consider(SelectedEntity::Type::BlockRef, static_cast<int>(i));
      break;
    }
    default:
      break;
    }
    st.selection = std::move(next);
    EnsureAttrCounts(st);
    BumpCadGpuCache(st);
    if (log) {
      const std::string layerName = want.layer.empty() ? std::string("0") : want.layer;
      const std::string colorName = want.color.empty() ? std::string("ByLayer") : want.color;
      log->push_back("Select similar — " + std::to_string(st.selection.size()) +
                     " object(s) on layer " + layerName + ", colour " + colorName + ".");
    }
    return;
  }

  if (!st.selectedSurveyPointIndices.empty()) {
    ClearCadSelection(st);
    st.selectedSurveyPointIndices.clear();
    for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i)
      st.selectedSurveyPointIndices.push_back(static_cast<int>(i));
    for (int svi : st.selectedSurveyPointIndices) {
      if (svi >= 0 && static_cast<size_t>(svi) < st.drawing.surveyPoints.size())
        SyncSurveyPointLinkedMtextSelection(st, svi);
    }
    BumpCadGpuCache(st);
    if (log)
      log->push_back("Select similar — all " + std::to_string(st.drawing.surveyPoints.size()) + " survey point(s).");
  } else if (log)
    log->push_back("Select similar — nothing selected.");
}


void ApplySurveyPointClickSelection(AppCommandState& st, int surveyPointIndex, bool shiftModifier,
                                    std::vector<std::string>* log) {
  if (surveyPointIndex < 0 || static_cast<size_t>(surveyPointIndex) >= st.drawing.surveyPoints.size())
    return;
  auto& v = st.selectedSurveyPointIndices;
  const auto it = std::find(v.begin(), v.end(), surveyPointIndex);
  if (shiftModifier) {
    if (it != v.end()) {
      v.erase(it);
      if (log)
        log->push_back("Survey point removed from selection.");
    } else {
      v.push_back(surveyPointIndex);
      if (log)
        log->push_back("Survey point added to selection.");
    }
  } else if (it == v.end()) {
    v.push_back(surveyPointIndex);
  } else {
    v.clear();
    v.push_back(surveyPointIndex);
  }
}


namespace {

/// Depth sort key for one entity at a pick — ray \p t when orbited, closest-point Z in plan view.
double CadEntityPickDepthAtPick(const AppCommandState& st, const SelectedEntity& e, double wx, double wy,
                                const ray3d::Ray* pickRay) {
  const bool useRay = pickRay != nullptr && pickRay->valid();
  // The depth of the piece the cursor is ON, not of the object's nearest end to the eye: otherwise the
  // hidden far side of a large object counts as in front of whatever covers it. Where the cursor is on
  // several pieces at once, the one nearest the eye is the one seen.
  constexpr double kSameMiss = 1e-6;
  double nearestMiss = 1e300, nearestT = 0.0;
  const auto along = [&](const ray3d::Vec3& a, const ray3d::Vec3& b) {
    double t = 0.0;
    const double miss = ray3d::RaySegmentDistance(*pickRay, a, b, &t);
    if (miss < nearestMiss - kSameMiss || (miss <= nearestMiss + kSameMiss && t < nearestT)) {
      nearestMiss = std::min(miss, nearestMiss);
      nearestT = t;
    }
  };
  using T = SelectedEntity::Type;
  switch (e.type) {
  case T::LineSeg: {
    const size_t li = static_cast<size_t>(e.index);
    if (li >= st.drawing.lineCount())
      return 0.0;
    const CadLineRecord seg = st.drawing.line(li);
    if (useRay) {
      double t = 0.0;
      (void)ray3d::RaySegmentDistance(*pickRay, ray3d::Vec3{seg.x0, seg.y0, seg.z0},
                                      ray3d::Vec3{seg.x1, seg.y1, seg.z1}, &t);
      return t;
    }
    const double ax = seg.x0, ay = seg.y0, az = seg.z0;
    const double bx = seg.x1, by = seg.y1, bz = seg.z1;
    const double vx = bx - ax, vy = by - ay;
    const double len2 = vx * vx + vy * vy;
    if (len2 < 1e-24)
      return az;
    const double u = std::clamp(((wx - ax) * vx + (wy - ay) * vy) / len2, 0.0, 1.0);
    return az + u * (bz - az);
  }
  case T::Circle: {
    const size_t ci = static_cast<size_t>(e.index);
    if (ci >= st.drawing.circleCount())
      return 0.0;
    const CadCircleRecord cc = st.drawing.circle(ci);
    if (useRay) {
      constexpr int n = 24;
      constexpr double twopi = 6.28318530717958647692;
      const double cx = cc.cx, cy = cc.cy, cz = cc.cz, r = cc.r;
      ray3d::Vec3 prev{cx + r, cy, cz};
      for (int i = 1; i <= n; ++i) {
        const double ang = twopi * static_cast<double>(i) / static_cast<double>(n);
        const ray3d::Vec3 next{cx + r * std::cos(ang), cy + r * std::sin(ang), cz};
        along(prev, next);
        prev = next;
      }
      return nearestT;
    }
    return cc.cz;
  }
  case T::Arc: {
    if (static_cast<size_t>(e.index) >= st.drawing.userArcs.size())
      return 0.0;
    const CadArc& a = st.drawing.userArcs[static_cast<size_t>(e.index)];
    if (useRay) {
      constexpr int n = 24;
      ray3d::Vec3 prev{};
      for (int i = 0; i <= n; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(n);
        const double ang = static_cast<double>(a.startRad) + static_cast<double>(a.sweepRad) * u;
        const double x = static_cast<double>(a.cx) + static_cast<double>(a.r) * std::cos(ang);
        const double y = static_cast<double>(a.cy) + static_cast<double>(a.r) * std::sin(ang);
        const ray3d::Vec3 next{x, y, static_cast<double>(a.z)};
        if (i > 0)
          along(prev, next);
        prev = next;
      }
      return nearestT;
    }
    return static_cast<double>(a.z);
  }
  case T::Spline: {  // REQ-443: nearest point of its control polygon by elevation
    if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadSplines.size() ||
        st.drawing.cadSplines[static_cast<size_t>(e.index)].ctrl.empty())
      return 0.0;
    return st.drawing.cadSplines[static_cast<size_t>(e.index)].ctrl.front().z;
  }
  case T::Point: {
    if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadPoints.size())
      return 0.0;
    return st.drawing.cadPoints[static_cast<size_t>(e.index)].z;
  }
  case T::Ellipse: {
    if (static_cast<size_t>(e.index) >= st.drawing.userEllipses.size())
      return 0.0;
    const CadEllipse& el = st.drawing.userEllipses[static_cast<size_t>(e.index)];
    return static_cast<double>(el.z);
  }
  case T::Polyline: {
    if (static_cast<size_t>(e.index) + 1 >= st.drawing.userPolylineOffsets.size())
      return 0.0;
    const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(e.index)];
    const int v1 = st.drawing.userPolylineOffsets[(static_cast<size_t>(e.index)+ 1)];
    double bestDepth = -1e300;
    for (int vi = v0; vi + 1 < v1; ++vi) {
      const size_t A = static_cast<size_t>(vi), B = (static_cast<size_t>(vi)+ 1);
      if (B >= st.drawing.vertexCount())
        break;
      if (useRay) {
        along(ray3d::Vec3{st.drawing.vertex(A).x, st.drawing.vertex(A).y, st.drawing.vertex(A).z},
              ray3d::Vec3{st.drawing.vertex(B).x, st.drawing.vertex(B).y, st.drawing.vertex(B).z});
      } else {
        const double az = st.drawing.vertex(A).z, bz = st.drawing.vertex(B).z;
        bestDepth = std::max(bestDepth, std::max(az, bz));
      }
    }
    return useRay ? nearestT : bestDepth;
  }
  case T::FeatureLine: {
    std::vector<ray3d::Vec3> path;
    SampleFeatureLinePath(st.drawing, static_cast<size_t>(e.index), path);
    if (path.size() < 2) return 0.0;
    double bestDepth = -1e300;
    for (size_t i = 1; i < path.size(); ++i) {
      const auto& a = path[i - 1];
      const auto& b = path[i];
      if (useRay) {
        along(a, b);
      } else {
        bestDepth = std::max(bestDepth, std::max(a.z, b.z));
      }
    }
    return useRay ? nearestT : bestDepth;
  }
  case T::Solid: {
    if (static_cast<size_t>(e.index) >= st.drawing.cadSolids.size())
      return 0.0;
    const CadSolidPtr& sp = st.drawing.cadSolids[static_cast<size_t>(e.index)];
    double bestDepth = -1e300;
    for (const brep::Edge& ed : sp->edges) {
      const int steps = ed.kind == brep::CurveKind::Arc ? 12 : 1;
      ray3d::Vec3 prev = brep::EdgePointAt(*sp, ed, 0.0);
      for (int i = 1; i <= steps; ++i) {
        const ray3d::Vec3 next = brep::EdgePointAt(*sp, ed, static_cast<double>(i) / steps);
        if (useRay) {
          along(prev, next);
        } else {
          bestDepth = std::max(bestDepth, std::max(prev.z, next.z));
        }
        prev = next;
      }
    }
    return useRay ? nearestT : bestDepth;
  }
  case T::Surface:
  case T::BlockRef:
  case T::Table:
  case T::Annotation:
  case T::FilledRegion:
  case T::PdfUnderlay:
  case T::Mesh:
  case T::PipeRun:
  case T::PointCloud:
    return static_cast<double>(e.index);
  case T::SectionPlane:
    // REQ-343 amended / ADR-059 (i), issue #479. Unreachable: nothing in this file ever builds a
    // CadPickCandidate with type SectionPlane — the plane is a type TAG only, picked and selected
    // through its own dedicated path (SubmitSectionPlaneClick / sectionPlaneSelected), never through
    // the normal PICK -> st.selection route this depth-sort key serves. Stated explicitly to keep
    // this switch -Wswitch-clean rather than leave it a silent fallthrough.
    return 0.0;
  }
  return 0.0;
}

} // namespace

bool PickCadEntityByDepth(const std::vector<CadPickCandidate>& candidates, SelectedEntity* out,
                          const ray3d::Ray* pickRay) {
  if (candidates.empty() || !out)
    return false;
  const bool useRay = pickRay != nullptr && pickRay->valid();
  const CadPickCandidate* best = &candidates.front();
  for (const CadPickCandidate& c : candidates) {
    if (useRay) {
      if (c.depthKey < best->depthKey - 1e-9)
        best = &c;
    } else if (c.depthKey > best->depthKey + 1e-9) {
      best = &c;
    }
  }
  *out = best->entity;
  return true;
}

bool PickClosestCadEntity(const AppCommandState& st, double wx, double wy, double tolWorld, SelectedEntity* out,
                          double* outDistSq, const ray3d::Ray* pickRay,
                          std::vector<CadPickCandidate>* allCandidates) {
  // \p outDistSq is optional: a caller that wants only the entity passes null. Rejecting null
  // here is what made every `UCS Object` pick answer "no object found at that point" - the
  // option could not succeed anywhere, at any zoom, on any drawing, under a green suite.
  double unusedDistSq = 0.0;
  if (!out)
    return false;
  if (!outDistSq)
    outDistSq = &unusedDistSq;
  const double tol2 = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);

  // Distance metric (REQ-058). With no ray this is the historical plan-view XY distance, unchanged
  // and bit-identical. With a ray — an orbited camera — it is the true 3D distance from the
  // cursor's ray to the geometry, which is the only way to pick something that is elevated: the
  // ray crosses the work plane at one XY and the elevated entity at another, so an XY test would
  // measure against the wrong point entirely.
  //
  // Only the METRIC changes here. Entity enumeration, strides and indexing are shared by both
  // paths, so the orbited path cannot drift out of step with the plan path.
  const bool useRay = pickRay != nullptr && pickRay->valid();
  auto d2Point = [&](double px, double py, double pz) -> double {
    if (!useRay) {
      const double dx = wx - px, dy = wy - py;
      return dx * dx + dy * dy;
    }
    const double d = ray3d::RayPointDistance(*pickRay, ray3d::Vec3{px, py, pz});
    return d * d;
  };
  auto d2Segment = [&](double ax, double ay, double az, double bx, double by, double bz) -> double {
    if (!useRay)
      return PickDistSqPointSegmentD(wx, wy, ax, ay, bx, by);
    const double d = ray3d::RaySegmentDistance(*pickRay, ray3d::Vec3{ax, ay, az}, ray3d::Vec3{bx, by, bz});
    return d * d;
  };
  bool any = false;
  double best = 0.0;
  SelectedEntity bestE{};
  auto consider = [&](const SelectedEntity& e, double d2) {
    if (d2 > tol2)
      return;
    // REQ-084 (d): an isolated-out entity is invisible, so it must not answer a click either.
    // Gated at this single funnel — every entity type this function enumerates passes through it,
    // so there is no per-type gate to forget.
    if (CadSelectedEntityHidden(st, e))
      return;
    // Nor does one on a layer that is off or frozen. A block is left alone: its contents
    // can sit on other layers that are still showing.
    if (e.type != SelectedEntity::Type::BlockRef && EntityLayerInvisible(st, e))
      return;
    if (allCandidates)
      allCandidates->push_back({e, d2, 0.0});
    if (!any || d2 < best - 1e-12) {
      any = true;
      best = d2;
      bestE = e;
    }
  };

  // Every Document kind is measured by its per-kind hit distance (ADR-0011, issue #1700 phase 5b):
  // in plan from the cursor point, orbited from the cursor ray. Solids are gated one level earlier
  // by `SolidVisible`, which carries the layer rule the renderer applies to them. Annotations,
  // hatches and meshes are picked by their own tests, pipe runs by their solid under the cursor.
  //
  // The kinds are visited in the order this function always used, other systems' kinds in between:
  // `consider` keeps the first of two equally near objects, so the order decides a tie.
  namespace doc = GoSurvey::Document;
  doc::EntityHitProbe probe;
  probe.wx = wx;
  probe.wy = wy;
  probe.ray = useRay ? pickRay : nullptr;
  probe.tolWorld = tolWorld;
  const doc::EntityBoundsContext hitCtx = CadEntityBoundsContext(st);
  const auto pickKinds = [&](std::initializer_list<EntityKind> kinds) {
    for (EntityKind kind : kinds) {
      const size_t n = doc::EntityCountForKind(st.drawing, kind);
      for (size_t i = 0; i < n; ++i) {
        if (kind == EntityKind::Solid && !SolidVisible(st, i))
          continue;
        SelectedEntity e{};
        e.type = SelectionTypeForEntityKind(kind);
        e.index = static_cast<int>(i);
        consider(e, doc::EntityHitDistSq(st.drawing, EntityRef{kind, static_cast<int>(i)}, probe, hitCtx));
      }
    }
  };
  pickKinds({EntityKind::Line, EntityKind::Circle, EntityKind::Arc, EntityKind::Ellipse, EntityKind::Spline});
  // REQ-480: an alignment is measured against the chords of its display sampling, the metric the spline uses.
  for (size_t ai = 0; ai < st.drawing.alignments.size(); ++ai) {
    if (st.drawing.alignments[ai].Empty())
      continue;
    const std::vector<alignment::Point2> ap = st.drawing.alignments[ai].SampleForDisplay(0.01);
    if (ap.size() < 2)
      continue;
    SelectedEntity e{};
    e.type = SelectedEntity::Type::Alignment;
    e.index = static_cast<int>(ai);
    double bestD2 = 1e300;
    for (size_t i = 1; i < ap.size(); ++i)
      bestD2 = std::min(bestD2, d2Segment(ap[i - 1].x, ap[i - 1].y, 0.0, ap[i].x, ap[i].y, 0.0));
    consider(e, bestD2);
  }
  pickKinds({EntityKind::Point, EntityKind::Polyline});

  // Feature lines (REQ-087) — identical segment walk, through the same `consider` funnel, which is
  // what makes a feature line compete with every other entity on distance rather than being picked
  // by a separate rule. ADR-034 relies on this being the single funnel; so does this.
  {
    const int nFl =
        static_cast<int>(st.drawing.featureLineOffsets.size() > 0 ? st.drawing.featureLineOffsets.size() - 1 : 0);
    std::vector<ray3d::Vec3> path;
    for (int fi = 0; fi < nFl; ++fi) {
      SelectedEntity e{};
      e.type = SelectedEntity::Type::FeatureLine;
      e.index = fi;
      double bestD2 = 1e300;
      SampleFeatureLinePath(st.drawing, static_cast<size_t>(fi), path);
      for (size_t i = 1; i < path.size(); ++i) {
        const auto& a = path[i - 1];
        const auto& b = path[i];
        bestD2 = std::min(bestD2, d2Segment(a.x, a.y, a.z, b.x, b.y, b.z));
      }
      consider(e, bestD2);
    }
  }

  // TIN surfaces (REQ-068 / ADR-036 (b)) — a click anywhere near a triangle edge selects the WHOLE
  // surface, so this competes on distance through the same `consider` funnel as everything above.
  //
  // **Layer and isolation are filtered here, not in `consider`.** Every other kind reaches
  // `consider` and is gated there by `CadSelectedEntityHidden`; a surface is gated one level earlier
  // by `SurfaceVisible`, because that predicate also carries the layer rule the renderer applies to
  // surfaces (REQ-068) and which `consider` does not know about. Filtering the whole surface once is
  // also what keeps a hidden 200k-triangle surface from costing a full walk per frame.
  //
  // **The per-triangle plan-AABB reject is load-bearing, not a micro-optimisation.** Hover runs this
  // every frame, and REQ-100's surface profile is ~200k triangles = 600k edges. Four compares that
  // discard a triangle before three distance computations is the difference between a pick that fits
  // the frame budget and one that does not. Under a ray (an orbited camera) the plan AABB does not
  // bound the ray, so the reject is skipped rather than made approximately correct — a pick that
  // silently misses is worse than a slow one.
  for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    if (!SurfaceVisible(st, si))
      continue;
    const CadTin& t = *st.drawing.cadSurfaces[si].tin;
    const std::vector<double>& V = t.vertsXyz;
    SelectedEntity e{};
    e.type = SelectedEntity::Type::Surface;
    e.index = static_cast<int>(si);
    double bestD2 = 1e300;
    for (size_t i = 0; i + 2 < t.indices.size(); i += 3) {
      const size_t a = static_cast<size_t>(t.indices[i]) * 3;
      const size_t b = static_cast<size_t>(t.indices[i + 1]) * 3;
      const size_t c = static_cast<size_t>(t.indices[i + 2]) * 3;
      if (a + 2 >= V.size() || b + 2 >= V.size() || c + 2 >= V.size())
        break;
      if (!useRay) {
        const double lo_x = std::min(std::min(V[a], V[b]), V[c]);
        const double hi_x = std::max(std::max(V[a], V[b]), V[c]);
        const double lo_y = std::min(std::min(V[a + 1], V[b + 1]), V[c + 1]);
        const double hi_y = std::max(std::max(V[a + 1], V[b + 1]), V[c + 1]);
        if (wx < lo_x - tolWorld || wx > hi_x + tolWorld || wy < lo_y - tolWorld || wy > hi_y + tolWorld)
          continue;
      }
      bestD2 = std::min(bestD2, d2Segment(V[a], V[a + 1], V[a + 2], V[b], V[b + 1], V[b + 2]));
      bestD2 = std::min(bestD2, d2Segment(V[b], V[b + 1], V[b + 2], V[c], V[c + 1], V[c + 2]));
      bestD2 = std::min(bestD2, d2Segment(V[c], V[c + 1], V[c + 2], V[a], V[a + 1], V[a + 2]));
    }
    consider(e, bestD2);
  }

  pickKinds({EntityKind::Solid});

  // Point clouds (REQ-171 part 14) — walk the bounded PREVIEW sample only (`pc->pointsXyz`, capped
  // at `pointcloudcmd::kPreviewCap`), never the full out-of-core `.gscloud` cache. Hover runs this every
  // frame; a disk read per hover frame is exactly what the LOD renderer's reselect hysteresis
  // (TASK-270 §10h/10j) was built to avoid, so picking must not reintroduce it. Same precedent as
  // the extents/zoom-extents walks, which also only look at resident points.
  for (size_t pci = 0; pci < st.drawing.cadPointClouds.size(); ++pci) {
    if (!PointCloudVisible(st, pci))
      continue;
    const std::shared_ptr<const CadPointCloud>& pc = st.drawing.cadPointClouds[pci];
    if (!pc)
      continue;
    const std::vector<double>& P = pc->pointsXyz;
    if (P.size() < 3)
      continue;
    if (!useRay) {
      double lo_x = P[0], hi_x = P[0], lo_y = P[1], hi_y = P[1];
      for (size_t i = 0; i + 2 < P.size(); i += 3) {
        lo_x = std::min(lo_x, static_cast<double>(P[i]));
        hi_x = std::max(hi_x, static_cast<double>(P[i]));
        lo_y = std::min(lo_y, static_cast<double>(P[i + 1]));
        hi_y = std::max(hi_y, static_cast<double>(P[i + 1]));
      }
      if (wx < lo_x - tolWorld || wx > hi_x + tolWorld || wy < lo_y - tolWorld || wy > hi_y + tolWorld)
        continue;
    }
    SelectedEntity e{};
    e.type = SelectedEntity::Type::PointCloud;
    e.index = static_cast<int>(pci);
    double bestD2 = 1e300;
    for (size_t i = 0; i + 2 < P.size(); i += 3)
      bestD2 = std::min(bestD2, d2Point(P[i], P[i + 1], P[i + 2]));
    consider(e, bestD2);
  }

  pickKinds({EntityKind::Table, EntityKind::PositionMarker, EntityKind::Multileader, EntityKind::BlockRef});

  if (!any)
    return false;
  if (allCandidates) {
    for (CadPickCandidate& c : *allCandidates)
      c.depthKey = CadEntityPickDepthAtPick(st, c.entity, wx, wy, pickRay);
  }
  *out = bestE;
  *outDistSq = best;
  return true;
}

bool CadFilledRegionContainsPoint(const CadFilledRegion& fr, double x, double y) {
  return hatchgeom::ContainsPoint(fr, x, y);
}

int PickFilledRegionAt(const AppCommandState& st, double wxIn, double wyIn, const ray3d::Ray* ray) {
  int best = -1;
  double bestArea = 0.0;
  for (size_t i = 0; i < st.drawing.cadFilledRegions.size(); ++i) {
    // REQ-084 (d): an isolated-out fill is invisible and must not answer a click.
    if (!st.hiddenEntityIds.empty() && i < st.drawing.cadFilledRegionAttrs.size() &&
        CadEntityIdHidden(&st.hiddenEntityIds, st.drawing.cadFilledRegionAttrs[i].id))
      continue;
    double wx = wxIn;
    double wy = wyIn;
    if (ray) {
      // Orbited (issue #564 §2): where the ray meets this region's own plane.
      const auto& v = st.drawing.cadFilledRegions[i].vertsXyz;
      double fx = 0.0, fy = 0.0;
      if (v.size() < 3 || !RayAtElevation(*ray, static_cast<double>(v[2]), &fx, &fy))
        continue;
      wx = fx;
      wy = fy;
    }
    if (!hatchgeom::ContainsPoint(st.drawing.cadFilledRegions[i], wx, wy))
      continue;
    const double area = hatchgeom::OuterAreaAbs(st.drawing.cadFilledRegions[i]);
    if (best < 0 || area < bestArea) {
      best = static_cast<int>(i);
      bestArea = area;
    }
  }
  return best;
}


static int PickPdfUnderlayAt(const AppCommandState& st, double localX, double localY) {
  for (int pi = static_cast<int>(st.drawing.pdfAttachments.size()) - 1; pi >= 0; --pi) {
    const PdfAttachment& att = st.drawing.pdfAttachments[static_cast<std::size_t>(pi)];
    if (att.pageWidthPts <= 0.0 || att.pageHeightPts <= 0.0)
      continue;
    double px = 0.0, py = 0.0;
    PdfWorldToPage(att, localX, localY, &px, &py);
    if (px >= 0.0 && py >= 0.0 && px <= att.pageWidthPts && py <= att.pageHeightPts)
      return pi;
  }
  return -1;
}

ViewportPickResult ResolveViewportPick(const AppCommandState& st, const ViewportPickRequest& rq) {
  ViewportPickResult r;
  const ray3d::Vec3 eo = rq.eyeRay.origin;
  const ray3d::Vec3 ed = rq.eyeRay.dir;
  const double edLen2 = ray3d::Dot(ed, ed);
  const double edLen = std::sqrt(edLen2);

  // 1. The solid under the eye ray, and how far along it (issue #564 §2). Solids yield to a survey
  //    point, as they always have.
  bool haveSolid = false;
  SelectedEntity solidE{};
  double tSolid = 0.0;
  double solidMiss = 0.0;  // how far the cursor is from the solid's edge or vertex (0 on a face)

  if (rq.modelSpace && rq.eyeRayValid && edLen > 1e-12 && !rq.surveyPointUnderCursor &&
      (!st.drawing.cadSolids.empty() || !st.pipeRunWorldSolids.empty())) {
    // The tolerance linework gets, so the hover and a click's tight pass answer with the face under the
    // cursor. A wider one let another solid's edge, well off the cursor but nearer the eye, take the pick.
    haveSolid = PickClosestSolidEntity(st, rq.eyeRay, rq.lineTol, &solidE, &tSolid, &solidMiss, rq.skipSolids);
  }
  // Only a DRAWN surface hides what is behind it: in 2D Wireframe a solid is see-through (Q1).
  const bool wireframe = EffectiveVisualStyle(st) == VisualStyle::Wireframe2D;
  const bool opaque = haveSolid && !wireframe;
  // "On the surface" counts as in front: a line drawn on a face, or the face's own edge, must still
  // win over the face. The pick tolerance is that allowance, converted to ray-parameter units.
  const double depthTolT = haveSolid ? rq.lineTol / edLen : 0.0;
  const auto tAtZ = [&](double z, double* t) {
    if (std::fabs(ed.z) < 1e-12)
      return false;
    *t = (z - eo.z) / ed.z;
    return true;
  };
  const auto hiddenAtT = [&](double t) { return opaque && t > tSolid + depthTolT; };
  const auto hiddenAtZ = [&](double z) {
    double t = 0.0;
    return opaque && tAtZ(z, &t) && hiddenAtT(t);
  };
  // A linework candidate's depth on the eye ray. Orbited, its depthKey IS the parameter on this same
  // ray (the caller passes one ray as both); in plan it is the entity's Z at the closest point.
  const auto candT = [&](const CadPickCandidate& c, double* t) {
    if (rq.orbitRay) {
      *t = c.depthKey;
      return true;
    }
    return tAtZ(c.depthKey, t);
  };

  // 2. Tables, then text — their long-standing precedence over linework, unless an opaque solid is
  //    in front of them. Tables carry no elevation of their own and are drawn at Z = 0.
  if (rq.modelSpace) {
    const int tbl = PickCadTableAt(rq.rawX, rq.rawY, st, rq.orthoHalfH,
                                   rq.viewportHeightPx);
    if (tbl >= 0 && !hiddenAtZ(0.0)) {
      r.family = ViewportPickFamily::Table;
      r.entity.type = SelectedEntity::Type::Table;
      r.entity.index = tbl;
      return r;
    }
    const int ann = PickCadAnnotationAt(rq.rawX, rq.rawY, st,
                                        rq.orthoHalfH, rq.viewportHeightPx, rq.orbitRay);
    bool annHiddenByReplay = false;
    if (ann >= 0 && st.fieldReplay.active) {
      const int spOwnerId = st.drawing.cadAnnotations[static_cast<size_t>(ann)].surveyPointLabelForId;
      if (spOwnerId > 0 && st.fieldReplay.visiblePointIds.find(spOwnerId) == st.fieldReplay.visiblePointIds.end()) {
        annHiddenByReplay = true;
      }
    }
    if (ann >= 0 && !annHiddenByReplay && !hiddenAtZ(static_cast<double>(st.drawing.cadAnnotations[static_cast<size_t>(ann)].insZ))) {
      r.family = ViewportPickFamily::Annotation;
      r.entity.type = SelectedEntity::Type::Annotation;
      r.entity.index = ann;
      return r;
    }
  }

  // 3. Survey points and linework. Both test against drawn geometry within rq.lineTol; when both
  //    answer, the closer hit to the cursor wins (ties favor the survey point).
  int spHit = -1;
  double spDistSq = std::numeric_limits<double>::infinity();
  std::vector<int> spCands;
  if (rq.modelSpace && !st.drawing.surveyPoints.empty()) {
    std::vector<int> rawSpCands;
    std::vector<double> distances;
    (void)PickClosestSurveyPoint(st, rq.rawX, rq.rawY, rq.lineTol, rq.orbitRay, rq.orthoHalfH,
                                 nullptr, &rawSpCands, &distances);
    for (std::size_t i = 0; i < rawSpCands.size(); ++i) {
      const int idx = rawSpCands[i];
      const SurveyPoint& candPt = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
      if (st.fieldReplay.active) {
        const bool inVisible = st.fieldReplay.visiblePointIds.find(candPt.id) != st.fieldReplay.visiblePointIds.end();
        const bool inGhost = st.fieldReplay.ghostFutureShots &&
                             st.fieldReplay.filteredAllPointIds.find(candPt.id) != st.fieldReplay.filteredAllPointIds.end();
        if (!inVisible && !inGhost) continue;
      }
      if (hiddenAtZ(candPt.elevation)) continue;
      if (spCands.empty()) {
        spHit = idx;
        spDistSq = distances[i];
      }
      spCands.push_back(idx);
    }
  }

  if (rq.modelSpace && rq.viewportWidthPx > 0 && rq.viewportHeightPx > 0) {
    const Camera camera = CadViewCamera(st);
    const double worldPerPixel = 2.0 * rq.orthoHalfH / rq.viewportHeightPx;
    const double tolerance = rq.lineTol / worldPerPixel;
    for (size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i) {
      const auto& source = st.drawing.cadAnnotations[i];
      if (!source.surveyLabelHasUserOffset || source.surveyPointLabelForId < 0) continue;
      const int index = SurveyPointIndexForId(st, source.surveyPointLabelForId);
      if (index < 0) continue;
      const auto& point = st.drawing.surveyPoints[static_cast<size_t>(index)];
      if (!SurveyLeaderLabelVisible(st, point, static_cast<int>(i), !rq.orbitRay) || hiddenAtZ(point.elevation)) continue;
      const auto label = CadAnnotationAsDrawn(source, nullptr, st.drawing.modelUnitsPerPlottedInch,
          &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
      const double mup = AnnotativeModelUnitsPerPlottedInch(label, nullptr, st.drawing.modelUnitsPerPlottedInch,
          &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
      const auto leader = BuildSurveyLabelLeader(st, point, label, mup, &camera, rq.viewportWidthPx, rq.viewportHeightPx);
      if (!leader) continue;
      const auto distance = [&](const auto& a, const auto& b) {
        return PointToSegmentDistSq2D(rq.screenX, rq.screenY, a.x, a.y, b.x, b.y);
      };
      const double d = std::min({distance(leader->label, leader->elbow), distance(leader->elbow, leader->tip),
          distance(leader->tip, leader->arrowLeft), distance(leader->tip, leader->arrowRight),
          distance(leader->arrowLeft, leader->arrowRight)});
      if (d > tolerance * tolerance) continue;
      spCands.erase(std::remove(spCands.begin(), spCands.end(), index), spCands.end());
      if (d * worldPerPixel * worldPerPixel < spDistSq || index == spHit) {
        spHit = index;
        spDistSq = std::min(spDistSq, d * worldPerPixel * worldPerPixel);
        spCands.insert(spCands.begin(), index);
      } else {
        spCands.push_back(index);
      }
    }
  }

  SelectedEntity hit{};
  double d2 = 0.0;
  std::vector<CadPickCandidate> cands;
  bool lineWinner = false;
  double lineBestDistSq = std::numeric_limits<double>::infinity();
  std::vector<CadPickCandidate> lineVisible;
  if (PickClosestCadEntity(st, rq.rawX, rq.rawY, rq.lineTol, &hit, &d2, rq.orbitRay, &cands)) {
    // Drop what an opaque solid's surface hides (none without a solid, or in 2D Wireframe), and the
    // solids this pick skips: they are candidates here by their edges too.
    const auto skipped = [&](const SelectedEntity& e) {
      return e.type == SelectedEntity::Type::Solid && PickSkipsSolid(rq.skipSolids, e.index);
    };
    std::vector<CadPickCandidate> visible;
    for (const CadPickCandidate& c : cands) {
      double t = 0.0;
      if (!skipped(c.entity) && (!candT(c, &t) || !hiddenAtT(t)))
        visible.push_back(c);
    }
    // No candidate list to judge by: keep PickClosestCadEntity's answer, unless this pick skips it.
    bool lineOk = cands.empty() && !skipped(hit);
    double tLine = -std::numeric_limits<double>::infinity();
    lineBestDistSq = static_cast<double>(d2);
    if (!visible.empty()) {
      // In 2D Wireframe nothing hides anything, so the candidate nearest the cursor wins and depth
      // only breaks a tie (issue #1796); where faces are drawn, the one nearest the eye.
      const auto nearer = [&](const CadPickCandidate& a, const CadPickCandidate& b) {
        if (wireframe && std::fabs(std::sqrt(a.distSq) - std::sqrt(b.distSq)) > kPickDistanceTie)
          return a.distSq < b.distSq;
        const double da = rq.orbitRay ? a.depthKey : -a.depthKey;  // smaller = nearer the eye
        const double db = rq.orbitRay ? b.depthKey : -b.depthKey;
        if (da < db - 1e-9)
          return true;
        if (db < da - 1e-9)
          return false;
        return a.distSq < b.distSq;
      };
      auto it = visible.begin();
      for (auto k = visible.begin(); k != visible.end(); ++k)
        if (nearer(*k, *it))
          it = k;
      hit = it->entity;
      lineBestDistSq = static_cast<double>(it->distSq);
      lineOk = true;
      double t = 0.0;
      if (candT(*it, &t))
        tLine = t;
    }
    // Against the solid: where faces are drawn, the nearer one along the ray; in 2D Wireframe, where
    // nothing hides anything, the one nearer the cursor (issue #1796). Depth there let a solid's far
    // edge, seen behind a circle on screen, take every click aimed at the circle. A tie in cursor
    // distance falls back to depth, with the same on-the-surface allowance as the opaque rule.
    const double lineMiss = std::sqrt(lineBestDistSq);
    const bool inFront = tLine <= tSolid + depthTolT;
    const bool beatsSolid =
        !haveSolid || (opaque ? inFront
                              : lineMiss < solidMiss - kPickDistanceTie ||
                                    (lineMiss <= solidMiss + kPickDistanceTie && inFront));
    if (lineOk && beatsSolid) {
      lineWinner = true;
      lineVisible = std::move(visible);
    }
  }

  if (spHit >= 0 && (!lineWinner || spDistSq <= lineBestDistSq + 1e-12)) {
    r.family = ViewportPickFamily::SurveyPoint;
    r.surveyPointIndex = spHit;
    r.surveyPointCandidates = std::move(spCands);
    return r;
  }
  if (lineWinner) {
    r.family = ViewportPickFamily::Linework;
    r.entity = hit;
    r.candidates = std::move(lineVisible);
    return r;
  }

  // 4. The solid.
  if (haveSolid) {
    r.family = ViewportPickFamily::Solid;
    r.entity = solidE;
    return r;
  }

  // 5. PDF underlays (behind linework; only when nothing closer was hit).
  if (rq.modelSpace) {
    const int pdf = PickPdfUnderlayAt(st, rq.rawX, rq.rawY);
    if (pdf >= 0 && !hiddenAtZ(0.0)) {
      r.family = ViewportPickFamily::PdfUnderlay;
      r.entity.type = SelectedEntity::Type::PdfUnderlay;
      r.entity.index = pdf;
      return r;
    }
  }

  // 6. Filled regions, lowest (REQ-042).
  const int fr = PickFilledRegionAt(st, rq.rawX, rq.rawY, rq.orbitRay);
  if (fr >= 0) {
    r.family = ViewportPickFamily::FilledRegion;
    r.entity.type = SelectedEntity::Type::FilledRegion;
    r.entity.index = fr;
  }
  return r;
}

ViewportPickResult ResolveViewportClickPick(const AppCommandState& st, const ViewportPickRequest& rq,
                                            double hoverLineTol) {
  ViewportPickRequest tight = rq;
  tight.lineTol = hoverLineTol;
  ViewportPickResult near = ResolveViewportPick(st, tight);
  ViewportPickResult wide = ResolveViewportPick(st, rq);
  if (near.family == ViewportPickFamily::None)
    return wide;
  if (near.family == ViewportPickFamily::Linework && wide.family == ViewportPickFamily::Linework)
    near.candidates = std::move(wide.candidates);
  if (near.family == ViewportPickFamily::SurveyPoint && wide.family == ViewportPickFamily::SurveyPoint)
    near.surveyPointCandidates = std::move(wide.surveyPointCandidates);
  return near;
}


void BeginSelectionBoxCorner(AppCommandState& st, double wx, double wy, double anchorScreenX,
                             double anchorScreenY) {
  AbortMtextGripInteraction(st);
  ClearDimGripInteraction(st);
  st.selBoxAnchorX = wx;
  st.selBoxAnchorY = wy;
  // The corner's ELEVATION, taken from the cursor's published work-plane Z rather than threaded
  // through all five call sites — the same seam `resolvedPointZ` uses, and for the same reason: a
  // parameter added to five signatures is a parameter one of them eventually forgets to pass.
  //
  // Zero here is what put the fence on the wrong pixels under a tilted UCS: a fence is projected to
  // screen when the view is orbited, and a projection needs all three coordinates.
  st.selBoxAnchorZ = st.uiCursorWorldZ;
  st.selBoxAnchorScreenX = anchorScreenX;
  st.selBoxAnchorScreenY = anchorScreenY;
  st.selBoxLasso.clear();
  st.selBoxWaitingSecond = true;
}

void UpdateSelectionBoxPreview(AppCommandState& st, double wx, double wy, bool windowMode, const Camera* cam,
                               double vpW, double vpH) {
  if (!st.selBoxWaitingSecond) {
    st.selBoxPreview.clear();
    st.selBoxPreviewKeyValid = false;
    return;
  }
  const std::array<double, 12> key = {st.selBoxAnchorX,
                                      st.selBoxAnchorY,
                                      st.selBoxAnchorZ,
                                      wx,
                                      wy,
                                      st.uiCursorWorldZ,
                                      windowMode ? 1.0 : 0.0,
                                      st.viewportPanX + st.viewportPanY,
                                      st.viewportZoom,
                                      static_cast<double>(st.cadGpuRevision),
                                      static_cast<double>(st.hiddenEntityIds.size()),
                                      static_cast<double>(st.selBoxLasso.size())};
  if (st.selBoxPreviewKeyValid && key == st.selBoxPreviewKey)
    return;
  st.selBoxPreviewKey = key;
  st.selBoxPreviewKeyValid = true;

  // ComputeSelectionFromRect merges into st.selection / selectedSurveyPointIndices, so run it on an
  // empty pair and put the real ones back — the preview must never change the selection.
  std::vector<SelectedEntity> savedSel;
  savedSel.swap(st.selection);
  std::vector<int> savedSurvey;
  savedSurvey.swap(st.selectedSurveyPointIndices);
  ComputeSelectionFromRect(st, st.selBoxAnchorX, st.selBoxAnchorY, st.selBoxAnchorZ, wx, wy, st.uiCursorWorldZ,
                           /*subtract=*/false, windowMode, /*includeSurveyPoints=*/true, cam, vpW, vpH, &st.selBoxLasso);
  for (int index : st.selectedSurveyPointIndices) SyncSurveyPointLinkedMtextSelection(st, index);
  st.selBoxPreview.swap(st.selection);
  st.selection.swap(savedSel);
  st.selectedSurveyPointIndices.swap(savedSurvey);
}


static void ToggleAccumulateSelectedEntity(AppCommandState& st, const SelectedEntity& hit, bool shift) {
  auto it = std::find_if(st.selection.begin(), st.selection.end(), [&](const SelectedEntity& entity) {
    return entity.type == hit.type && entity.index == hit.index;
  });
  if (shift) {
    if (it != st.selection.end())
      st.selection.erase(it);
  } else if (it == st.selection.end()) {
    st.selection.push_back(hit);
  }
  EnsureAttrCounts(st);
}

bool SubmitViewportSelectionAccumulateClick(AppCommandState& st, double rawLocalX, double rawLocalY,
                                            double anchorScreenX, double anchorScreenY, bool shiftModifier,
                                            bool ctrlModifier, const ray3d::Ray* pickRay,
                                            double viewportWidthPx, double viewportHeightPx, float orthoHalfH,
                                            std::vector<std::string>& log, bool beginBoxOnMiss) {
  using K = AppCommandState::Kind;
  const bool modelSpace = st.activeSpaceIndex == kModelSpaceIndex || InFloatingModelSpace(st);
  const auto* gizmoSess = st.sessionAs<stepengine::GizmoCmdSession>();
  const bool gizmoMoveSubObject =
      gizmoSess && st.active == K::Move3d && gizmoSess->phase == stepengine::GizmoCmdPhase::SelectObjects;
  const bool pressPullSelectTarget =
      st.sessionAs<stepengine::PressPullSession>() &&
      st.sessionAs<stepengine::PressPullSession>()->phase == stepengine::PressPullPhase::SelectTarget;
  if (modelSpace && ctrlModifier && (pressPullSelectTarget || gizmoMoveSubObject)) {
    AbortMtextGripInteraction(st);
    ClearDimGripInteraction(st);
    solidpick::Tolerance subTol;
    subTol.vertex = static_cast<double>(CadOffsetEntityPickTolWorld(st));
    subTol.edge = subTol.vertex;
    const Camera cam = CadViewCamera(st);
    const ray3d::Ray subRay = pickRay ? *pickRay
                                      : cam.ScreenRay(anchorScreenX, anchorScreenY, viewportWidthPx,
                                                      viewportHeightPx);
    SubmitSubObjectPick(st, subRay, subTol, shiftModifier, log);
    BumpCadGpuCache(st);
    return true;
  }

  const bool solidClickable = modelSpace && (!st.drawing.cadSolids.empty() || !st.pipeRunWorldSolids.empty());
  ViewportPickRequest rq;
  rq.rawX = rawLocalX;
  rq.rawY = rawLocalY;
  rq.orbitRay = CadViewIsPlan(st) ? nullptr : pickRay;
  rq.eyeRayValid = solidClickable;
  if (solidClickable) {
    if (pickRay)
      rq.eyeRay = *pickRay;
    else {
      const Camera cam = CadViewCamera(st);
      rq.eyeRay = cam.ScreenRay(anchorScreenX, anchorScreenY, viewportWidthPx, viewportHeightPx);
    }
  }
  rq.lineTol = CadOffsetEntityPickTolWorld(st);
  rq.orthoHalfH = orthoHalfH;
  rq.viewportHeightPx = viewportHeightPx;
  rq.viewportWidthPx = viewportWidthPx;
  rq.screenX = anchorScreenX;
  rq.screenY = anchorScreenY;
  rq.modelSpace = modelSpace;
  rq.skipSolids = BooleanPickSkippedSolids(st);
  const ViewportPickResult accPick = ResolveViewportClickPick(st, rq, CadHoverEntityPickTolWorld(st));

  bool handled = false;
  const auto toggleHit = [&](const SelectedEntity& entity) {
    ToggleAccumulateSelectedEntity(st, entity, shiftModifier);
    handled = true;
  };
  if (accPick.family == ViewportPickFamily::SurveyPoint && accPick.surveyPointIndex >= 0) {
    auto& sv = st.selectedSurveyPointIndices;
    const auto it = std::find(sv.begin(), sv.end(), accPick.surveyPointIndex);
    if (shiftModifier) {
      if (it != sv.end()) {
        sv.erase(it);
        const int labelIx = FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints[static_cast<std::size_t>(accPick.surveyPointIndex)]);
        if (labelIx >= 0) {
          st.selection.erase(std::remove_if(st.selection.begin(), st.selection.end(),
                                            [labelIx](const SelectedEntity& e) {
                                              return e.type == SelectedEntity::Type::Annotation && e.index == labelIx;
                                            }),
                             st.selection.end());
        }
      }
    } else if (it == sv.end()) {
      sv.push_back(accPick.surveyPointIndex);
      SyncSurveyPointLinkedMtextSelection(st, accPick.surveyPointIndex);
    }
    handled = true;
  } else if (accPick.family == ViewportPickFamily::Table && accPick.entity.index >= 0)
    toggleHit(accPick.entity);
  else if (accPick.family == ViewportPickFamily::Annotation && accPick.entity.index >= 0)
    toggleHit(accPick.entity);
  else if (accPick.family == ViewportPickFamily::Linework)
    toggleHit(accPick.entity);
  else if (accPick.family == ViewportPickFamily::Solid)
    toggleHit(accPick.entity);
  else if (accPick.family == ViewportPickFamily::FilledRegion && accPick.entity.index >= 0)
    toggleHit(accPick.entity);
  else if (accPick.family == ViewportPickFamily::PdfUnderlay && accPick.entity.index >= 0)
    toggleHit(accPick.entity);

  if (handled) {
    if (!shiftModifier)
      CadPropCommandSelectionChanged(st, log);
    return true;
  }
  if (!beginBoxOnMiss)
    return false;
  BeginSelectionBoxCorner(st, rawLocalX, rawLocalY, anchorScreenX,
                          anchorScreenY);
  return false;
}

// REQ-101 / decision D-2026-08-17-b: establish the document origin BEFORE a typed coordinate of
// state-plane magnitude is narrowed into the float local frame.
//
// Why here, and not at the commit sites: this is the single place every typed coordinate passes
// through before any command interprets it, so one call covers LINE, POLYLINE, RECT, CIRCLE and every
// other command with no signature change and no `const` removed from the 29 ParseStoragePoint callers.
// A "parse" function that silently rebased the whole drawing would also be the wrong owner for a
// document-wide mutation.
//
// Why it fires at most once per drawing: MaybeRebaseLargeCoordinates' own guard is
// `worldDocumentOrigin != (0,0) -> return false`, so once a frame is established this is inert. That
// matters more than it looks — re-centring the origin as the drawing grew would round every stored
// coordinate through float again on each move, which is exactly the compounding drift REQ-079's
// idempotence condition forbids. One establishment, never a moving target.
