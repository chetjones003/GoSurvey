#pragma once

#include "CadCommands.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <string>
#include <vector>

/// Standard parts put where they were found, rather than fitted to a click (issue #1953).

/// A standard part whose flange face is at a place in the drawing.
struct CadPipeFlangeSpot {
  std::string part;   ///< its name in `StandardPipeParts`
  ray3d::Vec3 face;   ///< the middle of the face
  ray3d::Vec3 facing;  ///< the way the face looks, away from the pipe
  double length = 0.0;  ///< from where the pipe is welded on to the face, in feet
};

/// A standard elbow at a bend, in place of bent pipe.
struct CadPipeElbowSpot {
  std::string part;     ///< its name in `StandardPipeParts`
  ray3d::Vec3 corner;   ///< where the axes of its two ends cross
  ray3d::Vec3 in, out;  ///< the way the pipe goes before it and after it
  double takeout = 0.0;  ///< from the corner to either end, in feet
};

/// A run with standard parts in it: the pipe between them, and the parts.
struct CadPipeFittedRun {
  CadPipeRun whole;  ///< the run before it was cut, with its corners where the joints below were closed
  std::vector<CadPipeRun> pipes;
  std::vector<CadPipeFlangeSpot> flanges;
  std::vector<CadPipeElbowSpot> elbows;
  int flangesWithoutRoom = 0;  ///< left out: the straight they are on is shorter than they are
  int bendsWithoutRoom = 0;  ///< of 45 or 90 degrees, left as bent pipe: an elbow would run into what is next to it
  int closedJoints = 0;     ///< places where an elbow and what it is welded to were measured not quite touching
  double mostClosed = 0.0;  ///< the farthest one of them was off, in feet
};

/// Cuts \p run where \p flanges take its place, and with \p elbows also where long-radius elbows do: at the bends of exactly
/// 45 or 90 degrees with room for one. An elbow a scan's error away from the next fitting is brought up to it, and all
/// beyond moves along. A flange's face is on one of the run's straights.
[[nodiscard]] CadPipeFittedRun CadPipeCutForFittings(const CadPipeRun& run, std::vector<CadPipeFlangeSpot> flanges,
                                                     bool elbows);

/// Adds the pipes and parts of \p placed to the drawing as one undo step. False with \p why and nothing changed when one
/// of them cannot be built.
bool CadPipePlaceFittedRun(AppCommandState& st, const CadPipeFittedRun& placed, const std::string& undoName,
                            std::string* why);
