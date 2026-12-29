#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include "StandardSteelTables.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>

namespace {

using ray3d::Vec3;

constexpr double kInch = 1.0 / 12.0, kMillimeter = kInch / 25.4;  // in feet

template <std::size_t N>
void Add(const steelshapes::Row (&rows)[N], SteelFamily family, std::vector<StandardSteelShape>* out, double unit = kInch) {
  for (const steelshapes::Row& r : rows)
    out->push_back({r.name, family, r.depth * unit, r.width * unit, r.web * unit, r.flange * unit});
}

brep::Profile ProfileOf(const std::vector<Vec3>& corners, const ucs::Ucs& frame) {
  brep::Profile p;
  p.plane = frame;
  for (const Vec3& c : corners)
    p.vertices.push_back(ucs::UcsToWorld(frame, c));
  p.edges.resize(corners.size());
  return p;
}

}  // namespace

const std::vector<StandardSteelShape>& StandardSteelShapes(SteelStandard standard) {
  static const std::vector<StandardSteelShape> aisc = [] {
    std::vector<StandardSteelShape> out;
    Add(steelshapes::kW, SteelFamily::WideFlange, &out);
    Add(steelshapes::kM, SteelFamily::WideFlange, &out);
    Add(steelshapes::kS, SteelFamily::WideFlange, &out);
    Add(steelshapes::kHp, SteelFamily::WideFlange, &out);
    Add(steelshapes::kC, SteelFamily::Channel, &out);
    Add(steelshapes::kMc, SteelFamily::Channel, &out);
    Add(steelshapes::kL, SteelFamily::Angle, &out);
    Add(steelshapes::kHss, SteelFamily::Tube, &out);
    return out;
  }();
  static const std::vector<StandardSteelShape> european = [] {
    std::vector<StandardSteelShape> out;
    Add(steelshapes::kIpe, SteelFamily::WideFlange, &out, kMillimeter);
    Add(steelshapes::kHea, SteelFamily::WideFlange, &out, kMillimeter);
    Add(steelshapes::kHeb, SteelFamily::WideFlange, &out, kMillimeter);
    Add(steelshapes::kHem, SteelFamily::WideFlange, &out, kMillimeter);
    return out;
  }();
  return standard == SteelStandard::European ? european : aisc;
}

const StandardSteelShape* FindStandardSteelShape(std::string_view name, SteelStandard standard) {
  const auto same = [](char a, char b) {
    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
  };
  for (const StandardSteelShape& s : StandardSteelShapes(standard))
    if (s.name.size() == name.size() && std::equal(name.begin(), name.end(), s.name.begin(), same))
      return &s;
  return nullptr;
}

std::vector<Vec3> SteelOutline(const StandardSteelShape& s) {
  const double x = 0.5 * s.width, y = 0.5 * s.depth, w = 0.5 * s.web, f = y - s.flange;
  switch (s.family) {
  case SteelFamily::WideFlange:
    return {{-x, -y, 0}, {x, -y, 0}, {x, -f, 0}, {w, -f, 0}, {w, f, 0}, {x, f, 0},
            {x, y, 0}, {-x, y, 0}, {-x, f, 0}, {-w, f, 0}, {-w, -f, 0}, {-x, -f, 0}};
  case SteelFamily::Channel:
    return {{-x, -y, 0}, {x, -y, 0}, {x, -f, 0}, {s.web - x, -f, 0}, {s.web - x, f, 0}, {x, f, 0}, {x, y, 0}, {-x, y, 0}};
  case SteelFamily::Angle:
    return {{-x, -y, 0}, {x, -y, 0}, {x, s.web - y, 0}, {s.web - x, s.web - y, 0}, {s.web - x, y, 0}, {-x, y, 0}};
  case SteelFamily::Tube:
    break;
  }
  return {{-x, -y, 0}, {x, -y, 0}, {x, y, 0}, {-x, y, 0}};
}

bool MakeSteelMember(const StandardSteelShape& shape, const ucs::Ucs& frame, double length, brep::Solid* out,
                     brep::Problem* outWhy) {
  const brep::Profile outside = ProfileOf(SteelOutline(shape), frame);
  if (shape.family != SteelFamily::Tube)
    return brep::Extrude(outside, length, out, outWhy);
  StandardSteelShape bore = shape;
  bore.width -= 2.0 * shape.web;
  bore.depth -= 2.0 * shape.web;
  brep::SweepPath path;
  path.points = {frame.origin, ray3d::Add(frame.origin, ray3d::Scale(frame.zAxis, length))};
  path.segments = {brep::SweepSegment{}};
  return brep::SweepTube(outside, ProfileOf(SteelOutline(bore), frame), path, brep::SweepOptions{}, out, outWhy);
}
