#include "pointcloud/CadPointCloudFaces.hpp"

#include "CadCommandsInternal.hpp"
#include <GoSurvey/Core/NumFormat.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace scanshape;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

/// Faces that end this near the line where their planes meet do meet there, in feet. A fillet, a weld or caulk can be
/// between them.
constexpr double kFacesMeet = 0.25;
/// As scanned, a line keeps every place where it is this far off the straight, in feet.
constexpr double kFinest = 0.02;

double LengthOf(const std::vector<Vec3>& line, bool closed) {
  double length = 0.0;
  for (std::size_t i = 0; i + (closed ? 0 : 1) < line.size(); ++i)
    length += Length(Sub(line[(i + 1) % line.size()], line[i]));
  return length;
}

/// Whether the \p count coordinates from \p first of \p flat are those of \p was.
template <class Flat>
bool SamePlaces(const Flat& flat, std::size_t first, std::size_t count, const std::vector<double>& was, std::size_t wasFirst) {
  constexpr double kSame = 1e-3;
  if (first + count > flat.size())
    return false;
  for (std::size_t i = 0; i < count; ++i)
    if (std::fabs(static_cast<double>(flat[first + i]) - was[wasFirst + i]) > kSame)
      return false;
  return true;
}

/// How near the corners of \p face are to 45 and 90 degrees.
std::string CornersOf(const pointcloud::FlatFace& face, double tolerance) {
  int squares = 0, others = 0;
  double worst = 0.0;
  const std::size_t n = face.outline.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Vec3 in = Sub(face.outline[i], face.outline[(i + n - 1) % n]), out = Sub(face.outline[(i + 1) % n], face.outline[i]);
    const double turn = std::atan2(Length(ray3d::Cross(in, out)), Dot(in, out)) * 180.0 / kPi, off = std::fabs(turn - 45.0 * std::round(turn / 45.0));
    if (off <= tolerance)
      ++squares, worst = std::max(worst, off);
    else
      ++others;
  }
  std::string text = squares > 0 ? std::to_string(squares) + " at 45 or 90 degrees" + Text(", %.2f degrees off at worst", worst) : std::string();
  if (others > 0)
    text += (text.empty() ? "" : "; ") + std::to_string(others) + " at other angles";
  return text;
}

}  // namespace

void RunPointCloudFace(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudFaceSession>(), log);
}
void RunPointCloudEdge(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudEdgeSession>(), log);
}

namespace stepengine {

PointCloudFaceSession::PointCloudFaceSession()
    : ScanShapeSession({"POINTCLOUDFACE", "Flat Face from Point Cloud", "click a flat face of the scan",
                        "Place it, then click one beside it to get the line where they meet.", "Looking for the edges of the face"}) {}

std::vector<ScanShapeOption> PointCloudFaceSession::options(const AppCommandState& st) const {
  return {{"OUTLINE", "Draw its outline", "A closed 3D polyline round the face.", {"ON", "OFF"}, st.pointCloudFaceOutline ? "ON" : "OFF"},
          {"MEET", "Draw where it meets the faces before", "A line where the face meets each one placed since the command began, such as a wall and a floor.",
           {"ON", "OFF"}, st.pointCloudFaceMeet ? "ON" : "OFF"}};
}

bool PointCloudFaceSession::setOption(AppCommandState& st, const std::string& word, const std::string& value) {
  (word == "outline" ? st.pointCloudFaceOutline : st.pointCloudFaceMeet) = value == "on";
  return true;
}

ScanShapeSession::Finder PointCloudFaceSession::finder(const AppCommandState&) const {
  return [](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pointcloud::FindFlatFace(at, {}, pointsNear); };
}

std::string PointCloudFaceSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto face = std::any_cast<pointcloud::FlatFace>(std::move(found));
  if (!face.ok)
    return "no flat face was found there. Click the middle of one that has at least a few scan points a foot.";
  scanned_ = std::move(face);
  return {};
}

/// False once what was drawn of it was erased or changed. One of which nothing was drawn stays.
bool PointCloudFaceSession::isThere(const AppCommandState& st, const Placed& placed) {
  const auto& d = st.drawing;
  if (!placed.outline.empty()) {
    for (std::size_t i = 0; i + 1 < d.userPolylineOffsets.size(); ++i) {
      const std::size_t from = static_cast<std::size_t>(d.userPolylineOffsets[i]) * 3, to = static_cast<std::size_t>(d.userPolylineOffsets[i + 1]) * 3;
      if (to - from == placed.outline.size() && SamePlaces(d.userPolylineVerts, from, to - from, placed.outline, 0))
        return true;
    }
    return false;
  }
  for (std::size_t line = 0; line < placed.lines.size(); line += 6)
    for (std::size_t i = 0; i < d.userLinesFlat.size(); i += 6)
      if (SamePlaces(d.userLinesFlat, i, 6, placed.lines, line))
        return true;
  return placed.lines.empty();
}

void PointCloudFaceSession::findMeets(const AppCommandState& st) {
  meets_.clear();
  facesMet_ = 0;
  placed_.erase(std::remove_if(placed_.begin(), placed_.end(), [&](const Placed& p) { return !isThere(st, p); }), placed_.end());
  if (!st.pointCloudFaceMeet)
    return;
  for (const Placed& other : placed_) {
    const auto lines = pointcloud::WhereFacesMeet(drawn_, other.face, std::max(kFacesMeet, 3.0 * std::max(drawn_.spacing, other.face.spacing)));
    facesMet_ += !lines.empty();
    meets_.insert(meets_.end(), lines.begin(), lines.end());
  }
}

void PointCloudFaceSession::makeReview(const AppCommandState& st) {
  const ScanShapeSquare squared = square(st);
  drawn_ = scanned_;
  bool notSquared = false;
  if (squared.on) {
    if (auto face = pointcloud::SquareFace(scanned_, squared.tolerance))
      drawn_ = std::move(*face);
    else
      notSquared = true;
  }
  const double area = pointcloud::AreaOf(drawn_);
  review_.title = "a face of " + FormatLinear(area, 1) + " square feet with " + std::to_string(drawn_.outline.size()) + " sides";
  std::vector<double> off;
  for (std::size_t i = 0; i + 2 < scanned_.points.size(); i += 3)
    off.push_back(std::fabs(Dot(Sub(PointAt(scanned_.points, i / 3), drawn_.at), drawn_.normal)));
  addRow("Off the scan", OffTheScan(st, off));
  // A face is level when what stands on it is plumb.
  ScanShapeReview::Row slope = SlopeRow(scanned_.normal, squared.tolerance);
  if (slope.what == "Level")
    slope.what = "Plumb";
  else if (slope.what == "Plumb")
    slope.what = "Level";
  review_.report.push_back(std::move(slope));
  addRow("Corners", CornersOf(scanned_, squared.tolerance));
  if (notSquared)
    addRow("Square up", "not possible, as its sides would no longer meet; the outline is as scanned");
  double moved = 0.0;
  for (const Vec3& p : drawn_.outline)
    moved = std::max(moved, pointcloud::DistanceToLine(scanned_.outline, true, p));
  if (squared.on && !notSquared)
    addRow("Outline moved", FormatLinear(moved, st.displayLinearPrecision) + " at most, to square it up");
  addRow("Outline", FormatLinear(LengthOf(drawn_.outline, true), st.displayLinearPrecision) + " round it. The scan has a point about every " +
                        FormatLinear(scanned_.spacing, st.displayLinearPrecision) + " there, and its corners are no surer than that");
  if (scanned_.cutOff)
    addRow("Cut off", Text("it goes on beyond %.0f feet from the click", pointcloud::FaceSettings{}.farthest));
  if (scanned_.holes > 0)
    addRow("Not drawn", Counted(scanned_.holes, "opening or shadow", "openings and shadows") + " in it");

  findMeets(st);
  double length = 0.0;
  for (const auto& [from, to] : meets_) {
    length += Length(Sub(to, from));
    AddLine({from, to}, false, &preview_);
  }
  if (st.pointCloudFaceMeet && !placed_.empty())
    addRow("Meets", meets_.empty() ? std::string("none of the faces before")
                                   : Counted(facesMet_, "face", "faces") + " along " + FormatLinear(length, st.displayLinearPrecision));
  if (st.pointCloudFaceOutline)
    AddLine(drawn_.outline, true, &preview_);
}

bool PointCloudFaceSession::place(AppCommandState& st, std::string* note) {
  findMeets(st);  // a face before can have been erased or changed while this one was looked at
  Placed placed{drawn_, {}, {}};
  if (st.pointCloudFaceOutline || !meets_.empty()) {
    PushUndoSnapshot(st, "Face from a point cloud");
    const auto& d = st.drawing;
    if (st.pointCloudFaceOutline) {
      const std::size_t before = d.userPolylineVerts.size();
      PlacePolyline(st, drawn_.outline, true);
      placed.outline.assign(d.userPolylineVerts.begin() + static_cast<std::ptrdiff_t>(before), d.userPolylineVerts.end());
    }
    const std::size_t before = d.userLinesFlat.size();
    for (const auto& [from, to] : meets_)
      PlaceLine(st, from, to);
    placed.lines.assign(d.userLinesFlat.begin() + static_cast<std::ptrdiff_t>(before), d.userLinesFlat.end());
    BumpCadGpuCache(st);
  } else {
    *note = "nothing was drawn, but the face is kept for the next one to meet";
  }
  placed_.push_back(std::move(placed));
  return true;
}

PointCloudEdgeSession::PointCloudEdgeSession()
    : ScanShapeSession({"POINTCLOUDEDGE", "Edge from Point Cloud", "click a curb, a pavement edge or a break in the ground",
                        "It is followed both ways, round its bends and corners.", "Following the edge"}) {}

std::vector<ScanShapeOption> PointCloudEdgeSession::options(const AppCommandState& st) const {
  const auto lines = st.pointCloudEdgeLines;
  return {{"LINES", "Lines", "Which lines of a curb to draw: the top of its face, the bottom, which is the flow line, or both.", {"Both", "Top", "Bottom"},
           lines == AppCommandState::CurbLines::Both ? "Both" : lines == AppCommandState::CurbLines::Top ? "Top" : "Bottom"}};
}

ScanShapeSquare PointCloudEdgeSession::square(const AppCommandState& st) const {
  ScanShapeSquare s;
  s.label = "Straighten, within";
  s.tip = "Off: drawn with every bend that was scanned.\nOn: drawn with as few straights as stay this close to the scan, in feet.";
  s.on = st.pointCloudEdgeStraight;
  s.tolerance = st.pointCloudEdgeWithin;
  s.most = 2.0;
  s.inFeet = true;
  return s;
}

void PointCloudEdgeSession::setSquare(AppCommandState& st, bool on, double tolerance) const {
  st.pointCloudEdgeStraight = on;
  st.pointCloudEdgeWithin = tolerance;
}

bool PointCloudEdgeSession::setOption(AppCommandState& st, const std::string&, const std::string& value) {
  if (value != "both" && value != "top" && value != "bottom")
    return false;
  using Lines = AppCommandState::CurbLines;
  st.pointCloudEdgeLines = value == "both" ? Lines::Both : value == "top" ? Lines::Top : Lines::Bottom;
  return true;
}

ScanShapeSession::Finder PointCloudEdgeSession::finder(const AppCommandState&) const {
  return [](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pointcloud::FindEdge(at, {}, pointsNear); };
}

std::string PointCloudEdgeSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto edge = std::any_cast<pointcloud::ScannedEdge>(std::move(found));
  if (!edge.ok)
    return "no curb or edge was found there. Click its face, or its top close to the edge.";
  edge_ = std::move(edge);
  return {};
}

void PointCloudEdgeSession::makeReview(const AppCommandState& st) {
  const ScanShapeSquare straighten = square(st);
  drawn_.clear();
  std::vector<double> off;
  double length = 0.0;
  std::size_t corners = 0;
  const auto draw = [&](const std::vector<Vec3>& scanned) {
    std::vector<Vec3> line = straighten.on ? pointcloud::StraightenLine(scanned, edge_.closed, straighten.tolerance)
                                           : pointcloud::SimplifyLine(scanned, edge_.closed, kFinest);
    for (const Vec3& p : scanned)
      off.push_back(pointcloud::DistanceToLine(line, edge_.closed, p));
    length = std::max(length, LengthOf(line, edge_.closed));
    corners += line.size();
    AddLine(line, edge_.closed, &preview_);
    drawn_.push_back(std::move(line));
  };
  // A break in the ground has one line.
  if (!edge_.step || st.pointCloudEdgeLines != AppCommandState::CurbLines::Bottom)
    draw(edge_.top);
  if (edge_.step && st.pointCloudEdgeLines != AppCommandState::CurbLines::Top)
    draw(edge_.bottom);
  const auto feet = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  review_.title = (edge_.step ? "a curb or step " + feet(edge_.height) + " high and " : std::string("a break in the ground ")) + feet(length) + " long";
  addRow("Off the scan", OffTheScan(st, off, "places measured along it"));
  if (edge_.step)
    addRow("Height", feet(edge_.height) + ", from " + feet(edge_.lowest) + " to " + feet(edge_.highest));
  double run = 0.0;
  for (std::size_t i = 0; i + 1 < edge_.top.size(); ++i)
    run += std::hypot(edge_.top[i + 1].x - edge_.top[i].x, edge_.top[i + 1].y - edge_.top[i].y);
  if (const double rise = edge_.top.back().z - edge_.top.front().z; !edge_.closed && run > 0.0)
    addRow("Grade", Text("%.2f%% from end to end", 100.0 * std::fabs(rise) / run) + ", " + feet(std::fabs(rise)) + " in all");
  addRow("Drawn", Counted(static_cast<int>(drawn_.size()), "3D polyline", "3D polylines") + " with " +
                      Counted(static_cast<int>(corners), "point", "points") + (edge_.closed ? ", closed" : ""));
  if (straighten.on)
    addRow("Straightened", "within " + feet(straighten.tolerance));
}

bool PointCloudEdgeSession::place(AppCommandState& st, std::string*) {
  PushUndoSnapshot(st, "Edge from a point cloud");
  for (const std::vector<Vec3>& line : drawn_)
    PlacePolyline(st, line, edge_.closed);
  BumpCadGpuCache(st);
  return true;
}

}  // namespace stepengine
