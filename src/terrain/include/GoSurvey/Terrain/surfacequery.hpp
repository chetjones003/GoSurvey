#pragma once

/// Elevation / slope / aspect of a triangulated surface (REQ-137). Pure util: no document types.

#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <cstdint>
#include <vector>

struct SurfaceProfileSample {
  double station = 0.0;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  bool onSurface = false;
};

class ISurfaceQuery {
public:
  virtual ~ISurfaceQuery() = default;
  [[nodiscard]] virtual bool elevationAt(double x, double y, double* outZ) const = 0;
  [[nodiscard]] virtual bool slopePercentAt(double x, double y, double* outPct) const = 0;
  [[nodiscard]] virtual bool slopeAngleDegAt(double x, double y, double* outDeg) const = 0;
  [[nodiscard]] virtual bool aspectDegAt(double x, double y, double* outDeg) const = 0;
};

class TinSurfaceQuery final : public ISurfaceQuery {
public:
  TinSurfaceQuery(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices);
  [[nodiscard]] bool elevationAt(double x, double y, double* outZ) const override;
  [[nodiscard]] bool slopePercentAt(double x, double y, double* outPct) const override;
  [[nodiscard]] bool slopeAngleDegAt(double x, double y, double* outDeg) const override;
  [[nodiscard]] bool aspectDegAt(double x, double y, double* outDeg) const override;

private:
  const std::vector<double>* verts_ = nullptr;
  const std::vector<std::uint32_t>* indices_ = nullptr;
  TinSpatialIndex index_;
  [[nodiscard]] bool triangleAt(double x, double y, double* outZ, size_t* outTri) const;
};

