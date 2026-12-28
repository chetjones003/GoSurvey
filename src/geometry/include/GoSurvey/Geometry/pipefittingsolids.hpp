#pragma once

#include <GoSurvey/Geometry/brep.hpp>

/// Closed, hollow solids for pipe fittings whose walls cross each other: elbows with straight arms, tees,
/// and branch outlets that sit on a pipe. Fittings that are plain sweeps or turnings are built with
/// \ref brep::SweepTube, \ref brep::LoftTube and \ref brep::Revolve instead.
namespace brep {

/// One end of a bored fitting. The fitting's own bore is \ref boreRadius; a socket or tapped end widens it to
/// \ref socketRadius for \ref socketDepth in from the end. A zero depth is a plain butt end.
struct FittingEnd {
  double outerRadius = 0.0;
  double boreRadius = 0.0;
  double length = 0.0;  ///< from the fitting's centre to the end face
  double socketRadius = 0.0;
  double socketDepth = 0.0;
};

/// An elbow of two straight, mitred arms. Its centre is the origin; the ends face `-X` and
/// `(cos turnRad, sin turnRad, 0)`, the way a pipe running along `+X` turns by \p turnRad.
[[nodiscard]] bool MakeBoredElbow(double turnRad, const FittingEnd& end, Solid* out, Problem* outWhy);

/// A tee: the run along X with ends facing `-X` and `+X`, the branch facing `+Y`, its centre the origin. The
/// branch is the run's own diameter, or smaller both inside and out.
[[nodiscard]] bool MakeBoredTee(const FittingEnd& run, const FittingEnd& branch, Solid* out, Problem* outWhy);

/// A branch outlet shaped to sit on a pipe of outside radius \p runRadius along X, its outlet facing `+Z`. The
/// origin is on the pipe's centreline and `outlet.length` is measured from there. The base is a band of
/// \p baseRadius (smaller than the pipe's) up to \p bandTop, then tapers to the outlet.
[[nodiscard]] bool MakeBranchOutlet(double runRadius, double baseRadius, double bandTop, const FittingEnd& outlet,
                                    Solid* out, Problem* outWhy);

}  // namespace brep
