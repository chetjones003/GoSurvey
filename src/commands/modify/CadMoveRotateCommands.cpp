#include "CadCommandsInternal.hpp"
#include "modify/CadModifyInternal.hpp"
#include "modify/CadModifySessions.hpp"
#include "engine/StepEngine.hpp"
#include "CadBlocks.hpp"
#include "CadCoordinateFrame.hpp"
#include <GoSurvey/Geometry/spline.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

double RotateDeltaFromReferenceAndNewSegment(double refX1, double refY1, double refX2, double refY2,
                                             double newX1, double newY1, double newX2, double newY2) {
  const double thetaRef = std::atan2(refY2 - refY1, refX2 - refX1);
  const double thetaNew = std::atan2(newY2 - newY1, newX2 - newX1);
  return thetaNew - thetaRef;
}


using GoSurvey::Document::EntityOp;
using GoSurvey::Document::SimilarityTransform;

// Public API (declared in `CadCommands.hpp`): REQ-060 requires that a gizmo drag and the equivalent
// typed command produce the same coordinates, so both call this.
void ApplyTranslationToSelection(AppCommandState& st, double dx, double dy, double dz,
                                std::vector<std::string>& log) {
  TransformSelection(st, SimilarityTransform::Translation({dx, dy, dz}), EntityOp::Move, "MOVE",
                     /*duplicate=*/false, log);
}

/// Decimal degrees, or degrees, minutes and seconds with any of the usual marks: 12d34m56s, 12°34'56", 12-34-56,
/// 12 34 56. Text it cannot read in full is refused, never cut short: 12-34-56 must not turn an object 12 degrees.
bool ParseAngleDegreesInternal(const std::string& raw, double* degreesOut) {
  const std::string low = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(raw));
  size_t at = 0;
  const bool negative = !low.empty() && low[0] == '-';
  if (negative || (!low.empty() && low[0] == '+'))
    ++at;
  // The marks that may follow each part, so 12d5s is not read as 12 degrees 5 minutes.
  static constexpr const char* kMarks[3][4] = {
      {"\xC2\xB0", "d", ":", "-"}, {"\xE2\x80\xB2", "'", "m", ":"}, {"\xE2\x80\xB3", "\"", "s", "''"}};
  double parts[3] = {};
  int count = 0;
  bool wholeSoFar = true;
  const auto skipSpaces = [&] {
    while (at < low.size() && low[at] == ' ')
      ++at;
  };
  for (skipSpaces(); at < low.size(); skipSpaces()) {
    if (count == 3 || !wholeSoFar || !(std::isdigit(static_cast<unsigned char>(low[at])) || low[at] == '.'))
      return false;
    double& part = parts[count];
    const auto read = std::from_chars(low.data() + at, low.data() + low.size(), part);
    if (read.ec != std::errc{} || (count > 0 && part >= 60.0))
      return false;
    at = static_cast<size_t>(read.ptr - low.data());
    wholeSoFar = part == std::floor(part);
    skipSpaces();
    for (const char* mark : kMarks[count]) {
      const size_t length = std::char_traits<char>::length(mark);
      if (low.compare(at, length, mark) != 0 && !(count == 1 && low.compare(at, 1, "-") == 0 && *mark == ':'))
        continue;
      at += low.compare(at, length, mark) == 0 ? length : 1;
      // A mark that only separates must have something after it.
      if ((*mark == ':' || *mark == '-') && at >= low.size())
        return false;
      break;
    }
    ++count;
  }
  if (count == 0)
    return false;
  *degreesOut = (negative ? -1.0 : 1.0) * (parts[0] + parts[1] / 60.0 + parts[2] / 3600.0);
  return true;
}

/// Peel an optional third component off a typed point, returning the `X,Y` part and the elevation.
///
/// The same shape `ParseSolidBasePoint` uses, and for the same reason: the shared 2D parser reads
/// two numbers and ignores the rest, so `1,2,3` would otherwise land silently at (1,2) with the
/// elevation dropped on the floor. Strict about the field count for the same reason.
///
/// An omitted Z is zero and `*outHasZ` is false, so every existing drawing, transcript and habit
/// behaves exactly as it did (REQ-322 item 4).


void ApplyRotationAboutUcsZ(AppCommandState& st, double bx, double by, double bz, double rad,
                            std::vector<std::string>& log) {
  // ROTATE turns the selection about an axis through the base point parallel to the active UCS Z
  // (REQ-329), the same axis the preview turns about.
  ApplyRotationAboutAxis(st, {bx, by, bz}, CadRotateAxisUnit(st), rad, log);
}

void ApplyRotationAboutAxis(AppCommandState& st, const ray3d::Vec3& axisPoint,
                            const ray3d::Vec3& axisUnit, double rad, std::vector<std::string>& log) {
  const SimilarityTransform xf = SimilarityTransform::RotationAboutAxis(axisPoint, axisUnit, rad);
  TransformSelection(st, xf, xf.isPlanarZ() ? EntityOp::RotatePlan : EntityOp::Rotate3d, "ROTATE",
                     /*duplicate=*/false, log);
}

void StartMoveCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {  // REQ-035: move viewports
    StartPaperMoveCopyViewports(st, /*copy=*/false, log);
    return;
  }
  ClearPendingViewportZoom(st);
  const bool haveSel = !st.selection.empty() || !st.selectedSurveyPointIndices.empty();
  const auto initialPhase =
      haveSel ? stepengine::ModifyPhase::NeedBase : stepengine::ModifyPhase::PickSelection;
  stepengine::BeginSession(st, std::make_unique<stepengine::MoveCopySession>(false, initialPhase), true);
  if (haveSel)
    log.push_back("MOVE — specify base point (click or type X,Y). ESC to cancel.");
  else
    log.push_back(kSelectObjectsPrompt);
}

void StartCopyCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {  // REQ-035: copy viewports
    StartPaperMoveCopyViewports(st, /*copy=*/true, log);
    return;
  }
  ClearPendingViewportZoom(st);
  const bool haveSel = !st.selection.empty() || !st.selectedSurveyPointIndices.empty();
  const auto initialPhase =
      haveSel ? stepengine::ModifyPhase::NeedBase : stepengine::ModifyPhase::PickSelection;
  stepengine::BeginSession(st, std::make_unique<stepengine::MoveCopySession>(true, initialPhase), true);
  if (haveSel)
    log.push_back("COPY — specify base point (click or type X,Y). ESC to cancel.");
  else
    log.push_back(kSelectObjectsPrompt);
}

void StartRotateCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {  // REQ-037: rotate paper geometry
    if (st.selectedPaperEntities.empty()) {
      log.push_back("ROTATE — select paper object(s) first.");
      return;
    }
    st.active = AppCommandState::Kind::None;  // paper-space edit ops are not a model command
    st.paperRotatePhase = 1;
    log.push_back("ROTATE — specify base point (click or type X,Y). ESC to cancel.");
    return;
  }
  ClearPendingViewportZoom(st);
  st.pendingSurveyDupIsRotate = false;
  const bool haveSel = !st.selection.empty() || !st.selectedSurveyPointIndices.empty();
  const auto initialPhase =
      haveSel ? stepengine::RotatePhase::NeedBase : stepengine::RotatePhase::PickSelection;
  stepengine::BeginSession(st, std::make_unique<stepengine::RotateSession>(initialPhase), true);
  if (haveSel)
    log.push_back("ROTATE — specify base point (click or type X,Y). ESC to cancel.");
  else
    log.push_back(kSelectObjectsPrompt);
}
