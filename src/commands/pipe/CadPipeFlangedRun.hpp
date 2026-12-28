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

/// A run with weld-neck flanges on it: the pipe between them, and the flanges.
struct CadPipeFlangedRun {
  std::vector<CadPipeRun> pipes;
  std::vector<CadPipeFlangeSpot> flanges;
  int noRoom = 0;  ///< flanges left out: the straight they are on is shorter than they are
};

/// Cuts \p run where \p flanges take its place. A flange's face is on one of the run's straights.
[[nodiscard]] CadPipeFlangedRun CadPipeCutForFlanges(const CadPipeRun& run, const std::vector<CadPipeFlangeSpot>& flanges);

/// Adds the pipes and parts of \p placed to the drawing as one undo step. False with \p why and nothing changed when one
/// of them cannot be built.
bool CadPipePlaceFlangedRun(AppCommandState& st, const CadPipeFlangedRun& placed, const std::string& undoName,
                            std::string* why);
