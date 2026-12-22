#include "CadCommandsInternal.hpp"
#include "modify/CadOffsetInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>
#include <algorithm>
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

void StartOffsetCommand(AppCommandState& st, std::vector<std::string>& log) {
  using K = AppCommandState::Kind;
  if (st.active != K::None) {
    log.push_back("OFFSET — finish or cancel the active command first.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::make_unique<stepengine::OffsetSession>(), true);
  log.push_back("OFFSET — specify offset distance, or T for through-point mode. ESC cancels.");
}

static void HandlePaperOffsetViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  auto* ofs = st.sessionAs<stepengine::OffsetSession>();
  if (!ofs)
    return;
  using OP = stepengine::OffsetPhase;
  if (ofs->paperLayoutIndex >= 0 && st.activeSpaceIndex != ofs->paperLayoutIndex) {
    log.push_back("OFFSET — return to the paper layout where the object was picked, or cancel OFFSET.");
    return;
  }
  if (ofs->phase == OP::WaitDistanceOrThrough) {
    log.push_back("OFFSET — type a positive offset distance, or T for through-point mode.");
    return;
  }
  if (ofs->phase == OP::WaitSelectEntity) {
    if (st.activeSpaceIndex < 0 || static_cast<size_t>(st.activeSpaceIndex) >= st.drawing.paperLayouts.size()) {
      log.push_back("OFFSET — no active paper layout.");
      return;
    }
    PaperRef hit{};
    const PaperLayout& layout = st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)];
    double tolerance = 0.05;
    if (st.viewportLastSurveyLayoutHeightPx > 1.f && st.viewportLastSurveyLayoutOrthoHalfH > 0.f) {
      const double worldTol = st.objectSnapAperturePx *
          ((2.f * st.viewportLastSurveyLayoutOrthoHalfH) / std::max(st.viewportLastSurveyLayoutHeightPx, 1.f));
      tolerance = std::clamp(worldTol, 0.01, 0.25);
    }
    if (!PickPaperEntityAt(layout, wx, wy, tolerance, &hit, nullptr)) {
      log.push_back("OFFSET — nothing under cursor; try again.");
      return;
    }
    SelectedEntity::Type type{};
    switch (hit.type) {
    case PaperRef::Type::Line: type = SelectedEntity::Type::LineSeg; break;
    case PaperRef::Type::Circle: type = SelectedEntity::Type::Circle; break;
    case PaperRef::Type::Arc: type = SelectedEntity::Type::Arc; break;
    case PaperRef::Type::Ellipse: type = SelectedEntity::Type::Ellipse; break;
    case PaperRef::Type::Polyline: type = SelectedEntity::Type::Polyline; break;
    case PaperRef::Type::Text:
      log.push_back("OFFSET — paper text cannot be offset. Pick a line, circle, arc, ellipse, or polyline.");
      return;
    case PaperRef::Type::Block:
      log.push_back("OFFSET — paper blocks cannot be offset. Pick a line, circle, arc, ellipse, or polyline.");
      return;
    default:
      log.push_back("OFFSET — unsupported paper object. Pick a line, circle, arc, ellipse, or polyline.");
      return;
    }
    ofs->entity = {type, hit.index};
    ofs->entityValid = true;
    ofs->paperLayoutIndex = st.activeSpaceIndex;
    if (ofs->throughMode) {
      if (type == SelectedEntity::Type::Ellipse || type == SelectedEntity::Type::Polyline) {
        log.push_back("OFFSET — through-point mode does not support paper ellipses or polylines. Pick a line, circle, or arc.");
        ofs->entityValid = false;
        ofs->paperLayoutIndex = -1;
        return;
      }
      ofs->phase = OP::WaitThroughPick;
      log.push_back("OFFSET — click the through point (line / circle / arc).");
    } else {
      ofs->phase = OP::WaitSidePick;
      log.push_back("OFFSET — pick which side of the object to offset.");
    }
    return;
  }
  if (ofs->phase == OP::WaitThroughPick || ofs->phase == OP::WaitSidePick)
    OffsetCmd::CommitPaperOffset(st, wx, wy, log);
}

void SubmitOffsetViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  const auto* ofs = st.sessionAs<stepengine::OffsetSession>();
  if (!ofs)
    return;
  if (ofs->paperLayoutIndex >= 0 || (st.activeSpaceIndex >= 0 && !InFloatingModelSpace(st)))
    HandlePaperOffsetViewportPick(st, wx, wy, log);
  else
    OffsetCmd::HandleOffsetViewportPick(st, wx, wy, log);
}


namespace {

static void OfsClosestPtSeg(double ax, double ay, double bx, double by, double px, double py, double* qx, double* qy) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 < 1e-18) {
    *qx = ax;
    *qy = ay;
    return;
  }
  const double t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0, 1.0);
  *qx = ax + t * vx;
  *qy = ay + t * vy;
}

static void OfsUnitLeftNormal(double ax, double ay, double bx, double by, double* nx, double* ny) {
  double vx = bx - ax;
  double vy = by - ay;
  const double len = std::hypot(vx, vy);
  if (len < 1e-12) {
    *nx = 0.0;
    *ny = 1.0;
    return;
  }
  vx /= len;
  vy /= len;
  *nx = -vy;
  *ny = vx;
}

static double OfsSignedSideLine(double ax, double ay, double bx, double by, double px, double py) {
  double qx = 0.0, qy = 0.0;
  OfsClosestPtSeg(ax, ay, bx, by, px, py, &qx, &qy);
  double nx = 0.0, ny = 0.0;
  OfsUnitLeftNormal(ax, ay, bx, by, &nx, &ny);
  return (px - qx) * nx + (py - qy) * ny;
}

static double OfsSignedSideCircle(double cx, double cy, double r, double px, double py) {
  const double d = std::hypot(px - cx, py - cy);
  return d - r;
}

static bool OfsLineLineIntersectInf(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy,
                                    double* ox, double* oy) {
  const double rx = bx - ax, ry = by - ay;
  const double sx = dx - cx, sy = dy - cy;
  const double det = rx * sy - ry * sx;
  if (std::fabs(det) < 1e-12 * std::max(1.0, std::hypot(rx, ry) * std::hypot(sx, sy)))
    return false;
  const double t = ((cx - ax) * sy - (cy - ay) * sx) / det;
  *ox = ax + t * rx;
  *oy = ay + t * ry;
  return true;
}

static bool TryOffsetSignedDFromCursor(const AppCommandState& st, double px, double py, double* signedDOut) {
  using OP = stepengine::OffsetPhase;
  using T = SelectedEntity::Type;
  const auto* ofs = st.sessionAs<stepengine::OffsetSession>();
  if (!ofs || !ofs->entityValid)
    return false;
  const SelectedEntity& e = ofs->entity;
  if (ofs->phase == OP::WaitSidePick) {
    if (ofs->typedDistance <= 0.0)
      return false;
    const double d = ofs->typedDistance;
    double sgn = 1.0;
    switch (e.type) {
    case T::LineSeg: {
      const size_t k = static_cast<size_t>(e.index);
      if (k >= st.drawing.lineCount())
        return false;
      const double sd = OfsSignedSideLine(st.drawing.line(k).x0, st.drawing.line(k).y0, st.drawing.line(k).x1,
                                         static_cast<double>(st.drawing.line(k).y1), px, py);
      sgn = sd >= 0.0 ? 1.0 : -1.0;
      break;
    }
    case T::Circle: {
      const size_t ci = static_cast<size_t>(e.index);
      if (ci >= st.drawing.circleCount())
        return false;
      const CadCircleRecord cr = st.drawing.circle(ci);
      const double cx = cr.cx;
      const double cy = cr.cy;
      const double r = cr.r;
      const double side = OfsSignedSideCircle(cx, cy, r, px, py);
      sgn = side >= 0.0 ? 1.0 : -1.0;
      break;
    }
    case T::Arc: {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.userArcs.size())
        return false;
      const CadArc& a = st.drawing.userArcs[static_cast<size_t>(e.index)];
      const double side = OfsSignedSideCircle(a.cx, a.cy, a.r, px, py);
      sgn = side >= 0.0 ? 1.0 : -1.0;
      break;
    }
    case T::Ellipse:
    case T::Polyline: {
      if (e.type == T::Polyline) {
        const int pi = e.index;
        if (pi >= 0 && (static_cast<size_t>(pi)+ 1) < st.drawing.userPolylineOffsets.size()) {
          const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
          const int v1 = st.drawing.userPolylineOffsets[(static_cast<size_t>(pi)+ 1)];
          double best = 1e30;
          double bestS = 1.0;
          for (int vi = v0; vi + 1 < v1; ++vi) {
            const double ax = st.drawing.vertex(vi).x;
            const double ay = st.drawing.vertex(vi).y;
            const double bx = st.drawing.vertex(static_cast<size_t>(vi + 1)).x;
            const double by = st.drawing.vertex(static_cast<size_t>(vi + 1)).y;
            double qx = 0.0, qy = 0.0;
            OfsClosestPtSeg(ax, ay, bx, by, px, py, &qx, &qy);
            const double sd = OfsSignedSideLine(ax, ay, bx, by, px, py);
            const double dx = px - qx;
            const double dy = py - qy;
            const double dist2 = dx * dx + dy * dy;
            if (dist2 < best) {
              best = dist2;
              bestS = sd >= 0.0 ? 1.0 : -1.0;
            }
          }
          sgn = bestS;
        }
      } else if (e.index >= 0 && static_cast<size_t>(e.index) < st.drawing.userEllipses.size()) {
        const CadEllipse& el = st.drawing.userEllipses[static_cast<size_t>(e.index)];
        const double ma = std::hypot(el.majVx, el.majVy);
        if (ma >= 1e-8) {
          const double ux = el.majVx / ma;
          const double uy = el.majVy / ma;
          const double pxn = -uy;
          const double pyn = ux;
          const double mb = ma * el.ratio;
          constexpr double twopi = 6.28318530718;
          double best = 1e30;
          double bx = el.cx, by = el.cy;
          for (int i = 0; i <= 48; ++i) {
            const double ang = twopi * static_cast<double>(i) / 48.0;
            const double c0 = std::cos(ang);
            const double s0 = std::sin(ang);
            const double ex = el.cx + ux * (ma * c0) + pxn * (mb * s0);
            const double ey = el.cy + uy * (ma * c0) + pyn * (mb * s0);
            const double dx = px - ex;
            const double dy = py - ey;
            const double dist2 = dx * dx + dy * dy;
            if (dist2 < best) {
              best = dist2;
              bx = ex;
              by = ey;
            }
          }
          const double ox = bx - el.cx;
          const double oy = by - el.cy;
          const double inX = px - el.cx;
          const double inY = py - el.cy;
          sgn = (inX * ox + inY * oy) >= 0.0 ? 1.0 : -1.0;
        }
      }
      break;
    }
    default:
      return false;
    }
    *signedDOut = d * sgn;
    return true;
  }
  if (ofs->phase == OP::WaitThroughPick) {
    double signedD = 0.0;
    switch (e.type) {
    case T::LineSeg: {
      const size_t k = static_cast<size_t>(e.index);
      if (k >= st.drawing.lineCount())
        return false;
      signedD = OfsSignedSideLine(st.drawing.line(k).x0, st.drawing.line(k).y0, st.drawing.line(k).x1,
                                  static_cast<double>(st.drawing.line(k).y1), px, py);
      break;
    }
    case T::Circle: {
      const size_t ci = static_cast<size_t>(e.index);
      if (ci >= st.drawing.circleCount())
        return false;
      const CadCircleRecord cr = st.drawing.circle(ci);
      signedD = OfsSignedSideCircle(cr.cx, cr.cy, cr.r, px,
                                  py);
      break;
    }
    case T::Arc: {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.userArcs.size())
        return false;
      const CadArc& a = st.drawing.userArcs[static_cast<size_t>(e.index)];
      signedD = OfsSignedSideCircle(a.cx, a.cy, a.r, px, py);
      break;
    }
    default:
      return false;
    }
    if (std::fabs(signedD) < 1e-7)
      return false;
    *signedDOut = signedD;
    return true;
  }
  return false;
}

static void AppendArcPreviewStrip(double z, const CadArc& a, std::vector<float>* lines) {
  AppendArcLineSegments(*lines, static_cast<double>(a.cx), static_cast<double>(a.cy), static_cast<double>(a.r),
                        static_cast<double>(a.startRad), static_cast<double>(a.sweepRad), 56, z);
}

static void AppendEllipsePreviewStrip(double z, const CadEllipse& el, std::vector<float>* lines) {
  AppendEllipseLineSegments(*lines, static_cast<double>(el.cx), static_cast<double>(el.cy),
                            static_cast<double>(el.majVx), static_cast<double>(el.majVy),
                            static_cast<double>(el.ratio), 56, z);
}

static void AppendPolylineOffsetPreview(const AppCommandState& st, int pi, double signedD, double z,
                                        std::vector<float>* lines) {
  if (pi < 0 || (static_cast<size_t>(pi)+ 1) >= st.drawing.userPolylineOffsets.size())
    return;
  const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
  const int v1 = st.drawing.userPolylineOffsets[(static_cast<size_t>(pi)+ 1)];
  const int nv = v1 - v0;
  if (nv < 2)
    return;
  const bool closed =
      static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[static_cast<size_t>(pi)];

  std::vector<std::pair<double, double>> v;
  v.reserve(static_cast<size_t>(nv));
  for (int i = v0; i < v1; ++i)
    v.push_back({st.drawing.vertex(i).x, st.drawing.vertex(i).y});

  const int n = static_cast<int>(v.size());
  const int nEdges = closed ? n : n - 1;
  if (nEdges < 1)
    return;

  std::vector<std::pair<double, double>> pa(static_cast<size_t>(nEdges)), pb(static_cast<size_t>(nEdges));
  for (int ei = 0; ei < nEdges; ++ei) {
    const int ia = ei;
    const int ib = closed ? (ei + 1) % n : ei + 1;
    const double ax = v[static_cast<size_t>(ia)].first;
    const double ay = v[static_cast<size_t>(ia)].second;
    const double bx = v[static_cast<size_t>(ib)].first;
    const double by = v[static_cast<size_t>(ib)].second;
    double nx = 0.0, ny = 0.0;
    OfsUnitLeftNormal(ax, ay, bx, by, &nx, &ny);
    pa[static_cast<size_t>(ei)] = {ax + nx * signedD, ay + ny * signedD};
    pb[static_cast<size_t>(ei)] = {bx + nx * signedD, by + ny * signedD};
  }

  std::vector<std::pair<double, double>> out;
  if (!closed) {
    if (nEdges == 1) {
      out.push_back(pa[0]);
      out.push_back(pb[0]);
    } else {
      out.push_back(pa[0]);
      for (int ei = 0; ei < nEdges - 1; ++ei) {
        const auto& a0 = pa[static_cast<size_t>(ei)];
        const auto& b0 = pb[static_cast<size_t>(ei)];
        const auto& a1 = pa[(static_cast<size_t>(ei)+ 1)];
        const auto& b1 = pb[(static_cast<size_t>(ei)+ 1)];
        double ix = 0.0, iy = 0.0;
        if (OfsLineLineIntersectInf(a0.first, a0.second, b0.first, b0.second, a1.first, a1.second, b1.first, b1.second,
                                    &ix, &iy))
          out.push_back({ix, iy});
        else {
          out.push_back({0.5 * (b0.first + a1.first), 0.5 * (b0.second + a1.second)});
        }
      }
      out.push_back(pb[(static_cast<size_t>(nEdges)- 1)]);
    }
  } else {
    out.resize(static_cast<size_t>(nEdges));
    for (int ei = 0; ei < nEdges; ++ei) {
      const int en = (ei + 1) % nEdges;
      const auto& a0 = pa[static_cast<size_t>(ei)];
      const auto& b0 = pb[static_cast<size_t>(ei)];
      const auto& a1 = pa[static_cast<size_t>(en)];
      const auto& b1 = pb[static_cast<size_t>(en)];
      double ix = 0.0, iy = 0.0;
      if (OfsLineLineIntersectInf(a0.first, a0.second, b0.first, b0.second, a1.first, a1.second, b1.first, b1.second,
                                  &ix, &iy))
        out[static_cast<size_t>(ei)] = {ix, iy};
      else
        out[static_cast<size_t>(ei)] = {0.5 * (b0.first + a1.first), 0.5 * (b0.second + a1.second)};
    }
  }
  if (out.size() < 2)
    return;
  for (size_t i = 0; i + 1 < out.size(); ++i) {
    lines->push_back(static_cast<float>(out[i].first));
    lines->push_back(static_cast<float>(out[i].second));
    lines->push_back(static_cast<float>(z));
    lines->push_back(static_cast<float>(out[i + 1].first));
    lines->push_back(static_cast<float>(out[i + 1].second));
    lines->push_back(static_cast<float>(z));
  }
  if (closed && out.size() >= 2) {
    lines->push_back(static_cast<float>(out.back().first));
    lines->push_back(static_cast<float>(out.back().second));
    lines->push_back(static_cast<float>(z));
    lines->push_back(static_cast<float>(out[0].first));
    lines->push_back(static_cast<float>(out[0].second));
    lines->push_back(static_cast<float>(z));
  }
}

} // namespace


void CadOffsetAppendLivePreview(const AppCommandState& cmd, double cursorWx, double cursorWy,
                                std::vector<float>* previewLines, std::vector<float>* previewCircles) {
  if (!previewLines || !previewCircles)
    return;
  previewLines->clear();
  previewCircles->clear();
  const auto* ofs = cmd.sessionAs<stepengine::OffsetSession>();
  if (!ofs || !ofs->entityValid)
    return;
  if (!CadWorkPlaneIsWorldXy(cmd))
    return;
  double signedD = 0.0;
  if (!TryOffsetSignedDFromCursor(cmd, cursorWx, cursorWy, &signedD))
    return;

  using T = SelectedEntity::Type;
  const SelectedEntity& e = ofs->entity;
  constexpr double zl = 0.022;

  switch (e.type) {
  case T::LineSeg: {
    const size_t k = static_cast<size_t>(e.index);
    if (k >= cmd.drawing.lineCount())
      return;
    const double x0 = cmd.drawing.line(k).x0;
    const double y0 = cmd.drawing.line(k).y0;
    const double x1 = cmd.drawing.line(k).x1;
    const double y1 = cmd.drawing.line(k).y1;
    const double dx = x1 - x0;
    const double dy = y1 - y0;
    if (std::hypot(dx, dy) < 1e-8)
      return;
    double nx = 0.0, ny = 0.0;
    OfsUnitLeftNormal(x0, y0, x1, y1, &nx, &ny);
    previewLines->push_back(static_cast<float>(x0 + nx * signedD));
    previewLines->push_back(static_cast<float>(y0 + ny * signedD));
    previewLines->push_back(static_cast<float>(zl));
    previewLines->push_back(static_cast<float>(x1 + nx * signedD));
    previewLines->push_back(static_cast<float>(y1 + ny * signedD));
    previewLines->push_back(static_cast<float>(zl));
    break;
  }
  case T::Circle: {
    const size_t ci = static_cast<size_t>(e.index);
    if (ci >= cmd.drawing.circleCount())
      return;
    const CadCircleRecord cc = cmd.drawing.circle(ci);
    const double cx = cc.cx;
    const double cy = cc.cy;
    const double r = cc.r;
    const double nr = r + signedD;
    if (nr <= 1e-6)
      return;
    previewCircles->push_back(static_cast<float>(cx));
    previewCircles->push_back(static_cast<float>(cy));
    previewCircles->push_back(static_cast<float>(nr));
    break;
  }
  case T::Arc: {
    if (e.index < 0 || static_cast<size_t>(e.index) >= cmd.drawing.userArcs.size())
      return;
    CadArc o = cmd.drawing.userArcs[static_cast<size_t>(e.index)];
    o.r += signedD;
    if (o.r <= 1e-6)
      return;
    AppendArcPreviewStrip(zl, o, previewLines);
    break;
  }
  case T::Ellipse: {
    if (e.index < 0 || static_cast<size_t>(e.index) >= cmd.drawing.userEllipses.size())
      return;
    const CadEllipse& el0 = cmd.drawing.userEllipses[static_cast<size_t>(e.index)];
    const double ma = std::hypot(el0.majVx, el0.majVy);
    if (ma < 1e-8 || ma + signedD <= 1e-6)
      return;
    CadEllipse el = el0;
    const double f = (ma + signedD) / ma;
    el.majVx *= f;
    el.majVy *= f;
    AppendEllipsePreviewStrip(zl, el, previewLines);
    break;
  }
  case T::Polyline:
    AppendPolylineOffsetPreview(cmd, e.index, signedD, zl, previewLines);
    break;
  default:
    break;
  }
}
