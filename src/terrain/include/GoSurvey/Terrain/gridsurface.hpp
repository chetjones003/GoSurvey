#pragma once

/// Grid storage helpers and display-TIN tessellation (REQ-137).

#include <cstdint>
#include <string>
#include <vector>

#include <GoSurvey/Terrain/tinbuild.hpp>

[[nodiscard]] bool GridIndexValid(int cols, int rows, const std::vector<double>& z);

/// Bilinear elevation. False when the point is outside the grid rectangle or the grid is malformed.
[[nodiscard]] bool GridElevationAt(double originX, double originY, double spacingX, double spacingY, int cols,
                                   int rows, const std::vector<double>& z, double x, double y, double* outZ);

/// Two triangles per cell. Empty result when the grid is smaller than 2×2 or Z is the wrong length.
void GridBuildDisplayTin(double originX, double originY, double spacingX, double spacingY, int cols, int rows,
                         const std::vector<double>& z, TinBuildResult* out);

/// Comparison minus base at shared nodes. False when layouts disagree or no pair of finite Z values
/// overlap.
[[nodiscard]] bool GridVolumeSubtract(double originX, double originY, double spacingX, double spacingY, int cols,
                                      int rows, const std::vector<double>& baseZ, const std::vector<double>& compZ,
                                      std::vector<double>* outZ, std::string* why);
