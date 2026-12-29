#pragma once
// Quick TRIM (issue #1624): what a click on an object removes, and removing it.

#include <string>
#include <vector>

#include <GoSurvey/Math/ray3d.hpp>

#include "CadCommands.hpp"

struct QuickTrimPlan {
  SelectedEntity target{};
  double lo = 0.0, hi = 0.0;  ///< the removed stretch, as places along the target
  bool whole = false;         ///< nothing crosses it: the whole object goes
  std::vector<ray3d::Vec3> removed;  ///< the removed stretch as drawn, for the preview
};

/// What trimming at the pick would remove. \p onlyCutters limits what cuts; null means every visible object
/// cuts and an object nothing crosses is erased. False when there is nothing to trim, with the reason in
/// \p why (empty when nothing is under the pick).
bool CadQuickTrimPlan(const AppCommandState& st, double wx, double wy, double tol, const ray3d::Ray* ray,
                      const std::vector<SelectedEntity>* onlyCutters, QuickTrimPlan* out, std::string* why);
/// What trimming with a line drawn along the piece to remove would remove. \p inPlan ignores heights (a plan view);
/// otherwise the line is matched to objects in space. Never erases.
bool CadDrawnTrimPlan(const AppCommandState& st, const ray3d::Vec3& from, const ray3d::Vec3& to, bool inPlan, double tol,
                      QuickTrimPlan* out, std::string* why);
/// Carry \p plan out. The caller takes the undo snapshot and bumps the geometry.
bool CadQuickTrimApply(AppCommandState& st, const QuickTrimPlan& plan);
/// Where a fence from (x0, y0) to (x1, y1) crosses something trimmable: one pick per crossing.
std::vector<ray3d::Vec3> CadQuickTrimFenceHits(const AppCommandState& st, double x0, double y0, double x1, double y1);
