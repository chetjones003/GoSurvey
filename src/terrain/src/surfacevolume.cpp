#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <GoSurvey/Terrain/tinbuild.hpp>

#include <GoSurvey/Geometry/TriangleGridIndex.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

TinSpatialIndex BuildTinSpatialIndex(const std::vector<double>& vertsXyz,
                                     const std::vector<std::uint32_t>& indices) {
  return geometry::BuildTriangleGridIndex(vertsXyz, indices);
}

bool TinElevationAtIndexed(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
                           const TinSpatialIndex& index, double x, double y, double* outZ, size_t* outTri) {
  if (!outZ || index.empty())
    return false;
  const int c = std::clamp(static_cast<int>((x - index.minX) / index.cellSize), 0, index.cols - 1);
  const int r = std::clamp(static_cast<int>((y - index.minY) / index.cellSize), 0, index.rows - 1);
  const auto& bucket = index.cells[static_cast<size_t>(r) * static_cast<size_t>(index.cols) + static_cast<size_t>(c)];
  for (std::uint32_t triOrdinal : bucket) {
    const size_t t = static_cast<size_t>(triOrdinal) * 3;
    if (t + 2 >= indices.size())
      continue;
    if (TinTriangleElevationAt(vertsXyz, indices[t], indices[t + 1], indices[t + 2], x, y, outZ)) {
      if (outTri)
        *outTri = static_cast<size_t>(triOrdinal);
      return true;
    }
  }
  return false;
}

namespace {

struct PlanPoint {
  double x = 0.0, y = 0.0;
};

double Cross(const PlanPoint& a, const PlanPoint& b, double x, double y) {
  return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

/// A triangle, counter-clockwise in plan, with its plan box.
struct PlanTriangle {
  PlanPoint p[3];
  double z[3] = {};
  double area2 = 0.0;
  double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;

  [[nodiscard]] double ElevationAt(double x, double y) const {
    const double u = Cross(p[2], p[0], x, y) / area2, v = Cross(p[0], p[1], x, y) / area2;
    return z[0] + u * (z[1] - z[0]) + v * (z[2] - z[0]);
  }
};

/// False for a triangle with a bad index or no plan area.
bool ReadTriangle(const std::vector<double>& verts, const std::vector<std::uint32_t>& indices, size_t ordinal,
                  PlanTriangle* out) {
  for (size_t k = 0; k < 3; ++k) {
    const size_t v = static_cast<size_t>(indices[ordinal * 3 + k]) * 3;
    if (v + 2 >= verts.size())
      return false;
    out->p[k] = {verts[v], verts[v + 1]};
    out->z[k] = verts[v + 2];
  }
  out->area2 = Cross(out->p[0], out->p[1], out->p[2].x, out->p[2].y);
  if (out->area2 < 0.0) {
    std::swap(out->p[1], out->p[2]);
    std::swap(out->z[1], out->z[2]);
    out->area2 = -out->area2;
  }
  std::tie(out->minX, out->maxX) = std::minmax({out->p[0].x, out->p[1].x, out->p[2].x});
  std::tie(out->minY, out->maxY) = std::minmax({out->p[0].y, out->p[1].y, out->p[2].y});
  return out->area2 > 0.0;
}

using PlanPolygon = std::vector<PlanPoint>;

/// Keeps the part of convex \p poly inside the counter-clockwise convex \p window.
void ClipConvex(PlanPolygon* poly, const PlanPoint* window, size_t count, PlanPolygon* scratch) {
  for (size_t e = 0; e < count && !poly->empty(); ++e) {
    const PlanPoint& a = window[e];
    const PlanPoint& b = window[(e + 1) % count];
    if (a.x == b.x && a.y == b.y)
      continue;
    scratch->clear();
    PlanPoint from = poly->back();
    double sFrom = Cross(a, b, from.x, from.y);
    for (const PlanPoint& to : *poly) {
      const double sTo = Cross(a, b, to.x, to.y);
      if ((sFrom < 0.0 && sTo > 0.0) || (sFrom > 0.0 && sTo < 0.0)) {
        const double t = sFrom / (sFrom - sTo);
        scratch->push_back({from.x + t * (to.x - from.x), from.y + t * (to.y - from.y)});
      }
      if (sTo >= 0.0)
        scratch->push_back(to);
      from = to;
      sFrom = sTo;
    }
    poly->swap(*scratch);
  }
}

/// A trapezoid with level top and bottom: the ring cut at every corner's northing.
struct RingCell {
  PlanPoint p[4];
  double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
};

/// Cuts any ring, however bent, into convex cells, sorted south to north. Even-odd, as TinPointInPolygon is.
std::vector<RingCell> CutRing(const std::vector<std::pair<double, double>>& ring) {
  const size_t n = ring.size();
  std::vector<double> levels;
  for (const auto& p : ring)
    levels.push_back(p.second);
  for (size_t i = 0; i < n; ++i) {  // a ring that crosses itself is cut at the crossing too
    const PlanPoint a{ring[i].first, ring[i].second}, b{ring[(i + 1) % n].first, ring[(i + 1) % n].second};
    for (size_t j = i + 2; j < n; ++j) {
      const PlanPoint c{ring[j].first, ring[j].second}, d{ring[(j + 1) % n].first, ring[(j + 1) % n].second};
      const double sc = Cross(a, b, c.x, c.y), sd = Cross(a, b, d.x, d.y);
      if (sc * sd < 0.0 && Cross(c, d, a.x, a.y) * Cross(c, d, b.x, b.y) < 0.0)
        levels.push_back(c.y + sc / (sc - sd) * (d.y - c.y));
    }
  }
  std::sort(levels.begin(), levels.end());
  levels.erase(std::unique(levels.begin(), levels.end()), levels.end());

  struct Side {
    double middle, low, high;
  };
  std::vector<RingCell> cells;
  std::vector<Side> sides;
  for (size_t k = 0; k + 1 < levels.size(); ++k) {
    const double y0 = levels[k], y1 = levels[k + 1], ym = 0.5 * (y0 + y1);
    sides.clear();
    for (size_t i = 0; i < n; ++i) {
      const auto& a = ring[i];
      const auto& b = ring[(i + 1) % n];
      if ((a.second > ym) == (b.second > ym))
        continue;
      const auto at = [&](double y) {
        if (y == a.second) return a.first;
        if (y == b.second) return b.first;
        return a.first + (y - a.second) / (b.second - a.second) * (b.first - a.first);
      };
      sides.push_back({at(ym), at(y0), at(y1)});
    }
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.middle < b.middle; });
    for (size_t i = 0; i + 1 < sides.size(); i += 2) {
      const Side& l = sides[i];
      const Side& r = sides[i + 1];
      cells.push_back({{{l.low, y0}, {r.low, y0}, {r.high, y1}, {l.high, y1}},
                       std::min(l.low, l.high), std::max(r.low, r.high), y0, y1});
    }
  }
  return cells;
}

/// Differences below this many feet are double rounding in the plane arithmetic, not a cut or a fill.
constexpr double kSameElevationFt = 1.0e-9;

}  // namespace

void ForEachSurfaceOverlap(const std::vector<double>& baseVertsXyz, const std::vector<std::uint32_t>& baseIndices,
                           const std::vector<double>& compVertsXyz, const std::vector<std::uint32_t>& compIndices,
                           const std::vector<std::pair<double, double>>* clipRingXy,
                           const std::function<void(const std::vector<SurfaceOverlapPoint>&)>& visit) {
  const geometry::PlanBounds a = geometry::ComputePlanBounds(baseVertsXyz);
  const geometry::PlanBounds b = geometry::ComputePlanBounds(compVertsXyz);
  if (!a.hasAny || !b.hasAny || a.minX >= b.maxX || b.minX >= a.maxX || a.minY >= b.maxY || b.minY >= a.maxY)
    return;
  const TinSpatialIndex grid = BuildTinSpatialIndex(compVertsXyz, compIndices);
  if (grid.empty())
    return;
  const bool haveClip = clipRingXy && clipRingXy->size() >= 3;
  const std::vector<RingCell> ringCells = haveClip ? CutRing(*clipRingXy) : std::vector<RingCell>{};

  const auto colOf = [&grid](double x) {
    return std::clamp(static_cast<int>((x - grid.minX) / grid.cellSize), 0, grid.cols - 1);
  };
  const auto rowOf = [&grid](double y) {
    return std::clamp(static_cast<int>((y - grid.minY) / grid.cellSize), 0, grid.rows - 1);
  };
  std::vector<PlanTriangle> comp(compIndices.size() / 3);
  std::vector<char> usable(comp.size(), 0);
  for (size_t t = 0; t < comp.size(); ++t)
    usable[t] = ReadTriangle(compVertsXyz, compIndices, t, &comp[t]) ? 1 : 0;

  std::vector<size_t> lastSeenBy(comp.size(), 0);  // base ordinal + 1, so a triangle in two cells is met once
  PlanPolygon piece, scratch;
  std::vector<PlanPolygon> windows;
  std::vector<SurfaceOverlapPoint> corners;
  for (size_t t = 0; t < baseIndices.size() / 3; ++t) {
    PlanTriangle base;
    if (!ReadTriangle(baseVertsXyz, baseIndices, t, &base) || base.maxX <= b.minX || base.minX >= b.maxX ||
        base.maxY <= b.minY || base.minY >= b.maxY)
      continue;
    windows.clear();
    if (!haveClip) {
      windows.push_back({base.p[0], base.p[1], base.p[2]});
    } else {
      auto cell = std::partition_point(ringCells.begin(), ringCells.end(),
                                       [&](const RingCell& c) { return c.maxY <= base.minY; });
      for (; cell != ringCells.end() && cell->minY < base.maxY; ++cell) {
        if (cell->maxX <= base.minX || cell->minX >= base.maxX)
          continue;
        piece = {base.p[0], base.p[1], base.p[2]};
        ClipConvex(&piece, cell->p, 4, &scratch);
        if (piece.size() >= 3)
          windows.push_back(piece);
      }
    }
    if (windows.empty())
      continue;
    const int c0 = colOf(base.minX), c1 = colOf(base.maxX), r0 = rowOf(base.minY), r1 = rowOf(base.maxY);
    for (int r = r0; r <= r1; ++r) {
      for (int c = c0; c <= c1; ++c) {
        for (const std::uint32_t o :
             grid.cells[static_cast<size_t>(r) * static_cast<size_t>(grid.cols) + static_cast<size_t>(c)]) {
          if (lastSeenBy[o] == t + 1)
            continue;
          lastSeenBy[o] = t + 1;
          const PlanTriangle& other = comp[o];
          if (!usable[o] || other.maxX <= base.minX || other.minX >= base.maxX || other.maxY <= base.minY ||
              other.minY >= base.maxY)
            continue;
          for (const PlanPolygon& window : windows) {
            piece = window;
            ClipConvex(&piece, other.p, 3, &scratch);
            if (piece.size() < 3)
              continue;
            corners.clear();
            for (const PlanPoint& p : piece)
              corners.push_back({p.x, p.y, base.ElevationAt(p.x, p.y), other.ElevationAt(p.x, p.y)});
            visit(corners);
          }
        }
      }
    }
  }
}

SurfaceVolumeResult ComputeSurfaceVolume(const std::vector<double>& baseVertsXyz,
                                         const std::vector<std::uint32_t>& baseIndices,
                                         const std::vector<double>& compVertsXyz,
                                         const std::vector<std::uint32_t>& compIndices,
                                         std::vector<float>* outCutTrianglesXyz,
                                         std::vector<float>* outFillTrianglesXyz,
                                         const std::vector<std::pair<double, double>>* clipRingXy) {
  SurfaceVolumeResult out;

  struct Corner {
    double x = 0.0, y = 0.0, d = 0.0, zb = 0.0;
  };

  const auto emitTri = [](std::vector<float>* dest, const Corner& a, const Corner& b, const Corner& c) {
    if (!dest)
      return;
    for (const Corner* p : {&a, &b, &c})
      dest->insert(dest->end(), {static_cast<float>(p->x), static_cast<float>(p->y), static_cast<float>(p->zb)});
  };

  const auto lerpCorner = [](const Corner& a, const Corner& b) {  // where the difference is zero
    const double u = a.d / (a.d - b.d);
    return Corner{a.x + u * (b.x - a.x), a.y + u * (b.y - a.y), 0.0, a.zb + u * (b.zb - a.zb)};
  };

  const auto addSameSign = [&](const Corner& a, const Corner& b, const Corner& c, bool cut) {
    const double area = 0.5 * std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
    if (!(area > 0.0))
      return;
    const double volume = std::fabs(a.d + b.d + c.d) / 3.0 * area;
    (cut ? out.cutFt3 : out.fillFt3) += volume;
    (cut ? out.cutAreaFt2 : out.fillAreaFt2) += area;
    emitTri(cut ? outCutTrianglesXyz : outFillTrianglesXyz, a, b, c);
  };

  const auto addPrismTri = [&](const Corner& p0, const Corner& p1, const Corner& p2) {
    out.commonAreaFt2 += 0.5 * std::fabs((p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x));
    const int nPos = (p0.d > 0.0 ? 1 : 0) + (p1.d > 0.0 ? 1 : 0) + (p2.d > 0.0 ? 1 : 0);
    const int nNeg = (p0.d < 0.0 ? 1 : 0) + (p1.d < 0.0 ? 1 : 0) + (p2.d < 0.0 ? 1 : 0);
    if (nPos == 0 && nNeg == 0)
      return;
    if (nNeg == 0 || nPos == 0) {
      addSameSign(p0, p1, p2, nNeg == 0);
      return;
    }
    // Split on the zero line. The odd corner is the only one on its side; a corner ON the line goes with the others.
    const Corner v[3] = {p0, p1, p2};
    const bool oddIsCut = nPos == 1;
    int odd = 0;
    while (!(oddIsCut ? v[odd].d > 0.0 : v[odd].d < 0.0))
      ++odd;
    const Corner& o = v[odd];
    const Corner& a = v[(odd + 1) % 3];
    const Corner& b = v[(odd + 2) % 3];
    const Corner ca = lerpCorner(o, a);
    const Corner cb = lerpCorner(o, b);
    addSameSign(o, ca, cb, oddIsCut);
    addSameSign(ca, a, b, !oddIsCut);
    addSameSign(ca, b, cb, !oddIsCut);
  };

  std::vector<Corner> corners;
  ForEachSurfaceOverlap(baseVertsXyz, baseIndices, compVertsXyz, compIndices, clipRingXy,
                        [&](const std::vector<SurfaceOverlapPoint>& piece) {
                          corners.clear();
                          for (const SurfaceOverlapPoint& p : piece) {
                            const double d = p.zBase - p.zComparison;
                            corners.push_back({p.x, p.y, std::fabs(d) < kSameElevationFt ? 0.0 : d, p.zBase});
                          }
                          for (size_t i = 1; i + 1 < corners.size(); ++i)
                            addPrismTri(corners[0], corners[i], corners[i + 1]);
                        });

  // Surfaces that only share an edge can overlap by a hair of double rounding; that is not common ground.
  if (out.commonAreaFt2 < 1.0e-6)
    return SurfaceVolumeResult{};
  out.overlapped = true;
  out.netFt3 = out.fillFt3 - out.cutFt3;
  return out;
}
