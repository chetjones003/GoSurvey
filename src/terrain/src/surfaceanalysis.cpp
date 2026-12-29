#include <GoSurvey/Terrain/surfaceanalysis.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace {

/// The triangle's plane normal, as the cross product of two edge vectors. Its length is twice the
/// triangle's area, so a zero-length normal is exactly the degenerate case — collinear or coincident
/// corners — and is tested for by length rather than by comparing the corners to each other.
void PlaneNormal(const AnalysisTriangle& t, double* nx, double* ny, double* nz) {
  const double ux = t.x1 - t.x0, uy = t.y1 - t.y0, uz = t.z1 - t.z0;
  const double vx = t.x2 - t.x0, vy = t.y2 - t.y0, vz = t.z2 - t.z0;
  *nx = uy * vz - uz * vy;
  *ny = uz * vx - ux * vz;
  *nz = ux * vy - uy * vx;
}

} // namespace

double TriangleCentroidZ(const AnalysisTriangle& t) {
  return (t.z0 + t.z1 + t.z2) / 3.0;
}

double TrianglePlaneSlopePct(const AnalysisTriangle& t) {
  double nx = 0.0, ny = 0.0, nz = 0.0;
  PlaneNormal(t, &nx, &ny, &nz);

  const double horiz = std::sqrt(nx * nx + ny * ny);
  if (horiz == 0.0 && nz == 0.0)
    return 0.0;  // Degenerate: no plane, so no grade. Drawn flat, never given an arbitrary steepness.
  if (nz == 0.0)
    return std::numeric_limits<double>::infinity();  // Vertical face — see the header.

  // The plane's gradient is (-nx/nz, -ny/nz); its magnitude is rise over run, which is grade.
  return 100.0 * horiz / std::abs(nz);
}

bool TriangleDownhillDirection(const AnalysisTriangle& t, double flatGradePct, double* outDx,
                               double* outDy) {
  if (!outDx || !outDy)
    return false;

  double nx = 0.0, ny = 0.0, nz = 0.0;
  PlaneNormal(t, &nx, &ny, &nz);
  if (nz == 0.0)
    return false;  // Degenerate or vertical: no plane to fall down, or no XY direction to fall in.

  // Downhill is the negated gradient, (nx/nz, ny/nz). Dividing by the SIGNED nz is what makes the
  // answer independent of winding: reversing the corner order negates the whole normal, and the two
  // sign flips cancel.
  const double dx = nx / nz;
  const double dy = ny / nz;

  // The magnitude of that vector IS the grade (rise over run), so the flatness test costs nothing
  // extra and is expressed in the units ASSUMPTION-2 chose — percent, not vector length.
  const double len = std::sqrt(dx * dx + dy * dy);
  const double gradePct = 100.0 * len;
  // At or below the threshold is flat: the constant names the grade a drawing stops meaning to show
  // a direction for, so the boundary value is on the flat side of it. Written as a negated `>` so a
  // NaN grade is rejected too, which the comparison spelled the other way round would admit.
  if (!(gradePct > flatGradePct))
    return false;

  *outDx = dx / len;
  *outDy = dy / len;
  return true;
}

bool TriangleDownhillAspectDeg(const AnalysisTriangle& t, double flatGradePct, double* outDeg) {
  if (!outDeg)
    return false;
  double dx = 0.0, dy = 0.0;
  if (!TriangleDownhillDirection(t, flatGradePct, &dx, &dy))
    return false;
  // atan2(east, north): 0 along +Y, +90 along +X.
  double deg = std::atan2(dx, dy) * (180.0 / 3.14159265358979323846);
  if (deg < 0.0)
    deg += 360.0;
  *outDeg = deg;
  return true;
}

int AssignBand(double value, const std::vector<double>& upperBounds) {
  if (upperBounds.empty())
    return -1;

  // upper_bound returns the first bound strictly GREATER than the value, which is precisely the
  // half-open rule: a value sitting exactly on a breakpoint is not less than it, so it lands in the
  // band above. The rule is the search, rather than a chain of comparisons that has to re-state it.
  const auto it = std::upper_bound(upperBounds.begin(), upperBounds.end(), value);
  if (it != upperBounds.end())
    return static_cast<int>(it - upperBounds.begin());

  // Past the end: only the table's own maximum still has a band, because the topmost band is closed
  // at its top. Anything above it is outside the table and says so.
  if (value == upperBounds.back())
    return static_cast<int>(upperBounds.size()) - 1;
  return -1;
}

std::vector<TinSurfaceSpike> DetectTinSurfaceSpikes(const std::vector<double>& vertsXyz,
                                                    const std::vector<std::uint32_t>& indices,
                                                    double minGradePct, double minNeighborRatio) {
  std::vector<TinSurfaceSpike> spikes;
  const std::size_t vCount = vertsXyz.size() / 3;
  const std::size_t tCount = indices.size() / 3;
  if (vCount < 4 || tCount < 2 || !(minGradePct > 0.0) || !(minNeighborRatio > 0.0)) return spikes;

  std::vector<double> triGrade(tCount, 0.0);
  std::vector<std::vector<std::size_t>> vertTris(vCount);
  std::vector<std::vector<std::uint32_t>> vertNeighbors(vCount);

  auto addNeighbor = [&](std::uint32_t u, std::uint32_t v) {
    auto& nbrs = vertNeighbors[u];
    if (std::find(nbrs.begin(), nbrs.end(), v) == nbrs.end()) nbrs.push_back(v);
  };

  for (std::size_t t = 0; t < tCount; ++t) {
    const std::uint32_t i0 = indices[t * 3 + 0];
    const std::uint32_t i1 = indices[t * 3 + 1];
    const std::uint32_t i2 = indices[t * 3 + 2];
    if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
    AnalysisTriangle tri{vertsXyz[i0 * 3 + 0], vertsXyz[i0 * 3 + 1], vertsXyz[i0 * 3 + 2],
                         vertsXyz[i1 * 3 + 0], vertsXyz[i1 * 3 + 1], vertsXyz[i1 * 3 + 2],
                         vertsXyz[i2 * 3 + 0], vertsXyz[i2 * 3 + 1], vertsXyz[i2 * 3 + 2]};
    const double g = TrianglePlaneSlopePct(tri);
    triGrade[t] = std::isfinite(g) ? g : 1e6;
    vertTris[i0].push_back(t);
    vertTris[i1].push_back(t);
    vertTris[i2].push_back(t);
    addNeighbor(i0, i1);
    addNeighbor(i0, i2);
    addNeighbor(i1, i0);
    addNeighbor(i1, i2);
    addNeighbor(i2, i0);
    addNeighbor(i2, i1);
  }

  std::unordered_map<std::uint64_t, std::vector<std::size_t>> edgeTris;
  edgeTris.reserve(tCount * 3);
  auto edgeKey = [](std::uint32_t a, std::uint32_t b) -> std::uint64_t {
    const std::uint64_t lo = std::min(a, b);
    const std::uint64_t hi = std::max(a, b);
    return (lo << 32) | hi;
  };
  for (std::size_t t = 0; t < tCount; ++t) {
    const std::uint32_t i0 = indices[t * 3 + 0];
    const std::uint32_t i1 = indices[t * 3 + 1];
    const std::uint32_t i2 = indices[t * 3 + 2];
    if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
    edgeTris[edgeKey(i0, i1)].push_back(t);
    edgeTris[edgeKey(i1, i2)].push_back(t);
    edgeTris[edgeKey(i2, i0)].push_back(t);
  }

  for (std::uint32_t v = 0; v < static_cast<std::uint32_t>(vCount); ++v) {
    const auto& inc = vertTris[v];
    const auto& nbrs = vertNeighbors[v];
    if (inc.empty() || nbrs.size() < 2) continue;

    double maxIncGrade = 0.0;
    for (std::size_t t : inc) maxIncGrade = std::max(maxIncGrade, triGrade[t]);
    if (maxIncGrade < minGradePct) continue;

    std::unordered_set<std::size_t> incSet(inc.begin(), inc.end());
    std::unordered_set<std::size_t> outerSet;
    for (std::size_t t : inc) {
      const std::uint32_t i0 = indices[t * 3 + 0];
      const std::uint32_t i1 = indices[t * 3 + 1];
      const std::uint32_t i2 = indices[t * 3 + 2];
      for (const auto& k : {edgeKey(i0, i1), edgeKey(i1, i2), edgeKey(i2, i0)}) {
        const auto it = edgeTris.find(k);
        if (it == edgeTris.end()) continue;
        for (std::size_t nt : it->second) {
          if (incSet.find(nt) == incSet.end()) outerSet.insert(nt);
        }
      }
    }
    if (outerSet.empty()) continue;

    std::vector<double> outerGrades;
    outerGrades.reserve(outerSet.size());
    for (std::size_t nt : outerSet) outerGrades.push_back(triGrade[nt]);
    std::sort(outerGrades.begin(), outerGrades.end());
    const double medianOuter = outerGrades[outerGrades.size() / 2];
    const double baseline = std::max(medianOuter, 1.0);
    if (maxIncGrade < minNeighborRatio * baseline) continue;

    std::vector<double> nbrZs;
    nbrZs.reserve(nbrs.size());
    for (std::uint32_t nb : nbrs) nbrZs.push_back(vertsXyz[nb * 3 + 2]);
    std::sort(nbrZs.begin(), nbrZs.end());
    const double medianNbrZ = nbrZs[nbrZs.size() / 2];
    const double vz = vertsXyz[v * 3 + 2];
    const double vDelta = vz - medianNbrZ;
    bool strictlyOutsideNeighbors = true;
    double minGap = std::numeric_limits<double>::infinity();
    for (double nz : nbrZs) {
      if ((vDelta > 0.0 && vz <= nz) || (vDelta < 0.0 && vz >= nz)) {
        strictlyOutsideNeighbors = false;
        break;
      }
      minGap = std::min(minGap, std::fabs(vz - nz));
    }
    if (!strictlyOutsideNeighbors || !(minGap > 1e-3)) continue;

    TinSurfaceSpike sp;
    sp.vertexIndex = v;
    sp.x = vertsXyz[v * 3 + 0];
    sp.y = vertsXyz[v * 3 + 1];
    sp.z = vz;
    sp.maxGradePct = maxIncGrade;
    sp.neighborMedianGradePct = medianOuter;
    sp.elevDeltaFromNeighbors = vDelta;
    spikes.push_back(sp);
  }

  return spikes;
}
