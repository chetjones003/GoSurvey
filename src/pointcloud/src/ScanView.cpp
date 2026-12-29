#include "GoSurvey/PointCloud/ScanView.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace pointcloud {
namespace {

double Dot(const std::array<double, 3>& a, double x, double y, double z) { return a[0] * x + a[1] * y + a[2] * z; }

bool OutlineContains(const std::vector<double>& outline, double u, double v) {
  bool inside = false;
  const std::size_t n = outline.size() / 2;
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    const double ui = outline[i * 2], vi = outline[i * 2 + 1], uj = outline[j * 2], vj = outline[j * 2 + 1];
    if ((vi > v) != (vj > v) && u < (uj - ui) * (v - vi) / (vj - vi) + ui)
      inside = !inside;
  }
  return inside;
}

/// Does the segment touch the rectangle? (Liang-Barsky)
bool SegmentTouchesRect(double u0, double v0, double u1, double v1, const double lo[2], const double hi[2]) {
  double t0 = 0.0, t1 = 1.0;
  const double d[2] = {u1 - u0, v1 - v0}, s[2] = {u0, v0};
  for (int k = 0; k < 2; ++k) {
    if (d[k] == 0.0) {
      if (s[k] < lo[k] || s[k] > hi[k])
        return false;
      continue;
    }
    double a = (lo[k] - s[k]) / d[k], b = (hi[k] - s[k]) / d[k];
    if (a > b)
      std::swap(a, b);
    t0 = std::max(t0, a);
    t1 = std::min(t1, b);
    if (t0 > t1)
      return false;
  }
  return true;
}

bool PassesClips(const std::vector<Clip>& clips, double x, double y, double z) {
  return std::all_of(clips.begin(), clips.end(),
                     [&](const Clip& c) { return c.region.contains(x, y, z) == c.keepInside; });
}

struct CellHash {
  std::size_t operator()(const std::array<std::int64_t, 3>& c) const {
    std::uint64_t h = 1469598103934665603ull;
    for (const std::int64_t v : c)
      h = (h ^ static_cast<std::uint64_t>(v)) * 1099511628211ull;
    return static_cast<std::size_t>(h ^ (h >> 32));
  }
};

}  // namespace

std::uint64_t PointPriority(double x, double y, double z) {
  std::uint64_t h = 0;
  for (const double v : {x, y, z}) {
    // Rounded, so that moving a scan and working its cache coordinates out again gives the same number.
    const double rounded = std::round(v * 1.0e4) + 0.0;  // + 0.0: no negative zero
    std::uint64_t bits = 0;
    std::memcpy(&bits, &rounded, sizeof(bits));
    h += bits + 0x9e3779b97f4a7c15ull;  // splitmix64
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
    h ^= h >> 31;
  }
  return h;
}

bool InSample(double x, double y, double z, std::int64_t every) {
  return every <= 1 || PointPriority(x, y, z) < std::numeric_limits<std::uint64_t>::max() / static_cast<std::uint64_t>(every);
}

std::string ClassName(std::uint8_t cls) {
  static constexpr const char* kNames[kNamedClassCount] = {
      "Never classified", "Unclassified", "Ground",       "Low vegetation", "Medium vegetation",
      "High vegetation",  "Building",     "Noise",        "Key point",      "Water",
      "Rail",             "Road surface", "Overlap",      "Shield wire",    "Conductor wire",
      "Tower",            "Wire fitting", "Bridge deck",  "High noise"};
  return cls < kNamedClassCount ? kNames[cls] : "Class " + std::to_string(cls);
}

std::array<float, 3> ClassColor(std::uint8_t cls) {
  static constexpr std::array<float, 3> kColors[kNamedClassCount] = {
      {0.60f, 0.60f, 0.60f}, {0.75f, 0.75f, 0.75f}, {0.72f, 0.48f, 0.24f}, {0.65f, 0.85f, 0.35f}, {0.30f, 0.70f, 0.25f},
      {0.10f, 0.50f, 0.15f}, {0.90f, 0.35f, 0.25f}, {1.00f, 0.20f, 0.90f}, {1.00f, 0.90f, 0.30f}, {0.20f, 0.50f, 0.95f},
      {0.55f, 0.35f, 0.75f}, {0.40f, 0.42f, 0.48f}, {0.95f, 0.70f, 0.75f}, {0.95f, 0.75f, 0.10f}, {1.00f, 0.60f, 0.00f},
      {0.20f, 0.75f, 0.80f}, {0.60f, 0.90f, 0.90f}, {0.70f, 0.60f, 0.50f}, {0.75f, 0.10f, 0.65f}};
  if (cls < kNamedClassCount)
    return kColors[cls];
  // The rest take the named colors in turn, past the two greys.
  return kColors[2 + (cls - kNamedClassCount) % (kNamedClassCount - 2)];
}

bool Region::valid() const {
  if (outline.size() < 6 || outline.size() % 2 != 0 || !(minN < maxN))
    return false;
  const auto finite = [](double v) { return std::isfinite(v); };
  if (!std::all_of(outline.begin(), outline.end(), finite) || !std::all_of(origin.begin(), origin.end(), finite))
    return false;
  const std::array<double, 3>* axes[3] = {&uAxis, &vAxis, &nAxis};
  for (int i = 0; i < 3; ++i)
    for (int j = i; j < 3; ++j) {
      const double d = Dot(*axes[i], (*axes[j])[0], (*axes[j])[1], (*axes[j])[2]);
      if (!(std::fabs(d - (i == j ? 1.0 : 0.0)) < 1.0e-6))  // refuses NaN too
        return false;
    }
  return true;
}

bool Region::contains(double x, double y, double z) const {
  const double dx = x - origin[0], dy = y - origin[1], dz = z - origin[2];
  const double n = Dot(nAxis, dx, dy, dz);
  return n >= minN && n <= maxN && OutlineContains(outline, Dot(uAxis, dx, dy, dz), Dot(vAxis, dx, dy, dz));
}

Region::Overlap Region::overlap(const Bounds& box) const {
  double lo[3], hi[3];
  for (int corner = 0; corner < 8; ++corner) {
    const double dx = ((corner & 1) ? box.maxX : box.minX) - origin[0];
    const double dy = ((corner & 2) ? box.maxY : box.minY) - origin[1];
    const double dz = ((corner & 4) ? box.maxZ : box.minZ) - origin[2];
    const double p[3] = {Dot(uAxis, dx, dy, dz), Dot(vAxis, dx, dy, dz), Dot(nAxis, dx, dy, dz)};
    for (int k = 0; k < 3; ++k) {
      lo[k] = corner == 0 ? p[k] : std::min(lo[k], p[k]);
      hi[k] = corner == 0 ? p[k] : std::max(hi[k], p[k]);
    }
  }
  if (hi[2] < minN || lo[2] > maxN)
    return Overlap::None;
  const std::size_t n = outline.size() / 2;
  for (std::size_t i = 0, j = n - 1; i < n; j = i++)
    if (SegmentTouchesRect(outline[j * 2], outline[j * 2 + 1], outline[i * 2], outline[i * 2 + 1], lo, hi))
      return Overlap::Partial;
  // The outline does not cross the box's shadow, so all of it is on one side.
  if (!OutlineContains(outline, (lo[0] + hi[0]) / 2.0, (lo[1] + hi[1]) / 2.0))
    return Overlap::None;
  return lo[2] >= minN && hi[2] <= maxN ? Overlap::Whole : Overlap::Partial;
}

bool PointSet::consistent() const {
  return xyz.size() % 3 == 0 && (colorsRgb.empty() || colorsRgb.size() == xyz.size()) &&
         (intensity.empty() || intensity.size() == count()) && (classes.empty() || classes.size() == count()) &&
         (deviations.empty() || deviations.size() == count());
}

void PointSet::clear() {
  xyz.clear();
  colorsRgb.clear();
  intensity.clear();
  classes.clear();
  deviations.clear();
}

void PointSet::append(const PointSet& from, std::size_t i) {
  xyz.insert(xyz.end(), from.xyz.begin() + static_cast<std::ptrdiff_t>(i * 3),
             from.xyz.begin() + static_cast<std::ptrdiff_t>(i * 3 + 3));
  if (!from.colorsRgb.empty())
    colorsRgb.insert(colorsRgb.end(), from.colorsRgb.begin() + static_cast<std::ptrdiff_t>(i * 3),
                     from.colorsRgb.begin() + static_cast<std::ptrdiff_t>(i * 3 + 3));
  if (!from.intensity.empty())
    intensity.push_back(from.intensity[i]);
  if (!from.classes.empty())
    classes.push_back(from.classes[i]);
  if (!from.deviations.empty())
    deviations.push_back(from.deviations[i]);
}

bool ScanView::empty() const {
  return clips.empty() && classEdits.empty() && hiddenClasses.none() && !(spacing > 0.0) && classLayer.empty();
}

bool ScanView::hides(const Bounds& box) const {
  return std::any_of(clips.begin(), clips.end(), [&](const Clip& c) {
    return c.region.overlap(box) == (c.keepInside ? Region::Overlap::None : Region::Overlap::Whole);
  });
}

std::uint8_t ScanView::classOf(double x, double y, double z, std::uint8_t sourceClass) const {
  std::uint8_t cls = sourceClass;
  for (const ClassEdit& e : classEdits)
    if (cls != e.toClass && !e.hiddenClasses[cls] && e.region.contains(x, y, z) && PassesClips(e.clips, x, y, z))
      cls = e.toClass;
  return cls;
}

bool ScanView::shows(double x, double y, double z, std::uint8_t effectiveClass) const {
  return !hiddenClasses[effectiveClass] && PassesClips(clips, x, y, z);
}

void ScanView::apply(const Bounds& box, PointSet* points, PointSet* removed,
                     std::vector<std::uint8_t>* keptSourceClasses) const {
  const std::size_t n = points->count();
  // Only the rules that cut through this box are tried point by point.
  ScanView here;
  here.hiddenClasses = hiddenClasses;
  bool hidden = false;
  for (const Clip& c : clips) {
    const Region::Overlap o = c.region.overlap(box);
    if (o == Region::Overlap::Partial)
      here.clips.push_back(c);
    else
      hidden = hidden || (o == Region::Overlap::Whole) != c.keepInside;
  }
  for (const ClassEdit& e : classEdits)
    if (e.region.overlap(box) != Region::Overlap::None)
      here.classEdits.push_back(e);

  std::vector<std::uint8_t> classes(n);
  std::vector<bool> keep(n);
  for (std::size_t i = 0; i < n; ++i) {
    const double* p = &points->xyz[i * 3];
    classes[i] = here.classOf(p[0], p[1], p[2], points->classes.empty() ? std::uint8_t{0} : points->classes[i]);
    keep[i] = !hidden && here.shows(p[0], p[1], p[2], classes[i]);
  }
  if (spacing > 0.0) {
    struct Best {
      std::uint64_t priority;
      std::size_t point;
    };
    // The cubes start off to the side: scans are often on round numbers, and a point on a cube's face could fall either
    // way once the cloud is moved.
    const auto cell = [this](double v) { return static_cast<std::int64_t>(std::floor(v / spacing + 0.381966)); };
    std::unordered_map<std::array<std::int64_t, 3>, Best, CellHash> cells;
    for (std::size_t i = 0; i < n; ++i) {
      if (!keep[i])
        continue;
      const double* p = &points->xyz[i * 3];
      const Best mine{PointPriority(p[0], p[1], p[2]), i};
      const auto [it, first] = cells.insert({{cell(p[0]), cell(p[1]), cell(p[2])}, mine});
      if (first)
        continue;
      const bool better = mine.priority < it->second.priority;
      keep[better ? it->second.point : i] = false;
      if (better)
        it->second = mine;
    }
  }

  PointSet kept;
  std::vector<std::uint8_t> keptSource;
  const bool writeClasses = !points->classes.empty() || !classEdits.empty();
  for (std::size_t i = 0; i < n; ++i) {
    if (!keep[i]) {
      if (removed)
        removed->append(*points, i);
      continue;
    }
    if (keptSourceClasses && !points->classes.empty())
      keptSource.push_back(points->classes[i]);
    kept.append(*points, i);
    if (writeClasses) {
      if (points->classes.empty())
        kept.classes.push_back(classes[i]);
      else
        kept.classes.back() = classes[i];
    }
  }
  *points = std::move(kept);
  if (keptSourceClasses)
    *keptSourceClasses = std::move(keptSource);
}

Octree ScanView::withoutHidden(Octree tree) const {
  if (clips.empty() || tree.nodes.empty())
    return tree;
  // A node with nothing left is emptied along with everything under it, for readers that go through the list of nodes.
  const auto prune = [&](const auto& self, std::int32_t index, bool hidden) -> bool {  // false: nothing left here
    Node& node = tree.nodes[static_cast<std::size_t>(index)];
    hidden = hidden || hides(node.bounds);
    if (node.isLeaf()) {
      if (hidden)
        node.pointCount = 0;
      return node.pointCount > 0;
    }
    bool any = false;
    for (std::int32_t& child : node.children)
      if (child >= 0) {
        if (self(self, child, hidden))
          any = true;
        else
          child = -1;
      }
    if (!any)
      node.pointCount = 0;
    return any;
  };
  prune(prune, 0, false);
  return tree;
}

}  // namespace pointcloud
