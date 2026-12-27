#include "GoSurvey/PointCloud/CylinderFit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <limits>

namespace cylinderfit {

namespace {

/// Symmetric 3x3 eigen-decomposition via the cyclic Jacobi method. `m` is read/written in place as
/// the rotation sweeps converge it toward diagonal; `eigenvectors` accumulates the rotations
/// (columns are the eigenvectors, matching `m`'s final diagonal order). Small, fixed problem size —
/// hand-written rather than a dependency, per REQ-300.
void JacobiEigenSymmetric3x3(std::array<std::array<double, 3>, 3> &m,
                              std::array<std::array<double, 3>, 3> &eigenvectors) {
  eigenvectors = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
  for (int sweep = 0; sweep < 50; ++sweep) {
    double offDiagSum = std::fabs(m[0][1]) + std::fabs(m[0][2]) + std::fabs(m[1][2]);
    if (offDiagSum < 1e-14) break;
    for (int p = 0; p < 2; ++p) {
      for (int q = p + 1; q < 3; ++q) {
        if (std::fabs(m[p][q]) < 1e-15) continue;
        const double theta = (m[q][q] - m[p][p]) / (2.0 * m[p][q]);
        const double t = (theta >= 0 ? 1.0 : -1.0) /
                         (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
        const double c = 1.0 / std::sqrt(t * t + 1.0);
        const double s = t * c;
        const double mpp = m[p][p], mqq = m[q][q], mpq = m[p][q];
        m[p][p] = mpp - t * mpq;
        m[q][q] = mqq + t * mpq;
        m[p][q] = m[q][p] = 0.0;
        for (int i = 0; i < 3; ++i) {
          if (i != p && i != q) {
            const double mip = m[i][p], miq = m[i][q];
            m[i][p] = m[p][i] = c * mip - s * miq;
            m[i][q] = m[q][i] = s * mip + c * miq;
          }
          const double vip = eigenvectors[i][p], viq = eigenvectors[i][q];
          eigenvectors[i][p] = c * vip - s * viq;
          eigenvectors[i][q] = s * vip + c * viq;
        }
      }
    }
  }
}

}  // namespace

FitResult FitCylinderAxisLeastSquares(const std::vector<double> &pointsXyz,
                                       const FitParams &params) {
  FitResult result;
  const int n = static_cast<int>(pointsXyz.size() / 3);
  if (n < params.minPoints) return result;

  double cx = 0, cy = 0, cz = 0;
  for (int i = 0; i < n; ++i) {
    cx += pointsXyz[i * 3 + 0];
    cy += pointsXyz[i * 3 + 1];
    cz += pointsXyz[i * 3 + 2];
  }
  cx /= n;
  cy /= n;
  cz /= n;

  std::array<std::array<double, 3>, 3> cov{};
  for (int i = 0; i < n; ++i) {
    const double dx = pointsXyz[i * 3 + 0] - cx;
    const double dy = pointsXyz[i * 3 + 1] - cy;
    const double dz = pointsXyz[i * 3 + 2] - cz;
    cov[0][0] += dx * dx;
    cov[0][1] += dx * dy;
    cov[0][2] += dx * dz;
    cov[1][1] += dy * dy;
    cov[1][2] += dy * dz;
    cov[2][2] += dz * dz;
  }
  cov[1][0] = cov[0][1];
  cov[2][0] = cov[0][2];
  cov[2][1] = cov[1][2];
  for (auto &row : cov)
    for (double &v : row) v /= n;

  std::array<std::array<double, 3>, 3> eigenvectors{};
  JacobiEigenSymmetric3x3(cov, eigenvectors);

  int dominant = 0;
  for (int i = 1; i < 3; ++i)
    if (cov[i][i] > cov[dominant][dominant]) dominant = i;

  double ax = eigenvectors[0][dominant];
  double ay = eigenvectors[1][dominant];
  double az = eigenvectors[2][dominant];
  const double axisLen = std::sqrt(ax * ax + ay * ay + az * az);
  if (axisLen < 1e-12) return result;  // degenerate: no dominant direction (points near-coincident)
  ax /= axisLen;
  ay /= axisLen;
  az /= axisLen;

  // Coordinates of a point against the present axis: u and v across it, t along it.
  double ux = 0, uy = 0, uz = 0, vx = 0, vy = 0, vz = 0;
  const auto setFrame = [&] {
    ux = std::abs(ax) < 0.9 ? 1.0 : 0.0, uy = 1.0 - ux, uz = 0.0;
    const double along = ux * ax + uy * ay;
    ux -= along * ax, uy -= along * ay, uz -= along * az;
    const double length = std::sqrt(ux * ux + uy * uy + uz * uz);
    ux /= length, uy /= length, uz /= length;
    vx = ay * uz - az * uy, vy = az * ux - ax * uz, vz = ax * uy - ay * ux;
  };
  const auto local = [&](int i) {
    const double dx = pointsXyz[i * 3 + 0] - cx;
    const double dy = pointsXyz[i * 3 + 1] - cy;
    const double dz = pointsXyz[i * 3 + 2] - cz;
    return std::array<double, 3>{dx * ux + dy * uy + dz * uz, dx * vx + dy * vy + dz * vz, dx * ax + dy * ay + dz * az};
  };

  // The axis goes through the centre of the circle that fits the points across it, not through their
  // centroid: a scanner rarely sees all the way round a pipe, and the centroid of the seen side is off
  // centre. This is the least-squares circle u^2 + v^2 = A u + B v + C.
  setFrame();
  double suu = 0, svv = 0, suv = 0, suq = 0, svq = 0;
  for (int i = 0; i < n; ++i) {
    const auto [u, v, t] = local(i);
    const double q = u * u + v * v;
    suu += u * u;
    svv += v * v;
    suv += u * v;
    suq += u * q;
    svq += v * q;
  }
  const double det = suu * svv - suv * suv;
  if (!(det > 1e-9 * (suu + svv) * (suu + svv))) return result;  // flat or collinear across the axis
  const double offU = 0.5 * (suq * svv - svq * suv) / det;
  const double offV = 0.5 * (svq * suu - suq * suv) / det;
  double radius = std::sqrt(offU * offU + offV * offV + (suu + svv) / n);
  cx += offU * ux + offV * vx;
  cy += offU * uy + offV * vy;
  cz += offU * uz + offV * vz;

  // The eigenvector is a poor direction when the seen piece is about as long as it is wide, so settle
  // direction, centre and radius together: Gauss-Newton on (distance from the axis - radius). After a
  // few passes each point is weighed by how far off it is against the typical point, so a flange or a
  // hanger at the end of the piece does not tip the axis.
  std::vector<double> misses(n);
  double typical = 0.0;
  for (int pass = 0; pass < 60; ++pass) {
    std::array<std::array<double, 6>, 5> m{};
    for (int i = 0; i < n; ++i) {
      const auto [u, v, t] = local(i);
      const double d = std::hypot(u, v);
      misses[i] = std::abs(d - radius);
      if (d < 1e-12) continue;
      const double off = pass < 4 ? 0.0 : (d - radius) / typical;
      const double weight = 1.0 / (1.0 + off * off);
      const std::array<double, 5> g{-u / d, -v / d, -u * t / d, -v * t / d, -1.0};
      for (int r = 0; r < 5; ++r) {
        for (int c = 0; c < 5; ++c) m[r][c] += weight * g[r] * g[c];
        m[r][5] -= weight * g[r] * (d - radius);
      }
    }
    std::nth_element(misses.begin(), misses.begin() + n / 2, misses.end());
    typical = std::max(3.0 * misses[n / 2], 1e-4 * std::abs(radius) + 1e-12);
    for (int k = 0; k < 5; ++k) {  // Gauss-Jordan with row pivoting
      int pivot = k;
      for (int r = k + 1; r < 5; ++r)
        if (std::abs(m[r][k]) > std::abs(m[pivot][k])) pivot = r;
      if (std::abs(m[pivot][k]) < 1e-12 * n) return result;  // the points do not pin a cylinder down
      std::swap(m[k], m[pivot]);
      for (int r = 0; r < 5; ++r) {
        if (r == k) continue;
        const double f = m[r][k] / m[k][k];
        for (int c = k; c < 6; ++c) m[r][c] -= f * m[k][c];
      }
    }
    std::array<double, 5> step{};
    double size = 0.0;
    for (int k = 0; k < 5; ++k) {
      step[k] = m[k][5] / m[k][k];
      size += std::abs(step[k]);
    }
    if (!std::isfinite(size)) return result;
    // Far from the answer a full step can overshoot, so none leans the axis more than about 15 degrees.
    const double lean = std::hypot(step[2], step[3]), take = lean > 0.27 ? 0.27 / lean : 1.0;
    for (double& value : step) value *= take;
    cx += step[0] * ux + step[1] * vx;
    cy += step[0] * uy + step[1] * vy;
    cz += step[0] * uz + step[1] * vz;
    ax += step[2] * ux + step[3] * vx;
    ay += step[2] * uy + step[3] * vy;
    az += step[2] * uz + step[3] * vz;
    radius += step[4];
    const double length = std::sqrt(ax * ax + ay * ay + az * az);
    ax /= length;
    ay /= length;
    az /= length;
    setFrame();
    if (pass > 4 && size < 1e-9) break;
  }
  if (!(radius > 1e-9)) return result;

  // How far the points miss the fitted cylinder, how far the points reach from their own middle, and the
  // extent along the axis.
  double meanRx = 0, meanRy = 0, meanRz = 0;
  double axialMin = std::numeric_limits<double>::max();
  double axialMax = std::numeric_limits<double>::lowest();
  std::vector<std::array<double, 3>> across(n);
  for (int i = 0; i < n; ++i) {
    const double dx = pointsXyz[i * 3 + 0] - cx;
    const double dy = pointsXyz[i * 3 + 1] - cy;
    const double dz = pointsXyz[i * 3 + 2] - cz;
    const double t = dx * ax + dy * ay + dz * az;
    across[i] = {dx - t * ax, dy - t * ay, dz - t * az};
    const auto& [rx, ry, rz] = across[i];
    meanRx += rx;
    meanRy += ry;
    meanRz += rz;
    axialMin = std::min(axialMin, t);
    axialMax = std::max(axialMax, t);
  }
  meanRx /= n;
  meanRy /= n;
  meanRz /= n;
  double sumSqResidual = 0, reach2 = 0;
  for (const auto& [rx, ry, rz] : across) {
    const double d = std::sqrt(rx * rx + ry * ry + rz * rz) - radius;
    sumSqResidual += d * d;
    const double ox = rx - meanRx, oy = ry - meanRy, oz = rz - meanRz;
    reach2 = std::max(reach2, ox * ox + oy * oy + oz * oz);
  }
  const double rms = std::sqrt(sumSqResidual / n);
  if (rms > params.maxResidualToRadiusRatio * radius) return result;
  // A nearly flat patch fits a huge circle. Trust the centre only when the points reach about as far
  // from their middle as the radius, which takes roughly 135 degrees of the pipe.
  if (radius * radius > 1.05 * reach2) return result;

  result.ok = true;
  result.axisX = ax;
  result.axisY = ay;
  result.axisZ = az;
  result.centerX = cx;
  result.centerY = cy;
  result.centerZ = cz;
  result.radius = radius;
  result.rmsResidual = rms;
  result.p0X = cx + ax * axialMin;
  result.p0Y = cy + ay * axialMin;
  result.p0Z = cz + az * axialMin;
  result.p1X = cx + ax * axialMax;
  result.p1Y = cy + ay * axialMax;
  result.p1Z = cz + az * axialMax;
  return result;
}

}  // namespace cylinderfit
