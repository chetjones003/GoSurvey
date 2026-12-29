#include <GoSurvey/Geometry/geom2d.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

int PlanBulgeArcSegmentCount(const BulgeArcSpan& arc) {
  const double maxAngle = std::acos(std::clamp(1.0 - 0.002 / arc.radius, -1.0, 1.0)) * 2.0;
  return static_cast<int>(std::clamp(
      std::ceil(std::fabs(arc.sweep) / std::max(maxAngle, 1.e-9)), 2.0, 256.0));
}

void SamplePlanBulgeChain(const double* xyz, std::size_t vertexCount, bool closed,
                          const std::vector<double>* bulges, std::vector<ray3d::Vec3>& path) {
  path.clear();
  if (vertexCount < 2) return;
  const auto point = [&](std::size_t vertex) {
    const double* p = xyz + vertex * 3;
    return ray3d::Vec3{p[0], p[1], p[2]};
  };
  path.reserve(vertexCount);
  path.push_back(point(0));
  const std::size_t segmentCount = vertexCount - (closed ? 0 : 1);
  for (std::size_t vertex = 0; vertex < segmentCount; ++vertex) {
    const auto a = point(vertex);
    const auto b = point((vertex + 1) % vertexCount);
    const double bulge = bulges && vertex < bulges->size() ? (*bulges)[vertex] : 0.0;
    const auto arc = BulgeArc(a.x, a.y, b.x, b.y, bulge);
    if (arc.valid && std::isfinite(arc.radius) && std::isfinite(arc.sweep) &&
        std::isfinite(arc.cx) && std::isfinite(arc.cy)) {
      const int steps = PlanBulgeArcSegmentCount(arc);
      for (int step = 1; step < steps; ++step) {
        const double fraction = static_cast<double>(step) / steps;
        const double angle = arc.startAngle + arc.sweep * fraction;
        path.push_back({arc.cx + arc.radius * std::cos(angle),
                        arc.cy + arc.radius * std::sin(angle), a.z + (b.z - a.z) * fraction});
      }
    }
    path.push_back(b);
  }
}

bool SegIntersectsAABB(double x0, double y0, double x1, double y1, double mnX, double mxX, double mnY, double mxY) {
  auto ins = [&](double x, double y) { return x >= mnX && x <= mxX && y >= mnY && y <= mxY; };
  if (ins(x0, y0) || ins(x1, y1))
    return true;
  auto edgeHit = [&](double ex0, double ey0, double ex1, double ey1) {
    double dxs = x1 - x0;
    double dys = y1 - y0;
    double dxe = ex1 - ex0;
    double dye = ey1 - ey0;
    double denom = dxs * dye - dys * dxe;
    if (std::fabs(denom) < 1e-12)
      return false;
    double t = ((ex0 - x0) * dye - (ey0 - y0) * dxe) / denom;
    double u = ((ex0 - x0) * dys - (ey0 - y0) * dxs) / denom;
    return t >= 0.0 && t <= 1.0 && u >= 0.0 && u <= 1.0;
  };
  if (edgeHit(mnX, mnY, mxX, mnY))
    return true;
  if (edgeHit(mxX, mnY, mxX, mxY))
    return true;
  if (edgeHit(mxX, mxY, mnX, mxY))
    return true;
  if (edgeHit(mnX, mxY, mnX, mnY))
    return true;
  return false;
}

bool CircleIntersectsAABB(double cx, double cy, double r, double mnX, double mxX, double mnY, double mxY) {
  if (r <= 0.0)
    return false;
  // Crossing fence: use the circle *curve* (circumference), not the filled disk. The old disk test
  // selected circles whenever the box lay inside the disk (closest point in rect to center < r),
  // even when the box never touched the visible circle.
  const double qx = std::clamp(cx, mnX, mxX);
  const double qy = std::clamp(cy, mnY, mxY);
  const double dx0 = cx - qx;
  const double dy0 = cy - qy;
  const double dMinSq = dx0 * dx0 + dy0 * dy0;
  auto cornerDsq = [&](double x, double y) {
    const double dx = cx - x;
    const double dy = cy - y;
    return dx * dx + dy * dy;
  };
  double dMaxSq = cornerDsq(mnX, mnY);
  dMaxSq = std::max(dMaxSq, cornerDsq(mxX, mnY));
  dMaxSq = std::max(dMaxSq, cornerDsq(mxX, mxY));
  dMaxSq = std::max(dMaxSq, cornerDsq(mnX, mxY));
  const double r2 = r * r;
  const double tol = 1e-5 * (std::fabs(r2) + 1.0);
  return dMinSq <= r2 + tol && r2 <= dMaxSq + tol;
}

bool CircleFullyInsideRect(double cx, double cy, double r, double mnX, double mxX, double mnY, double mxY) {
  if (r <= 0.0)
    return false;
  return cx - r >= mnX && cx + r <= mxX && cy - r >= mnY && cy + r <= mxY;
}

bool PointInsideClosedRect(double x, double y, double mnX, double mxX, double mnY, double mxY) {
  return x >= mnX && x <= mxX && y >= mnY && y <= mxY;
}

SelectRegion SelectRegion::Rect(double xa, double ya, double xb, double yb) {
  SelectRegion r;
  r.mnX = std::min(xa, xb);
  r.mxX = std::max(xa, xb);
  r.mnY = std::min(ya, yb);
  r.mxY = std::max(ya, yb);
  constexpr double kExpand = 1e-4;  // a box with no width still touches what it lies on
  if (r.mxX - r.mnX < kExpand) {
    r.mnX -= kExpand;
    r.mxX += kExpand;
  }
  if (r.mxY - r.mnY < kExpand) {
    r.mnY -= kExpand;
    r.mxY += kExpand;
  }
  return r;
}

SelectRegion SelectRegion::Lasso(std::vector<Pt> outline) {
  outline.erase(std::remove_if(outline.begin(), outline.end(),
                               [](const Pt& p) { return !std::isfinite(p.x) || !std::isfinite(p.y); }),
                outline.end());
  if (outline.size() < 3) {  // goes round nothing
    SelectRegion nothing;
    nothing.mnX = nothing.mnY = std::numeric_limits<double>::infinity();
    nothing.mxX = nothing.mxY = -nothing.mnX;
    return nothing;
  }
  double x0 = outline[0].x, x1 = x0, y0 = outline[0].y, y1 = y0;
  for (const Pt& p : outline) {
    x0 = std::min(x0, p.x);
    x1 = std::max(x1, p.x);
    y0 = std::min(y0, p.y);
    y1 = std::max(y1, p.y);
  }
  SelectRegion r = Rect(x0, y0, x1, y1);
  r.m_Outline = std::move(outline);
  constexpr std::size_t kBands = 64;
  r.m_Bands.resize(kBands);
  const std::size_t n = r.m_Outline.size();
  for (std::size_t i = 0; i < n; ++i) {
    const double ya = r.m_Outline[i].y, yb = r.m_Outline[(i + 1) % n].y;
    for (int b = r.BandOf(std::min(ya, yb)); b <= r.BandOf(std::max(ya, yb)); ++b)
      r.m_Bands[static_cast<std::size_t>(b)].push_back(static_cast<int>(i));
  }
  return r;
}

namespace {

bool AllFinite(std::initializer_list<double> values) {
  return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); });
}

double DistanceToSegment(double x, double y, const SelectRegion::Pt& a, const SelectRegion::Pt& b) {
  const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
  const double t = len2 > 0.0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len2, 0.0, 1.0) : 0.0;
  return std::hypot(a.x + t * dx - x, a.y + t * dy - y);
}

}  // namespace

int SelectRegion::BandOf(double y) const {
  const int last = static_cast<int>(m_Bands.size()) - 1;
  const double t = (y - mnY) / (mxY - mnY) * static_cast<double>(m_Bands.size());
  return !(t > 0.0) ? 0 : t >= last ? last : static_cast<int>(t);
}

bool SelectRegion::ContainsPoint(double x, double y) const {
  if (!PointInsideClosedRect(x, y, mnX, mxX, mnY, mxY))
    return false;
  if (m_Outline.empty())
    return true;
  const double onLine = 1e-9 * std::max(mxX - mnX, mxY - mnY);  // the outline belongs to the area, as a box's sides do
  int winding = 0;
  for (const int i : m_Bands[static_cast<std::size_t>(BandOf(y))]) {
    const Pt& a = m_Outline[static_cast<std::size_t>(i)];
    const Pt& b = m_Outline[(static_cast<std::size_t>(i) + 1) % m_Outline.size()];
    if (DistanceToSegment(x, y, a, b) <= onLine)
      return true;
    if ((a.y <= y) == (b.y <= y))
      continue;
    const double side = (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y);
    if (b.y > a.y ? side > 0.0 : side < 0.0)
      winding += b.y > a.y ? 1 : -1;
  }
  return winding != 0;
}

bool SelectRegion::CrossesOutline(double x0, double y0, double x1, double y1) const {
  if (std::max(x0, x1) < mnX || std::min(x0, x1) > mxX || std::max(y0, y1) < mnY || std::min(y0, y1) > mxY)
    return false;
  const auto side = [](double ax, double ay, double bx, double by, double px, double py) {
    const double c = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    return c > 0.0 ? 1 : c < 0.0 ? -1 : 0;
  };
  const int last = BandOf(std::max(y0, y1));
  for (int band = BandOf(std::min(y0, y1)); band <= last; ++band)
    for (const int i : m_Bands[static_cast<std::size_t>(band)]) {
      const Pt& a = m_Outline[static_cast<std::size_t>(i)];
      const Pt& b = m_Outline[(static_cast<std::size_t>(i) + 1) % m_Outline.size()];
      // The boxes first: collinear pieces pass both side tests even when they lie apart.
      if (std::max(a.x, b.x) < std::min(x0, x1) || std::min(a.x, b.x) > std::max(x0, x1) ||
          std::max(a.y, b.y) < std::min(y0, y1) || std::min(a.y, b.y) > std::max(y0, y1))
        continue;
      if (side(x0, y0, x1, y1, a.x, a.y) * side(x0, y0, x1, y1, b.x, b.y) <= 0 &&
          side(a.x, a.y, b.x, b.y, x0, y0) * side(a.x, a.y, b.x, b.y, x1, y1) <= 0)
        return true;
    }
  return false;
}

bool SelectRegion::ContainsSegment(double x0, double y0, double x1, double y1) const {
  if (!ContainsPoint(x0, y0) || !ContainsPoint(x1, y1))
    return false;
  if (m_Outline.empty() || !CrossesOutline(x0, y0, x1, y1))
    return true;
  // It meets the outline, which it may only touch. Between two meetings it is all inside or all outside.
  const double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
  if (!(len2 > 0.0))
    return true;
  std::vector<double> meets{0.0, 1.0};
  const auto meet = [&](double t) {
    if (t > 0.0 && t < 1.0)
      meets.push_back(t);
  };
  for (std::size_t i = 0; i < m_Outline.size(); ++i) {
    const Pt& a = m_Outline[i];
    const Pt& b = m_Outline[(i + 1) % m_Outline.size()];
    const double ex = b.x - a.x, ey = b.y - a.y, cross = dx * ey - dy * ex;
    if (cross != 0.0) {
      const double s = ((a.x - x0) * dy - (a.y - y0) * dx) / cross;
      if (s >= -1e-9 && s <= 1.0 + 1e-9)
        meet(((a.x - x0) * ey - (a.y - y0) * ex) / cross);
    }
    meet(((a.x - x0) * dx + (a.y - y0) * dy) / len2);  // a side along the segment ends beside its corners
  }
  std::sort(meets.begin(), meets.end());
  for (std::size_t i = 0; i + 1 < meets.size(); ++i) {
    const double t = 0.5 * (meets[i] + meets[i + 1]);
    if (!ContainsPoint(x0 + t * dx, y0 + t * dy))
      return false;
  }
  return true;
}

bool SelectRegion::TouchesSegment(double x0, double y0, double x1, double y1) const {
  if (!AllFinite({x0, y0, x1, y1, mnX}))
    return false;
  if (m_Outline.empty())
    return SegIntersectsAABB(x0, y0, x1, y1, mnX, mxX, mnY, mxY);
  return CrossesOutline(x0, y0, x1, y1) || ContainsPoint(x0, y0);
}

bool SelectRegion::ContainsBox(double bx0, double by0, double bx1, double by1) const {
  if (!(bx0 >= mnX && bx1 <= mxX && by0 >= mnY && by1 <= mxY))
    return false;
  return m_Outline.empty() || (ContainsSegment(bx0, by0, bx1, by0) && ContainsSegment(bx1, by0, bx1, by1) &&
                               ContainsSegment(bx1, by1, bx0, by1) && ContainsSegment(bx0, by1, bx0, by0));
}

bool SelectRegion::TouchesBox(double bx0, double by0, double bx1, double by1) const {
  if (!AllFinite({bx0, by0, bx1, by1, mnX}))
    return false;
  if (bx1 < mnX || bx0 > mxX || by1 < mnY || by0 > mxY)
    return false;
  if (m_Outline.empty())
    return true;
  const Pt p = AnyPoint();
  return PointInsideClosedRect(p.x, p.y, bx0, bx1, by0, by1) || TouchesSegment(bx0, by0, bx1, by0) ||
         TouchesSegment(bx1, by0, bx1, by1) || TouchesSegment(bx1, by1, bx0, by1) || TouchesSegment(bx0, by1, bx0, by0);
}

bool SelectRegion::ContainsCircle(double cx, double cy, double r) const {
  if (!CircleFullyInsideRect(cx, cy, r, mnX, mxX, mnY, mxY))
    return false;
  if (m_Outline.empty())
    return true;
  // As for a segment: between two places where it meets the outline the circle is all inside or all outside.
  std::vector<double> meets;
  for (std::size_t i = 0; i < m_Outline.size(); ++i) {
    const Pt& a = m_Outline[i];
    const Pt& b = m_Outline[(i + 1) % m_Outline.size()];
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    if (!(len2 > 0.0))
      continue;
    const double nearest = ((cx - a.x) * dx + (cy - a.y) * dy) / len2;
    const double off = std::hypot(a.x + nearest * dx - cx, a.y + nearest * dy - cy);
    if (off > r)
      continue;
    const double half = std::sqrt((r - off) * (r + off) / len2);
    for (const double t : {nearest - half, nearest + half})
      if (t >= -1e-9 && t <= 1.0 + 1e-9)
        meets.push_back(std::atan2(a.y + t * dy - cy, a.x + t * dx - cx));
  }
  if (meets.empty())
    return ContainsPoint(cx + r, cy);
  std::sort(meets.begin(), meets.end());
  meets.push_back(meets.front() + 2.0 * 3.14159265358979323846);
  for (std::size_t i = 0; i + 1 < meets.size(); ++i) {
    const double angle = 0.5 * (meets[i] + meets[i + 1]);
    if (!ContainsPoint(cx + r * std::cos(angle), cy + r * std::sin(angle)))
      return false;
  }
  return true;
}

bool SelectRegion::TouchesCircle(double cx, double cy, double r) const {
  if (!AllFinite({cx, cy, r, mnX}) || !CircleIntersectsAABB(cx, cy, r, mnX, mxX, mnY, mxY))
    return false;
  return m_Outline.empty() || ContainsPoint(cx + r, cy) || OutlineMeetsCircle(cx, cy, r);
}

bool SelectRegion::OutlineMeetsCircle(double cx, double cy, double r) const {
  for (std::size_t i = 0; i < m_Outline.size(); ++i) {
    const Pt& a = m_Outline[i];
    const Pt& b = m_Outline[(i + 1) % m_Outline.size()];
    if (DistanceToSegment(cx, cy, a, b) <= r && std::max(std::hypot(a.x - cx, a.y - cy), std::hypot(b.x - cx, b.y - cy)) >= r)
      return true;
  }
  return false;
}

SelectRegion::Pt SelectRegion::AnyPoint() const {
  return m_Outline.empty() ? Pt{0.5 * (mnX + mxX), 0.5 * (mnY + mxY)} : m_Outline.front();
}

/// ADR-054 (b): this is the single authorized `double`->`float` narrowing point for geometry
/// coordinates on the way to the GPU vertex buffer (TASK-228 Phase D). It takes `double` world
/// coordinates from the authoritative stores, subtracts the view anchor while still in `double`
/// (§11.8's document-origin rebase, moved down one layer), and only then narrows — so the value
/// narrowed is already at view-local magnitude, not survey/state-plane magnitude, and is never read
/// back as authoritative geometry (object snap reads the `double` store, never this output).
void WorldToViewRelativeFloat(double worldX, double worldY, double anchorX, double anchorY, float* relX,
                              float* relY) {
  *relX = static_cast<float>(worldX - anchorX);
  *relY = static_cast<float>(worldY - anchorY);
}

void CirclePointViewRel(double localCx, double localCy, double anchorX, double anchorY, double r, double angleRad,
                        double* relX, double* relY) {
  const double rcx = localCx - anchorX;
  const double rcy = localCy - anchorY;
  const double c = std::cos(angleRad);
  const double s = std::sin(angleRad);
  *relX = rcx + r * c;
  *relY = rcy + r * s;
}

int CircleTessellationSegmentCount(double radiusWorld, double orthoHalfHeightWorld, int framebufferHeightPx,
                                   int maxSegmentCap) {
  if (radiusWorld <= 1e-12)
    return 0;
  const double halfH = std::max(orthoHalfHeightWorld, 1e-12);
  const double fbH = static_cast<double>(std::max(framebufferHeightPx, 1));
  const double pixPerWorld = fbH / (2.0 * halfH);
  const double rPix = radiusWorld * pixPerWorld;
  constexpr double kTwoPi = 6.283185307179586;
  constexpr double kTargetChordPx = 4.0;
  const int segs = static_cast<int>(std::ceil(kTwoPi * rPix / kTargetChordPx));
  const int upper = std::clamp(maxSegmentCap, 8, 20000);
  return std::clamp(segs, 24, upper);
}

void CirclePointWorld(double cx, double cy, double r, double angleRad, double* outX, double* outY) {
  const double c = std::cos(angleRad);
  const double s = std::sin(angleRad);
  *outX = cx + r * c;
  *outY = cy + r * s;
}

BulgeArcSpan BulgeArc(double x0, double y0, double x1, double y1, double bulge) {
  BulgeArcSpan r;
  constexpr double kPi = 3.14159265358979323846;
  if (std::fabs(bulge) < 1e-12)
    return r;
  const double thetaMag = 4.0 * std::atan(std::fabs(bulge));  // included angle, > 0
  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double chord = std::hypot(dx, dy);
  if (chord < 1e-12 || thetaMag < 1e-12)
    return r;
  const double R = chord / (2.0 * std::sin(thetaMag * 0.5));
  const double alpha = std::atan2(dy, dx);
  const double gamma = (kPi - thetaMag) / 2.0;
  const double phi = alpha + (bulge >= 0.0 ? gamma : -gamma);
  const double cx = x0 + R * std::cos(phi);
  const double cy = y0 + R * std::sin(phi);
  // Back from the centre to p0, and the included angle itself: re-deriving either from the rounded centre is wrong
  // for a nearly straight arc (centre far away) and for a nearly full circle.
  const double a0 = std::remainder(phi + kPi, 2.0 * kPi);
  const double sweep = std::copysign(thetaMag, bulge);
  r.valid = true;
  r.cx = cx;
  r.cy = cy;
  r.radius = R;
  r.startAngle = a0;
  r.sweep = sweep;
  return r;
}

double ArcBulgeThrough(double ax, double ay, double px, double py, double bx, double by) {
  constexpr double kPi = 3.14159265358979323846;
  // Measured from A, so large coordinates do not swamp a small arc.
  const double pdx = px - ax, pdy = py - ay, bdx = bx - ax, bdy = by - ay;
  const double d = 2.0 * (pdx * bdy - bdx * pdy);
  if (std::fabs(d) < 1e-9)
    return 0.0;  // collinear
  const double p2 = pdx * pdx + pdy * pdy;
  const double b2 = bdx * bdx + bdy * bdy;
  const double ux = (p2 * bdy - b2 * pdy) / d;
  const double uy = (b2 * pdx - p2 * bdx) / d;
  const double a0 = std::atan2(-uy, -ux);
  const double a1 = std::atan2(bdy - uy, bdx - ux);
  const double ap = std::atan2(pdy - uy, pdx - ux);
  auto wrap2pi = [](double t) {
    while (t < 0.0) t += 2.0 * kPi;
    while (t >= 2.0 * kPi) t -= 2.0 * kPi;
    return t;
  };
  const double ccwEnd = wrap2pi(a1 - a0);   // CCW sweep from A to B
  const double ccwMid = wrap2pi(ap - a0);   // where P sits along that CCW path
  const double sweep = (ccwMid <= ccwEnd) ? ccwEnd : ccwEnd - 2.0 * kPi;
  return std::tan(sweep / 4.0);
}

double PointArcDistanceSq(double px, double py, const BulgeArcSpan& s) {
  if (!s.valid || s.radius <= 0.0)
    return 1e300;
  constexpr double kPi = 3.14159265358979323846;
  const double dx = px - s.cx;
  const double dy = py - s.cy;
  const double dc = std::hypot(dx, dy);
  // Is the cursor's bearing from the centre inside the arc's angular span?
  double t = std::atan2(dy, dx) - s.startAngle;
  const double sweepMag = std::fabs(s.sweep);
  // Fold `t` into the sweep direction, then to [0, 2pi).
  if (s.sweep < 0.0)
    t = -t;
  while (t < 0.0) t += 2.0 * kPi;
  while (t >= 2.0 * kPi) t -= 2.0 * kPi;
  if (t <= sweepMag) {
    const double radial = dc - s.radius;
    return radial * radial;  // perpendicular foot lands on the arc
  }
  // Outside the span: nearest of the two endpoints.
  const double e0x = s.cx + s.radius * std::cos(s.startAngle);
  const double e0y = s.cy + s.radius * std::sin(s.startAngle);
  const double e1x = s.cx + s.radius * std::cos(s.startAngle + s.sweep);
  const double e1y = s.cy + s.radius * std::sin(s.startAngle + s.sweep);
  const double d0 = (px - e0x) * (px - e0x) + (py - e0y) * (py - e0y);
  const double d1 = (px - e1x) * (px - e1x) + (py - e1y) * (py - e1y);
  return std::min(d0, d1);
}

double BulgeSegmentLength(double x0, double y0, double x1, double y1, double bulge) {
  const BulgeArcSpan a = BulgeArc(x0, y0, x1, y1, bulge);
  if (!a.valid)
    return std::hypot(x1 - x0, y1 - y0);
  return std::fabs(a.sweep) * a.radius;
}

double BulgePart(double bulge, double part) { return bulge == 0.0 ? 0.0 : std::tan(std::atan(bulge) * part); }

BulgePoint PointOnBulgeSegment(double x0, double y0, double x1, double y1, double bulge, double fraction) {
  const double dx = x1 - x0, dy = y1 - y0;
  const double half = 2.0 * std::atan(bulge);  // half the arc's angle, signed
  if (std::fabs(half) < 1e-12)
    return {x0 + dx * fraction, y0 + dy * fraction, fraction};
  // The chord to a point part way round turns off the full chord by half the angle still to run.
  const double scale = std::sin(half * fraction) / std::sin(half);
  const double turn = -half * (1.0 - fraction);
  const double c = std::cos(turn) * scale, s = std::sin(turn) * scale;
  return {x0 + dx * c - dy * s, y0 + dx * s + dy * c, fraction};
}

BulgePoint ClosestPointOnBulgeSegment(double x0, double y0, double x1, double y1, double bulge, double px, double py) {
  constexpr double kPi = 3.14159265358979323846;
  const BulgeArcSpan arc = BulgeArc(x0, y0, x1, y1, bulge);
  double fraction = 0.0;
  if (arc.valid) {
    double along = std::atan2(py - arc.cy, px - arc.cx) - arc.startAngle;
    if (arc.sweep < 0.0)
      along = -along;
    along = std::fmod(along, 2.0 * kPi);
    if (along < 0.0)
      along += 2.0 * kPi;
    const double sweep = std::fabs(arc.sweep);
    if (along <= sweep)
      fraction = along / sweep;
    else
      fraction = std::hypot(px - x1, py - y1) < std::hypot(px - x0, py - y0) ? 1.0 : 0.0;
  } else {
    const double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    fraction = len2 > 0.0 ? std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.0, 1.0) : 0.0;
  }
  if (fraction >= 1.0)
    return {x1, y1, 1.0};
  return PointOnBulgeSegment(x0, y0, x1, y1, bulge, fraction);
}

double SignedPlanArea(const double* xyz, std::size_t vertexCount, const double* bulges, std::size_t bulgeCount) {
  double area = 0.0;
  for (std::size_t i = 0; i < vertexCount; ++i) {
    const double* a = xyz + i * 3;
    const double* b = xyz + (i + 1) % vertexCount * 3;
    // Measured from the first corner, so large coordinates do not swamp a small area.
    area += 0.5 * ((a[0] - xyz[0]) * (b[1] - xyz[1]) - (b[0] - xyz[0]) * (a[1] - xyz[1]));
    const double bulge = i < bulgeCount ? bulges[i] : 0.0;
    if (bulge == 0.0)
      continue;
    // The strip between the arc and its chord: R^2 (angle - sin angle) / 2.
    const double angle = 4.0 * std::atan(bulge), a2 = angle * angle;
    const double dx = b[0] - a[0], dy = b[1] - a[1], half = std::sin(angle / 2.0);
    const double beyond = std::fabs(angle) < 0.1 ? angle * a2 / 6.0 * (1.0 - a2 / 20.0 * (1.0 - a2 / 42.0 * (1.0 - a2 / 72.0)))
                                                 : angle - std::sin(angle);
    if (half != 0.0)
      area += (dx * dx + dy * dy) * beyond / (8.0 * half * half);
  }
  return area;
}

void AppendLineSeg3(std::vector<float>& out, double x0, double y0, double z, double x1, double y1) {
  out.push_back(static_cast<float>(x0));
  out.push_back(static_cast<float>(y0));
  out.push_back(static_cast<float>(z));
  out.push_back(static_cast<float>(x1));
  out.push_back(static_cast<float>(y1));
  out.push_back(static_cast<float>(z));
}

void AppendArcLineSegments(std::vector<float>& out, double cx, double cy, double r, double startRad, double sweepRad,
                           int segments, double z) {
  if (r <= 1e-12 || segments < 1)
    return;
  for (int i = 0; i < segments; ++i) {
    const double u0 = static_cast<double>(i) / static_cast<double>(segments);
    const double u1 = static_cast<double>(i + 1) / static_cast<double>(segments);
    const double t0 = startRad + sweepRad * u0;
    const double t1 = startRad + sweepRad * u1;
    double wx0 = 0.;
    double wy0 = 0.;
    double wx1 = 0.;
    double wy1 = 0.;
    CirclePointWorld(cx, cy, r, t0, &wx0, &wy0);
    CirclePointWorld(cx, cy, r, t1, &wx1, &wy1);
    AppendLineSeg3(out, wx0, wy0, z, wx1, wy1);
  }
}

void AppendEllipseLineSegments(std::vector<float>& out, double cx, double cy, double majVx, double majVy, double ratio,
                               int segments, double z) {
  const double ma = std::hypot(majVx, majVy);
  if (ma < 1e-12 || segments < 1)
    return;
  const double ux = majVx / ma;
  const double uy = majVy / ma;
  const double px = -uy;
  const double py = ux;
  const double mb = ma * ratio;
  constexpr double kTwoPi = 6.283185307179586;
  for (int i = 0; i < segments; ++i) {
    const double u0 = kTwoPi * static_cast<double>(i) / static_cast<double>(segments);
    const double u1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(segments);
    const double c0 = std::cos(u0);
    const double s0 = std::sin(u0);
    const double c1 = std::cos(u1);
    const double s1 = std::sin(u1);
    const double x0 = cx + ux * (ma * c0) + px * (mb * s0);
    const double y0 = cy + uy * (ma * c0) + py * (mb * s0);
    const double x1 = cx + ux * (ma * c1) + px * (mb * s1);
    const double y1 = cy + uy * (ma * c1) + py * (mb * s1);
    AppendLineSeg3(out, x0, y0, z, x1, y1);
  }
}

void ExpandExtents(double x, double y, double* mnX, double* mxX, double* mnY, double* mxY, bool* any) {
  if (!any || !mnX || !mxX || !mnY || !mxY)
    return;
  if (!*any) {
    *mnX = *mxX = x;
    *mnY = *mxY = y;
    *any = true;
  } else {
    *mnX = std::min(*mnX, x);
    *mxX = std::max(*mxX, x);
    *mnY = std::min(*mnY, y);
    *mxY = std::max(*mxY, y);
  }
}

double RevisionCloudArcPerChord() {
  const double theta = 4.0 * std::atan(kRevisionCloudBulge);
  return theta / (2.0 * std::sin(theta * 0.5));
}

bool BuildRevisionCloud(const std::vector<double>& xyIn, double arcLength, bool reverse,
                        std::vector<double>* outXy, std::vector<double>* outBulge, std::string* why) {
  auto fail = [&](const char* msg) {
    if (why)
      *why = msg;
    return false;
  };
  if (!(arcLength > 0.0) || !std::isfinite(arcLength))
    return fail("the arc length must be a positive number");

  // The corners, with a repeated point (including the path closing back onto its start) dropped:
  // a zero-length edge has no scallops and no direction.
  std::vector<double> xy;
  for (std::size_t i = 0; i + 1 < xyIn.size(); i += 2) {
    if (!std::isfinite(xyIn[i]) || !std::isfinite(xyIn[i + 1]))
      return fail("a corner is not a finite number");
    if (!xy.empty() && std::hypot(xyIn[i] - xy[xy.size() - 2], xyIn[i + 1] - xy.back()) < 1e-9)
      continue;
    xy.push_back(xyIn[i]);
    xy.push_back(xyIn[i + 1]);
  }
  if (xy.size() >= 6 && std::hypot(xy[0] - xy[xy.size() - 2], xy[1] - xy.back()) < 1e-9) {
    xy.pop_back();
    xy.pop_back();
  }
  const std::size_t n = xy.size() / 2;
  if (n < 3)
    return fail("a cloud needs at least three corners");

  // Shoelace: the sign says which way round the path runs, which is what decides which side of
  // the travel direction is OUTSIDE. A positive DXF bulge swings to the right of travel, and the
  // outside of a counter-clockwise path is on its right.
  double area2 = 0.0;
  double extent = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i + 1) % n;
    area2 += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
    extent = std::max(extent, std::hypot(xy[2 * j] - xy[2 * i], xy[2 * j + 1] - xy[2 * i + 1]));
  }
  if (std::fabs(area2) < 1e-9 * extent * extent)
    return fail("the path encloses no area");
  const double bulge = ((area2 > 0.0) != reverse ? 1.0 : -1.0) * kRevisionCloudBulge;

  // A scallop is an arc, longer than the chord it spans by a fixed factor, so the chord is cut
  // to fit the arc length rather than the other way round.
  const double arcPerChord = RevisionCloudArcPerChord();

  std::vector<int> counts(n);
  long long total = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i + 1) % n;
    const double d = std::hypot(xy[2 * j] - xy[2 * i], xy[2 * j + 1] - xy[2 * i + 1]);
    const double k = std::ceil(d * arcPerChord / arcLength - 1e-9);
    if (k > static_cast<double>(kRevisionCloudMaxScallops))
      return fail("that arc length is too small for this path; the cloud would be enormous");
    counts[i] = std::max(1, static_cast<int>(k));
    total += counts[i];
    if (total > kRevisionCloudMaxScallops)
      return fail("that arc length is too small for this path; the cloud would be enormous");
  }

  std::vector<double> oxy;
  std::vector<double> ob;
  oxy.reserve(static_cast<std::size_t>(total) * 2);
  ob.reserve(static_cast<std::size_t>(total));
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t j = (i + 1) % n;
    for (int s = 0; s < counts[i]; ++s) {
      const double t = static_cast<double>(s) / counts[i];
      oxy.push_back(xy[2 * i] + (xy[2 * j] - xy[2 * i]) * t);
      oxy.push_back(xy[2 * i + 1] + (xy[2 * j + 1] - xy[2 * i + 1]) * t);
      ob.push_back(bulge);
    }
  }
  if (outXy)
    *outXy = std::move(oxy);
  if (outBulge)
    *outBulge = std::move(ob);
  return true;
}
