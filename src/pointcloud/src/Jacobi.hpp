#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace pointcloud::detail {

/// Eigen-decomposition of a small symmetric matrix by the cyclic Jacobi method. `m` is read/written in place as
/// the rotation sweeps converge it toward diagonal; `eigenvectors` accumulates the rotations
/// (columns are the eigenvectors, matching `m`'s final diagonal order). Small, fixed problem size, so
/// written by hand rather than taken from a library. Numbers near 1 are expected: it stops at a fixed size.
template <std::size_t N>
void JacobiEigenSymmetric(std::array<std::array<double, N>, N> &m, std::array<std::array<double, N>, N> &eigenvectors) {
  eigenvectors = {};
  for (std::size_t i = 0; i < N; ++i) eigenvectors[i][i] = 1.0;
  for (int sweep = 0; sweep < 50; ++sweep) {
    double offDiagSum = 0.0;
    for (std::size_t p = 0; p < N; ++p)
      for (std::size_t q = p + 1; q < N; ++q) offDiagSum += std::fabs(m[p][q]);
    if (offDiagSum < 1e-14) break;
    for (std::size_t p = 0; p + 1 < N; ++p) {
      for (std::size_t q = p + 1; q < N; ++q) {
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
        for (std::size_t i = 0; i < N; ++i) {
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
