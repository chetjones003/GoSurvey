#include <GoSurvey/Geometry/pipefittingsolids.hpp>

#include "brep_internal.hpp"

namespace brep {
namespace {

/// The circle at one end of a wall: two half arcs about the axis that points out of the fitting there. The
/// first runs from `v0` to `v1`, the second back.
struct Rim {
  ucs::Ucs frame;  ///< origin at the centre, Z out of the fitting, X toward `v0`
  int v0 = -1;
  int v1 = -1;
  int first = -1;
  int second = -1;
};

/// The rim's loop, counter-clockwise about its outward axis or, for a hole, the other way round.
Loop RimLoop(const Rim& r, bool hole = false) {
  if (hole)
    return Loop{{{r.second, true}, {r.first, true}}};
  return Loop{{{r.first, false}, {r.second, false}}};
}

ucs::Ucs EndFrame(const Vec3& centre, const Vec3& outward, const Vec3& toV0) {
  ucs::Ucs f;
  f.origin = centre;
  f.zAxis = outward;
  f.xAxis = toV0;
  f.yAxis = ray3d::Normalize(ray3d::Cross(outward, toV0));
  return f;
}

/// The same end, \p back nearer the fitting's centre.
ucs::Ucs Back(ucs::Ucs frame, double back) {
  frame.origin = ray3d::Sub(frame.origin, ray3d::Scale(frame.zAxis, back));
  return frame;
}

Rim AddRim(Solid* s, const ucs::Ucs& frame, double radius) {
  Rim r;
  r.frame = frame;
  r.v0 = AddVertex(s, ucs::UcsToWorld(frame, Vec3{radius, 0.0, 0.0}));
  r.v1 = AddVertex(s, ucs::UcsToWorld(frame, Vec3{-radius, 0.0, 0.0}));
  r.first = AddArc(s, r.v0, r.v1, frame.origin, frame.zAxis, kPi);
  r.second = AddArc(s, r.v1, r.v0, frame.origin, frame.zAxis, kPi);
  return r;
}

/// Adds faces of an outer wall as given, or of a bore turned inside out.
struct WallFaces {
  Solid* s = nullptr;
  bool inward = false;

  void Add(Surface surface, double u0, double u1, std::vector<Loop> loops) const {
    Face f;
    surface.inward = inward;
    f.surface = std::move(surface);
    f.uStart = u0;
    f.uEnd = u1;
    if (inward)
      for (Loop& lp : loops) {
        std::reverse(lp.uses.begin(), lp.uses.end());
        for (EdgeUse& u : lp.uses)
          u.reversed = !u.reversed;
      }
    f.loops = std::move(loops);
    s->faces.push_back(std::move(f));
  }
};

Surface CylinderSurface(const ucs::Ucs& frame, double radius, double height) {
  Surface sf;
  sf.kind = SurfaceKind::Cylinder;
  sf.frame = frame;
  sf.radius = radius;
  sf.radius2 = radius;
  sf.height = height;
  return sf;
}

/// The wall between two rims on one axis: a cylinder, or a cone where their radii differ.
void AddBand(const WallFaces& w, const Rim& bottom, double r0, const Rim& top, double r1) {
  const double h = ray3d::Dot(ray3d::Sub(top.frame.origin, bottom.frame.origin), bottom.frame.zAxis);
  Surface sf = CylinderSurface(bottom.frame, r0, h);
  if (std::fabs(r1 - r0) > 1e-12) {
    sf.kind = SurfaceKind::Cone;
    sf.radius2 = r1;
  }
  const int side0 = AddLine(w.s, bottom.v0, top.v0);
  const int side1 = AddLine(w.s, bottom.v1, top.v1);
  w.Add(sf, 0.0, kPi, {Loop{{{bottom.first, false}, {side1, false}, {top.first, true}, {side0, true}}}});
  w.Add(sf, kPi, kTwoPi, {Loop{{{bottom.second, false}, {side0, false}, {top.second, true}, {side1, true}}}});
}

void AddRing(Solid* s, const Rim& outer, const Rim& inner) {
  Face f = MakePlaneFace(outer.frame.origin, outer.frame.zAxis, RimLoop(outer).uses);
  f.loops.push_back(RimLoop(inner, /*hole=*/true));
  s->faces.push_back(std::move(f));
}

/// Closes one end between the outer wall's rim and the bore's, with the socket between them if it has one.
void CloseEnd(Solid* s, const FittingEnd& end, const Rim& outer, const Rim& bore) {
  if (!(end.socketDepth > 0.0)) {
    AddRing(s, outer, bore);
    return;
  }
  const Rim bottom = AddRim(s, bore.frame, end.socketRadius);
  const Rim mouth = AddRim(s, outer.frame, end.socketRadius);
  AddRing(s, bottom, bore);  // the shoulder the pipe stops at
  AddBand(WallFaces{s, true}, bottom, end.socketRadius, mouth, end.socketRadius);
  AddRing(s, outer, mouth);
}

bool EndOk(const FittingEnd& e) {
  if (!AllFinite({e.outerRadius, e.boreRadius, e.length, e.socketRadius, e.socketDepth}))
    return false;
  const double widest = e.socketDepth > 0.0 ? e.socketRadius : e.boreRadius;
  return e.boreRadius > 0.0 && widest >= e.boreRadius && e.outerRadius > widest && e.socketDepth >= 0.0 &&
         e.length > e.socketDepth && (e.socketDepth <= 0.0 || e.socketRadius > e.boreRadius);
}

/// How far from the centre the bore proper ends: at the socket's bottom, or the end face.
double BoreLength(const FittingEnd& e) { return e.length - e.socketDepth; }

bool Finish(Solid s, Solid* out, Problem* outWhy) {
  AddSingleShell(&s);
  const Problem why = Validate(s);
  if (why != Problem::Ok)
    return Fail(why, outWhy);
  if (SelfIntersects(s))
    return Fail(Problem::BooleanResultInvalid, outWhy);
  *out = std::move(s);
  return Succeed(outWhy);
}

/// Two cylinders meeting at the plane that halves the turn. \p ends are the arms' end frames, X along +Z.
void AddElbowWalls(const WallFaces& w, double radius, double turnRad, const Rim (&ends)[2]) {
  const Vec3 up{0.0, 0.0, 1.0};
  const Vec3 centre{};
  const Vec3 inside{-std::sin(0.5 * turnRad), std::cos(0.5 * turnRad), 0.0};
  const Vec3 axis = ray3d::Cross(up, inside);
  const double major = radius / std::cos(0.5 * turnRad);
  const int v0 = AddVertex(w.s, ray3d::Scale(up, radius));
  const int v1 = AddVertex(w.s, ray3d::Scale(up, -radius));
  const int in = AddEllipse(w.s, v0, v1, centre, axis, inside, major, radius, kPi);
  const int outer = AddEllipse(w.s, v0, v1, centre, ray3d::Scale(axis, -1.0), inside, major, radius, kPi);
  for (int k = 0; k < 2; ++k) {
    const Rim& end = ends[k];
    const double length = ray3d::Length(end.frame.origin);
    const Surface sf = CylinderSurface(Back(end.frame, length), radius, length);
    const int side0 = AddLine(w.s, v0, end.v0);
    const int side1 = AddLine(w.s, v1, end.v1);
    // Each arm's first half is the side its own Y axis points to: the inside of the turn on one, the outside on
    // the other.
    const int near = k == 0 ? in : outer;
    const int far = k == 0 ? outer : in;
    w.Add(sf, 0.0, kPi, {Loop{{{near, false}, {side1, false}, {end.first, true}, {side0, true}}}});
    w.Add(sf, kPi, kTwoPi, {Loop{{{far, true}, {side0, false}, {end.second, true}, {side1, true}}}});
  }
}

/// A tee's three walls. \p fr has the run along Z and the branch along X; the rims are the run's `-Z` and `+Z`
/// ends and the branch's.
void AddTeeWalls(const WallFaces& w, const ucs::Ucs& fr, double runRadius, double branchRadius, const Rim& runLow,
                 const Rim& runHigh, const Rim& branch) {
  Solid* s = w.s;
  const Vec3 c = fr.origin;
  const double low = ray3d::Length(ray3d::Sub(runLow.frame.origin, c));
  const double high = ray3d::Length(ray3d::Sub(runHigh.frame.origin, c));
  const double out = ray3d::Length(ray3d::Sub(branch.frame.origin, c));
  ucs::Ucs fromLow = fr;
  fromLow.origin = runLow.frame.origin;
  const Surface back = CylinderSurface(fromLow, runRadius, low + high);

  if (runRadius - branchRadius <= 1e-9 * runRadius) {
    // One diameter: the walls cross in two flat ellipse halves.
    const double r = runRadius;
    const Vec3 X = fr.xAxis;
    const Vec3 Z = fr.zAxis;
    const int v0 = AddVertex(s, ray3d::Add(c, ray3d::Scale(fr.yAxis, r)));
    const int v1 = AddVertex(s, ray3d::Add(c, ray3d::Scale(fr.yAxis, -r)));
    const Vec3 plus = ray3d::Normalize(ray3d::Add(Z, X));
    const Vec3 minus = ray3d::Normalize(ray3d::Sub(X, Z));
    const double major = r * std::sqrt(2.0);
    const int upper = AddEllipse(s, v1, v0, c, ray3d::Scale(minus, -1.0), plus, major, r, kPi);
    const int lower = AddEllipse(s, v1, v0, c, plus, minus, major, r, kPi);
    const int high0 = AddLine(s, v0, runHigh.v0);
    const int high1 = AddLine(s, v1, runHigh.v1);
    const int low0 = AddLine(s, v0, runLow.v0);
    const int low1 = AddLine(s, v1, runLow.v1);
    const int side0 = AddLine(s, v0, branch.v0);
    const int side1 = AddLine(s, v1, branch.v1);
    w.Add(CylinderSurface(fr, r, high), -kHalfPi, kHalfPi,
          {Loop{{{upper, false}, {high0, false}, {runHigh.second, true}, {high1, true}}}});
    w.Add(CylinderSurface(fromLow, r, low), -kHalfPi, kHalfPi,
          {Loop{{{lower, true}, {low1, false}, {runLow.first, true}, {low0, true}}}});
    w.Add(back, kHalfPi, kHalfPi + kPi,
          {Loop{{{high1, false},
                 {runHigh.first, true},
                 {high0, true},
                 {low0, false},
                 {runLow.second, true},
                 {low1, true}}}});
    ucs::Ucs side;
    side.origin = c;
    side.zAxis = X;
    side.xAxis = Z;
    side.yAxis = ray3d::Normalize(ray3d::Cross(X, Z));
    const Surface arm = CylinderSurface(side, r, out);
    w.Add(arm, -kHalfPi, kHalfPi, {Loop{{{upper, true}, {side1, false}, {branch.first, true}, {side0, true}}}});
    w.Add(arm, kHalfPi, kHalfPi + kPi,
          {Loop{{{lower, false}, {side0, false}, {branch.second, true}, {side1, true}}}});
    return;
  }

  // A smaller branch: its mouth is a curved cut in the run's front half.
  const double r = branchRadius;
  const double R = runRadius;
  Surface arm = CylinderSurface(branch.frame, r, out);
  arm.frame.origin = c;
  const Surface run = CylinderSurface(fr, R, low + high);
  const auto mouth = [&](double phi) {
    const double across = r * std::sin(phi);
    return ucs::UcsToWorld(fr, Vec3{std::sqrt(std::max(0.0, R * R - across * across)), -across, r * std::cos(phi)});
  };
  const int p0 = AddVertex(s, mouth(0.0));
  const int p1 = AddVertex(s, mouth(kPi));
  const auto cut = [&](double throughPhi) {
    Edge e;
    e.kind = CurveKind::Intersection;
    e.v0 = p0;
    e.v1 = p1;
    e.frame.origin = mouth(throughPhi);
    e.isectSurfaces = {arm, run};
    s->edges.push_back(std::move(e));
    return static_cast<int>(s->edges.size()) - 1;
  };
  const int first = cut(0.5 * kPi);
  const int second = cut(1.5 * kPi);
  const int seam0 = AddLine(s, runLow.v0, runHigh.v0);
  const int seam1 = AddLine(s, runLow.v1, runHigh.v1);
  w.Add(back, -kHalfPi, kHalfPi,
        {Loop{{{runLow.first, true}, {seam0, false}, {runHigh.second, true}, {seam1, true}}},
         Loop{{{second, false}, {first, true}}}});
  w.Add(back, kHalfPi, kHalfPi + kPi,
        {Loop{{{runLow.second, true}, {seam1, false}, {runHigh.first, true}, {seam0, true}}}});
  const int side0 = AddLine(s, p0, branch.v0);
  const int side1 = AddLine(s, p1, branch.v1);
  w.Add(arm, 0.0, kPi, {Loop{{{first, false}, {side1, false}, {branch.first, true}, {side0, true}}}});
  w.Add(arm, kPi, kTwoPi, {Loop{{{second, true}, {side0, false}, {branch.second, true}, {side1, true}}}});
}

}  // namespace

bool MakeBoredElbow(double turnRad, const FittingEnd& end, Solid* out, Problem* outWhy) {
  if (!out)
    return false;
  if (!std::isfinite(turnRad) || !(turnRad > 1e-6) || !(turnRad < kPi - 1e-3))
    return Fail(Problem::NonPositiveAngle, outWhy);
  // The arms must reach past where they meet on the inside of the turn.
  const double reach = std::tan(0.5 * turnRad);
  const double widest = std::max(end.boreRadius, end.socketDepth > 0.0 ? end.socketRadius : 0.0);
  if (!EndOk(end) || !(end.length > end.outerRadius * reach) || !(BoreLength(end) > widest * reach))
    return Fail(Problem::NonPositiveRadius, outWhy);
  const Vec3 up{0.0, 0.0, 1.0};
  const Vec3 outward[2] = {Vec3{-1.0, 0.0, 0.0}, Vec3{std::cos(turnRad), std::sin(turnRad), 0.0}};
  Solid s;
  Rim outer[2];
  Rim bore[2];
  for (int k = 0; k < 2; ++k) {
    const ucs::Ucs face = EndFrame(ray3d::Scale(outward[k], end.length), outward[k], up);
    outer[k] = AddRim(&s, face, end.outerRadius);
    bore[k] = AddRim(&s, Back(face, end.socketDepth), end.boreRadius);
  }
  AddElbowWalls(WallFaces{&s, false}, end.outerRadius, turnRad, outer);
  AddElbowWalls(WallFaces{&s, true}, end.boreRadius, turnRad, bore);
  for (int k = 0; k < 2; ++k)
    CloseEnd(&s, end, outer[k], bore[k]);
  return Finish(std::move(s), out, outWhy);
}

bool MakeBoredTee(const FittingEnd& run, const FittingEnd& branch, Solid* out, Problem* outWhy) {
  if (!out)
    return false;
  const auto socket = [](const FittingEnd& e) { return e.socketDepth > 0.0 ? e.socketRadius : e.boreRadius; };
  const double eps = 1e-9 * run.outerRadius;
  if (!EndOk(run) || !EndOk(branch) || branch.outerRadius > run.outerRadius + eps ||
      branch.boreRadius > run.boreRadius + eps || !(run.length > branch.outerRadius) ||
      !(branch.length > run.outerRadius) || !(BoreLength(run) > socket(branch)) ||
      !(BoreLength(branch) > socket(run)))
    return Fail(Problem::NonPositiveRadius, outWhy);
  ucs::Ucs fr;  // the run along Z, the branch along X
  fr.zAxis = Vec3{1.0, 0.0, 0.0};
  fr.xAxis = Vec3{0.0, 1.0, 0.0};
  fr.yAxis = Vec3{0.0, 0.0, 1.0};
  Solid s;
  const auto rims = [&](double runRadius, double branchRadius, bool bore) {
    // Both walls start their seams where the walls cross: on the Y axis for one diameter, along the run for two.
    const bool same = runRadius - branchRadius <= 1e-9 * runRadius;
    const auto at = [&](const Vec3& outward, const Vec3& toV0, const FittingEnd& e, double radius) {
      return AddRim(&s, EndFrame(ray3d::Scale(outward, bore ? BoreLength(e) : e.length), outward, toV0), radius);
    };
    return std::array<Rim, 3>{at(ray3d::Scale(fr.zAxis, -1.0), fr.yAxis, run, runRadius),
                              at(fr.zAxis, fr.yAxis, run, runRadius),
                              at(fr.xAxis, same ? fr.yAxis : fr.zAxis, branch, branchRadius)};
  };
  const std::array<Rim, 3> outer = rims(run.outerRadius, branch.outerRadius, false);
  const std::array<Rim, 3> bore = rims(run.boreRadius, branch.boreRadius, true);
  AddTeeWalls(WallFaces{&s, false}, fr, run.outerRadius, branch.outerRadius, outer[0], outer[1], outer[2]);
  AddTeeWalls(WallFaces{&s, true}, fr, run.boreRadius, branch.boreRadius, bore[0], bore[1], bore[2]);
  CloseEnd(&s, run, outer[0], bore[0]);
  CloseEnd(&s, run, outer[1], bore[1]);
  CloseEnd(&s, branch, outer[2], bore[2]);
  return Finish(std::move(s), out, outWhy);
}

bool MakeBranchOutlet(double runRadius, double baseRadius, double bandTop, const FittingEnd& outlet, Solid* out,
                      Problem* outWhy) {
  if (!out)
    return false;
  if (!AllFinite({runRadius, baseRadius, bandTop}) || !EndOk(outlet) || !(baseRadius > outlet.boreRadius) ||
      !(runRadius > baseRadius) || !(bandTop > runRadius) || !(outlet.length > bandTop) ||
      !(BoreLength(outlet) > runRadius))
    return Fail(Problem::NonPositiveRadius, outWhy);
  ucs::Ucs fr;  // the pipe along Z, the outlet along X
  fr.zAxis = Vec3{1.0, 0.0, 0.0};
  fr.xAxis = Vec3{0.0, 0.0, 1.0};
  fr.yAxis = Vec3{0.0, -1.0, 0.0};
  const Vec3 up = fr.xAxis;
  const double R = runRadius;
  Surface pipe = CylinderSurface(fr, R, 4.0 * R);
  Solid s;

  struct Mouth {
    int v0, v1, first, second;
  };
  // Where a wall of radius r stands on the pipe, and the wall from there up to `top`.
  const auto standing = [&](const WallFaces& w, double r, const Rim& top) {
    Surface wall = CylinderSurface(top.frame, r, ray3d::Length(top.frame.origin));
    wall.frame.origin = Vec3{};
    const auto at = [&](double phi) {
      const double across = r * std::sin(phi);
      return ucs::UcsToWorld(fr, Vec3{std::sqrt(R * R - across * across), -across, r * std::cos(phi)});
    };
    Mouth m{};
    m.v0 = AddVertex(&s, at(0.0));
    m.v1 = AddVertex(&s, at(kPi));
    const auto cut = [&](double throughPhi) {
      Edge e;
      e.kind = CurveKind::Intersection;
      e.v0 = m.v0;
      e.v1 = m.v1;
      e.frame.origin = at(throughPhi);
      e.isectSurfaces = {wall, pipe};
      s.edges.push_back(std::move(e));
      return static_cast<int>(s.edges.size()) - 1;
    };
    m.first = cut(0.5 * kPi);
    m.second = cut(1.5 * kPi);
    const int side0 = AddLine(&s, m.v0, top.v0);
    const int side1 = AddLine(&s, m.v1, top.v1);
    w.Add(wall, 0.0, kPi, {Loop{{{m.first, false}, {side1, false}, {top.first, true}, {side0, true}}}});
    w.Add(wall, kPi, kTwoPi, {Loop{{{m.second, true}, {side0, false}, {top.second, true}, {side1, true}}}});
    return m;
  };

  const ucs::Ucs face = EndFrame(ray3d::Scale(up, outlet.length), up, fr.zAxis);
  const Rim band = AddRim(&s, Back(face, outlet.length - bandTop), baseRadius);
  const Rim end = AddRim(&s, face, outlet.outerRadius);
  const Rim bore = AddRim(&s, Back(face, outlet.socketDepth), outlet.boreRadius);
  const Mouth outside = standing(WallFaces{&s, false}, baseRadius, band);
  AddBand(WallFaces{&s, false}, band, baseRadius, end, outlet.outerRadius);
  const Mouth inside = standing(WallFaces{&s, true}, outlet.boreRadius, bore);
  CloseEnd(&s, outlet, end, bore);

  // The base: the pipe's own surface between the two mouths, seen from the pipe's side.
  Face base;
  base.surface = pipe;
  base.surface.inward = true;
  const double halfWidth = std::asin(baseRadius / R);
  base.uStart = -halfWidth;
  base.uEnd = halfWidth;
  base.loops = {Loop{{{outside.first, true}, {outside.second, false}}},
                Loop{{{inside.second, true}, {inside.first, false}}}};
  s.faces.push_back(std::move(base));
  return Finish(std::move(s), out, outWhy);
}

}  // namespace brep
