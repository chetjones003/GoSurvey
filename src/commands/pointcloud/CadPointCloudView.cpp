#include "pointcloud/CadPointCloudView.hpp"

#include "CadCommandsInternal.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "engine/CommandRegistry.hpp"
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudStray.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <sstream>

using pointcloud::ScanView;
using ray3d::Vec3;

namespace pointcloudcmd {

bool ParseNumber(const std::string& text, double* out) {
  const std::string t = StringUtil::trimCopy(text);
  char* end = nullptr;
  *out = std::strtod(t.c_str(), &end);
  return !t.empty() && end == t.c_str() + t.size() && std::isfinite(*out);
}

int IndexOfCloud(const AppCommandState& st, std::uint64_t id) {
  const auto& attrs = st.drawing.cadPointCloudAttrs;
  for (std::size_t i = 0; i < std::min(st.drawing.cadPointClouds.size(), attrs.size()); ++i)
    if (attrs[i].id == id && st.drawing.cadPointClouds[i])
      return static_cast<int>(i);
  return -1;
}

std::vector<std::uint64_t> TargetClouds(const AppCommandState& st) {
  const auto& attrs = st.drawing.cadPointCloudAttrs;
  std::vector<std::uint64_t> ids;
  const std::size_t count = std::min(st.drawing.cadPointClouds.size(), attrs.size());
  for (const SelectedEntity& e : st.selection)
    if (e.type == SelectedEntity::Type::PointCloud && e.index >= 0 && static_cast<std::size_t>(e.index) < count)
      ids.push_back(attrs[static_cast<std::size_t>(e.index)].id);
  if (ids.empty())
    for (std::size_t i = 0; i < count; ++i)
      if (PointCloudVisible(st, i))
        ids.push_back(attrs[i].id);
  return ids;
}

std::vector<std::uint64_t> StartOn(AppCommandState& st, const char* verb, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back(std::string(verb) + " - the project is read-only; nothing was changed.");
    return {};
  }
  if (st.pointCloudStrayAsync) {
    log.push_back(std::string(verb) + " - wait for the search for stray points to finish, or cancel it.");
    return {};
  }
  std::vector<std::uint64_t> ids;
  bool locked = false;
  for (const std::uint64_t id : TargetClouds(st)) {
    const std::string& name = st.drawing.cadPointCloudAttrs[static_cast<std::size_t>(IndexOfCloud(st, id))].layer;
    const CadLayerRow* layer = FindDrawingLayerRowCi(st, name.empty() ? "0" : name);
    if (!layer || !layer->locked) {
      ids.push_back(id);
      continue;
    }
    locked = true;
    log.push_back(std::string(verb) + " - the point cloud is on locked layer \"" + layer->name +
                  "\"; unlock the layer to change it.");
  }
  if (ids.empty() && !locked)
    log.push_back(std::string(verb) + " - there is no visible point cloud in this drawing.");
  return ids;
}

void MapToCache(const pointcloud::Placement& place, std::vector<double>* xyz) {
  if (place.isIdentity())
    return;
  for (std::size_t i = 0; i + 2 < xyz->size(); i += 3) {
    double* p = xyz->data() + i;
    double q[3] = {p[0], p[1], p[2]};
    if (place.toCache(p[0], p[1], p[2], q))
      std::copy(q, q + 3, p);
  }
}

}  // namespace pointcloudcmd

using namespace pointcloudcmd;

namespace {

/// "7", "ground" or "Class 40".
bool ParseClass(const std::string& text, std::uint8_t* cls) {
  const std::string t = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(text));
  for (int i = 0; i < 256; ++i) {
    const auto c = static_cast<std::uint8_t>(i);
    if (t == std::to_string(i) || t == StringUtil::toLowerAsciiCopy(pointcloud::ClassName(c))) {
      *cls = c;
      return true;
    }
  }
  return false;
}

/// One class by name, or any number of them by number: "road surface", "7 18", "3,4,5".
bool ParseClasses(const std::string& text, std::bitset<256>* out) {
  std::uint8_t cls = 0;
  if (ParseClass(text, &cls)) {
    out->set(cls);
    return true;
  }
  std::string spaced = text;
  std::replace(spaced.begin(), spaced.end(), ',', ' ');
  std::istringstream in(spaced);
  for (std::string word; in >> word; out->set(cls))
    if (!ParseClass(word, &cls))
      return false;
  return out->any();
}

std::string PercentText(double share) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), share > 0.0 && share < 0.1 ? "%.1f%%" : "%.0f%%", share * 100.0);
  return buf;
}

/// Replaces the view of each of \p ids as one undo step. \p change edits a copy of the cloud's view and returns false
/// when it leaves it as it was.
void ChangeViews(AppCommandState& st, const std::vector<std::uint64_t>& ids, const std::string& verb,
                 const std::string& what, const std::function<bool(const CadPointCloud&, ScanView*)>& change,
                 std::vector<std::string>& log) {
  std::vector<std::pair<std::size_t, std::shared_ptr<const CadPointCloud>>> changed;
  bool refused = false;
  std::int64_t shown = 0, total = 0;
  for (const std::uint64_t id : ids) {
    const int index = IndexOfCloud(st, id);
    if (index < 0)
      continue;
    const CadPointCloud& pc = *st.drawing.cadPointClouds[static_cast<std::size_t>(index)];
    ScanView view = pc.view ? *pc.view : ScanView{};
    if (!change(pc, &view))
      continue;
    std::string why;
    std::shared_ptr<const CadPointCloud> next = PointCloudWithView(pc, std::move(view), &why);
    if (!next) {
      log.push_back(verb + " - " + why);
      refused = true;
      continue;
    }
    shown += next->pointCount();
    total += next->pointCount() + static_cast<std::int64_t>(next->hiddenPreview.count());
    changed.emplace_back(static_cast<std::size_t>(index), std::move(next));
  }
  if (changed.empty()) {
    if (!refused)
      log.push_back(verb + " - nothing to change.");
    return;
  }
  PushUndoSnapshot(st, what);
  for (auto& [index, next] : changed)
    st.drawing.cadPointClouds[index] = std::move(next);
  BumpCadGpuCache(st);
  log.push_back(verb + " - " + what + ": about " + PercentText(static_cast<double>(shown) / static_cast<double>(total)) +
                " of the scan is shown.");
}

/// The region in the cloud's own coordinates.
bool RegionToCache(const pointcloud::Placement& place, pointcloud::Region* r) {
  const double scale = place.scale();
  std::array<double, 3> origin{};
  if (!(scale > 0.0) || !place.toCache(r->origin[0], r->origin[1], r->origin[2], origin.data()))
    return false;
  r->origin = origin;
  for (std::array<double, 3>* axis : {&r->uAxis, &r->vAxis, &r->nAxis}) {
    std::array<double, 3> a{};
    if (!place.directionToCache((*axis)[0], (*axis)[1], (*axis)[2], a.data()))
      return false;
    for (std::size_t k = 0; k < 3; ++k)
      (*axis)[k] = a[k] * scale;  // directionToCache divides a length by the scale; an axis stays of unit length
  }
  for (double& d : r->outline)
    d /= scale;
  r->minN /= scale;
  r->maxN /= scale;
  return r->valid();
}

pointcloud::Bounds BoundsOf(const std::vector<double>& xyz) {
  pointcloud::Bounds b{xyz[0], xyz[1], xyz[2], xyz[0], xyz[1], xyz[2]};
  for (std::size_t i = 3; i + 2 < xyz.size(); i += 3) {
    b.minX = std::min(b.minX, xyz[i]);
    b.maxX = std::max(b.maxX, xyz[i]);
    b.minY = std::min(b.minY, xyz[i + 1]);
    b.maxY = std::max(b.maxY, xyz[i + 1]);
    b.minZ = std::min(b.minZ, xyz[i + 2]);
    b.maxZ = std::max(b.maxZ, xyz[i + 2]);
  }
  return b;
}

bool ParseShape(const std::string& word, PointCloudShape* shape) {
  const std::string w = StringUtil::toLowerAsciiCopy(word);
  if (w == "r" || w == "rectangle")
    *shape = PointCloudShape::Rectangle;
  else if (w == "p" || w == "polygon")
    *shape = PointCloudShape::Polygon;
  else if (w == "b" || w == "box")
    *shape = PointCloudShape::Box;
  else
    return false;
  return true;
}

using Action = stepengine::PointCloudRegionSession::Action;

void StartRegion(AppCommandState& st, Action action, PointCloudShape shape, std::vector<std::string>& log) {
  const char* verb = action == Action::Clip ? "POINTCLOUDCLIP" : "POINTCLOUDCLASS";
  if (st.activeSpaceIndex != kModelSpaceIndex) {
    log.push_back(std::string(verb) + " - switch to model space first.");
    return;
  }
  std::vector<std::uint64_t> ids = StartOn(st, verb, log);
  if (ids.empty())
    return;
  if (st.active != CadCommandKind::None)
    stepengine::CancelActiveSession(st, log);
  auto session = std::make_unique<stepengine::PointCloudRegionSession>(action, shape, std::move(ids));
  const std::string prompt = session->currentStep(st).prompt;
  stepengine::BeginSession(st, std::move(session), true);
  log.push_back(prompt);
}

void RunPointCloudClip(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  PointCloudShape shape = PointCloudShape::Rectangle;
  std::istringstream in(args);
  for (std::string word; in >> word;) {
    const std::string w = StringUtil::toLowerAsciiCopy(word);
    if (w == "i" || w == "inside")
      st.pointCloudClipKeepInside = true;
    else if (w == "o" || w == "outside")
      st.pointCloudClipKeepInside = false;
    else if (!ParseShape(w, &shape)) {
      log.push_back("POINTCLOUDCLIP - use POINTCLOUDCLIP [Rectangle|Polygon|Box] [Inside|Outside].");
      return;
    }
  }
  StartRegion(st, Action::Clip, shape, log);
}

void RunPointCloudClass(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  PointCloudShape shape = PointCloudShape::Polygon;
  std::string cls = StringUtil::trimCopy(args);
  const std::size_t space = cls.find_last_of(' ');
  if (ParseShape(cls.substr(space == std::string::npos ? 0 : space + 1), &shape))
    cls.resize(space == std::string::npos ? 0 : space);
  if (!cls.empty()) {
    std::uint8_t parsed = 0;
    if (!ParseClass(cls, &parsed)) {
      log.push_back("POINTCLOUDCLASS - no class \"" + cls + "\". Use a number from 0 to 255 or a name such as Ground.");
      return;
    }
    st.pointCloudPaintClass = parsed;
  }
  StartRegion(st, Action::Paint, shape, log);
}

void RunPointCloudUnclip(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string a = StringUtil::toLowerAsciiCopy(args);
  if (!a.empty() && a != "last" && a != "all") {
    log.push_back("POINTCLOUDUNCLIP - use POINTCLOUDUNCLIP [LAST|ALL].");
    return;
  }
  const std::vector<std::uint64_t> ids = StartOn(st, "POINTCLOUDUNCLIP", log);
  if (ids.empty())
    return;
  const bool last = a == "last";
  const auto removeClips = [last](const CadPointCloud&, ScanView* view) {
    if (view->clips.empty())
      return false;
    view->clips.resize(last ? view->clips.size() - 1 : 0);
    return true;
  };
  ChangeViews(st, ids, "POINTCLOUDUNCLIP", last ? "last clip removed" : "clips removed", removeClips, log);
}

void RunPointCloudThin(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  double spacing = st.pointCloudThinSpacing;
  if (StringUtil::toLowerAsciiCopy(args) == "off")
    spacing = 0.0;
  else if (!args.empty() && (!ParseNumber(args, &spacing) || spacing < 0.0)) {
    log.push_back("POINTCLOUDTHIN - use POINTCLOUDTHIN <spacing>, or POINTCLOUDTHIN OFF for every point.");
    return;
  }
  const std::vector<std::uint64_t> ids = StartOn(st, "POINTCLOUDTHIN", log);
  if (ids.empty())
    return;
  if (spacing > 0.0)
    st.pointCloudThinSpacing = spacing;
  const auto thin = [spacing](const CadPointCloud& pc, ScanView* view) {
    const double inCache = spacing / pc.placement.scale();
    return std::exchange(view->spacing, inCache) != inCache;
  };
  ChangeViews(st, ids, "POINTCLOUDTHIN",
              spacing > 0.0 ? "one point every " + FormatLinear(spacing, st.displayLinearPrecision) : "every point",
              thin, log);
}

void RunPointCloudClasses(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::size_t space = args.find(' ');
  const std::string option = StringUtil::toLowerAsciiCopy(args.substr(0, space));
  const std::string list = space == std::string::npos ? std::string() : args.substr(space + 1);
  std::bitset<256> classes;
  const bool all = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(list)) == "all";
  if ((option != "hide" && option != "show" && option != "only") ||
      (all ? option != "show" : !ParseClasses(list, &classes))) {
    log.push_back("POINTCLOUDCLASSES - use POINTCLOUDCLASSES HIDE <classes>, SHOW <classes>|ALL or ONLY <classes>; "
                  "a class is a number from 0 to 255 or a name such as Ground.");
    return;
  }
  const std::vector<std::uint64_t> ids = StartOn(st, "POINTCLOUDCLASSES", log);
  if (ids.empty())
    return;
  const auto showHide = [&](const CadPointCloud&, ScanView* view) {
    const std::bitset<256> before = view->hiddenClasses;
    if (all)
      view->hiddenClasses.reset();
    else if (option == "hide")
      view->hiddenClasses |= classes;
    else if (option == "show")
      view->hiddenClasses &= ~classes;
    else
      view->hiddenClasses = ~classes;
    return view->hiddenClasses != before;
  };
  ChangeViews(st, ids, "POINTCLOUDCLASSES", "classes shown changed", showHide, log);
}

}  // namespace

std::shared_ptr<const CadPointCloud> PointCloudWithView(const CadPointCloud& pc, ScanView view, std::string* why) {
  if (!pc.placement.isSimilarity()) {
    *why = "the point cloud's placement cannot be used.";
    return nullptr;
  }
  auto out = std::make_shared<CadPointCloud>(pc);

  // Everything the preview has, as it came.
  pointcloud::PointSet points{std::move(out->pointsXyz), std::move(out->colorsRgb), std::move(out->intensity),
                              std::move(out->sourceClasses)};
  const auto addHidden = [](auto& to, const auto& hidden) { to.insert(to.end(), hidden.begin(), hidden.end()); };
  addHidden(points.xyz, pc.hiddenPreview.xyz);
  addHidden(points.colorsRgb, pc.hiddenPreview.colorsRgb);
  addHidden(points.intensity, pc.hiddenPreview.intensity);
  addHidden(points.classes, pc.hiddenPreview.classes);
  if (points.xyz.empty() || !points.consistent()) {
    *why = "the point cloud has no points to work on.";
    return nullptr;
  }

  out->sourceClasses.clear();
  out->hiddenPreview.clear();
  MapToCache(pc.placement, &points.xyz);
  view.apply(BoundsOf(points.xyz), &points, &out->hiddenPreview, &out->sourceClasses);
  if (points.xyz.empty()) {
    *why = "that would leave no points, or next to none, of " +
           std::filesystem::u8path(pc.sourcePath).filename().u8string() + ".";
    return nullptr;
  }
  pc.placement.mapToDrawing(points.xyz);
  pc.placement.mapToDrawing(out->hiddenPreview.xyz);
  out->pointsXyz = std::move(points.xyz);
  out->colorsRgb = std::move(points.colorsRgb);
  out->intensity = std::move(points.intensity);
  out->classes = std::move(points.classes);
  out->view = view.empty() ? nullptr : std::make_shared<const ScanView>(std::move(view));
  if (pc.hasOutOfCoreCache()) {
    pointcloudcache::OpenResult opened = pointcloudcache::Open(pc.cloudCachePath, out->view);
    out->octree = opened.ok ? std::move(opened.cache.octree) : pointcloud::Octree{};
  }
  return out;
}

std::int64_t PointCloudShownCount(const CadPointCloud& pc) {
  const std::int64_t shown = pc.pointCount();
  if (!pc.view)
    return pc.totalPointCount > 0 ? pc.totalPointCount : shown;
  const double sampled = static_cast<double>(shown) + static_cast<double>(pc.hiddenPreview.count());
  return std::llround(static_cast<double>(pc.totalPointCount) * static_cast<double>(shown) / std::max(1.0, sampled));
}

std::vector<std::shared_ptr<const CadPointCloud>> PointCloudsWorkedOn(const AppCommandState& st) {
  std::vector<std::shared_ptr<const CadPointCloud>> clouds;
  for (const std::uint64_t id : TargetClouds(st))
    if (const int index = IndexOfCloud(st, id); index >= 0)
      clouds.push_back(st.drawing.cadPointClouds[static_cast<std::size_t>(index)]);
  return clouds;
}

std::vector<Vec3> PointCloudRegionPreview(const AppCommandState& st, const Vec3& cursor) {
  const auto* region = st.sessionAs<stepengine::PointCloudRegionSession>();
  return region ? region->previewSegments(cursor) : std::vector<Vec3>{};
}

PointCloudClassUse PointCloudClassesInUse(const AppCommandState& st) {
  PointCloudClassUse use;
  use.hidden.set();
  std::array<std::int64_t, 256> counts{};
  std::int64_t total = 0;
  for (const auto& cloud : PointCloudsWorkedOn(st)) {
    const CadPointCloud& pc = *cloud;
    ++use.cloudCount;
    for (std::size_t i = 0; i < pc.pointsXyz.size() / 3; ++i)
      ++counts[pc.classes.empty() ? 0 : pc.classes[i]];
    total += pc.pointCount();
    if (!pc.view) {
      use.hidden.reset();
      continue;
    }
    use.hidden &= pc.view->hiddenClasses;
    // Points only their class hides still count, or a hidden class could never be found again.
    ScanView clipsOnly;
    clipsOnly.clips = pc.view->clips;
    std::vector<double> xyz = pc.hiddenPreview.xyz;
    MapToCache(pc.placement, &xyz);
    for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
      const double* p = &xyz[i * 3];
      const std::uint8_t source = pc.hiddenPreview.classes.empty() ? std::uint8_t{0} : pc.hiddenPreview.classes[i];
      if (!clipsOnly.shows(p[0], p[1], p[2], source))
        continue;
      ++counts[pc.view->classOf(p[0], p[1], p[2], source)];
      ++total;
    }
  }
  if (use.cloudCount == 0)
    use.hidden.reset();
  for (std::size_t c = 0; c < counts.size(); ++c)
    use.share[c] = total > 0 ? static_cast<double>(counts[c]) / static_cast<double>(total) : 0.0;
  return use;
}

namespace stepengine {

StepDescriptor PointCloudRegionSession::currentStep(const AppCommandState& st) const {
  std::string prompt = std::string(verb()) + ": ";
  StepDynInputSpec dyn;
  if (!heights_.empty())
    prompt += "Top of the box - pick a point at that height, or type an elevation";
  else if (shape_ == PointCloudShape::Box && outline_.size() == 2)
    prompt += "Bottom of the box - pick a point at that height, type an elevation or bottom,top, or Enter for no limit";
  else if (outline_.empty())
    prompt += shape_ == PointCloudShape::Polygon ? "First corner" : "First corner of the rectangle";
  else if (shape_ != PointCloudShape::Polygon)
    prompt += "Opposite corner";
  else
    prompt += outline_.size() < 3 ? "Next corner [Undo]" : "Next corner, or Enter to close [Undo]";
  if (!outline_.empty()) {
    dyn.haveBase = true;
    dyn.basePoint = outline_.back();
  } else if (action_ == Action::Clip) {
    prompt += st.pointCloudClipKeepInside ? ", keeping what is inside [Outside/Rectangle/Polygon/Box]"
                                          : ", keeping what is outside [Inside/Rectangle/Polygon/Box]";
  } else {
    prompt += ", for class " + std::to_string(st.pointCloudPaintClass) + ", " +
              pointcloud::ClassName(static_cast<std::uint8_t>(st.pointCloudPaintClass)) +
              " [Rectangle/Polygon/Box], or Enter to end";
  }
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

double PointCloudRegionSession::heightOf(const Vec3& p) const {
  return ray3d::Dot(ray3d::Sub(p, outline_.front()), frame_.n);
}

std::vector<Vec3> PointCloudRegionSession::corners(const Vec3* cursor) const {
  std::vector<Vec3> pts = outline_;
  if (cursor && (shape_ == PointCloudShape::Polygon || outline_.size() < 2))
    pts.push_back(*cursor);
  if (shape_ == PointCloudShape::Polygon || pts.size() < 2)
    return pts;
  const Vec3 d = ray3d::Sub(pts[1], pts[0]);
  const Vec3 du = ray3d::Scale(frame_.u, ray3d::Dot(d, frame_.u)), dv = ray3d::Scale(frame_.v, ray3d::Dot(d, frame_.v));
  return {pts[0], ray3d::Add(pts[0], du), ray3d::Add(ray3d::Add(pts[0], du), dv), ray3d::Add(pts[0], dv)};
}

std::vector<Vec3> PointCloudRegionSession::previewSegments(const Vec3& cursor) const {
  std::vector<Vec3> segments;
  if (outline_.empty())
    return segments;
  const std::vector<Vec3> ring = corners(&cursor);
  const auto addRing = [&](double height) {
    const Vec3 lift = ray3d::Scale(frame_.n, height);
    for (std::size_t i = 0; i < ring.size(); ++i) {
      segments.push_back(ray3d::Add(ring[i], lift));
      segments.push_back(ray3d::Add(ring[(i + 1) % ring.size()], lift));
    }
  };
  if (shape_ != PointCloudShape::Box || outline_.size() < 2) {
    addRing(0.0);
    return segments;
  }
  const double cursorHeight = heightOf(cursor);
  addRing(cursorHeight);
  if (heights_.empty())
    return segments;
  addRing(heights_.front());
  for (const Vec3& p : ring)
    for (const double h : {heights_.front(), cursorHeight})
      segments.push_back(ray3d::Add(p, ray3d::Scale(frame_.n, h)));
  return segments;
}

bool PointCloudRegionSession::addPoint(AppCommandState& st, const Vec3& p, std::vector<std::string>& log) {
  if (outline_.empty()) {
    if (shape_ == PointCloudShape::Box) {
      const ucs::Ucs u = CadActiveUcsStorage(st);
      frame_ = {u.xAxis, u.yAxis, u.zAxis};
      datum_ = -ray3d::Dot(ray3d::Sub(p, u.origin), u.zAxis);
    } else {
      const Camera cam = CadViewCamera(st);
      if (cam.projection == Camera::Projection::Perspective) {
        log.push_back(std::string(verb()) + " - a rectangle or polygon cuts straight through along the view, which "
                      "needs a parallel view. Turn perspective off, or use Box.");
        return true;
      }
      frame_ = {cam.RightWorld(), cam.UpWorld(), ray3d::Scale(cam.ForwardWorld(), -1.0)};
    }
  }
  if (shape_ == PointCloudShape::Box && outline_.size() == 2) {
    const double height = heightOf(p);
    if (!heights_.empty() && std::fabs(height - heights_.front()) < 1e-9) {
      log.push_back(std::string(verb()) + " - the top is at the bottom's height; pick a point at another height.");
      return false;
    }
    heights_.push_back(height);
    if (heights_.size() == 2)
      return apply(st, log);
  } else {
    outline_.push_back(p);
    if (shape_ != PointCloudShape::Polygon && outline_.size() == 2) {
      const std::vector<Vec3> ring = corners(nullptr);
      if (ray3d::Length(ray3d::Sub(ring[1], ring[0])) < 1e-9 || ray3d::Length(ray3d::Sub(ring[3], ring[0])) < 1e-9) {
        outline_.pop_back();
        log.push_back(std::string(verb()) + " - the two corners make no area; pick the opposite corner again.");
        return false;
      }
      if (shape_ == PointCloudShape::Rectangle)
        return apply(st, log);
    }
  }
  log.push_back(currentStep(st).prompt);
  return false;
}

bool PointCloudRegionSession::apply(AppCommandState& st, std::vector<std::string>& log) {
  pointcloud::Region region;
  const Vec3 o = outline_.front();
  region.origin = {o.x, o.y, o.z};
  region.uAxis = {frame_.u.x, frame_.u.y, frame_.u.z};
  region.vAxis = {frame_.v.x, frame_.v.y, frame_.v.z};
  region.nAxis = {frame_.n.x, frame_.n.y, frame_.n.z};
  for (const Vec3& p : corners(nullptr)) {
    const Vec3 d = ray3d::Sub(p, o);
    region.outline.push_back(ray3d::Dot(d, frame_.u));
    region.outline.push_back(ray3d::Dot(d, frame_.v));
  }
  if (heights_.size() == 2) {
    region.minN = std::min(heights_[0], heights_[1]);
    region.maxN = std::max(heights_[0], heights_[1]);
  }
  const bool clip = action_ == Action::Clip;
  const bool inside = st.pointCloudClipKeepInside;
  const auto toClass = static_cast<std::uint8_t>(st.pointCloudPaintClass);
  const auto addRegion = [&](const CadPointCloud& pc, ScanView* view) {
    pointcloud::Region own = region;
    if (!RegionToCache(pc.placement, &own))
      return false;
    if (clip)
      view->clips.push_back({std::move(own), inside});
    else
      view->classEdits.push_back({std::move(own), toClass, view->clips, view->hiddenClasses});
    return true;
  };
  ChangeViews(st, cloudIds_, verb(),
              !clip    ? "painted " + pointcloud::ClassName(toClass)
              : inside ? "clipped to the inside"
                       : "clipped to the outside",
              addRegion, log);
  outline_.clear();
  heights_.clear();
  if (!clip)
    log.push_back(currentStep(st).prompt);  // painting carries on with the next region
  return clip;
}

StepSubmitResult PointCloudRegionSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                                 std::vector<std::string>& log) {
  const std::string word = StringUtil::toLowerAsciiCopy(trimmedLine);
  const auto result = [](bool over) { return over ? StepSubmitResult::Finished : StepSubmitResult::Handled; };
  bool answered = false;
  if (outline_.empty()) {
    answered = ParseShape(word, &shape_);
    const bool in = word == "i" || word == "inside", out = word == "o" || word == "outside";
    if (action_ == Action::Clip && (in || out)) {
      st.pointCloudClipKeepInside = in;
      answered = true;
    }
  } else if (word == "u" || word == "undo") {
    if (heights_.empty())
      outline_.pop_back();
    else
      heights_.pop_back();
    answered = true;
  }
  if (answered) {
    log.push_back(currentStep(st).prompt);
    return StepSubmitResult::Handled;
  }
  if (shape_ == PointCloudShape::Box && outline_.size() == 2) {
    const std::size_t comma = trimmedLine.find(',');
    double a = 0.0, b = 0.0;
    if (comma == std::string::npos && ParseNumber(trimmedLine, &a))
      return result(addPoint(st, ray3d::Add(outline_.front(), ray3d::Scale(frame_.n, a + datum_)), log));
    if (heights_.empty() && comma != std::string::npos && ParseNumber(trimmedLine.substr(0, comma), &a) &&
        ParseNumber(trimmedLine.substr(comma + 1), &b) && a != b) {
      heights_ = {a + datum_, b + datum_};
      return result(apply(st, log));
    }
    log.push_back(std::string(verb()) + " - type an elevation such as 12.5" +
                  (heights_.empty() ? ", or the bottom and top such as 10,24." : "."));
    return StepSubmitResult::Handled;
  }
  double x = 0.0, y = 0.0, z = 0.0;
  const bool relative = !outline_.empty();
  const Vec3 base = relative ? outline_.back() : Vec3{};
  if (!ParseStoragePointZ(st, trimmedLine, &x, &y, &z, relative, base.x, base.y, relative ? &base.z : nullptr)) {
    log.push_back(std::string(verb()) + " - could not read that point. Pick it, or type X,Y or X,Y,Z.");
    return StepSubmitResult::Handled;
  }
  return result(addPoint(st, {x, y, z}, log));
}

StepSubmitResult PointCloudRegionSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if ((shape_ == PointCloudShape::Polygon && outline_.size() >= 3) ||
      (shape_ == PointCloudShape::Box && outline_.size() == 2 && heights_.empty()))
    return apply(st, log) ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  if (outline_.empty()) {
    onCancel(st, log);
    return StepSubmitResult::Finished;
  }
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

void PointCloudRegionSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                             std::vector<std::string>& log) {
  if (addPoint(st, {pick.localX, pick.localY, CadCommitElevation(st)}, log))
    EndSession(st);
}

void PointCloudRegionSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back(std::string(verb()) + " ended.");
}

void RegisterPointCloudViewCommands(CommandRegistry& reg) {
  reg.Add({"pointcloudclip", "pcclip",
           "Show only part of a point cloud: POINTCLOUDCLIP [Rectangle|Polygon|Box] [Inside|Outside]. The scan is not changed",
           CadCommandKind::PointCloudClip, true, true, RunPointCloudClip});
  reg.Add({"pointcloudunclip", "pcunclip", "Remove a point cloud's clips: POINTCLOUDUNCLIP [LAST|ALL]",
           CadCommandKind::None, false, true, RunPointCloudUnclip});
  reg.Add({"pointcloudclass", "pcclass",
           "Give scan points a class by hand: POINTCLOUDCLASS [<class>] [Rectangle|Polygon|Box]",
           CadCommandKind::PointCloudClass, true, true, RunPointCloudClass});
  reg.Add({"pointcloudclasses", "pcclasses",
           "Show or hide a point cloud's classes: POINTCLOUDCLASSES HIDE <classes>, SHOW <classes>|ALL or ONLY <classes>",
           CadCommandKind::None, false, true, RunPointCloudClasses});
  reg.Add({"pointcloudstray", "pcstray",
           "Hide a point cloud's stray points: POINTCLOUDSTRAY [<distance>|AUTO] [<neighbours>]", CadCommandKind::None,
           false, true, RunPointCloudStray});
  reg.Add({"pointcloudthin", "pcthin", "Thin a point cloud to one point every <spacing>: POINTCLOUDTHIN <spacing>|OFF",
           CadCommandKind::None, false, true, RunPointCloudThin});
}

}  // namespace stepengine
