#include "pipe/CadPipeFlangedRun.hpp"

#include "CadBlocks.hpp"
#include "CadCommandsInternal.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include <GoSurvey/Document/StandardPipeParts.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {

using ray3d::Add;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

/// A run's path, measured along it from its start.
struct Route {
  std::vector<Vec3> at;
  std::vector<double> along;

  explicit Route(const CadPipeRun& run) {
    for (std::size_t i = 0; i + 2 < run.vertsXyz.size(); i += 3) {
      const Vec3 p{run.vertsXyz[i], run.vertsXyz[i + 1], run.vertsXyz[i + 2]};
      along.push_back(at.empty() ? 0.0 : along.back() + Length(Sub(p, at.back())));
      at.push_back(p);
    }
  }
  /// The straight nearest \p p that runs along \p dir, either way, and where on it \p p is. False when there is none.
  bool find(const Vec3& p, const Vec3& dir, std::size_t* leg, double* station) const {
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
      const double length = along[i + 1] - along[i];
      if (!(length > 0.0))
        continue;
      const Vec3 way = Scale(Sub(at[i + 1], at[i]), 1.0 / length);
      if (std::fabs(Dot(way, dir)) < 0.99)
        continue;
      const double t = std::clamp(Dot(Sub(p, at[i]), way), 0.0, length);
      const double off = Length(Sub(p, Add(at[i], Scale(way, t))));
      if (off < nearest) {
        nearest = off;
        *leg = i;
        *station = along[i] + t;
      }
    }
    return std::isfinite(nearest);
  }
  /// The corners from \p from to \p to, with a point at each.
  std::vector<double> between(double from, double to) const {
    std::vector<double> xyz;
    const auto add = [&](const Vec3& p) { xyz.insert(xyz.end(), {p.x, p.y, p.z}); };
    const auto pointAt = [&](double s) {
      std::size_t i = 0;
      while (i + 2 < at.size() && s > along[i + 1])
        ++i;
      const double length = along[i + 1] - along[i];
      return Add(at[i], Scale(Sub(at[i + 1], at[i]), length > 0.0 ? (s - along[i]) / length : 0.0));
    };
    add(pointAt(from));
    for (std::size_t i = 0; i < at.size(); ++i)
      if (along[i] > from + 1e-6 && along[i] < to - 1e-6)
        add(at[i]);
    add(pointAt(to));
    return xyz;
  }
};

/// A turn that puts a part's +Z along \p facing, and its +X level. Two flanges face to face then have their bolt holes in
/// line.
bool TurnTo(const Vec3& facing, CadBlockXform* xf) {
  const Vec3 across = std::fabs(facing.z) < 0.999 ? ray3d::Normalize(ray3d::Cross({0.0, 0.0, 1.0}, facing)) : Vec3{1.0, 0.0, 0.0};
  return CadBlockOrientTwoPortFitting({0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}, facing, across, xf);
}

}  // namespace

CadPipeFlangedRun CadPipeCutForFlanges(const CadPipeRun& run, const std::vector<CadPipeFlangeSpot>& flanges) {
  CadPipeFlangedRun out;
  const Route route(run);
  if (route.at.size() < 2)
    return out;
  const double end = route.along.back();
  double od = 0.0;
  if (!CadPipeRunOdFeet(run, &od))
    return out;
  std::vector<std::pair<double, double>> cuts;  // from, to
  for (const CadPipeFlangeSpot& flange : flanges) {
    std::size_t leg = 0;
    double face = 0.0;
    if (!route.find(flange.face, flange.facing, &leg, &face)) {
      ++out.noRoom;
      continue;
    }
    const bool ahead = Dot(flange.facing, Sub(route.at[leg + 1], route.at[leg])) > 0.0;
    const double weld = ahead ? face - flange.length : face + flange.length;
    if (weld < route.along[leg] - 1e-9 || weld > route.along[leg + 1] + 1e-9) {
      ++out.noRoom;
      continue;
    }
    cuts.emplace_back(std::min(face, weld), std::max(face, weld));
    out.flanges.push_back(flange);
  }
  std::sort(cuts.begin(), cuts.end());
  cuts.emplace_back(end, end);
  double from = 0.0;
  for (const auto& [start, stop] : cuts) {
    // Shorter than this there is no pipe between two faces, or past the last one.
    if (start - from > 0.25 * od) {
      CadPipeRun pipe = run;
      pipe.vertsXyz = route.between(from, start);
      out.pipes.push_back(std::move(pipe));
    }
    from = std::max(from, stop);
  }
  return out;
}

bool CadPipePlaceFlangedRun(AppCommandState& st, const CadPipeFlangedRun& placed, const std::string& undoName,
                            std::string* why) {
  std::vector<CadSolidPtr> built;
  for (const CadPipeRun& pipe : placed.pipes)
    if (!CadBuildPipeRunSolids(pipe, &built)) {
      *why = "a piece of the pipe cannot be built; two bends are too close together for its size";
      return false;
    }
  // The parts the drawing has not got yet.
  std::vector<CadBlockDefinition> parts;
  std::vector<CadBlockXform> places;
  for (const CadPipeFlangeSpot& spot : placed.flanges) {
    const auto named = [&](const CadBlockDefinition& def) { return def.name == spot.part; };
    if (CadBlockFindDef(st.drawing.blockDefs, spot.part) < 0 && std::none_of(parts.begin(), parts.end(), named)) {
      const StandardPipePart* part = FindStandardPipePart(spot.part);
      CadBlockDefinition def;
      if (!part || !BuildStandardPipePart(*part, &def, why)) {
        *why = "\"" + spot.part + "\" could not be built";
        return false;
      }
      parts.push_back(std::move(def));
    }
    CadBlockXform xf;
    if (!TurnTo(spot.facing, &xf)) {
      *why = "\"" + spot.part + "\" has no direction to face";
      return false;
    }
    const Vec3 weld = Sub(spot.face, Scale(spot.facing, spot.length));  // the part's origin
    xf.x = weld.x;
    xf.y = weld.y;
    xf.z = weld.z;
    places.push_back(xf);
  }
  PushUndoSnapshot(st, undoName);
  for (CadBlockDefinition& def : parts)
    st.drawing.blockDefs.push_back(std::move(def));
  for (const CadPipeRun& pipe : placed.pipes) {
    st.drawing.cadPipeRuns.push_back(pipe);
    st.drawing.cadPipeRunAttrs.push_back(MakeNewPipeRunAttrs(st, pipe.nominalSize));
  }
  std::vector<std::string> inserts;  // the caller tells what was placed
  for (std::size_t i = 0; i < places.size(); ++i) {
    // On its pipe's layer and in its color. One on its own goes where fittings go.
    const EntityAttributes attrs = placed.pipes.empty() ? EntityAttributes{} : MakeNewPipeRunAttrs(st, placed.pipes.front().nominalSize);
    // It fails only without the definition, which is there by now.
    (void)CadBlockPlaceInsertNoUndo(st, placed.flanges[i].part, places[i], inserts, placed.pipes.empty() ? nullptr : &attrs);
  }
  BumpCadGpuCache(st);
  return true;
}
