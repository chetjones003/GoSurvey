#pragma once

#include "CadCommands.hpp"

#include <GoSurvey/Geometry/spline.hpp>

#include <cmath>
#include <string>
#include <vector>

/// Every shape in the answer keys, put in a drawing and given with what a surveyor would get for it by hand (issue #1908).
namespace handmath {

struct Shape {
  SelectedEntity entity;
  std::string length, area;             ///< "" where the shape has none.
  long long e = 0, n = 0, radius = 0;   ///< Centre and radius in thousandths, where it has them.
  std::string major, minor;
  long long sweep = 0;                  ///< Tenths of a second.
};

inline EntityAttributes Attrs(std::uint64_t id) {
  EntityAttributes a;
  a.id = id;
  a.layer = "0";
  return a;
}

/// Adds them all to \p d, whose own origin is taken off as it is for anything drawn.
inline std::vector<Shape> AddShapes(DrawingContent& d) {
  constexpr double kTenth = 3.14159265358979323846 / 6480000.0;
  const auto X = [&](double e) { return e - d.worldDocumentOriginX; };
  const auto Y = [&](double n) { return n - d.worldDocumentOriginY; };
  using T = SelectedEntity::Type;
  std::vector<Shape> all;
  std::uint64_t id = 50000;
  const auto add = [&](T type, size_t index) -> Shape& {
    all.push_back({});
    all.back().entity = {type, static_cast<int>(index)};
    return all.back();
  };
#define ROUND(x, y, mils, around, area_)                                                     \
  {                                                                                       \
    d.pushCircle(CadCircleRecord{X((x) / 1000.0), Y((y) / 1000.0), 0.0, (mils) / 1000.0});   \
    d.userCircleAttrs.push_back(Attrs(++id));                                             \
    Shape& s = add(T::Circle, d.circleCount() - 1);                                       \
    s.e = x, s.n = y, s.radius = mils, s.length = #around, s.area = #area_;                  \
  }
#define BEND(x, y, mils, from, turn, along)                                                  \
  {                                                                                       \
    CadArc a;                                                                             \
    a.cx = X((x) / 1000.0), a.cy = Y((y) / 1000.0), a.r = (mils) / 1000.0;                   \
    a.startRad = (from) * kTenth, a.sweepRad = (turn) * kTenth;                           \
    d.userArcs.push_back(a);                                                              \
    d.userArcAttrs.push_back(Attrs(++id));                                                \
    Shape& s = add(T::Arc, d.userArcs.size() - 1);                                        \
    s.e = x, s.n = y, s.radius = mils, s.sweep = turn, s.length = #along;                    \
  }
#define OVAL(x, y, dx, dy, share, from, turn, major_, minor_, along, area_)               \
  {                                                                                       \
    CadEllipse a;                                                                         \
    a.cx = X((x) / 1000.0), a.cy = Y((y) / 1000.0), a.majVx = (dx) / 1000.0, a.majVy = (dy) / 1000.0; \
    a.ratio = (share) / 1000.0, a.startRad = (from) * kTenth, a.sweepRad = (turn) * kTenth; \
    d.userEllipses.push_back(a);                                                          \
    d.userEllAttrs.push_back(Attrs(++id));                                                \
    Shape& s = add(T::Ellipse, d.userEllipses.size() - 1);                                \
    s.e = x, s.n = y, s.sweep = turn, s.major = #major_, s.minor = #minor_, s.length = #along, s.area = #area_; \
  }
  struct Flowing { int kind; std::string length; std::vector<spline::Vec3> through; };
  std::vector<Flowing> flowing;
#define FLOWING(kind, along) flowing.push_back({kind, #along, {}});
#define THROUGH(x, y) flowing.back().through.push_back({X((x) / 1000.0), Y((y) / 1000.0), 0.0});
#include "HandMathShapes.inc"
#undef ROUND
#undef BEND
#undef OVAL
#undef FLOWING
#undef THROUGH
  for (const Flowing& f : flowing) {
    CadSpline s;
    std::string why;
    if (!(f.kind == 2 ? spline::MakeFit(f.through, false, &s, &why) : spline::MakeControl(f.through, f.kind == 1, &s, &why))) continue;
    d.cadSplines.push_back(s);
    d.cadSplineAttrs.push_back(Attrs(++id));
    add(T::Spline, d.cadSplines.size() - 1).length = f.length;
  }
  if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
  const auto end = [&] {
    if (d.userPolylineOffsets.back() == static_cast<int>(d.userPolylineVerts.size() / 3)) return;
    d.userPolylineOffsets.push_back(static_cast<int>(d.userPolylineVerts.size() / 3));
  };
#define SHAPE(isClosed, area_, around)                                                    \
  end();                                                                                  \
  d.userPolylineClosed.push_back(isClosed ? 1 : 0);                                       \
  d.userPolylineAttrs.push_back(Attrs(++id));                                             \
  {                                                                                       \
    Shape& s = add(T::Polyline, d.userPolylineClosed.size() - 1);                         \
    s.length = #around, s.area = isClosed ? #area_ : "";                                  \
  }
#define CORNER(x, y, b)                                                                   \
  d.userPolylineVerts.insert(d.userPolylineVerts.end(), {X((x) / 1000.0), Y((y) / 1000.0), 0.0}); \
  d.userPolylineVertsBulge.push_back((b) / 1000000.0);                                    \
  d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
#define MIDDLE(x, y)
#define DIVIDED(n, x, y)
#define MEASURED(s, x, y)
#include "HandMathAreas.inc"
#undef SHAPE
#undef CORNER
#undef MIDDLE
#undef DIVIDED
#undef MEASURED
  end();
  return all;
}

}  // namespace handmath
