#pragma once

#include <array>
#include <cmath>

namespace pointcloud::detail {

/// Symmetric 3x3 eigen-decomposition via the cyclic Jacobi method. `m` is read/written in place as
/// the rotation sweeps converge it toward diagonal; `eigenvectors` accumulates the rotations
/// (columns are the eigenvectors, matching `m`'s final diagonal order). Small, fixed problem size, so
/// written by hand rather than taken from a library.
inline void JacobiEigenSymmetric3x3(std::array<std::array<double, 3>, 3> &m,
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

}  // namespace pointcloud::detail
