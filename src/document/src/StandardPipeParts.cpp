#include <GoSurvey/Document/StandardPipeParts.hpp>

#include "StandardPipePartTables.hpp"

#include <GoSurvey/Document/cadpiperun.hpp>
#include <GoSurvey/Geometry/pipefittingsolids.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace {

using brep::Problem;
using brep::Solid;
using pipeparts::ForgedRow;
using ray3d::Vec3;

constexpr double kPi = 3.14159265358979323846;
constexpr double kInch = 1.0 / 12.0;          // feet
constexpr double kMillimetre = kInch / 25.4;  // feet

/// Pipe of one nominal size, in feet.
struct Pipe {
  double outer = 0.0;  ///< outside radius
  double bore = 0.0;   ///< inside radius, schedule 40
};

Pipe PipeOf(double nps) {
  for (const CadPipeNpsEntry& e : kCadPipeNpsTable)
    if (e.nps == nps)
      return {0.5 * e.odIn * kInch, (0.5 * e.odIn - e.sch40WallIn) * kInch};
  return {};
}

/// Where a pipe or another part joins this one. \p slide is how far a pipe runs into the end.
void AddPort(CadBlockDefinition* def, const char* name, CadBlockConnectionRole role, double nps, const Vec3& at,
             const Vec3& outward, double centreToEnd, double slide = 0.0) {
  CadBlockConnection c;
  c.name = name;
  c.role = role;
  c.nominalSize = CadPipeNpsLabel(nps);
  c.x = at.x;
  c.y = at.y;
  c.z = at.z;
  c.nx = outward.x;
  c.ny = outward.y;
  c.nz = outward.z;
  c.centreToEnd = centreToEnd;
  CadBlockConnectionMode pipe;
  pipe.name = "Pipe end";
  pipe.target = CadConnectionModeTarget::PipeEnd;
  pipe.role = role;
  pipe.engagementLength = slide;
  CadBlockConnectionMode part = pipe;
  part.name = "Fitting";
  part.target = CadConnectionModeTarget::GenericPort;
  part.engagementLength = 0.0;
  part.isDefault = true;
  c.modes = {pipe, part};
  def->connections.push_back(std::move(c));
}

/// Builds one part's solid and adds its connection points.
using Make = std::function<bool(CadBlockDefinition*, Solid*, Problem*)>;

struct Entry {
  StandardPipePart part;
  Make make;
};

constexpr CadBlockConnectionRole kInlet = CadBlockConnectionRole::Inlet;
constexpr CadBlockConnectionRole kOutlet = CadBlockConnectionRole::Outlet;
constexpr CadBlockConnectionRole kBranch = CadBlockConnectionRole::Branch;
constexpr Vec3 kBack{-1.0, 0.0, 0.0};
constexpr Vec3 kAhead{1.0, 0.0, 0.0};
constexpr Vec3 kSide{0.0, 1.0, 0.0};
constexpr Vec3 kUp{0.0, 0.0, 1.0};

Vec3 Along(const Vec3& dir, double d) { return ray3d::Scale(dir, d); }

/// A solid turned about the X axis from its outline, given as (distance along X, radius).
bool Turned(const std::vector<std::array<double, 2>>& outline, Solid* out, Problem* why) {
  brep::Profile p;
  if (!ucs::FromNormal(Vec3{}, kUp, &p.plane))
    return false;
  for (const std::array<double, 2>& v : outline)
    p.vertices.push_back(Vec3{v[0], v[1], 0.0});
  p.edges.assign(p.vertices.size(), brep::ProfileEdge{});
  return brep::Revolve(p, Vec3{}, kAhead, 2.0 * kPi, out, why);
}

void AddStraightPorts(CadBlockDefinition* def, double nps, double centreToEnd, double slide = 0.0) {
  AddPort(def, "inlet", kInlet, nps, Along(kBack, centreToEnd), kBack, centreToEnd, slide);
  AddPort(def, "outlet", kOutlet, nps, Along(kAhead, centreToEnd), kAhead, centreToEnd, slide);
}

void AddElbowPorts(CadBlockDefinition* def, double nps, double turnRad, double centreToEnd, double slide = 0.0) {
  const Vec3 out{std::cos(turnRad), std::sin(turnRad), 0.0};
  AddPort(def, "inlet", kInlet, nps, Along(kBack, centreToEnd), kBack, centreToEnd, slide);
  AddPort(def, "outlet", kOutlet, nps, Along(out, centreToEnd), out, centreToEnd, slide);
}

Make ButtWeldElbow(double nps, double turnRad, double centreToEnd) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const Pipe pipe = PipeOf(nps);
    const Vec3 start = Along(kBack, centreToEnd);
    brep::SweepPath path;
    path.points = {start, Along(Vec3{std::cos(turnRad), std::sin(turnRad), 0.0}, centreToEnd)};
    brep::SweepSegment bend;
    bend.arc = true;
    bend.centre = Vec3{start.x, centreToEnd / std::tan(0.5 * turnRad), 0.0};
    bend.normal = kUp;
    bend.sweep = turnRad;
    path.segments = {bend};
    brep::Profile outer;
    brep::Profile inner;
    AddElbowPorts(def, nps, turnRad, centreToEnd);
    return CadBuildPipeProfile(pipe.outer, start, kAhead, &outer) &&
           CadBuildPipeProfile(pipe.bore, start, kAhead, &inner) &&
           brep::SweepTube(outer, inner, path, brep::SweepOptions{}, out, why);
  };
}

Make ButtWeldTee(double run, double branch, double runLength, double branchLength) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const Pipe r = PipeOf(run);
    const Pipe b = PipeOf(branch);
    AddStraightPorts(def, run, runLength);
    AddPort(def, "branch", kBranch, branch, Along(kSide, branchLength), kSide, branchLength);
    return brep::MakeBoredTee({r.outer, r.bore, runLength}, {b.outer, b.bore, branchLength}, out, why);
  };
}

/// How much of a reducer's length is straight at each end.
constexpr double kReducerStraight = 0.15;

Make ConcentricReducer(double large, double small, double length) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const Pipe a = PipeOf(large);
    const Pipe b = PipeOf(small);
    const double half = 0.5 * length;
    const double taper = half - kReducerStraight * length;
    AddPort(def, "inlet", kInlet, large, Along(kBack, half), kBack, half);
    AddPort(def, "outlet", kOutlet, small, Along(kAhead, half), kAhead, half);
    return Turned({{-half, a.bore},
                   {-half, a.outer},
                   {-taper, a.outer},
                   {taper, b.outer},
                   {half, b.outer},
                   {half, b.bore},
                   {taper, b.bore},
                   {-taper, a.bore}},
                  out, why);
  };
}

/// Flat along the bottom: the small end sits lower than the large one.
Make EccentricReducer(double large, double small, double length) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const Pipe a = PipeOf(large);
    const Pipe b = PipeOf(small);
    const double half = 0.5 * length;
    const double taper = half - kReducerStraight * length;
    const double drop = a.outer - b.outer;
    const Vec3 at[4] = {{-half, 0.0, 0.0}, {-taper, 0.0, 0.0}, {taper, 0.0, -drop}, {half, 0.0, -drop}};
    std::vector<brep::Profile> outer(4);
    std::vector<brep::Profile> inner(4);
    for (std::size_t i = 0; i < 4; ++i) {
      const Pipe& p = i < 2 ? a : b;
      if (!CadBuildPipeProfile(p.outer, at[i], kAhead, &outer[i]) ||
          !CadBuildPipeProfile(p.bore, at[i], kAhead, &inner[i]))
        return false;
    }
    AddPort(def, "inlet", kInlet, large, at[0], kBack, half);
    AddPort(def, "outlet", kOutlet, small, at[3], kAhead, half);
    return brep::LoftTube(outer, inner, out, why);
  };
}

/// A 2:1 elliptical head on a straight skirt.
Make ButtWeldCap(double nps, double length) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    constexpr int kBands = 6;
    const Pipe p = PipeOf(nps);
    std::vector<std::array<double, 2>> outline{{0.0, p.outer}};
    const auto head = [&](int i, double radius, double crown) {
      const double t = 0.5 * kPi * i / kBands;
      const double depth = 0.5 * radius;
      outline.push_back({crown - depth + depth * std::sin(t), i == kBands ? 0.0 : radius * std::cos(t)});
    };
    for (int i = 0; i <= kBands; ++i)
      head(i, p.outer, length);
    for (int i = kBands; i >= 0; --i)
      head(i, p.bore, length - (p.outer - p.bore));
    outline.push_back({0.0, p.bore});
    AddPort(def, "end", kInlet, nps, Vec3{}, kBack, 0.0);
    return Turned(outline, out, why);
  };
}

/// One end of a class 3000 socket-weld fitting. \p stop is from the centre to where the pipe stops.
brep::FittingEnd SocketEnd(const ForgedRow& f, double stop) {
  const double socket = 0.5 * f.socketBore * kMillimetre;
  const double depth = f.socketDepth * kMillimetre;
  return {socket + f.socketWall * kMillimetre, PipeOf(f.nps).bore, stop + depth, socket, depth};
}

/// One end of a class 3000 threaded fitting; \p length is from the centre to its face.
brep::FittingEnd ThreadedEnd(const ForgedRow& f, double diameterMm, double length) {
  const Pipe p = PipeOf(f.nps);
  return {0.5 * diameterMm * kMillimetre, p.bore, length, p.outer, f.threadLength * kMillimetre};
}

Make ForgedElbow(double nps, double turnRad, const brep::FittingEnd& end) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    AddElbowPorts(def, nps, turnRad, end.length, end.socketDepth);
    return brep::MakeBoredElbow(turnRad, end, out, why);
  };
}

Make ForgedTee(double nps, const brep::FittingEnd& end) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    AddStraightPorts(def, nps, end.length, end.socketDepth);
    AddPort(def, "branch", kBranch, nps, Along(kSide, end.length), kSide, end.length, end.socketDepth);
    return brep::MakeBoredTee(end, end, out, why);
  };
}

/// A straight body bored through, with a socket or thread in each end.
Make ForgedCoupling(double nps, const brep::FittingEnd& e) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    AddStraightPorts(def, nps, e.length, e.socketDepth);
    const double stop = e.length - e.socketDepth;
    return Turned({{-e.length, e.socketRadius},
                   {-e.length, e.outerRadius},
                   {e.length, e.outerRadius},
                   {e.length, e.socketRadius},
                   {stop, e.socketRadius},
                   {stop, e.boreRadius},
                   {-stop, e.boreRadius},
                   {-stop, e.socketRadius}},
                  out, why);
  };
}

Make ForgedCap(double nps, const brep::FittingEnd& e) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    AddPort(def, "end", kInlet, nps, Vec3{}, kBack, 0.0, e.socketDepth);
    return Turned({{0.0, e.socketRadius},
                   {0.0, e.outerRadius},
                   {e.length, e.outerRadius},
                   {e.length, 0.0},
                   {e.socketDepth, 0.0},
                   {e.socketDepth, e.socketRadius}},
                  out, why);
  };
}

/// An outlet standing \p height off a pipe of size \p run, along +Z from the pipe's centreline.
Make BranchOutlet(double run, double branch, double height, double baseRadius, const brep::FittingEnd& outlet) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const double pipe = PipeOf(run).outer;
    brep::FittingEnd end = outlet;
    end.length = pipe + height;
    AddPort(def, "branch", kBranch, branch, Along(kUp, end.length), kUp, end.length, end.socketDepth);
    // A real base nearly as wide as the pipe wraps past its sides; it is drawn just inside them.
    return brep::MakeBranchOutlet(pipe, std::min(baseRadius, 0.97 * pipe), pipe + 0.25 * height, end, out, why);
  };
}

constexpr const char* kFlange150 = "FLANGE_WN_CS150";
constexpr const char* kFlange300 = "FLANGE_WN_CS300";
constexpr const char* kNozzle150 = "NOZZLE_CS150";
constexpr const char* kNozzle300 = "NOZZLE_CS300";

/// How far a flange's raised face stands out.
constexpr double kRaise = 2.0 * kMillimetre;

/// A weld-neck flange, its face up at height \p projection. The end at the origin, called \p start, is the neck's or that
/// of a length of pipe welded to it.
Make WeldNeck(const pipeparts::FlangeRow& f, double projection, const char* start) {
  return [=](CadBlockDefinition* def, Solid* out, Problem* why) {
    const Pipe p = PipeOf(f.nps);
    const double flat = projection - kRaise;
    const double back = flat - f.thickness * kMillimetre;
    const double rim = 0.5 * f.outside * kMillimetre;
    const double raised = 0.5 * f.raisedFace * kMillimetre;
    std::vector<std::array<double, 2>> outline{{0.0, p.bore}, {0.0, p.outer}};
    if (const double neck = flat - f.throughHub * kMillimetre; neck > 1e-9)
      outline.push_back({neck, p.outer});
    outline.insert(outline.end(), {{back, 0.5 * f.hub * kMillimetre},
                                   {back, rim},
                                   {flat, rim},
                                   {flat, raised},
                                   {projection, raised},
                                   {projection, p.bore}});
    Solid body;
    if (!Turned(outline, &body, why))
      return false;
    for (int i = 0; i < f.bolts; ++i) {
      const double a = 2.0 * kPi * (i + 0.5) / f.bolts;  // the holes straddle the centrelines
      const double r = 0.5 * f.boltCircle * kMillimetre;
      Solid drilled;
      if (!brep::SubtractCircleThrough(body, Vec3{flat, r * std::cos(a), r * std::sin(a)}, kAhead,
                                       0.5 * f.holeIn * kInch, &drilled, why))
        return false;
      body = std::move(drilled);
    }
    if (!brep::Rotate(body, Vec3{}, kSide, -0.5 * kPi, out, why))  // stand it up along Z
      return false;
    AddPort(def, start, kInlet, f.nps, Vec3{}, Along(kUp, -1.0), 0.0);
    CadBlockConnection face;
    face.name = "flangeFace";
    face.role = kOutlet;
    face.nominalSize = CadPipeNpsLabel(f.nps);
    face.z = projection;
    face.nz = 1.0;
    CadBlockConnectionMode bolted;
    bolted.name = "Flange face";
    bolted.target = CadConnectionModeTarget::FlangeFace;
    bolted.role = kOutlet;
    face.modes = {bolted};
    def->connections.push_back(std::move(face));
    return true;
  };
}

/// What names and files one part.
struct Label {
  const char* suffix;  ///< of the block's name, after its sizes
  const char* description;
  CadPipePartType type;
  bool automatic = false;
};

class EntryList {
 public:
  std::vector<Entry> all;

  void Add(const Label& label, double size, double second, Make make,
           CadPipePressureClass pressureClass = CadPipePressureClass::None) {
    Entry e;
    e.part.name = CadPipeNpsLabel(size) + (second > 0.0 ? "_x_" + CadPipeNpsLabel(second) : std::string()) + "_" + label.suffix;
    e.part.description = label.description;
    e.part.partType = label.type;
    e.part.nominalSize = CadPipeNpsLabel(size);
    if (second > 0.0 && second != size)
      e.part.secondSize = CadPipeNpsLabel(second);
    e.part.pressureClass = pressureClass;
    e.part.automatic = label.automatic;
    e.make = std::move(make);
    all.push_back(std::move(e));
  }
};

constexpr const char *kElbow90 = "ELBOW_90_LR", *kElbow45 = "ELBOW_45_LR";

constexpr double kQuarterTurn = 0.5 * kPi;
constexpr double kEighthTurn = 0.25 * kPi;

const pipeparts::ButtWeldRow& ButtWeldOf(double nps) {
  return *std::find_if(std::begin(pipeparts::kButtWeld), std::end(pipeparts::kButtWeld),
                       [&](const pipeparts::ButtWeldRow& r) { return r.nps == nps; });
}

void AddButtWeld(EntryList* list) {
  using T = CadPipePartType;
  for (const pipeparts::ButtWeldRow& r : pipeparts::kButtWeld) {
    list->Add({kElbow90, "90 elbow, long radius, butt weld", T::Elbow90, true}, r.nps, 0,
              ButtWeldElbow(r.nps, kQuarterTurn, r.elbow90 * kInch));
    if (r.elbow90Short > 0.0)
      list->Add({"ELBOW_90_SR", "90 elbow, short radius, butt weld", T::Elbow90}, r.nps, 0,
                ButtWeldElbow(r.nps, kQuarterTurn, r.elbow90Short * kInch));
    list->Add({kElbow45, "45 elbow, long radius, butt weld", T::Elbow45, true}, r.nps, 0,
              ButtWeldElbow(r.nps, kEighthTurn, r.elbow45 * kInch));
    list->Add({"TEE", "Equal tee, butt weld", T::Tee, true}, r.nps, 0,
              ButtWeldTee(r.nps, r.nps, r.tee * kInch, r.tee * kInch));
    list->Add({"CAP", "Cap, butt weld", T::Cap, true}, r.nps, 0, ButtWeldCap(r.nps, r.cap * kInch));
  }
  for (const pipeparts::ReducingTeeRow& r : pipeparts::kReducingTees)
    list->Add({"TEE", "Reducing tee, butt weld", T::Tee, true}, r.run, r.outlet,
              ButtWeldTee(r.run, r.outlet, ButtWeldOf(r.run).tee * kInch, r.outletLength * kInch));
  for (const pipeparts::ReducerSizes& r : pipeparts::kReducers)
    for (const double small : r.small) {
      if (!(small > 0.0))
        break;
      const double length = ButtWeldOf(r.large).reducer * kInch;
      list->Add({"REDUCER_CONC", "Concentric reducer, butt weld", T::Reducer, true}, r.large, small,
                ConcentricReducer(r.large, small, length));
      list->Add({"REDUCER_ECC", "Eccentric reducer, butt weld", T::Reducer}, r.large, small,
                EccentricReducer(r.large, small, length));
    }
}

void AddForged(EntryList* list) {
  using T = CadPipePartType;
  for (const ForgedRow& f : pipeparts::kForged) {
    const double n = f.nps;
    list->Add({"SW_ELBOW_90", "90 elbow, socket weld, class 3000", T::Elbow90}, n, 0,
              ForgedElbow(n, kQuarterTurn, SocketEnd(f, f.elbow90 * kMillimetre)));
    list->Add({"SW_ELBOW_45", "45 elbow, socket weld, class 3000", T::Elbow45}, n, 0,
              ForgedElbow(n, kEighthTurn, SocketEnd(f, f.elbow45 * kMillimetre)));
    list->Add({"SW_TEE", "Tee, socket weld, class 3000", T::Tee}, n, 0,
              ForgedTee(n, SocketEnd(f, f.elbow90 * kMillimetre)));
    list->Add({"SW_COUPLING", "Coupling, socket weld, class 3000", T::Coupling, true}, n, 0,
              ForgedCoupling(n, SocketEnd(f, 0.5 * f.couplingGap * kMillimetre)));
    brep::FittingEnd cap = SocketEnd(f, 0.0);
    cap.outerRadius = 0.5 * f.capDiameter * kMillimetre;
    cap.length = f.capLength * kMillimetre;
    list->Add({"SW_CAP", "Cap, socket weld, class 3000", T::Cap}, n, 0, ForgedCap(n, cap));
    list->Add({"THD_ELBOW_90", "90 elbow, threaded, class 3000", T::Elbow90}, n, 0,
              ForgedElbow(n, kQuarterTurn, ThreadedEnd(f, f.threadBand, f.thread90 * kMillimetre)));
    list->Add({"THD_ELBOW_45", "45 elbow, threaded, class 3000", T::Elbow45}, n, 0,
              ForgedElbow(n, kEighthTurn, ThreadedEnd(f, f.threadBand, f.thread45 * kMillimetre)));
    list->Add({"THD_TEE", "Tee, threaded, class 3000", T::Tee}, n, 0,
              ForgedTee(n, ThreadedEnd(f, f.threadBand, f.thread90 * kMillimetre)));
    list->Add({"THD_COUPLING", "Coupling, threaded, class 3000", T::Coupling}, n, 0,
              ForgedCoupling(n, ThreadedEnd(f, f.threadCouplingDiameter, 0.5 * f.threadCoupling * kMillimetre)));
    list->Add({"THD_CAP", "Cap, threaded, class 3000", T::Cap}, n, 0,
              ForgedCap(n, ThreadedEnd(f, f.threadCouplingDiameter, f.threadCap * kMillimetre)));
  }
}

void AddOutlets(EntryList* list) {
  using T = CadPipePartType;
  for (const CadPipeNpsEntry& run : kCadPipeNpsTable)
    for (const pipeparts::OutletRow& o : pipeparts::kOutlets) {
      if (o.nps > run.nps)
        continue;
      const bool full = o.nps == run.nps;
      const Pipe pipe = PipeOf(o.nps);
      const double base = 0.5 * o.weldBase * kMillimetre;
      list->Add({"WELDOLET", "Weldolet, butt weld branch", T::Olet, true}, run.nps, o.nps,
                BranchOutlet(run.nps, o.nps, (full ? o.weldHeightFull : o.weldHeight) * kMillimetre, base,
                             {pipe.outer, pipe.bore}));
      const ForgedRow* f = std::find_if(std::begin(pipeparts::kForged), std::end(pipeparts::kForged),
                                        [&](const ForgedRow& r) { return r.nps == o.nps; });
      if (!(o.socketHeight > 0.0) || f == std::end(pipeparts::kForged))
        continue;
      list->Add({"SOCKOLET", "Sockolet, socket weld branch, class 3000", T::Olet}, run.nps, o.nps,
                BranchOutlet(run.nps, o.nps, o.socketHeight * kMillimetre, base, SocketEnd(*f, 0.0)));
      list->Add({"THREADOLET", "Threadolet, threaded branch, class 3000", T::Olet}, run.nps, o.nps,
                BranchOutlet(run.nps, o.nps, (full ? o.threadHeightFull : o.threadHeight) * kMillimetre, base,
                             ThreadedEnd(*f, f->threadCouplingDiameter, 0.0)));
    }
}

/// How far a nozzle stands off its shell. No standard sets it; these are common.
double NozzleProjection(double nps) { return (nps <= 4.0 ? 6.0 : nps <= 12.0 ? 8.0 : 10.0) * kInch; }

template <std::size_t N>
void AddNozzles(EntryList* list, const pipeparts::FlangeRow (&rows)[N], const Label& label,
                CadPipePressureClass pressureClass) {
  for (const pipeparts::FlangeRow& f : rows)
    list->Add(label, f.nps, 0, WeldNeck(f, NozzleProjection(f.nps), "shell"), pressureClass);
}

template <std::size_t N>
void AddFlanges(EntryList* list, const pipeparts::FlangeRow (&rows)[N], const Label& label,
                CadPipePressureClass pressureClass) {
  for (const pipeparts::FlangeRow& f : rows)
    list->Add(label, f.nps, 0, WeldNeck(f, f.throughHub * kMillimetre + kRaise, "weldNeck"), pressureClass);
}

const std::vector<Entry>& Entries() {
  static const std::vector<Entry> all = [] {
    EntryList list;
    AddButtWeld(&list);
    AddForged(&list);
    AddOutlets(&list);
    AddNozzles(&list, pipeparts::kClass150,
               {kNozzle150, "Nozzle, weld neck flange, class 150", CadPipePartType::Nozzle, true},
               CadPipePressureClass::CS150);
    AddNozzles(&list, pipeparts::kClass300,
               {kNozzle300, "Nozzle, weld neck flange, class 300", CadPipePartType::Nozzle, true},
               CadPipePressureClass::CS300);
    AddFlanges(&list, pipeparts::kClass150, {kFlange150, "Flange, weld neck, class 150", CadPipePartType::Flange},
               CadPipePressureClass::CS150);
    AddFlanges(&list, pipeparts::kClass300, {kFlange300, "Flange, weld neck, class 300", CadPipePartType::Flange},
               CadPipePressureClass::CS300);
    return std::move(list.all);
  }();
  return all;
}

const Entry* FindEntry(std::string_view name) {
  const auto lower = [](std::string_view s) {
    std::string out(s);
    for (char& c : out)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
  };
  static const std::unordered_map<std::string, std::size_t> byName = [&] {
    std::unordered_map<std::string, std::size_t> m;
    for (std::size_t i = 0; i < Entries().size(); ++i)
      m.emplace(lower(Entries()[i].part.name), i);
    return m;
  }();
  const auto it = byName.find(lower(name));
  return it == byName.end() ? nullptr : &Entries()[it->second];
}

}  // namespace

const std::vector<StandardPipePart>& StandardPipeParts() {
  static const std::vector<StandardPipePart> parts = [] {
    std::vector<StandardPipePart> out;
    out.reserve(Entries().size());
    for (const Entry& e : Entries())
      out.push_back(e.part);
    return out;
  }();
  return parts;
}

StandardFlangeSize StandardFlange(std::string_view nominalSize, CadPipePressureClass pressureClass) {
  const CadPipeNpsEntry* size = CadPipeNpsFind(nominalSize);
  const auto in = [&](const auto& rows, const char* flange, const char* nozzle) -> StandardFlangeSize {
    for (const pipeparts::FlangeRow& f : rows)
      if (size && f.nps == size->nps)
        return {CadPipeNpsLabel(f.nps) + "_" + flange, CadPipeNpsLabel(f.nps) + "_" + nozzle, f.outside * kMillimetre,
                f.throughHub * kMillimetre + kRaise, NozzleProjection(f.nps)};
    return {};
  };
  switch (pressureClass) {
  case CadPipePressureClass::CS150: return in(pipeparts::kClass150, kFlange150, kNozzle150);
  case CadPipePressureClass::CS300: return in(pipeparts::kClass300, kFlange300, kNozzle300);
  default: return {};
  }
}

StandardElbowSize StandardElbow(std::string_view nominalSize, CadPipePartType type) {
  const CadPipeNpsEntry* size = CadPipeNpsFind(nominalSize);
  if (!size || (type != CadPipePartType::Elbow90 && type != CadPipePartType::Elbow45))
    return {};
  const bool quarter = type == CadPipePartType::Elbow90;
  const pipeparts::ButtWeldRow& row = ButtWeldOf(size->nps);
  return {CadPipeNpsLabel(size->nps) + "_" + (quarter ? kElbow90 : kElbow45), (quarter ? row.elbow90 : row.elbow45) * kInch};
}

const StandardPipePart* FindStandardPipePart(std::string_view name) {
  const Entry* e = FindEntry(name);
  return e ? &e->part : nullptr;
}

bool BuildStandardPipePart(const StandardPipePart& part, CadBlockDefinition* out, std::string* why) {
  const Entry* e = FindEntry(part.name);
  if (!e || !out)
    return false;
  CadBlockDefinition def;
  def.name = e->part.name;
  def.description = e->part.description;
  def.partType = e->part.partType;
  def.nominalSize = e->part.nominalSize;
  def.pressureClass = e->part.pressureClass;
  // No units of its own: like the pipe it joins, it is in the drawing's own feet and is never rescaled.
  def.units = "unitless";
  Solid solid;
  Problem problem = Problem::Ok;
  if (!e->make(&def, &solid, &problem)) {
    if (why)
      *why = std::string(brep::ProblemText(problem));
    return false;
  }
  def.content.cadSolids.push_back(std::make_shared<const Solid>(std::move(solid)));
  def.content.cadSolidAttrs.push_back(EntityAttributes{});
  *out = std::move(def);
  return true;
}
