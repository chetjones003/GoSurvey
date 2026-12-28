#include "pipe/CadPipeFittedRun.hpp"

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

/// What a corner of a run takes up of the straights on both sides of it.
struct Bend {
  double takeout = 0.0;
  CadPipeElbowSpot elbow;  ///< the standard one it can be; no part when it turns by another angle
  [[nodiscard]] bool isElbow() const { return !elbow.part.empty(); }
};

/// The standard elbow for a corner, with no part when there is none that turns like it.
CadPipeElbowSpot ElbowAt(const std::string& nominalSize, const Vec3& corner, const Vec3& in, const Vec3& out, double turn) {
  // Degrees. A square turn between two straights that fall 1/4" per foot is 0.025 off. At 0.03 the far end of a 24" elbow
  // is 0.002 ft from the pipe, and of a 4" one a tenth of that.
  constexpr double kSameAngle = 0.03;
  const double degrees = turn / cadpiperun_detail::kDegToRad;
  const CadPipePartType type = std::fabs(degrees - 90.0) < kSameAngle   ? CadPipePartType::Elbow90
                               : std::fabs(degrees - 45.0) < kSameAngle ? CadPipePartType::Elbow45
                                                                        : CadPipePartType::None;
  const StandardElbowSize size = StandardElbow(nominalSize, type);
  return {size.part, corner, in, out, size.centreToEnd};
}

/// What is at each corner of \p route; nothing at its ends. A corner in \p refused stays bent pipe.
std::vector<Bend> FindBends(const Route& route, const CadPipeRun& run, const std::vector<bool>& refused) {
  double nps = 0.0;
  (void)CadParsePipeNominalSizeInches(run.nominalSize, &nps);
  const double radius = run.bendRadiusFt > 0.0 ? run.bendRadiusFt : CadPipeFilletRadiusFeet(nps);
  std::vector<Bend> bends(route.at.size());
  for (std::size_t i = 1; i + 1 < bends.size(); ++i) {
    const Vec3 in = ray3d::Normalize(Sub(route.at[i], route.at[i - 1])), out = ray3d::Normalize(Sub(route.at[i + 1], route.at[i]));
    const double turn = std::atan2(Length(ray3d::Cross(in, out)), Dot(in, out));
    if (!refused[i])
      bends[i].elbow = ElbowAt(run.nominalSize, route.at[i], in, out, turn);
    bends[i].takeout = bends[i].isElbow() ? bends[i].elbow.takeout : radius * std::tan(0.5 * turn);
  }
  return bends;
}

/// What takes the pipe's place, from and to along the run.
struct Cut {
  double from, to;
  bool elbow;
};

/// Whether each bend has room for its elbow: it runs into no other bend and into none of the flanges in \p cuts.
std::vector<bool> FindRoom(const Route& route, const std::vector<Bend>& bends, const std::vector<Cut>& cuts) {
  constexpr double kTouching = 1e-6;
  std::vector<bool> room(bends.size(), true);
  for (std::size_t i = 0; i + 1 < bends.size(); ++i)
    if (bends[i].takeout + bends[i + 1].takeout > route.along[i + 1] - route.along[i] + kTouching)
      room[i] = room[i + 1] = false;
  for (std::size_t i = 0; i < bends.size(); ++i)
    for (const Cut& cut : cuts)
      if (cut.from < route.along[i] + bends[i].takeout - kTouching && cut.to > route.along[i] - bends[i].takeout + kTouching)
        room[i] = false;
  return room;
}

/// Where a flange is on a run.
struct FlangeStation {
  std::size_t leg = 0;
  double face = 0.0, weld = 0.0;  ///< along the run
  [[nodiscard]] double from() const { return std::min(face, weld); }
  [[nodiscard]] double to() const { return std::max(face, weld); }
};

/// False when the straight it is on is shorter than it is.
bool FindFlange(const Route& route, const CadPipeFlangeSpot& flange, FlangeStation* out) {
  if (!route.find(flange.face, flange.facing, &out->leg, &out->face))
    return false;
  const bool ahead = Dot(flange.facing, Sub(route.at[out->leg + 1], route.at[out->leg])) > 0.0;
  out->weld = ahead ? out->face - flange.length : out->face + flange.length;
  return out->weld >= route.along[out->leg] - 1e-9 && out->weld <= route.along[out->leg + 1] + 1e-9;
}

/// An elbow welded straight to a flange or to another elbow is measured a little too near to it or too far away. Moves what
/// is beyond such a joint along the straight, so that they touch, and counts the joints in \p out.
void CloseJoints(const CadPipeRun& run, const std::vector<bool>& refused, double most, std::vector<CadPipeFlangeSpot>* flanges,
                 CadPipeFittedRun* out) {
  const Route route(run);
  const std::vector<Bend> bends = FindBends(route, run, refused);
  std::vector<std::pair<FlangeStation, CadPipeFlangeSpot*>> stations;
  for (CadPipeFlangeSpot& flange : *flanges)
    if (FlangeStation at; FindFlange(route, flange, &at))
      stations.emplace_back(at, &flange);
  std::sort(stations.begin(), stations.end(), [](const auto& a, const auto& b) { return a.first.from() < b.first.from(); });

  Vec3 moved;  // so far
  for (std::size_t leg = 0; leg + 1 < route.at.size(); ++leg) {
    const Vec3 way = ray3d::Normalize(Sub(route.at[leg + 1], route.at[leg]));
    double before = route.along[leg] + bends[leg].takeout;  // where the last fitting ends, before any move
    bool fitting = bends[leg].isElbow(), elbow = fitting;
    // Brings what starts at \p start up to the last fitting, when they are meant to touch.
    const auto close = [&](double start, bool isElbow) {
      const double gap = start - before;
      if (!fitting || !(elbow || isElbow) || std::fabs(gap) > most || std::fabs(gap) < 1e-6)
        return;
      moved = Sub(moved, Scale(way, gap));
      ++out->closedJoints;
      out->mostClosed = std::max(out->mostClosed, std::fabs(gap));
    };
    for (const auto& [at, flange] : stations) {
      if (at.leg != leg)
        continue;
      close(at.from(), false);
      flange->face = Add(flange->face, moved);
      before = at.to();
      fitting = true;
      elbow = false;
    }
    if (bends[leg + 1].isElbow())
      close(route.along[leg + 1] - bends[leg + 1].takeout, true);
    const Vec3 corner = Add(route.at[leg + 1], moved);
    out->whole.vertsXyz[(leg + 1) * 3] = corner.x;
    out->whole.vertsXyz[(leg + 1) * 3 + 1] = corner.y;
    out->whole.vertsXyz[(leg + 1) * 3 + 2] = corner.z;
  }
}

/// A turn that puts a part's +Z along \p facing, and its +X level. Two flanges face to face then have their bolt holes in
/// line.
bool TurnTo(const Vec3& facing, CadBlockXform* xf) {
  const Vec3 across = std::fabs(facing.z) < 0.999 ? ray3d::Normalize(ray3d::Cross({0.0, 0.0, 1.0}, facing)) : Vec3{1.0, 0.0, 0.0};
  return CadBlockOrientTwoPortFitting({0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}, facing, across, xf);
}

/// Puts the flanges and elbows on \p run and lists them in \p cuts. A corner in \p refused gets no elbow. One that turns out
/// to have no room is added to it, and false is returned: joints were closed up to an elbow that is not there.
bool PutFittings(const CadPipeRun& run, std::vector<CadPipeFlangeSpot> flanges, double jointError, std::vector<bool>* refused,
                 std::vector<Cut>* cuts, CadPipeFittedRun* out) {
  *out = {};
  out->whole = run;
  cuts->clear();
  CloseJoints(run, *refused, jointError, &flanges, out);
  const Route route(out->whole);
  for (const CadPipeFlangeSpot& flange : flanges) {
    FlangeStation at;
    if (!FindFlange(route, flange, &at)) {
      ++out->flangesWithoutRoom;
      continue;
    }
    cuts->push_back({at.from(), at.to(), false});
    out->flanges.push_back(flange);
  }
  const std::vector<Bend> bends = FindBends(route, out->whole, *refused);
  const std::vector<bool> room = FindRoom(route, bends, *cuts);
  bool allFit = true;
  for (std::size_t i = 0; i < bends.size(); ++i) {
    if (!bends[i].isElbow())
      continue;
    if (!room[i]) {
      (*refused)[i] = true;
      allFit = false;
      continue;
    }
    cuts->push_back({route.along[i] - bends[i].takeout, route.along[i] + bends[i].takeout, true});
    out->elbows.push_back(bends[i].elbow);
  }
  return allFit;
}

}  // namespace

CadPipeFittedRun CadPipeCutForFittings(const CadPipeRun& run, const std::vector<CadPipeFlangeSpot>& flanges, bool elbows) {
  constexpr double kJointError = 0.04;  // feet; how far off a scan may put two fittings that touch
  CadPipeFittedRun out;
  out.whole = run;
  double od = 0.0;
  if (run.vertsXyz.size() < 6 || !CadPipeRunOdFeet(run, &od))
    return out;
  std::vector<Cut> cuts;
  std::vector<bool> refused(run.vertsXyz.size() / 3, !elbows);
  while (!PutFittings(run, flanges, std::min(kJointError, 0.25 * od), &refused, &cuts, &out)) {
    // Again without those: each time there is at least one elbow less.
  }
  if (elbows)
    out.bendsWithoutRoom = static_cast<int>(std::count(refused.begin(), refused.end(), true));
  const Route route(out.whole);
  std::sort(cuts.begin(), cuts.end(), [](const Cut& a, const Cut& b) { return std::pair(a.from, a.to) < std::pair(b.from, b.to); });
  const double end = route.along.back();
  cuts.push_back({end, end, false});
  double from = 0.0;
  bool afterElbow = false;
  for (const Cut& cut : cuts) {
    // Shorter than this there is no pipe between two faces, or past the last one. What is welded to an elbow is pipe, however
    // short: under a thousandth of a foot nothing can be seen of it.
    if (cut.from - from > (afterElbow || cut.elbow ? 0.001 : 0.25 * od)) {
      CadPipeRun pipe = out.whole;
      pipe.vertsXyz = route.between(from, cut.from);
      if (pipe.vertsXyz.size() == 6)
        pipe.bendRadiusFt = 0.0;  // it has no bend
      out.pipes.push_back(std::move(pipe));
    }
    from = std::max(from, cut.to);
    afterElbow = cut.elbow;
  }
  return out;
}

bool CadPipePlaceFittedRun(AppCommandState& st, const CadPipeFittedRun& placed, const std::string& undoName,
                            std::string* why) {
  std::vector<CadSolidPtr> built;
  for (const CadPipeRun& pipe : placed.pipes)
    if (!CadBuildPipeRunSolids(pipe, &built)) {
      *why = "a piece of the pipe cannot be built; two bends are too close together for its size";
      return false;
    }
  // The parts the drawing has not got yet.
  std::vector<CadBlockDefinition> parts;
  std::vector<std::pair<std::string, CadBlockXform>> places;
  // The part \p name, turned as \p xf is, with its origin at \p at.
  const auto place = [&](const std::string& name, CadBlockXform xf, const Vec3& at) {
    const auto named = [&](const CadBlockDefinition& def) { return def.name == name; };
    if (CadBlockFindDef(st.drawing.blockDefs, name) < 0 && std::none_of(parts.begin(), parts.end(), named)) {
      const StandardPipePart* part = FindStandardPipePart(name);
      CadBlockDefinition def;
      if (!part || !BuildStandardPipePart(*part, &def, why)) {
        *why = "\"" + name + "\" could not be built";
        return false;
      }
      parts.push_back(std::move(def));
    }
    xf.x = at.x;
    xf.y = at.y;
    xf.z = at.z;
    places.emplace_back(name, xf);
    return true;
  };
  const auto noDirection = [&](const std::string& name) {
    *why = "\"" + name + "\" has no direction to face";
    return false;
  };
  for (const CadPipeFlangeSpot& spot : placed.flanges) {
    CadBlockXform xf;
    if (!TurnTo(spot.facing, &xf))
      return noDirection(spot.part);
    if (!place(spot.part, xf, Sub(spot.face, Scale(spot.facing, spot.length))))
      return false;
  }
  for (const CadPipeElbowSpot& spot : placed.elbows) {
    // As the library makes them: pipe comes in along +X, and turns towards +Y.
    CadBlockXform xf;
    const Vec3 turnsTo{Dot(spot.in, spot.out), Length(ray3d::Cross(spot.in, spot.out)), 0.0};
    if (!CadBlockOrientTwoPortFitting({-1.0, 0.0, 0.0}, turnsTo, spot.in, spot.out, &xf))
      return noDirection(spot.part);
    if (!place(spot.part, xf, spot.corner))
      return false;
  }
  PushUndoSnapshot(st, undoName);
  for (CadBlockDefinition& def : parts)
    st.drawing.blockDefs.push_back(std::move(def));
  for (const CadPipeRun& pipe : placed.pipes) {
    st.drawing.cadPipeRuns.push_back(pipe);
    st.drawing.cadPipeRunAttrs.push_back(MakeNewPipeRunAttrs(st, pipe.nominalSize));
  }
  std::vector<std::string> inserts;  // the caller tells what was placed
  for (const auto& [name, xf] : places) {
    // On its pipe's layer and in its color. One on its own goes where fittings go.
    const EntityAttributes attrs = placed.pipes.empty() ? EntityAttributes{} : MakeNewPipeRunAttrs(st, placed.pipes.front().nominalSize);
    // It fails only without the definition, which is there by now.
    (void)CadBlockPlaceInsertNoUndo(st, name, xf, inserts, placed.pipes.empty() ? nullptr : &attrs);
  }
  BumpCadGpuCache(st);
  return true;
}
