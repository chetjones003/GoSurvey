// CadCommands_Mleader.cpp — MLEADER command (REQ-367 / issue #619): arrow tip, landing, MTEXT label.

#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "GoSurvey/Document/styleproperty.hpp"

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace {

void AppendPathPoint(CadMultileader* ml, double x, double y, double z) {
  ml->pathXyz.push_back(x);
  ml->pathXyz.push_back(y);
  ml->pathXyz.push_back(z);
}

void MultileaderLandingMetricsFor(const AppCommandState& st, const MultileaderStyle& style, bool annotative,
                                  double* doglegWorld, double* gapWorld) {
  const double mup = std::max<double>(
      ModelObjectUnitsPerPlottedInch(annotative, /*modelSpace=*/true, st.drawing.modelUnitsPerPlottedInch,
                                     st.drawing.annotationScales, st.currentAnnotationScaleIndex),
      1.e-6);
  const double overallScale = annotative ? 1.0 : std::max(StyleNumber(style.props, "overallScale", 1.0), 1.e-6);
  const bool landingEnabled = StyleFlag(style.props, "landingEnabled", true);
  const bool doglegEnabled = StyleFlag(style.props, "doglegEnabled", true);
  const double landingLenIn = std::max(0.0, StyleNumber(style.props, "landingLength", 0.25));
  *doglegWorld = (landingEnabled && doglegEnabled && landingLenIn > 0.0) ? (landingLenIn * overallScale * mup) : 0.0;
  *gapWorld = std::max(0.0, style.landingGapInches) * overallScale * mup;
}

void MultileaderLandingMetrics(const AppCommandState& st, double* doglegWorld, double* gapWorld) {
  const MultileaderStyle& style = st.drawing.activeMultileaderStyle;
  MultileaderLandingMetricsFor(st, style, style.annotativeDefault, doglegWorld, gapWorld);
}

int MultileaderAttachmentForSide(const MultileaderStyle& style, bool textOnRight) {
  const std::string att = StyleProperty(style.props, textOnRight ? "leftAttachment" : "rightAttachment",
                                        "Middle of top line");
  const int col = textOnRight ? 0 : 2;  // 0 = left edge of text (text extends right), 2 = right edge (text extends left)
  int row = 1;                          // middle (AutoCAD default: Middle of top line / Middle of text)
  if (att == "Top of top line")
    row = 0;
  else if (att == "Bottom of bottom line" || att == "Bottom of top line" || att == "Underline bottom line")
    row = 2;
  return 1 + row * 3 + col;
}

void InitMultileaderLabelAtLanding(CadMultileader* ml, double labelX, double landY, double landZ,
                                   bool textOnRight, AppCommandState& st) {
  const double mup = std::max(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
  const double plotH = std::max(st.drawing.activeMultileaderStyle.textSizeInches, 0.01);
  const double h = plotH * mup;
  CadAnnotation& a = ml->label;
  a.kind = CadAnnotation::Kind::Mtext;
  a.plottedHeightInches = plotH;
  MultileaderStyles::BakeOntoMultileaderLabel(a, st.drawing.activeMultileaderStyle);
  a.mtextAttach = MultileaderAttachmentForSide(st.drawing.activeMultileaderStyle, textOnRight);
  a.insX = labelX;
  a.insY = landY;
  a.insZ = landZ;
  // The frame from the insertion at the text side of the dogleg and the label's attachment, as every
  // transform reads it (a box placed above the landing jumped 2.6 heights on the first ROTATE).
  CadMtextPlaceFrame(a, 22.0 * h, 2.6 * h);
  a.text = StyleProperty(st.drawing.activeMultileaderStyle.props, "defaultText", "");
  StampActiveTextStyleOnNewText(st, a);
}

}  // namespace

void ResetMleaderDraft(AppCommandState&) {
  // Draft state lives in MleaderSession / MleaderAddLeaderSession.
}

namespace {

std::optional<int> SoleSelectedMultileaderIndex(const AppCommandState& st) {
  int found = -1;
  for (const SelectedEntity& e : st.selection) {
    if (e.type != SelectedEntity::Type::Multileader)
      continue;
    if (found >= 0)
      return std::nullopt;
    found = e.index;
  }
  if (found < 0 || static_cast<size_t>(found) >= st.drawing.cadMultileaders.size())
    return std::nullopt;
  return found;
}

}  // namespace

void AbandonJustPlacedMultileader(AppCommandState& st) {
  const int ix = st.mtextRichEditorMultileaderIndex;
  if (ix < 0 || static_cast<size_t>(ix) >= st.drawing.cadMultileaders.size())
    return;
  const auto at = static_cast<std::ptrdiff_t>(ix);
  st.drawing.cadMultileaders.erase(st.drawing.cadMultileaders.begin() + at);
  if (static_cast<size_t>(ix) < st.drawing.cadMultileaderAttrs.size())
    st.drawing.cadMultileaderAttrs.erase(st.drawing.cadMultileaderAttrs.begin() + at);
  BumpCadGpuCache(st);
}

void OpenMultileaderLabelEditor(AppCommandState& st, int multileaderIndex, bool justPlaced) {
  if (multileaderIndex < 0 || static_cast<size_t>(multileaderIndex) >= st.drawing.cadMultileaders.size())
    return;
  CloseMtextRichEditorUi(st);
  st.mtextRichEditorPlacement = false;
  st.mtextRichEditorPaper = false;
  st.mtextRichEditorPlain = false;
  st.mtextRichEditorAnnIndex = -1;
  st.mtextRichEditorMarkerIndex = -1;
  st.mtextRichEditorMultileaderIndex = multileaderIndex;
  st.mtextRichEditorMultileaderJustPlaced = justPlaced;
  st.mtextRichEditorBuf = st.drawing.cadMultileaders[static_cast<size_t>(multileaderIndex)].label.text;
  st.mtextRichEditorOpen = true;
  st.mtextRichEditorFocusRequest = true;
}

void CommitMleaderLandingAt(AppCommandState& st, double landX, double landY, std::vector<std::string>& log) {
  auto* mlSess = st.sessionAs<stepengine::MleaderSession>();
  if (!mlSess || mlSess->phase != stepengine::MleaderPhase::WaitLanding)
    return;
  const double landZ = CadCommitElevation(st);
  PushUndoSnapshot(st, "MLEADER");
  CadMultileader ml;
  ml.styleName = st.drawing.activeMultileaderStyle.name;
  ml.annotative = st.drawing.activeMultileaderStyle.annotativeDefault;
  ml.splinePath = StyleProperty(st.drawing.activeMultileaderStyle.props, "leaderType") == "Spline";
  ml.showArrow = StyleProperty(st.drawing.activeMultileaderStyle.props, "arrowSymbol") != "None";
  const bool textOnRight = (landX >= mlSess->tipX - 1.e-9);
  const double side = textOnRight ? 1.0 : -1.0;
  double doglegWorld = 0.0;
  double gapWorld = 0.0;
  MultileaderLandingMetrics(st, &doglegWorld, &gapWorld);
  AppendPathPoint(&ml, mlSess->tipX, mlSess->tipY, mlSess->tipZ);
  AppendPathPoint(&ml, landX, landY, landZ);
  double doglegEndX = landX;
  if (doglegWorld > 1.e-9) {
    doglegEndX = landX + side * doglegWorld;
    AppendPathPoint(&ml, doglegEndX, landY, landZ);
  }
  InitMultileaderLabelAtLanding(&ml, doglegEndX + side * gapWorld, landY, landZ, textOnRight, st);
  st.drawing.cadMultileaders.push_back(std::move(ml));
  st.drawing.cadMultileaderAttrs.push_back(MakeNewEntityAttrs(st));
  BumpCadGpuCache(st);
  const int ix = static_cast<int>(st.drawing.cadMultileaders.size()) - 1;
  mlSess->phase = stepengine::MleaderPhase::WaitLabel;
  log.push_back("MLEADER — edit the label (Save to finish; Esc cancels the whole multileader).");
  OpenMultileaderLabelEditor(st, ix, /*justPlaced=*/true);
}

void FinishMleaderCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.mtextRichEditorMultileaderJustPlaced = false;
  stepengine::EndSession(st);
  CloseMtextRichEditorUi(st);
  log.push_back("MLEADER placed.");
}

void StartMleaderStyleCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.mleaderStyleDraft = st.drawing.activeMultileaderStyle;
  st.showMleaderStyleDialog = true;
  log.push_back("MSTY — multileader style editor opened.");
}

void StartMleaderCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.active != AppCommandState::Kind::None) {
    log.push_back("MLEADER — finish or cancel the active command first.");
    return;
  }
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::MleaderSession>(), /*recordAsLastCommand=*/true);
  log.push_back("MLEADER — specify arrowhead location (click or type X,Y). ESC cancels.");
}

void StartMleaderAddLeaderCommand(AppCommandState& st, std::vector<std::string>& log) {
  if (st.active != AppCommandState::Kind::None) {
    log.push_back("Add Leader — finish or cancel the active command first.");
    return;
  }
  const std::optional<int> ix = SoleSelectedMultileaderIndex(st);
  if (!ix.has_value()) {
    log.push_back("Add Leader — select exactly one multileader first.");
    return;
  }
  const CadMultileader& ml = st.drawing.cadMultileaders[static_cast<size_t>(*ix)];
  if (ml.pathXyz.size() < 6) {
    log.push_back("Add Leader — selected multileader has no landing path.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::make_unique<stepengine::MleaderAddLeaderSession>(*ix),
                           /*recordAsLastCommand=*/false);
  log.push_back("Add Leader — specify arrowhead location for the new branch. ESC cancels.");
}

void RemoveLeaderFromSelectedMultileader(AppCommandState& st, std::vector<std::string>& log) {
  const std::optional<int> ix = SoleSelectedMultileaderIndex(st);
  if (!ix.has_value()) {
    log.push_back("Remove Leader — select exactly one multileader first.");
    return;
  }
  CadMultileader& ml = st.drawing.cadMultileaders[static_cast<size_t>(*ix)];
  if (!ml.extraLeaderPaths.empty()) {
    PushUndoSnapshot(st, "Remove Leader");
    ml.extraLeaderPaths.pop_back();
    BumpCadGpuCache(st);
    log.push_back("Remove Leader — extra branch removed.");
    return;
  }
  log.push_back("Remove Leader — multileader has only one branch.");
}

void CommitMleaderAddLeaderAt(AppCommandState& st, double tipX, double tipY, std::vector<std::string>& log) {
  auto* addSess = st.sessionAs<stepengine::MleaderAddLeaderSession>();
  if (!addSess || addSess->editIndex < 0)
    return;
  const size_t mi = static_cast<size_t>(addSess->editIndex);
  if (mi >= st.drawing.cadMultileaders.size())
    return;
  CadMultileader& ml = st.drawing.cadMultileaders[mi];
  if (ml.pathXyz.size() < 3)
    return;
  double landX = 0.0;
  double landY = 0.0;
  double landZ = 0.0;
  CadMultileaderLandingLocal(ml, &landX, &landY, &landZ);
  const double tipZ = CadCommitElevation(st);
  const MultileaderStyle* namedStyle = MultileaderStyles::Find(st.drawing.multileaderStyles, ml.styleName);
  const MultileaderStyle& targetStyle = namedStyle ? *namedStyle : st.drawing.activeMultileaderStyle;
  double doglegWorld = 0.0;
  double gapWorld = 0.0;
  MultileaderLandingMetricsFor(st, targetStyle, ml.annotative, &doglegWorld, &gapWorld);
  PushUndoSnapshot(st, "Add Leader");
  const size_t n = ml.pathXyz.size();
  const bool hasDogleg = n >= 9 && std::abs(ml.label.rotationRad) < 1.e-4 &&
                         std::abs(ml.pathXyz[n - 2] - ml.pathXyz[n - 5]) < 1.e-4 &&
                         std::abs(ml.pathXyz[n - 3] - ml.pathXyz[n - 6]) > 1.e-6;
  if (hasDogleg) {
    const double elbowX = ml.pathXyz[n - 6];
    const double elbowY = ml.pathXyz[n - 5];
    const double elbowZ = ml.pathXyz[n - 4];
    const double primarySide = (landX >= elbowX) ? 1.0 : -1.0;
    if ((ml.label.insX - tipX) * primarySide >= 0.0) {
      // Same side of the label's attachment edge as the existing dogleg: join cleanly at the break point.
      ml.extraLeaderPaths.push_back({tipX, tipY, tipZ, elbowX, elbowY, elbowZ});
    } else {
      // Opposite side of the text: locate the label's actual drawn far edge and attach a matching dogleg.
      double xs[4]{}, ys[4]{};
      CadMtextDrawnCorners(st, ml.label, xs, ys);
      const double farEdgeX = primarySide > 0.0 ? std::max({xs[0], xs[1], xs[2], xs[3], ml.label.insX})
                                                : std::min({xs[0], xs[1], xs[2], xs[3], ml.label.insX});
      const double oppEndX = farEdgeX + primarySide * gapWorld;
      const double oppDogleg = doglegWorld > 1.e-9 ? doglegWorld : std::abs(landX - elbowX);
      const double oppElbowX = oppEndX + primarySide * oppDogleg;
      ml.extraLeaderPaths.push_back({tipX, tipY, tipZ, oppElbowX, landY, landZ, oppEndX, landY, landZ});
    }
  } else {
    ml.extraLeaderPaths.push_back({tipX, tipY, tipZ, landX, landY, landZ});
  }
  BumpCadGpuCache(st);
  stepengine::EndSession(st);
  log.push_back("Add Leader — branch added.");
}
