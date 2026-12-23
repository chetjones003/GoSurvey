#pragma once

#include "PolylineTiltedArc.hpp"

#include <cmath>

// How DXF and DWG state arcs and ellipses, shared by both writers and both readers (issue #1908).
//
// Both formats draw an arc COUNTER-CLOCKWISE from its start to its end, and an ellipse's ratio is at most 1. GoSurvey's
// sweeps are signed, so an arc drawn clockwise written as "start, start + sweep" is the rest of the circle instead.

/// \p a drawn counter-clockwise: the same curve, from its other end when it ran clockwise.
[[nodiscard]] inline CadArc ArcForExchange(CadArc a) {
  if (a.sweepRad < 0.0) {
    a.startRad += a.sweepRad;
    a.sweepRad = -a.sweepRad;
  }
  return a;
}

/// The same for an ellipse, whose major axis is also made the longer one.
[[nodiscard]] inline CadEllipse EllipseForExchange(CadEllipse e) {
  if (e.ratio > 1.0) {
    const double x = -e.majVy * e.ratio, y = e.majVx * e.ratio;
    e.majVx = x;
    e.majVy = y;
    e.ratio = 1.0 / e.ratio;
    if (!EllipseIsFullTurn(e)) e.startRad -= 1.57079632679489661923;
  }
  if (e.sweepRad < 0.0) {
    e.startRad += e.sweepRad;
    e.sweepRad = -e.sweepRad;
  }
  return e;
}
