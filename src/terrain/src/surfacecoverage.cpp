#include <GoSurvey/Terrain/surfacecoverage.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

inline std::uint64_t UndirectedEdgeKey(std::uint32_t a, std::uint32_t b) {
  const std::uint32_t lo = (a < b) ? a : b;
  const std::uint32_t hi = (a < b) ? b : a;
  return (static_cast<std::uint64_t>(lo) << 32) | static_cast<std::uint64_t>(hi);
}

inline std::uint64_t DirectedEdgeKey(std::uint32_t from, std::uint32_t to) {
  return (static_cast<std::uint64_t>(from) << 32) | static_cast<std::uint64_t>(to);
}

inline bool ValidVertex(const std::vector<double>& vertsXyz, std::uint32_t idx) {
  const std::size_t base = static_cast<std::size_t>(idx) * 3u;
  if (base + 2u >= vertsXyz.size()) return false;
  return std::isfinite(vertsXyz[base]) && std::isfinite(vertsXyz[base + 1u]) &&
         std::isfinite(vertsXyz[base + 2u]);
}

inline double Cross2D(double ax, double ay, double bx, double by, double cx, double cy) {
  return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

inline double ComputeMetricValue(SurfaceCoverageMetric metric, double e0, double e1, double e2, double area) {
  const double maxE = std::max({e0, e1, e2});
  switch (metric) {
    case SurfaceCoverageMetric::MaxEdgeLength:
      return maxE;
    case SurfaceCoverageMetric::Circumradius: {
      // Exact maximum 2D distance from any point inside the triangle to its nearest vertex
      // (clipped Voronoi covering radius of the triangle).
      // Sort edge lengths so a <= b <= c (c is the longest edge opposite the largest angle).
      double a = e0, b = e1, c = e2;
      if (a > b) std::swap(a, b);
      if (b > c) std::swap(b, c);
      if (a > b) std::swap(a, b);
      const double a2 = a * a, b2 = b * b, c2 = c * c;
      if (a2 + b2 < c2) {
        // Obtuse triangle: the circumcenter lies outside the longest edge c, so the two
        // perpendicular bisectors of sides a and b cross edge c at distinct points at distances
        // d_a = a^2*c / (a^2 + c^2 - b^2) and d_b = b^2*c / (b^2 + c^2 - a^2) from their
        // respective endpoints. The larger of those two is the exact Voronoi covering radius.
        const double denomA = a2 + c2 - b2;
        const double denomB = b2 + c2 - a2;
        const double dA = (denomA > 1e-18) ? (a2 * c) / denomA : (0.5 * a);
        const double dB = (denomB > 1e-18) ? (b2 * c) / denomB : (0.5 * b);
        return std::max(dA, dB);
      }
      if (area <= 1e-12) return 0.5 * c;
      return (a * b * c) / (4.0 * area);
    }
    case SurfaceCoverageMetric::TriangleArea:
      return area;
    case SurfaceCoverageMetric::AspectRatio: {
      // Dimensionless quality ratio R / (2 * r) = a*b*c*(a+b+c) / (16 * Area^2).
      // Equals 1.0 for an equilateral triangle and grows unboundedly for thin slivers.
      if (area <= 1e-12) return std::numeric_limits<double>::infinity();
      const double perim = e0 + e1 + e2;
      return (e0 * e1 * e2 * perim) / (16.0 * area * area);
    }
  }
  return maxE;
}

double RingSignedArea2D(const std::vector<std::array<double, 3>>& ring) {
  if (ring.size() < 3) return 0.0;
  double sum = 0.0;
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const auto& a = ring[i];
    const auto& b = ring[(i + 1) % ring.size()];
    sum += a[0] * b[1] - b[0] * a[1];
  }
  return 0.5 * sum;
}

double VertexLoopSignedArea2D(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& loop) {
  if (loop.size() < 3) return 0.0;
  double sum = 0.0;
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const std::uint32_t a = loop[i];
    const std::uint32_t b = loop[(i + 1) % loop.size()];
    sum += vertsXyz[a * 3u] * vertsXyz[b * 3u + 1u] - vertsXyz[b * 3u] * vertsXyz[a * 3u + 1u];
  }
  return 0.5 * sum;
}

std::vector<std::vector<std::uint32_t>> TraceBoundaryVertexLoops(
    const std::vector<double>& vertsXyz,
    const std::unordered_map<std::uint64_t, int>& halfEdgeMultiplicity) {
  std::vector<std::vector<std::uint32_t>> vertLoops;
  if (halfEdgeMultiplicity.empty()) return vertLoops;

  struct OutEdge {
    std::uint32_t to = 0;
    bool used = false;
  };
  std::unordered_map<std::uint32_t, std::vector<OutEdge>> outgoing;
  std::vector<std::uint32_t> startVertices;
  outgoing.reserve(halfEdgeMultiplicity.size());
  std::size_t totalHalfEdges = 0;
  for (const auto& [key, count] : halfEdgeMultiplicity) {
    if (count <= 0) continue;
    const auto u = static_cast<std::uint32_t>(key >> 32);
    const auto v = static_cast<std::uint32_t>(key & 0xFFFFFFFFu);
    auto& list = outgoing[u];
    if (list.empty()) startVertices.push_back(u);
    for (int k = 0; k < count; ++k) list.push_back({v, false});
    totalHalfEdges += static_cast<std::size_t>(count);
  }
  std::sort(startVertices.begin(), startVertices.end());

  auto chooseNextEdge = [&](std::uint32_t prevV, std::uint32_t curV, std::vector<OutEdge>& edges) -> int {
    int chosen = -1;
    double bestTurn = std::numeric_limits<double>::infinity();
    const double cx = vertsXyz[curV * 3u], cy = vertsXyz[curV * 3u + 1u];
    const double inAng = std::atan2(cy - vertsXyz[prevV * 3u + 1u], cx - vertsXyz[prevV * 3u]);
    for (std::size_t i = 0; i < edges.size(); ++i) {
      if (edges[i].used) continue;
      if (edges.size() == 1u) return static_cast<int>(i);
      const std::uint32_t nxt = edges[i].to;
      const double outAng = std::atan2(vertsXyz[nxt * 3u + 1u] - cy, vertsXyz[nxt * 3u] - cx);
      constexpr double kCoveragePi = 3.14159265358979323846;
      double turn = inAng + kCoveragePi - outAng;
      while (turn <= 0.0) turn += 2.0 * kCoveragePi;
      while (turn > 2.0 * kCoveragePi) turn -= 2.0 * kCoveragePi;
      if (turn < bestTurn) {
        bestTurn = turn;
        chosen = static_cast<int>(i);
      }
    }
    return chosen;
  };

  for (std::uint32_t startV : startVertices) {
    auto sIt = outgoing.find(startV);
    if (sIt == outgoing.end()) continue;
    for (std::size_t ei = 0; ei < sIt->second.size(); ++ei) {
      if (sIt->second[ei].used) continue;
      sIt->second[ei].used = true;

      std::vector<std::uint32_t> vertLoop;
      vertLoop.push_back(startV);
      std::uint32_t prevV = startV;
      std::uint32_t curV = sIt->second[ei].to;
      const std::size_t maxSteps = totalHalfEdges + 4u;
      std::size_t steps = 0;
      bool closed = false;

      while (steps++ < maxSteps) {
        if (curV == startV) {
          closed = true;
          break;
        }
        vertLoop.push_back(curV);
        auto it = outgoing.find(curV);
        if (it == outgoing.end()) break;
        const int nextIdx = chooseNextEdge(prevV, curV, it->second);
        if (nextIdx < 0) break;
        it->second[static_cast<std::size_t>(nextIdx)].used = true;
        prevV = curV;
        curV = it->second[static_cast<std::size_t>(nextIdx)].to;
      }

      if (closed && vertLoop.size() >= 3u) {
        vertLoops.push_back(std::move(vertLoop));
      }
    }
  }
  return vertLoops;
}

}  // namespace

void DefaultSurfaceCoverageThresholds(SurfaceCoverageMetric metric, double metersPerUnit,
                                      double* outGood, double* outPoor) {
  const double mpu = (std::isfinite(metersPerUnit) && metersPerUnit > 1e-9) ? metersPerUnit : 0.3048;
  const double feetPerUnit = mpu / 0.3048;
  const double unitsPerFoot = (feetPerUnit > 1e-9) ? (1.0 / feetPerUnit) : 1.0;

  double good = 50.0;
  double poor = 100.0;
  switch (metric) {
    case SurfaceCoverageMetric::MaxEdgeLength:
      good = 50.0 * unitsPerFoot;
      poor = 100.0 * unitsPerFoot;
      break;
    case SurfaceCoverageMetric::Circumradius:
      good = 30.0 * unitsPerFoot;
      poor = 60.0 * unitsPerFoot;
      break;
    case SurfaceCoverageMetric::TriangleArea:
      good = 1000.0 * unitsPerFoot * unitsPerFoot;
      poor = 4000.0 * unitsPerFoot * unitsPerFoot;
      break;
    case SurfaceCoverageMetric::AspectRatio:
      good = 2.5;
      poor = 5.0;
      break;
  }
  // Round to clean numbers for display (e.g. 15 m / 30 m instead of 15.24 / 30.48).
  if (metric != SurfaceCoverageMetric::AspectRatio && std::fabs(mpu - 1.0) < 1e-4) {
    if (metric == SurfaceCoverageMetric::MaxEdgeLength) { good = 15.0; poor = 30.0; }
    else if (metric == SurfaceCoverageMetric::Circumradius) { good = 10.0; poor = 20.0; }
    else if (metric == SurfaceCoverageMetric::TriangleArea) { good = 100.0; poor = 400.0; }
  }
  if (outGood) *outGood = good;
  if (outPoor) *outPoor = poor;
}

const char* SurfaceCoverageMetricLabel(SurfaceCoverageMetric metric) {
  switch (metric) {
    case SurfaceCoverageMetric::MaxEdgeLength: return "Max Edge Length";
    case SurfaceCoverageMetric::Circumradius: return "Distance to Shot";
    case SurfaceCoverageMetric::TriangleArea: return "Triangle Area";
    case SurfaceCoverageMetric::AspectRatio: return "Aspect Ratio";
  }
  return "Max Edge Length";
}

SurfaceCoverageReport EvaluateSurfaceCoverage(
    const std::vector<double>& vertsXyz,
    const std::vector<std::uint32_t>& indices,
    const SurfaceCoverageSettings& settings) {
  SurfaceCoverageReport rep;
  const std::size_t triCount = indices.size() / 3u;
  if (triCount == 0 || vertsXyz.size() < 9u) return rep;

  rep.totalTriangles = static_cast<int>(triCount);
  rep.triangleTiers.assign(triCount, SurfaceCoverageTier::Excluded);
  rep.triangleValues.assign(triCount, 0.0);

  // Pass 1: trace external boundary loops via CCW directed half-edge cancellation so outer-hull
  // perimeter edges (CCW, positive signed area) are separated from internal holes / hide boundaries
  // (CW, negative signed area).
  std::unordered_set<std::uint64_t> outerHullEdges;
  if (settings.excludeOuterHull) {
    std::unordered_map<std::uint64_t, int> boundaryHalfEdges;
    boundaryHalfEdges.reserve(triCount * 2u);
    auto addHalfEdge = [&](std::uint32_t u, std::uint32_t v) {
      const std::uint64_t rev = DirectedEdgeKey(v, u);
      if (const auto rIt = boundaryHalfEdges.find(rev); rIt != boundaryHalfEdges.end() && rIt->second > 0) {
        --rIt->second;
        if (rIt->second == 0) boundaryHalfEdges.erase(rIt);
        return;
      }
      ++boundaryHalfEdges[DirectedEdgeKey(u, v)];
    };
    for (std::size_t t = 0; t < triCount; ++t) {
      std::uint32_t ia = indices[t * 3u + 0u];
      std::uint32_t ib = indices[t * 3u + 1u];
      std::uint32_t ic = indices[t * 3u + 2u];
      if (!ValidVertex(vertsXyz, ia) || !ValidVertex(vertsXyz, ib) || !ValidVertex(vertsXyz, ic)) continue;
      if (ia == ib || ib == ic || ic == ia) continue;
      const double cross = Cross2D(vertsXyz[ia * 3u], vertsXyz[ia * 3u + 1u],
                                   vertsXyz[ib * 3u], vertsXyz[ib * 3u + 1u],
                                   vertsXyz[ic * 3u], vertsXyz[ic * 3u + 1u]);
      if (cross < 0.0) std::swap(ib, ic);
      addHalfEdge(ia, ib);
      addHalfEdge(ib, ic);
      addHalfEdge(ic, ia);
    }
    const auto loops = TraceBoundaryVertexLoops(vertsXyz, boundaryHalfEdges);
    for (const auto& loop : loops) {
      if (VertexLoopSignedArea2D(vertsXyz, loop) <= 1e-9) continue;  // Internal hole (CW) — do not exclude.
      for (std::size_t i = 0; i < loop.size(); ++i) {
        outerHullEdges.insert(UndirectedEdgeKey(loop[i], loop[(i + 1) % loop.size()]));
      }
    }
  }

  const double goodT = std::max(0.0, std::isfinite(settings.goodThreshold) ? settings.goodThreshold : 0.0);
  const double poorT = std::max(goodT, std::isfinite(settings.poorThreshold) ? settings.poorThreshold : goodT);

  std::vector<double> evaluatedVals;
  evaluatedVals.reserve(triCount);

  // Pass 2: evaluate every triangle's quality value, area, and tier.
  for (std::size_t t = 0; t < triCount; ++t) {
    const std::uint32_t ia = indices[t * 3u + 0u];
    const std::uint32_t ib = indices[t * 3u + 1u];
    const std::uint32_t ic = indices[t * 3u + 2u];
    if (!ValidVertex(vertsXyz, ia) || !ValidVertex(vertsXyz, ib) || !ValidVertex(vertsXyz, ic)) continue;
    if (ia == ib || ib == ic || ic == ia) continue;

    const double x0 = vertsXyz[ia * 3u + 0u], y0 = vertsXyz[ia * 3u + 1u];
    const double x1 = vertsXyz[ib * 3u + 0u], y1 = vertsXyz[ib * 3u + 1u];
    const double x2 = vertsXyz[ic * 3u + 0u], y2 = vertsXyz[ic * 3u + 1u];

    const double e0 = std::hypot(x1 - x0, y1 - y0);
    const double e1 = std::hypot(x2 - x1, y2 - y1);
    const double e2 = std::hypot(x0 - x2, y0 - y2);
    const double area = 0.5 * std::fabs(Cross2D(x0, y0, x1, y1, x2, y2));
    const double val = ComputeMetricValue(settings.metric, e0, e1, e2, area);

    rep.triangleValues[t] = val;
    rep.totalArea += area;

    bool isHull = false;
    if (settings.excludeOuterHull) {
      isHull = (outerHullEdges.count(UndirectedEdgeKey(ia, ib)) > 0) ||
               (outerHullEdges.count(UndirectedEdgeKey(ib, ic)) > 0) ||
               (outerHullEdges.count(UndirectedEdgeKey(ic, ia)) > 0);
    }
    if (isHull) {
      rep.triangleTiers[t] = SurfaceCoverageTier::Excluded;
      ++rep.excludedHullTriangles;
      continue;
    }

    ++rep.evaluatedTriangles;
    rep.evaluatedArea += area;
    evaluatedVals.push_back(val);
    if (val > rep.worstValue) rep.worstValue = val;

    if (val <= goodT) {
      rep.triangleTiers[t] = SurfaceCoverageTier::Good;
      ++rep.goodTriangles;
      rep.goodArea += area;
    } else if (val <= poorT) {
      rep.triangleTiers[t] = SurfaceCoverageTier::Marginal;
      ++rep.marginalTriangles;
      rep.marginalArea += area;
    } else {
      rep.triangleTiers[t] = SurfaceCoverageTier::Poor;
      ++rep.poorTriangles;
      rep.poorArea += area;
    }
  }

  if (rep.evaluatedArea > 1e-12) {
    rep.goodAreaPercent = 100.0 * rep.goodArea / rep.evaluatedArea;
    rep.marginalAreaPercent = 100.0 * rep.marginalArea / rep.evaluatedArea;
    rep.poorAreaPercent = 100.0 * rep.poorArea / rep.evaluatedArea;
  }
  if (!evaluatedVals.empty()) {
    const std::size_t mid = evaluatedVals.size() / 2u;
    std::nth_element(evaluatedVals.begin(), evaluatedVals.begin() + static_cast<std::ptrdiff_t>(mid),
                     evaluatedVals.end());
    rep.medianValue = evaluatedVals[mid];
  }

  if (rep.poorTriangles > 0) {
    const auto rings = ExtractSurfaceCoveragePoorBoundaries(vertsXyz, indices, rep);
    int outerRegions = 0;
    for (const auto& ring : rings) {
      if (RingSignedArea2D(ring) > 1e-9) ++outerRegions;
    }
    rep.poorRegionCount = (outerRegions > 0) ? outerRegions : static_cast<int>(rings.size());
  }

  return rep;
}

std::vector<std::vector<std::array<double, 3>>> ExtractSurfaceCoveragePoorBoundaries(
    const std::vector<double>& vertsXyz,
    const std::vector<std::uint32_t>& indices,
    const SurfaceCoverageReport& report) {
  std::vector<std::vector<std::array<double, 3>>> loops;
  const std::size_t triCount = std::min(indices.size() / 3u, report.triangleTiers.size());
  if (triCount == 0 || report.poorTriangles == 0) return loops;

  // Emit CCW directed half-edges for every Poor triangle and cancel opposite shared interior edges.
  std::unordered_map<std::uint64_t, int> halfEdgeMultiplicity;
  halfEdgeMultiplicity.reserve(static_cast<std::size_t>(report.poorTriangles) * 3u);

  auto addHalfEdge = [&](std::uint32_t u, std::uint32_t v) {
    const std::uint64_t rev = DirectedEdgeKey(v, u);
    if (const auto rIt = halfEdgeMultiplicity.find(rev); rIt != halfEdgeMultiplicity.end() && rIt->second > 0) {
      --rIt->second;
      if (rIt->second == 0) halfEdgeMultiplicity.erase(rIt);
      return;
    }
    ++halfEdgeMultiplicity[DirectedEdgeKey(u, v)];
  };

  for (std::size_t t = 0; t < triCount; ++t) {
    if (report.triangleTiers[t] != SurfaceCoverageTier::Poor) continue;
    std::uint32_t ia = indices[t * 3u + 0u];
    std::uint32_t ib = indices[t * 3u + 1u];
    std::uint32_t ic = indices[t * 3u + 2u];
    if (!ValidVertex(vertsXyz, ia) || !ValidVertex(vertsXyz, ib) || !ValidVertex(vertsXyz, ic)) continue;
    if (ia == ib || ib == ic || ic == ia) continue;

    const double cross = Cross2D(vertsXyz[ia * 3u], vertsXyz[ia * 3u + 1u],
                                 vertsXyz[ib * 3u], vertsXyz[ib * 3u + 1u],
                                 vertsXyz[ic * 3u], vertsXyz[ic * 3u + 1u]);
    if (cross < 0.0) std::swap(ib, ic);
    addHalfEdge(ia, ib);
    addHalfEdge(ib, ic);
    addHalfEdge(ic, ia);
  }

  if (halfEdgeMultiplicity.empty()) return loops;

  const auto vertLoops = TraceBoundaryVertexLoops(vertsXyz, halfEdgeMultiplicity);
  for (const auto& vertLoop : vertLoops) {
    std::vector<std::array<double, 3>> ring;
    ring.reserve(vertLoop.size());
    for (std::uint32_t vid : vertLoop) {
      ring.push_back({vertsXyz[vid * 3u + 0u], vertsXyz[vid * 3u + 1u], vertsXyz[vid * 3u + 2u]});
    }
    if (std::fabs(RingSignedArea2D(ring)) > 1e-9) {
      loops.push_back(std::move(ring));
    }
  }

  return loops;
}
