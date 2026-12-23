#include <GoSurvey/Terrain/surfacequery.hpp>

#include <GoSurvey/Terrain/surfaceanalysis.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>

#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] double GradeToAngleDeg(double pct) {
  if (!std::isfinite(pct))
    return 90.0;
  return std::atan(pct / 100.0) * 180.0 / kPi;
}

}  // namespace

TinSurfaceQuery::TinSurfaceQuery(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices)
    : verts_(&vertsXyz), indices_(&indices), index_(BuildTinSpatialIndex(vertsXyz, indices)) {}

bool TinSurfaceQuery::triangleAt(double x, double y, double* outZ, size_t* outTri) const {
  if (!verts_ || !indices_ || !outZ)
    return false;
  if (!index_.empty())
    return TinElevationAtIndexed(*verts_, *indices_, index_, x, y, outZ, outTri);
  for (size_t t = 0; t + 2 < indices_->size(); t += 3) {
    if (TinTriangleElevationAt(*verts_, (*indices_)[t], (*indices_)[t + 1], (*indices_)[t + 2], x, y, outZ)) {
      if (outTri)
        *outTri = t / 3;
      return true;
    }
  }
  return false;
}

bool TinSurfaceQuery::elevationAt(double x, double y, double* outZ) const {
  return triangleAt(x, y, outZ, nullptr);
}

bool TinSurfaceQuery::slopePercentAt(double x, double y, double* outPct) const {
  if (!outPct || !verts_ || !indices_)
    return false;
  double z = 0.0;
  size_t tri = 0;
  if (!triangleAt(x, y, &z, &tri))
    return false;
  const size_t t = tri * 3;
  const std::uint32_t ia = (*indices_)[t], ib = (*indices_)[t + 1], ic = (*indices_)[t + 2];
  AnalysisTriangle a;
  a.x0 = (*verts_)[ia * 3 + 0];
  a.y0 = (*verts_)[ia * 3 + 1];
  a.z0 = (*verts_)[ia * 3 + 2];
  a.x1 = (*verts_)[ib * 3 + 0];
  a.y1 = (*verts_)[ib * 3 + 1];
  a.z1 = (*verts_)[ib * 3 + 2];
  a.x2 = (*verts_)[ic * 3 + 0];
  a.y2 = (*verts_)[ic * 3 + 1];
  a.z2 = (*verts_)[ic * 3 + 2];
  *outPct = TrianglePlaneSlopePct(a);
  return std::isfinite(*outPct);
}

bool TinSurfaceQuery::slopeAngleDegAt(double x, double y, double* outDeg) const {
  double pct = 0.0;
  if (!slopePercentAt(x, y, &pct) || !outDeg)
    return false;
  *outDeg = GradeToAngleDeg(pct);
  return true;
}

bool TinSurfaceQuery::aspectDegAt(double x, double y, double* outDeg) const {
  if (!outDeg || !verts_ || !indices_)
    return false;
  double z = 0.0;
  size_t tri = 0;
  if (!triangleAt(x, y, &z, &tri))
    return false;
  const size_t t = tri * 3;
  const std::uint32_t ia = (*indices_)[t], ib = (*indices_)[t + 1], ic = (*indices_)[t + 2];
  AnalysisTriangle a;
  a.x0 = (*verts_)[ia * 3 + 0];
  a.y0 = (*verts_)[ia * 3 + 1];
  a.z0 = (*verts_)[ia * 3 + 2];
  a.x1 = (*verts_)[ib * 3 + 0];
  a.y1 = (*verts_)[ib * 3 + 1];
  a.z1 = (*verts_)[ib * 3 + 2];
  a.x2 = (*verts_)[ic * 3 + 0];
  a.y2 = (*verts_)[ic * 3 + 1];
  a.z2 = (*verts_)[ic * 3 + 2];
  return TriangleDownhillAspectDeg(a, 1.0e-6, outDeg);  // a sheet drained at 0.05% still falls one way
}

