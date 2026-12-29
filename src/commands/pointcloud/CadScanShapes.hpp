#pragma once

#include "CadCommands.hpp"
#include "engine/CommandSession.hpp"

#include <any>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace stepengine {
class ScanShapeSession;
}

/// What the commands that take a shape from a scan share (issue #1953): click the scan, look at what was found there and how
/// well it fits, then place it. As scanned, or squared up.
namespace scanshape {

template <class... Args>
std::string Text(const char* fmt, Args... args) {
  char buf[256];
  PrintRounded(buf, sizeof(buf), fmt, args...);
  return buf;
}
[[nodiscard]] inline std::string Counted(int n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

inline constexpr double kPi = 3.14159265358979323846;
[[nodiscard]] inline ray3d::Vec3 PointAt(const std::vector<double>& xyz, std::size_t i) { return {xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]}; }
/// The place on the straight from \p a to \p b that is nearest \p p.
[[nodiscard]] ray3d::Vec3 NearestOn(const ray3d::Vec3& a, const ray3d::Vec3& b, const ray3d::Vec3& p);

/// Model space of a drawing that may be changed. Otherwise false, after telling why.
[[nodiscard]] bool MayDraw(const AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// Model space of a drawing in feet that may be changed and shows a scan. Otherwise false, after telling why.
[[nodiscard]] bool MayAddShape(const AppCommandState& st, const char* verb, std::vector<std::string>& log);

/// Starts \p session unless \ref MayAddShape says no.
void Start(AppCommandState& st, std::unique_ptr<stepengine::ScanShapeSession> session, std::vector<std::string>& log);

/// Adds the edges of \p solid to a preview, two points a segment.
void AddEdges(const CadSolidPtr& solid, std::vector<double>* out);
void AddCircle(const ray3d::Vec3& centre, const ray3d::Vec3& axis, double radius, std::vector<double>* out);
void AddLine(const std::vector<ray3d::Vec3>& line, bool closed, std::vector<double>* out);

/// The solid that \p outside makes when it goes round \p axis from \p from: x is out from the axis and y along it, from one end to
/// the other. Null when it makes none.
[[nodiscard]] CadSolidPtr SolidRoundAxis(const ray3d::Vec3& from, const ray3d::Vec3& axis, const std::vector<ray3d::Vec3>& outside);

/// The radius nearest \p radius that is a whole number of inches across, for a drawing in feet.
[[nodiscard]] double WholeInchRadius(double radius);

/// How far the top of something that stands is from above its foot, and which way: "0.30 over its height, toward azimuth 90".
[[nodiscard]] std::string LeanText(const ray3d::Vec3& along, int precision);

/// The azimuth of a level line that has no direction, in whole degrees, 0 to 179.
[[nodiscard]] int TwoWayAzimuth(const ray3d::Vec3& way);

[[nodiscard]] std::string Upper(std::string s);

/// Puts what was made in the drawing. The caller has taken the undo snapshot.
void PlaceSolid(AppCommandState& st, CadSolidPtr solid);
void PlacePolyline(AppCommandState& st, const std::vector<ray3d::Vec3>& line, bool closed);
void PlaceLine(AppCommandState& st, const ray3d::Vec3& from, const ray3d::Vec3& to);

/// "0.013 average, 0.052 worst, of 812 points", with how far each point is from what is drawn.
[[nodiscard]] std::string OffTheScan(const AppCommandState& st, const std::vector<double>& off, const char* of = "points");

/// How a straight lies: "Level", "Plumb", "At 45 degrees" or "Kept sloping", and by how much it misses.
[[nodiscard]] ScanShapeReview::Row SlopeRow(const ray3d::Vec3& along, double toleranceDegrees);

}  // namespace scanshape

namespace stepengine {

class ScanShapeSession : public CommandSession {
 public:
  explicit ScanShapeSession(ScanShapeTool tool) : tool_(std::move(tool)) {}

  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const final;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) final;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) final;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) final;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) final;
  void onReset(AppCommandState& st) final;

  using Clouds = std::vector<std::shared_ptr<const CadPointCloud>>;
  /// Looks at the same place once more when a setting has changed what can be found there and no scan is being read. Call every tick.
  void lookAgainIfDue(AppCommandState& st, std::vector<std::string>& log);
  /// The worker is done. \p found is what \ref finder returned.
  void found(AppCommandState& st, std::any found, const ray3d::Vec3& clicked, std::vector<std::string>& log);

  [[nodiscard]] const ScanShapeTool& tool() const { return tool_; }
  [[nodiscard]] const char* verb() const { return tool_.verb.c_str(); }
  [[nodiscard]] const ScanShapeReview* review() const { return has_ ? &review_ : nullptr; }
  [[nodiscard]] const std::vector<double>* preview() const { return has_ ? &preview_ : nullptr; }
  /// The settings of its own.
  [[nodiscard]] virtual std::vector<ScanShapeOption> options(const AppCommandState& st) const = 0;
  /// The switch that squares it up, and how far off it may be for that.
  [[nodiscard]] virtual ScanShapeSquare square(const AppCommandState& st) const;

 protected:
  using Finder = AppCommandState::PointCloudShapeAsync::Finder;
  /// What finds the shape. It runs on a worker, so it holds all it needs.
  [[nodiscard]] virtual Finder finder(const AppCommandState& st) const = 0;
  /// Takes what the finder returned. Gives why there is nothing to draw, or an empty string.
  [[nodiscard]] virtual std::string take(const AppCommandState& st, std::any found, const ray3d::Vec3& clicked) = 0;
  /// Makes \ref review_, which is empty, \ref preview_ and what will be placed.
  virtual void makeReview(const AppCommandState& st) = 0;
  /// Adds it to the drawing as one undo step. False when it could not, with why in \p note. Otherwise a note is said in place of
  /// what was placed.
  [[nodiscard]] virtual bool place(AppCommandState& st, std::string* note) = 0;
  /// Sets one of \ref options. \p value is in lower case; it is one of the choices, or anything else that was typed. False
  /// when it makes no sense.
  [[nodiscard]] virtual bool setOption(AppCommandState& st, const std::string& word, const std::string& value) = 0;
  virtual void setSquare(AppCommandState& st, bool on, double tolerance) const;

  void addRow(const std::string& what, const std::string& found) { review_.report.push_back({what, found}); }

  ScanShapeReview review_;
  std::vector<double> preview_;  ///< x,y,z of two points a segment

 private:
  void remake(const AppCommandState& st, std::vector<std::string>& log);
  /// Starts the worker that looks for the shape at \p at, a point of \p clouds.
  void look(AppCommandState& st, const ray3d::Vec3& at, Clouds clouds, std::vector<std::string>& log);

  ScanShapeTool tool_;
  bool has_ = false;
  Clouds from_;  ///< the clouds that were looked at, as they were then; empty when there is nothing to look at again
  ray3d::Vec3 clicked_;  ///< on them
  bool lookAgainDue_ = false;
};

}  // namespace stepengine
