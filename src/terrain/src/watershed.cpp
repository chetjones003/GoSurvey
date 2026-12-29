#include <GoSurvey/Terrain/watershed.hpp>

#include <GoSurvey/Terrain/surfaceanalysis.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace {

constexpr int kMaxWalk = 1000000;

struct TriGeom {
  AnalysisTriangle plane{};
  double cx = 0.0, cy = 0.0;
  double area2d = 0.0;
};

bool LoadTri(const std::vector<double>& verts, const std::vector<std::uint32_t>& idx, int t,
             TriGeom* out) {
  if (!out)
    return false;
  const size_t n = verts.size() / 3;
  const std::uint32_t ia = idx[static_cast<size_t>(t) * 3 + 0];
  const std::uint32_t ib = idx[static_cast<size_t>(t) * 3 + 1];
  const std::uint32_t ic = idx[static_cast<size_t>(t) * 3 + 2];
  if (ia >= n || ib >= n || ic >= n)
    return false;
  AnalysisTriangle& p = out->plane;
  p.x0 = verts[static_cast<size_t>(ia) * 3 + 0];
  p.y0 = verts[static_cast<size_t>(ia) * 3 + 1];
  p.z0 = verts[static_cast<size_t>(ia) * 3 + 2];
  p.x1 = verts[static_cast<size_t>(ib) * 3 + 0];
  p.y1 = verts[static_cast<size_t>(ib) * 3 + 1];
  p.z1 = verts[static_cast<size_t>(ib) * 3 + 2];
  p.x2 = verts[static_cast<size_t>(ic) * 3 + 0];
  p.y2 = verts[static_cast<size_t>(ic) * 3 + 1];
  p.z2 = verts[static_cast<size_t>(ic) * 3 + 2];
  out->cx = (p.x0 + p.x1 + p.x2) / 3.0;
  out->cy = (p.y0 + p.y1 + p.y2) / 3.0;
  const double ux = p.x1 - p.x0, uy = p.y1 - p.y0;
  const double vx = p.x2 - p.x0, vy = p.y2 - p.y0;
  out->area2d = 0.5 * std::abs(ux * vy - uy * vx);
  return true;
}

bool RayHitsSeg(double ox, double oy, double dx, double dy, double ax, double ay, double bx,
                double by, double* tOut) {
  if (!tOut)
    return false;
  const double ex = bx - ax, ey = by - ay;
  const double det = dx * (-ey) - (-ex) * dy;
  if (std::fabs(det) < 1.0e-18)
    return false;
  const double rhsx = ax - ox, rhsy = ay - oy;
  const double t = (rhsx * (-ey) - (-ex) * rhsy) / det;
  const double u = (dx * rhsy - dy * rhsx) / det;
  if (!(t > 1.0e-9))
    return false;
  if (u < -1.0e-7 || u > 1.0 + 1.0e-7)
    return false;
  *tOut = t;
  return true;
}

void CornerXY(const AnalysisTriangle& p, int c, double* x, double* y) {
  if (c == 0) {
    *x = p.x0;
    *y = p.y0;
  } else if (c == 1) {
    *x = p.x1;
    *y = p.y1;
  } else {
    *x = p.x2;
    *y = p.y2;
  }
}

int ExitEdgeFrom(const AnalysisTriangle& p, double ox, double oy, double dx, double dy) {
  int best = -1;
  double bestT = std::numeric_limits<double>::infinity();
  for (int e = 0; e < 3; ++e) {
    double ax = 0, ay = 0, bx = 0, by = 0;
    CornerXY(p, e, &ax, &ay);
    CornerXY(p, (e + 1) % 3, &bx, &by);
    double t = 0.0;
    if (!RayHitsSeg(ox, oy, dx, dy, ax, ay, bx, by, &t))
      continue;
    if (t < bestT) {
      bestT = t;
      best = e;
    }
  }
  return best;
}

void HitOnEdge(const AnalysisTriangle& p, int e, double ox, double oy, double dx, double dy,
               double* hx, double* hy) {
  double ax = 0, ay = 0, bx = 0, by = 0;
  CornerXY(p, e, &ax, &ay);
  CornerXY(p, (e + 1) % 3, &bx, &by);
  double t = 0.0;
  if (!RayHitsSeg(ox, oy, dx, dy, ax, ay, bx, by, &t)) {
    *hx = (ax + bx) * 0.5;
    *hy = (ay + by) * 0.5;
    return;
  }
  *hx = ox + t * dx;
  *hy = oy + t * dy;
}

template <class T>
void PushSeg(std::vector<T>* out, double x0, double y0, double z0, double x1, double y1,
             double z1) {
  out->push_back(static_cast<T>(x0));
  out->push_back(static_cast<T>(y0));
  out->push_back(static_cast<T>(z0));
  out->push_back(static_cast<T>(x1));
  out->push_back(static_cast<T>(y1));
  out->push_back(static_cast<T>(z1));
}

} // namespace

namespace {

constexpr double kRunoffEventTolerance = 1e-7;

double SegmentFraction(double x, double y, double ax, double ay, double bx, double by) {
  const double dx = bx - ax, dy = by - ay;
  const double lengthSq = dx * dx + dy * dy;
  return lengthSq == 0.0 ? 0.0 : std::clamp(((x - ax) * dx + (y - ay) * dy) / lengthSq, 0.0, 1.0);
}

bool OnRunoffSegment(double x, double y, double ax, double ay, double bx, double by, double tolerance) {
  const double t = SegmentFraction(x, y, ax, ay, bx, by);
  return std::hypot((x - ax) - (bx - ax) * t, (y - ay) - (by - ay) * t) <= tolerance;
}

std::optional<size_t> FirstRunoffOutlet(double x, double y, double nextX, double nextY,
                                       const std::vector<GradingRunoffOutlet>& outlets,
                                       const std::vector<bool>& allowed) {
  std::optional<size_t> hit;
  double earliest = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < outlets.size(); ++i) {
    if (!allowed.empty() && !allowed[i]) continue;
    const auto& o = outlets[i];
    if (OnRunoffSegment(x, y, o.x1, o.y1, o.x2, o.y2, kTinPlanEpsilon)) return i;
    double t = 0.0;
    const auto accept = [&](double candidate) {
      if (candidate <= 1.0 && candidate < earliest) {
        earliest = candidate;
        hit = i;
      }
    };
    if (RayHitsSeg(x, y, nextX - x, nextY - y, o.x1, o.y1, o.x2, o.y2, &t)) accept(t);
    // A point outlet, or the start of a collinear edge outlet, may lie along this flow segment.
    if (OnRunoffSegment(o.x1, o.y1, x, y, nextX, nextY, kTinPlanEpsilon))
      accept(SegmentFraction(o.x1, o.y1, x, y, nextX, nextY));
    if (OnRunoffSegment(o.x2, o.y2, x, y, nextX, nextY, kTinPlanEpsilon))
      accept(SegmentFraction(o.x2, o.y2, x, y, nextX, nextY));
  }
  return hit;
}

struct RunoffStep {
  double x = 0.0, y = 0.0;
  double grade = 0.0;
};

// A computed exit may round a fraction past the shared edge. The interpolation still belongs to
// that edge, so test signed perpendicular distances before evaluating the face's plane.
bool RunoffElevation(const AnalysisTriangle& p, double x, double y, double& z) {
  const double ux = p.x1 - p.x0, uy = p.y1 - p.y0;
  const double vx = p.x2 - p.x0, vy = p.y2 - p.y0;
  const double det = ux * vy - uy * vx;
  if (det == 0.0) return false;
  const double dx = x - p.x0, dy = y - p.y0;
  const double u = dx * vy - dy * vx, v = ux * dy - uy * dx;
  const double sign = std::copysign(1.0, det);
  if (sign * u < -kRunoffEventTolerance * std::hypot(vx, vy) ||
      sign * v < -kRunoffEventTolerance * std::hypot(ux, uy) ||
      sign * (det - u - v) < -kRunoffEventTolerance * std::hypot(vx - ux, vy - uy)) return false;
  z = p.z0 + (u * (p.z1 - p.z0) + v * (p.z2 - p.z0)) / det;
  return std::isfinite(z);
}

void ConsiderRunoffTriangle(const AnalysisTriangle& p, double x, double y, double z, RunoffStep& best) {
  const auto consider = [&](double nx, double ny, double nz) {
    const double distance = std::hypot(nx - x, ny - y);
    if (distance <= kRunoffEventTolerance) return;
    const double grade = (z - nz) / distance;
    if (grade > best.grade) best = {nx, ny, grade};
  };
  double dx = 0.0, dy = 0.0;
  bool followFace = TriangleDownhillDirection(p, 0.0, &dx, &dy);
  const double elevations[] = {p.z0, p.z1, p.z2};
  for (int e = 0; e < 3; ++e) {
    const int b = (e + 1) % 3;
    double ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
    CornerXY(p, e, &ax, &ay);
    CornerXY(p, b, &bx, &by);
    if (!OnRunoffSegment(x, y, ax, ay, bx, by, kRunoffEventTolerance)) continue;
    // At a valley, an incident face may fall back toward the edge. In that case the edge's
    // grade is a candidate, and the face's outward direction is unavailable.
    consider(ax, ay, elevations[e]);
    consider(bx, by, elevations[b]);
    CornerXY(p, (e + 2) % 3, &cx, &cy);
    const double ex = bx - ax, ey = by - ay;
    const double inside = ex * (cy - ay) - ey * (cx - ax);
    if (std::copysign(1.0, inside) * (ex * dy - ey * dx) < -kRunoffEventTolerance * std::hypot(ex, ey))
      followFace = false;
  }
  if (!followFace) return;
  const int exit = ExitEdgeFrom(p, x, y, dx, dy);
  if (exit < 0) return;
  double hx = 0.0, hy = 0.0, hz = 0.0;
  HitOnEdge(p, exit, x, y, dx, dy, &hx, &hy);
  if (RunoffElevation(p, hx, hy, hz)) consider(hx, hy, hz);
}

class RunoffTin {
public:
  RunoffTin(const std::vector<double>& verts, const std::vector<std::uint32_t>& indices)
      : grid_(BuildTinSpatialIndex(verts, indices)), triangles_(indices.size() / 3) {
    for (size_t i = 0; i < triangles_.size(); ++i) (void)LoadTri(verts, indices, static_cast<int>(i), &triangles_[i]);
  }

  GradingRunoffResult Trace(double x, double y, const std::vector<GradingRunoffOutlet>& outlets,
                            const GradingRunoffFilter& accepts) const {
    GradingRunoffResult result;
    result.outside = true;
    if (grid_.empty() || !std::isfinite(x) || !std::isfinite(y)) return result;
    std::vector<bool> allowed;
    if (accepts) {
      allowed.reserve(outlets.size());
      for (size_t i = 0; i < outlets.size(); ++i) allowed.push_back(accepts(x, y, i));
    }
    // A point can sit on a grid boundary. Look in each bucket touching the event tolerance.
    const auto cell = [this](double coord, double minimum, int count) {
      return static_cast<int>(std::clamp((coord - minimum) / grid_.cellSize, 0.0, static_cast<double>(count - 1)));
    };
    for (size_t steps = 0; steps <= triangles_.size() * 3 && steps < kMaxWalk; ++steps) {
      const int x0 = cell(x - kRunoffEventTolerance, grid_.minX, grid_.cols);
      const int x1 = cell(x + kRunoffEventTolerance, grid_.minX, grid_.cols);
      const int y0 = cell(y - kRunoffEventTolerance, grid_.minY, grid_.rows);
      const int y1 = cell(y + kRunoffEventTolerance, grid_.minY, grid_.rows);
      RunoffStep best{x, y, kRunoffEventTolerance};
      bool covered = false;
      for (int row = y0; row <= y1; ++row)
        for (int col = x0; col <= x1; ++col)
          for (const auto triangle : grid_.cells[static_cast<size_t>(row) * grid_.cols + col]) {
            const auto& p = triangles_[triangle].plane;
            double z = 0.0;
            if (!RunoffElevation(p, x, y, z)) continue;
            covered = true;
            ConsiderRunoffTriangle(p, x, y, z, best);
          }
      if (!covered) break;
      result.outside = false;
      result.outlet = FirstRunoffOutlet(x, y, best.x, best.y, outlets, allowed);
      if (result.outlet || best.grade <= kRunoffEventTolerance) break;
      x = best.x;
      y = best.y;
    }
    return result;
  }

  const std::vector<TriGeom>& Triangles() const { return triangles_; }

private:
  TinSpatialIndex grid_;
  std::vector<TriGeom> triangles_;
};

}  // namespace

GradingRunoffResult TraceGradingRunoff(
    const std::vector<double>& verts, const std::vector<std::uint32_t>& indices,
    double x, double y, const std::vector<GradingRunoffOutlet>& outlets, const GradingRunoffFilter& accepts) {
  return RunoffTin(verts, indices).Trace(x, y, outlets, accepts);
}

std::vector<GradingRunoffResult> TraceGradingRunoffPoints(
    const std::vector<double>& verts, const std::vector<std::uint32_t>& indices,
    const std::vector<double>& xy, const std::vector<GradingRunoffOutlet>& outlets,
    const GradingRunoffFilter& accepts) {
  const RunoffTin tin(verts, indices);
  std::vector<GradingRunoffResult> out;
  out.reserve(xy.size() / 2);
  for (size_t i = 0; i + 1 < xy.size(); i += 2) out.push_back(tin.Trace(xy[i], xy[i + 1], outlets, accepts));
  return out;
}

GradingRunoffAreas EstimateGradingRunoffAreas(
    const std::vector<double>& verts, const std::vector<std::uint32_t>& indices,
    const std::vector<GradingRunoffOutlet>& outlets,
    const GradingRunoffFilter& accepts) {
  const RunoffTin tin(verts, indices);
  GradingRunoffAreas areas;
  areas.outletFt2.resize(outlets.size());
  for (const auto& triangle : tin.Triangles()) {
    if (!(triangle.area2d > 0.0)) continue;
    const auto& p = triangle.plane;
    // Midpoint subdivision makes four triangles of equal area. One sample at each centroid.
    const double sx[] = {triangle.cx, (triangle.cx + p.x0) / 2.0, (triangle.cx + p.x1) / 2.0,
                         (triangle.cx + p.x2) / 2.0};
    const double sy[] = {triangle.cy, (triangle.cy + p.y0) / 2.0, (triangle.cy + p.y1) / 2.0,
                         (triangle.cy + p.y2) / 2.0};
    for (size_t i = 0; i < 4; ++i) {
      const auto flow = tin.Trace(sx[i], sy[i], outlets, accepts);
      if (flow.outlet)
        areas.outletFt2[*flow.outlet] += triangle.area2d / 4.0;
      else
        areas.blockedFt2 += triangle.area2d / 4.0;
    }
  }
  return areas;
}

void AppendPathAsLines(const std::vector<double>& pathXyz, std::vector<double>* out) {
  if (!out || pathXyz.size() < 6)
    return;
  const int n = static_cast<int>(pathXyz.size() / 3);
  for (int i = 0; i + 1 < n && i < kMaxWalk; ++i) {
    const size_t a = static_cast<size_t>(i) * 3;
    const size_t b = static_cast<size_t>(i + 1) * 3;
    PushSeg(out, pathXyz[a], pathXyz[a + 1], pathXyz[a + 2], pathXyz[b], pathXyz[b + 1], pathXyz[b + 2]);
  }
}

void AppendPathFlowArrows(const std::vector<double>& pathXyz, std::vector<double>* out) {
  if (!out || pathXyz.size() < 6)
    return;
  const auto push = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
    out->push_back(x0);
    out->push_back(y0);
    out->push_back(z0);
    out->push_back(x1);
    out->push_back(y1);
    out->push_back(z1);
  };
  const int n = static_cast<int>(pathXyz.size() / 3);
  double total = 0.0;
  for (int i = 0; i + 1 < n && i < kMaxWalk; ++i) {
    const size_t a = static_cast<size_t>(i) * 3;
    const size_t b = static_cast<size_t>(i + 1) * 3;
    total += std::hypot(static_cast<double>(pathXyz[b] - pathXyz[a]),
                        static_cast<double>(pathXyz[b + 1] - pathXyz[a + 1]));
  }
  if (total < 1.0e-6)
    return;
  const double spacing = std::max(total / 8.0, std::min(total * 0.5, 8.0));
  const double head = std::min(std::max(spacing * 0.22, 1.5), 12.0);
  double acc = 0.0;
  double nextAt = spacing * 0.45;
  for (int i = 0; i + 1 < n && i < kMaxWalk; ++i) {
    const size_t a = static_cast<size_t>(i) * 3;
    const size_t b = static_cast<size_t>(i + 1) * 3;
    const double x0 = pathXyz[a], y0 = pathXyz[a + 1], z0 = pathXyz[a + 2];
    const double x1 = pathXyz[b], y1 = pathXyz[b + 1], z1 = pathXyz[b + 2];
    const double dx = x1 - x0, dy = y1 - y0;
    const double seglen = std::hypot(dx, dy);
    if (seglen < 1.0e-9) {
      acc += seglen;
      continue;
    }
    const double ux = dx / seglen, uy = dy / seglen;
    while (acc + seglen + 1.0e-9 >= nextAt && nextAt <= total + 1.0e-9) {
      const double t = (nextAt - acc) / seglen;
      const double px = x0 + t * dx;
      const double py = y0 + t * dy;
      const double pz = z0 + t * (z1 - z0);
      const double ang = std::atan2(uy, ux);
      const double a0 = ang + 2.61799387799;  // ~150 deg
      const double a1 = ang - 2.61799387799;
      push(px, py, pz, px + std::cos(a0) * head, py + std::sin(a0) * head, pz);
      push(px, py, pz, px + std::cos(a1) * head, py + std::sin(a1) * head, pz);
      nextAt += spacing;
    }
    acc += seglen;
  }
}
