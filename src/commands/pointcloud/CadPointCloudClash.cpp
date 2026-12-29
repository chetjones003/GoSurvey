#include "pointcloud/CadPointCloudCompare.hpp"

#include "CadCommandsInternal.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadScanChecks.hpp"
#include "pointcloud/CadScanShapes.hpp"
#include "GoSurvey/PointCloud/ParallelFor.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Geometry/TriangleTree.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <tuple>

using namespace pointcloudcmd;
using namespace scanchecks;
using geometry::TriangleTree;
using ray3d::Vec3;
using Kind = ScanClashes::Kind;

namespace {

constexpr const char* kClashVerb = "POINTCLOUDCLASH";
/// The closest gap is looked for this far, in feet, or as far as the clearance when that is more.
constexpr double kSearchFeet = 20.0;

/// One object while the scan is read, and the nearest or deepest scan point so far.
struct Checked {
  TriangleTree tree;
  ScanClashes::Row row;
  bool any = false;

  /// How far a scan point can be and still matter.
  [[nodiscard]] double reach(const ScanClashes& c) const { return std::max(c.clearance, any ? row.gap : c.searched); }

  void look(const ScanClashes& c, const Vec3& at) {
    const double off = tree.box().distanceSquared(at);
    double within = reach(c);
    if (off > within * within)
      return;
    if (off <= 0.0)  // it can be deep inside, a long way from any face
      within = std::numeric_limits<double>::infinity();
    const auto nearest = tree.nearest(at, within);
    if (!nearest)
      return;
    if (nearest->distance < -c.overlap)
      ++row.inside;
    else if (nearest->distance < c.clearance)
      ++row.tooClose;
    if (!any || nearest->distance < row.gap) {
      any = true;
      row.gap = nearest->distance;
      row.scanPoint = at;
      row.designPoint = nearest->at;
    }
  }
};

TriangleTree::Box BoxInDrawing(const pointcloud::Bounds& b, const pointcloud::Placement& place) {
  constexpr double kNone = std::numeric_limits<double>::infinity();
  TriangleTree::Box box{{kNone, kNone, kNone}, {-kNone, -kNone, -kNone}};
  for (int corner = 0; corner < 8; ++corner) {
    double at[3];
    place.toDrawing((corner & 1) ? b.maxX : b.minX, (corner & 2) ? b.maxY : b.minY, (corner & 4) ? b.maxZ : b.minZ, at);
    for (std::size_t k = 0; k < 3; ++k) {
      box.low[k] = std::min(box.low[k], at[k]);
      box.high[k] = std::max(box.high[k], at[k]);
    }
  }
  return box;
}

/// Checks every object against one cloud. False when it stopped, with the error set unless it was told to.
bool CheckCloud(CompareRun* run, const ScanClashes& c, const OpenScan& scan, std::vector<Checked>* objects) {
  const CadPointCloud& pc = *scan.cloud;
  const pointcloud::ScanView view = pc.view ? *pc.view : pointcloud::ScanView{};
  pointcloud::PointSet leaf;
  std::vector<Vec3> at;
  std::vector<Checked*> close;
  for (std::size_t n = 0; n < scan.cache.octree.nodes.size(); ++n) {
    const pointcloud::Node& node = scan.cache.octree.nodes[n];
    if (!node.isLeaf() || node.pointCount == 0 || view.hides(node.bounds))
      continue;
    if (run->stopped())
      return false;
    run->pointsRead.fetch_add(node.pointCount, std::memory_order_relaxed);
    const TriangleTree::Box box = BoxInDrawing(node.bounds, pc.placement);
    close.clear();
    for (Checked& object : *objects)
      if (!object.tree.empty() && object.tree.box().distanceTo(box) <= object.reach(c))
        close.push_back(&object);
    if (close.empty())
      continue;
    if (!pointcloudcache::ReadLeaf(scan.cache, static_cast<int>(n), &leaf)) {
      run->error = "the scan's cache could not be read.";
      return false;
    }
    at.clear();
    for (std::size_t i = 0; i < leaf.count(); ++i) {
      const double* p = &leaf.xyz[i * 3];
      if (!view.shows(p[0], p[1], p[2], ClassAt(leaf, i)))
        continue;
      double q[3];
      pc.placement.toDrawing(p[0], p[1], p[2], q);
      at.push_back({q[0], q[1], q[2]});
    }
    ParallelFor(close.size(), 1, [&](std::size_t i) {
      for (const Vec3& p : at)
        close[i]->look(c, p);
    });
  }
  return true;
}

void FindClashes(CompareRun* run, ScanClashes& c) {
  std::vector<Checked> objects(c.design.objects.size());
  ParallelFor(objects.size(), 1, [&](std::size_t i) {
    if (run->stopped())
      return;
    std::vector<double> verts;
    std::vector<std::uint32_t> indices;
    objects[i].row.object = i;
    if (AddDesignTriangles(c.design.objects[i], c.design.chord, &verts, &indices))
      objects[i].tree = TriangleTree(verts, indices);
  });
  for (const OpenScan& scan : OpenEveryPoint(run))
    if (!CheckCloud(run, c, scan, &objects))
      return;
  for (Checked& object : objects) {
    ScanClashes::Row& row = object.row;
    row.kind = object.tree.empty()        ? Kind::NotChecked
               : !object.any              ? Kind::NothingNear
               : row.gap < -c.overlap     ? Kind::Clash
               : row.gap < c.clearance    ? Kind::TooClose
                                          : Kind::Clear;
    c.rows.push_back(row);
  }
  std::stable_sort(c.rows.begin(), c.rows.end(), [](const ScanClashes::Row& a, const ScanClashes::Row& b) {
    return std::tie(a.kind, a.gap) < std::tie(b.kind, b.gap);
  });
}

std::string GapText(const AppCommandState& st, const ScanClashes::Row& row) {
  const std::string size = FormatLinear(std::fabs(row.gap), st.displayLinearPrecision);
  return row.gap < 0.0 ? "the scan is " + size + " inside it" : "the closest scan point is " + size + " away";
}

void ShowRow(AppCommandState& st, ScanClashes* c, const std::string& which, std::vector<std::string>& log) {
  double number = 0.0;
  if (!ParseFiniteNumber(which, &number) || number != std::floor(number) || number < 1.0 ||
      number > static_cast<double>(c->rows.size())) {
    log.push_back(std::string(kClashVerb) + " - use SHOW <row>, 1 to " + std::to_string(c->rows.size()) + ".");
    return;
  }
  const ScanClashes::Row& row = c->rows[static_cast<std::size_t>(number) - 1];
  const std::string& name = c->design.objects[row.object].name;
  if (row.kind == Kind::NotChecked) {
    log.push_back(std::string(kClashVerb) + " - the shape of " + name + " could not be worked out, so it was not checked.");
    return;
  }
  if (row.kind == Kind::NothingNear) {
    log.push_back(std::string(kClashVerb) + " - no scan point is within " + FormatLinear(c->searched, st.displayLinearPrecision) +
                  " of " + name + ".");
    return;
  }
  c->shown = static_cast<int>(number) - 1;
  MarkPlace(st, row.scanPoint, row.designPoint, std::fabs(row.gap), log);
  log.push_back(std::string(kClashVerb) + " - " + name + ": " + GapText(st, row) + ", at " + ScanPlaceText(st, row.scanPoint) + ".");
}

void DrawGaps(AppCommandState& st, const ScanClashes& c, std::vector<std::string>& log) {
  if (!scanshape::MayDraw(st, kClashVerb, log))
    return;
  const auto refuse = [&](const char* why) { log.push_back(std::string(kClashVerb) + " - " + why); };
  if (!CheckedStill(st, c))
    return refuse("the scan or the objects changed since; check them again first.");
  const auto drawn = [](const ScanClashes::Row& row) {
    return (row.kind == Kind::Clash || row.kind == Kind::TooClose) && row.gap != 0.0;
  };
  const auto count = std::count_if(c.rows.begin(), c.rows.end(), drawn);
  if (count == 0)
    return refuse("nothing clashes or is too close, so there is nothing to draw.");
  PushUndoSnapshot(st, "Draw scan clashes");
  for (const ScanClashes::Row& row : c.rows)
    if (drawn(row))
      scanshape::PlaceLine(st, row.scanPoint, row.designPoint);
  BumpCadGpuCache(st);
  log.push_back(std::string(kClashVerb) + " - drew " + scanshape::Counted(static_cast<int>(count), "line", "lines") +
                ", each from the scan to the object at its worst place.");
}

/// Keeps a finished check and says what it found.
void TakeClashes(AppCommandState& st, const std::shared_ptr<ScanClashes>& clashes, std::vector<std::string>& log) {
  const ScanClashes& c = *clashes;
  const int clash = c.count(Kind::Clash), close = c.count(Kind::TooClose), unchecked = c.count(Kind::NotChecked);
  std::string text = std::to_string(clash) + " of " + scanshape::Counted(static_cast<int>(c.rows.size()), "object", "objects") +
                     (clash == 1 ? " clashes" : " clash") + " with the scan, and " + std::to_string(close) + (clash > 0 ? " more " : " ") +
                     (close == 1 ? "is" : "are") + " closer than " + FormatLinear(c.clearance, st.displayLinearPrecision) + ".";
  const auto worst = std::find_if(c.rows.begin(), c.rows.end(), [](const ScanClashes::Row& r) { return r.kind != Kind::NotChecked; });
  if (worst != c.rows.end() && worst->kind != Kind::NothingNear)
    text += " The worst is " + c.design.objects[worst->object].name + ": " + GapText(st, *worst) + ".";
  else if (worst != c.rows.end())
    text = "no scan point is within " + FormatLinear(c.searched, st.displayLinearPrecision) + " of any object.";
  if (unchecked > 0)
    text += " The shape of " + std::to_string(unchecked) + " could not be worked out, so " + (unchecked == 1 ? "it was" : "they were") +
            " not checked.";
  log.push_back(std::string(kClashVerb) + " - " + text);
  st.pointCloudClashes = clashes;
}

}  // namespace

int ScanClashes::count(Kind kind) const {
  return static_cast<int>(std::count_if(rows.begin(), rows.end(), [kind](const Row& r) { return r.kind == kind; }));
}

const char* ScanClashKindText(Kind kind) {
  switch (kind) {
    case Kind::Clash: return "Clash";
    case Kind::TooClose: return "Too close";
    case Kind::NotChecked: return "Not checked";
    case Kind::Clear: return "Clear";
    case Kind::NothingNear: break;
  }
  return "Nothing near";
}

double PointCloudClashClearance(const AppCommandState& st) { return UsedOr(st, st.pointCloudClashClearanceFeet, 0.25); }
double PointCloudClashOverlap(const AppCommandState& st) { return UsedOr(st, st.pointCloudClashOverlapFeet, 0.05); }

void RunPointCloudClash(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  std::vector<std::string> words;
  std::istringstream in(StringUtil::toLowerAsciiCopy(args));
  for (std::string word; in >> word;)
    words.push_back(word);
  const std::string first = words.empty() ? std::string() : words.front();
  if ((words.size() == 1 && (first == "off" || first == "draw")) || (words.size() == 2 && first == "show")) {
    if (!st.pointCloudClashes) {
      log.push_back(std::string(kClashVerb) + " - check the scan for clashes first.");
    } else if (first == "off") {
      st.pointCloudClashes.reset();
      st.pointCloudMark.clear();
      log.push_back(std::string(kClashVerb) + " - the clash list is closed.");
    } else if (first == "draw") {
      DrawGaps(st, *st.pointCloudClashes, log);
    } else {
      ShowRow(st, st.pointCloudClashes.get(), words[1], log);
    }
    return;
  }
  double clearance = PointCloudClashClearance(st), overlap = PointCloudClashOverlap(st);
  bool ok = words.size() % 2 == 0;
  for (std::size_t i = 0; ok && i < words.size(); i += 2) {
    double* const value = words[i] == "clearance" ? &clearance : words[i] == "overlap" ? &overlap : nullptr;
    ok = value && ParseFiniteNumber(words[i + 1], value) && *value > 0.0;
  }
  if (!ok) {
    log.push_back(std::string(kClashVerb) + " - use " + kClashVerb + " [CLEARANCE <distance>] [OVERLAP <distance>], or SHOW <row>, DRAW or OFF.");
    return;
  }
  if (!NoScanJobRunning(st, kClashVerb, log))
    return;
  const auto clashes = std::make_shared<ScanClashes>();
  ScanClashes& c = *clashes;
  c.working = "Looking for Clashes";
  c.clearance = clearance;
  c.overlap = overlap;
  c.searched = std::max(kSearchFeet / FeetPerUnit(st), clearance);
  c.design = ScanDesignShown(st);
  if (c.design.objects.empty()) {
    log.push_back(std::string(kClashVerb) + " - there is no visible solid, pipe, block with solids or mesh to check.");
    return;
  }
  const std::string what = c.design.text();
  if (!StartCheck(st, kClashVerb, clashes, [clashes](CompareRun* run) { FindClashes(run, *clashes); },
                  [clashes](AppCommandState& now, std::vector<std::string>& to) { TakeClashes(now, clashes, to); }, log))
    return;
  st.pointCloudClashClearanceFeet = clearance * FeetPerUnit(st);
  st.pointCloudClashOverlapFeet = overlap * FeetPerUnit(st);
  log.push_back(std::string(kClashVerb) + " - checking " + what + " against the scan...");
}
