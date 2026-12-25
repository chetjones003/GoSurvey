#include "UserPrefs.hpp"

#include "AppPaths.hpp"
#include "CadCommands.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>

namespace {

std::filesystem::path UserPrefsJsonPath() {
  const std::filesystem::path dir = UserDataDirectory();
  if (!dir.empty())
    return dir / "gosurvey-user.json";
  const std::filesystem::path exeDir = AppExecutableDirectory();
  if (!exeDir.empty())
    return exeDir / "gosurvey-user.json";
  return std::filesystem::path("gosurvey-user.json");
}

// Applies the "settings" sub-object from user.json to cmd. All fields are optional with safe clamping.
void ApplyUserPrefsSettings(AppCommandState& st, const nlohmann::json& s) {
  if (!s.is_object())
    return;

  auto num = [&](const char* k, float* out, float lo, float hi) {
    if (s.contains(k) && s[k].is_number())
      *out = std::clamp(s[k].get<float>(), lo, hi);
  };
  auto b = [&](const char* k, bool* out) {
    if (s.contains(k) && s[k].is_boolean())
      *out = s[k].get<bool>();
  };
  auto str = [&](const nlohmann::json& obj, const char* k, std::string* out) {
    if (obj.contains(k) && obj[k].is_string())
      *out = obj[k].get<std::string>();
  };

  // --- Display / System settings ---
  b("displayShowRolloverTooltips", &st.displayShowRolloverTooltips);
  if (s.contains("displayColorThemeIdx") && s["displayColorThemeIdx"].is_number_integer())
    st.displayColorThemeIdx = 0;  // only Dark; legacy Light (1) migrates to 0
  if (s.contains("settingsActiveTabIdx") && s["settingsActiveTabIdx"].is_number_integer())
    st.settingsActiveTabIdx = std::clamp(s["settingsActiveTabIdx"].get<int>(), 0, 10);
  if (s.contains("displayArcCircleSmoothness") && s["displayArcCircleSmoothness"].is_number_integer())
    st.displayArcCircleSmoothness = std::clamp(s["displayArcCircleSmoothness"].get<int>(), 8, 20000);
  if (s.contains("displayCrosshairSizePct") && s["displayCrosshairSizePct"].is_number_integer()) {
    st.displayCrosshairSizePct = std::clamp(s["displayCrosshairSizePct"].get<int>(), 1, 100);
    const float f = static_cast<float>(st.displayCrosshairSizePct) * 0.01f;
    st.viewportCrosshairArmFracX = std::clamp(f * 0.6f, 0.002f, 0.5f);
    st.viewportCrosshairArmFracY = std::clamp(f, 0.002f, 0.5f);
  }
  if (s.contains("displayWheelZoomFactor") && s["displayWheelZoomFactor"].is_number())
    st.displayWheelZoomFactor = std::clamp(s["displayWheelZoomFactor"].get<float>(), 1.01f, 3.0f);
  if (s.contains("displayFadeXref") && s["displayFadeXref"].is_number_integer())
    st.displayFadeXref = std::clamp(s["displayFadeXref"].get<int>(), 0, 90);
  if (s.contains("displayFadeInPlace") && s["displayFadeInPlace"].is_number_integer())
    st.displayFadeInPlace = std::clamp(s["displayFadeInPlace"].get<int>(), 0, 90);
  if (s.contains("displayLinearPrecision") && s["displayLinearPrecision"].is_number_integer())
    st.displayLinearPrecision = std::clamp(s["displayLinearPrecision"].get<int>(), 0, 12);
  if (s.contains("angleDisplayType") && s["angleDisplayType"].is_number_integer())
    st.angleDisplayType = std::clamp(s["angleDisplayType"].get<int>(), 0, 2);
  if (s.contains("angleDisplayPrecision") && s["angleDisplayPrecision"].is_number_integer())
    st.angleDisplayPrecision = std::clamp(s["angleDisplayPrecision"].get<int>(), 0, 6);
  if (s.contains("angleDisplayClockwise") && s["angleDisplayClockwise"].is_boolean())
    st.angleDisplayClockwise = s["angleDisplayClockwise"].get<bool>();
  if (s.contains("angleDisplayBaseDeg") && s["angleDisplayBaseDeg"].is_number())
    st.angleDisplayBaseDeg = s["angleDisplayBaseDeg"].get<double>();
  if (s.contains("angleInputDdmmss") && s["angleInputDdmmss"].is_boolean())
    st.angleInputDdmmss = s["angleInputDdmmss"].get<bool>();
  // POLAR tracking angle set (REQ-108 amended, REQ-346 D-2026-09-17-a): previously runtime-only,
  // resetting to the 90-degree default every launch. Clamped on load so a hand-edited or corrupted
  // file cannot hand SnapToPolarRay a zero/negative increment.
  if (s.contains("polarIncrementDeg") && s["polarIncrementDeg"].is_number())
    st.polarIncrementDeg = std::clamp(s["polarIncrementDeg"].get<double>(), 0.01, 180.0);
  if (s.contains("polarExtraAnglesDeg") && s["polarExtraAnglesDeg"].is_array()) {
    std::vector<double> extra;
    for (const auto& v : s["polarExtraAnglesDeg"]) {
      if (v.is_number())
        extra.push_back(v.get<double>());
    }
    st.polarExtraAnglesDeg = std::move(extra);
  }
  if (s.contains("systemHardwareAcceleration") && s["systemHardwareAcceleration"].is_boolean())
    st.systemHardwareAcceleration = s["systemHardwareAcceleration"].get<bool>();
  if (s.contains("systemPreferIntegratedGpu") && s["systemPreferIntegratedGpu"].is_boolean())
    st.systemPreferIntegratedGpu = s["systemPreferIntegratedGpu"].get<bool>();
  if (s.contains("gfxSmoothLineDisplay") && s["gfxSmoothLineDisplay"].is_boolean())
    st.gfxSmoothLineDisplay = s["gfxSmoothLineDisplay"].get<bool>();
  if (s.contains("gfxVideoMemoryCachingLevel") && s["gfxVideoMemoryCachingLevel"].is_number_integer())
    st.gfxVideoMemoryCachingLevel = std::clamp(s["gfxVideoMemoryCachingLevel"].get<int>(), 1, 5);

  // --- Crosshair appearance (User Preferences → Crosshair details) ---
  num("viewportCrosshairR",      &st.viewportCrosshairR,      0.f, 1.f);
  num("viewportCrosshairG",      &st.viewportCrosshairG,      0.f, 1.f);
  num("viewportCrosshairB",      &st.viewportCrosshairB,      0.f, 1.f);
  b  ("viewportCrosshair3d", &st.viewportCrosshair3d);
  num("viewportCrosshairHairPx", &st.viewportCrosshairHairPx, 0.75f, 4.f);
  // REQ-450: the pickbox half-size is one setting; X and Y are kept equal.
  num("viewportCrosshairPickHalfPxX", &st.viewportCrosshairPickHalfPxX, 2.f, 20.f);
  num("viewportCrosshairPickHalfPxY", &st.viewportCrosshairPickHalfPxY, 2.f, 20.f);

  // --- Viewport background (Display → Window Elements) ---
  b  ("viewportUseCustomBackground", &st.viewportUseCustomBackground);
  num("viewportBgR", &st.viewportBgR, 0.f, 1.f);
  num("viewportBgG", &st.viewportBgG, 0.f, 1.f);
  num("viewportBgB", &st.viewportBgB, 0.f, 1.f);

  // --- Survey display defaults for new blank drawings ---
  auto& defaults = st.defaultDrawingDisplay;
  num("surveyPointCrossSpanPlottedInches",    &defaults.surveyPointCrossSpanPlottedInches,    0.02f, 2.f);
  b  ("surveyPointShowIdInViewport",          &defaults.surveyPointShowIdInViewport);
  if (s.contains("surveyPointDisplayPrecision") && s["surveyPointDisplayPrecision"].is_number_integer())
    st.surveyPointDisplayPrecision = std::clamp(s["surveyPointDisplayPrecision"].get<int>(), 0, 12);
  num("surveyPointLabelPlottedHeightInches",  &defaults.surveyPointLabelPlottedHeightInches,  0.04f, 0.5f);
  num("surveyLabelOffsetEastPlottedIn",       &defaults.surveyLabelOffsetEastPlottedIn,       -2.f, 4.f);
  num("surveyLabelOffsetNorthPlottedIn",      &defaults.surveyLabelOffsetNorthPlottedIn,      -2.f, 4.f);
  if (s.contains("surveyLabelTemplates") && s["surveyLabelTemplates"].is_object()) {
    const auto& t = s["surveyLabelTemplates"];
    str(t, "numberDesc",    &defaults.surveyLabelTemplates.numberDesc);
    str(t, "numberOnly",    &defaults.surveyLabelTemplates.numberOnly);
    str(t, "descOnly",      &defaults.surveyLabelTemplates.descOnly);
    str(t, "numberElev",    &defaults.surveyLabelTemplates.numberElev);
    str(t, "numberElevDesc",     &defaults.surveyLabelTemplates.numberElevDesc);
    str(t, "numberNorthEast",   &defaults.surveyLabelTemplates.numberNorthEast);
    str(t, "northEast",         &defaults.surveyLabelTemplates.northEast);
    str(t, "numberNorthEastElev", &defaults.surveyLabelTemplates.numberNorthEastElev);
  }
  num("surveyLabelLeaderArrowPx", &defaults.surveyLabelLeaderArrowPx, 2.f, 30.f);

  // --- Text / MTEXT screen sizes (User Preferences tab) ---
  num("viewportTextMinPx",  &st.viewportTextMinPx,  4.f,  48.f);
  num("viewportTextMaxPx",  &st.viewportTextMaxPx,  24.f, 320.f);
  num("viewportMtextMinPx", &st.viewportMtextMinPx, 4.f,  48.f);
  num("viewportMtextMaxPx", &st.viewportMtextMaxPx, 24.f, 320.f);

  // --- Dimension settings (User Preferences tab) ---
  num("viewportDimExtLinePx",  &st.viewportDimExtLinePx,  0.25f, 8.f);
  num("viewportDimDimLinePx",  &st.viewportDimDimLinePx,  0.25f, 8.f);
  num("viewportDimArrowScale", &st.viewportDimArrowScale,  0.2f, 4.f);
  num("viewportDimTextMinPx",  &st.viewportDimTextMinPx,  4.f,  48.f);
  num("viewportDimTextMaxPx",  &st.viewportDimTextMaxPx,  24.f, 320.f);

  // --- Panel focus restoration ---
  if (s.contains("focusedSidePanel") && s["focusedSidePanel"].is_string()) {
    st.propertiesPanelActive = s["focusedSidePanel"].get<std::string>() == "Properties";
  }

  // --- Right-click behavior (Drafting tab legacy + User Preferences) ---
  b  ("rightClickRepeatLastCommand", &st.rightClickRepeatLastCommand);
  auto u8clamped = [&](const char* k, uint8_t* out, uint8_t hi) {
    if (s.contains(k) && s[k].is_number_unsigned())
      *out = static_cast<uint8_t>(std::min(s[k].get<unsigned>(), static_cast<unsigned>(hi)));
  };
  uint8_t tmp = 0;
  tmp = static_cast<uint8_t>(st.rightClickDefaultMode);
  u8clamped("rightClickDefaultMode",  &tmp, 1); st.rightClickDefaultMode  = static_cast<AppCommandState::RightClickDefaultMode>(tmp);
  tmp = static_cast<uint8_t>(st.rightClickEditMode);
  u8clamped("rightClickEditMode",     &tmp, 1); st.rightClickEditMode     = static_cast<AppCommandState::RightClickEditMode>(tmp);
  // Schema 1 corrects a shipped default: Edit Mode was RepeatLastCommand, which made the selection
  // shortcut menu (and with it Select similar) unreachable. Profiles written before schema 1 carry the old
  // default as if it were a choice, so the migration re-applies the compiled default once. Later profiles
  // keep whatever the user picked in Settings.
  if (!(s.contains("prefsSchemaVersion") && s["prefsSchemaVersion"].is_number_integer() &&
        s["prefsSchemaVersion"].get<int>() >= 1))
    st.rightClickEditMode = AppCommandState::RightClickEditMode::ShortcutMenu;
  tmp = static_cast<uint8_t>(st.rightClickCommandMode);
  u8clamped("rightClickCommandMode",  &tmp, 2); st.rightClickCommandMode  = static_cast<AppCommandState::RightClickCommandMode>(tmp);

  // Time-sensitive right-click (REQ-084). A profile written before this requirement has neither
  // key, so both keep the compiled defaults — which is exactly the "off by default, behaviour
  // unchanged on upgrade" the requirement asks for. No schema bump is needed for that reason.
  b("rightClickTimeSensitive", &st.rightClickTimeSensitive);
  if (s.contains("rightClickLongerClickMs") && s["rightClickLongerClickMs"].is_number_integer())
    st.rightClickLongerClickMs = std::clamp(s["rightClickLongerClickMs"].get<int>(),
                                            AppCommandState::kRightClickMinMs,
                                            AppCommandState::kRightClickMaxMs);

  // --- TRIMSTATE (REQ-056): 0 = draw a line to trim, 1 = pick cutting edges ---
  if (s.contains("trimState") && s["trimState"].is_number_integer())
    st.trimState = std::clamp(s["trimState"].get<int>(), 0, 1);

  // --- Active ribbon tab (REQ-302): intentionally NOT restored. The Home tab is
  // always focused on launch regardless of which tab was active at exit.
  st.activeRibbonTab = kRibbonTabHome;

  // --- FILLET/CHAMFER (REQ-103 step 6): app-level, not per-drawing — same shape as trimState above
  // (D-2026-08-24-g: a generalized "registry" was considered and explicitly declined) ---
  if (s.contains("filletRadius") && s["filletRadius"].is_number())
    st.filletRadius = std::max(0.0, s["filletRadius"].get<double>());
  if (s.contains("cornerTrimMode") && s["cornerTrimMode"].is_number_integer())
    st.cornerTrimMode = std::clamp(s["cornerTrimMode"].get<int>(), 0, 1);
  if (s.contains("chamferDist1") && s["chamferDist1"].is_number())
    st.chamferDist1 = std::max(0.0, s["chamferDist1"].get<double>());
  if (s.contains("chamferDist2") && s["chamferDist2"].is_number())
    st.chamferDist2 = std::max(0.0, s["chamferDist2"].get<double>());
  if (s.contains("chamferAngle") && s["chamferAngle"].is_number())
    st.chamferAngle = std::clamp(s["chamferAngle"].get<double>(), 0.01, 179.99);
  if (s.contains("chamferMode") && s["chamferMode"].is_number_integer())
    st.chamferMode = std::clamp(s["chamferMode"].get<int>(), 0, 1);

  // --- Update check (REQ-077) ---
  if (s.contains("updateCheckEnabled") && s["updateCheckEnabled"].is_boolean())
    st.updatePrefs.enabled = s["updateCheckEnabled"].get<bool>();
  if (s.contains("updateUseBetaChannel") && s["updateUseBetaChannel"].is_boolean())
    st.updatePrefs.useBetaChannel = s["updateUseBetaChannel"].get<bool>();
  if (s.contains("updateSkippedVersion") && s["updateSkippedVersion"].is_string())
    st.updatePrefs.skippedVersion = s["updateSkippedVersion"].get<std::string>();
  // `updateLastCheckUnix` was the 24-hour throttle anchor and is no longer read or written
  // (REQ-077 amended: every launch checks). A key left behind in an existing prefs file is
  // simply ignored, so no migration is needed.

  // REQ-336 — What's New auto-open dismiss (same shape as updateSkippedVersion).
  if (s.contains("whatsNewDismissedVersion") && s["whatsNewDismissedVersion"].is_string())
    st.whatsNewDismissedVersion = s["whatsNewDismissedVersion"].get<std::string>();

  // --- Undo/Redo ---
  if (s.contains("undoHistoryMaxSize") && s["undoHistoryMaxSize"].is_number_integer())
    st.undoHistoryMaxSize = std::clamp(s["undoHistoryMaxSize"].get<int>(), 1, 200);

  // --- Autosave ---
  b("autosaveEnabled", &st.autosaveEnabled);
  if (s.contains("autosaveIntervalMinutes") && s["autosaveIntervalMinutes"].is_number_integer())
    st.autosaveIntervalMinutes = std::clamp(s["autosaveIntervalMinutes"].get<int>(),
                                            AppCommandState::kAutosaveMinIntervalMinutes,
                                            AppCommandState::kAutosaveMaxIntervalMinutes);

  // --- Floating command bar (REQ-040) ---
  b  ("cmdLineClassicDock", &st.cmdLineClassicDock);
  b  ("cmdBarVisible",      &st.cmdBarVisible);
  b  ("cmdBarAnchorValid",  &st.cmdBarAnchorValid);
  num("cmdBarAnchorX",      &st.cmdBarAnchorX, -100000.f, 100000.f);
  num("cmdBarAnchorY",      &st.cmdBarAnchorY, -100000.f, 100000.f);
  num("cmdBarWidth",        &st.cmdBarWidth, 0.f, 100000.f);
  num("cmdConsoleHeight",   &st.cmdConsoleHeight, 0.f, 100000.f);
  num("cmdBarFadeDelaySec", &st.cmdBarFadeDelaySec, 0.5f, 60.f);
  num("cmdBarOpacity",      &st.cmdBarOpacity, 0.3f, 1.f);
  if (s.contains("cmdBarHistoryLines") && s["cmdBarHistoryLines"].is_number_integer())
    st.cmdBarHistoryLines = std::clamp(s["cmdBarHistoryLines"].get<int>(), 1, 20);

  // --- MTEXT "Text Formatting" panel (REQ-051) ---
  b  ("mtextPanelAnchorValid",  &st.mtextPanelAnchorValid);
  num("mtextPanelAnchorX",      &st.mtextPanelAnchorX, -100000.f, 100000.f);
  num("mtextPanelAnchorY",      &st.mtextPanelAnchorY, -100000.f, 100000.f);
  b  ("mtextPanelRulerVisible", &st.mtextPanelRulerVisible);
  b  ("mtextPanelRow2Visible",  &st.mtextPanelRow2Visible);
  b  ("mtextEditAutocorrectCapsLock", &st.mtextEditAutocorrectCapsLock);
  if (s.contains("mtextPanelRunColor") && s["mtextPanelRunColor"].is_number_integer())
    st.mtextPanelRunColor = s["mtextPanelRunColor"].get<unsigned int>() & 0xFFFFFFu;

  // --- Visual style (REQ-064) --- range-checked, so a bad value falls back to the default style.
  if (s.contains("viewportVisualStyle") && s["viewportVisualStyle"].is_number_integer()) {
    const int vsRaw = s["viewportVisualStyle"].get<int>();
    defaults.viewportVisualStyle = (vsRaw >= 0 && vsRaw <= static_cast<int>(VisualStyle::Shaded))
                                 ? static_cast<VisualStyle>(vsRaw)
                                 : VisualStyle::Wireframe2D;
  }

  // --- Object snap (Drafting tab) ---
  b  ("objectSnapEnabled",         &st.objectSnapEnabled);
  b  ("objectSnapTracking",        &st.objectSnapTracking);
  b  ("objectSnapEndpoint",        &st.objectSnapEndpoint);
  b  ("objectSnapMidpoint",        &st.objectSnapMidpoint);
  b  ("objectSnapCenter",          &st.objectSnapCenter);
  b  ("objectSnapQuadrant",        &st.objectSnapQuadrant);
  b  ("objectSnapStation",         &st.objectSnapStation);
  b  ("objectSnapNode",            &st.objectSnapNode);
  b  ("objectSnapPerpendicular",   &st.objectSnapPerpendicular);
  b  ("objectSnapSurveyPoint",     &st.objectSnapSurveyPoint);
  b  ("objectSnapGeometricCenter", &st.objectSnapGeometricCenter);
  b  ("objectSnapIntersection", &st.objectSnapIntersection);
  b  ("objectSnapApparentIntersection", &st.objectSnapApparentIntersection);
  b  ("objectSnapSurface",             &st.objectSnapSurface);
  b  ("objectSnapPointCloud",          &st.objectSnapPointCloud);
  // --- 3D Object Snap (REQ-325/#395, supersedes REQ-301's objectSnapSolid) ---
  b  ("objectSnap3dEnabled",           &st.objectSnap3dEnabled);
  b  ("objectSnap3dVertex",            &st.objectSnap3dVertex);
  b  ("objectSnap3dMidpointEdge",      &st.objectSnap3dMidpointEdge);
  b  ("objectSnap3dNearestFace",       &st.objectSnap3dNearestFace);
  b  ("objectSnap3dCenterFace",        &st.objectSnap3dCenterFace);
  b  ("objectSnap3dKnot",              &st.objectSnap3dKnot);
  b  ("objectSnap3dPerpendicular",     &st.objectSnap3dPerpendicular);
  // ISOLINES (REQ-313 as amended). Range-checked on read for the same reason the visual style below
  // is: a bad value should fall back to the default, not strip every curved solid to its edges.
  if (s.contains("viewportSolidIsolines") && s["viewportSolidIsolines"].is_number_integer())
    defaults.viewportSolidIsolines = std::clamp(s["viewportSolidIsolines"].get<int>(), 0, kSolidMaxIsolines);
  num("objectSnapAperturePx",      &st.objectSnapAperturePx,  4.f, 64.f);
  num("objectSnapGlyphHalfPx",     &st.objectSnapGlyphHalfPx, 3.f, 48.f);
  num("gripSizePx",                &st.gripSizePx,            2.f, 20.f);
}

} // namespace

void CopyUtf8PathCapped(char* dest, size_t cap, const char* utf8) {
  if (!dest || cap == 0)
    return;
  dest[0] = '\0';
  if (!utf8)
    return;
  const size_t maxCopy = cap - 1;
  const size_t n = strnlen(utf8, maxCopy + 1);
  const size_t len = std::min(n, maxCopy);
  if (len > 0)
    std::memcpy(dest, utf8, len);
  dest[len] = '\0';
}

void LoadUserStartupPrefs(AppCommandState& st) {
  st.defaultWorkspaceTemplatePathUtf8[0] = '\0';
  st.defaultDrawingTemplatePathUtf8[0] = '\0';
  CopyUtf8PathCapped(st.activeUiLayoutNameUtf8, sizeof(st.activeUiLayoutNameUtf8), "default");
  const auto path = UserPrefsJsonPath();
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return;
  try {
    nlohmann::json j;
    f >> j;
    if (!j.is_object())
      return;
    if (j.contains("defaultWorkspaceTemplatePath") && j["defaultWorkspaceTemplatePath"].is_string()) {
      const std::string s = j["defaultWorkspaceTemplatePath"].get<std::string>();
      CopyUtf8PathCapped(st.defaultWorkspaceTemplatePathUtf8, sizeof(st.defaultWorkspaceTemplatePathUtf8), s.c_str());
    }
    if (j.contains("defaultDrawingTemplatePath") && j["defaultDrawingTemplatePath"].is_string()) {
      const std::string s = j["defaultDrawingTemplatePath"].get<std::string>();
      CopyUtf8PathCapped(st.defaultDrawingTemplatePathUtf8, sizeof(st.defaultDrawingTemplatePathUtf8), s.c_str());
    }
    if (j.contains("activeUiLayout") && j["activeUiLayout"].is_string()) {
      const std::string s = j["activeUiLayout"].get<std::string>();
      CopyUtf8PathCapped(st.activeUiLayoutNameUtf8, sizeof(st.activeUiLayoutNameUtf8), s.c_str());
    }
    if (j.contains("settings") && j["settings"].is_object())
      ApplyUserPrefsSettings(st, j["settings"]);
    st.drawing.display = st.defaultDrawingDisplay;
  } catch (...) {  // NOLINT(bugprone-empty-catch): a corrupt/unreadable prefs file falls back to
                   // defaults; st was only ever partially written above, and every field already
                   // has a sane default.
  }
}

bool SaveUserStartupPrefs(const AppCommandState& st) {
  const auto path = UserPrefsJsonPath();
  nlohmann::json j = nlohmann::json::object();
  try {
    if (std::ifstream inf(path, std::ios::binary); inf)
      inf >> j;
  } catch (...) {
    j = nlohmann::json::object();
  }
  if (!j.is_object())
    j = nlohmann::json::object();

  j["defaultWorkspaceTemplatePath"] = std::string(st.defaultWorkspaceTemplatePathUtf8);
  j["defaultDrawingTemplatePath"] = std::string(st.defaultDrawingTemplatePathUtf8);
  j["activeUiLayout"] = std::string(st.activeUiLayoutNameUtf8);

  nlohmann::json s = nlohmann::json::object();

  // Display / System settings
  s["displayColorThemeIdx"]        = st.displayColorThemeIdx;
  s["settingsActiveTabIdx"]        = st.settingsActiveTabIdx;
  s["displayArcCircleSmoothness"]  = st.displayArcCircleSmoothness;
  s["displayCrosshairSizePct"]     = st.displayCrosshairSizePct;
  s["displayWheelZoomFactor"]      = st.displayWheelZoomFactor;
  s["displayFadeXref"]             = st.displayFadeXref;
  s["displayFadeInPlace"]          = st.displayFadeInPlace;
  s["displayLinearPrecision"]      = st.displayLinearPrecision;
  s["angleDisplayType"]            = st.angleDisplayType;
  s["angleDisplayPrecision"]       = st.angleDisplayPrecision;
  s["angleDisplayClockwise"]       = st.angleDisplayClockwise;
  s["angleDisplayBaseDeg"]         = st.angleDisplayBaseDeg;
  s["angleInputDdmmss"]            = st.angleInputDdmmss;
  s["polarIncrementDeg"]           = st.polarIncrementDeg;
  s["polarExtraAnglesDeg"]         = st.polarExtraAnglesDeg;
  s["systemHardwareAcceleration"]  = st.systemHardwareAcceleration;
  s["systemPreferIntegratedGpu"]   = st.systemPreferIntegratedGpu;
  s["gfxSmoothLineDisplay"]        = st.gfxSmoothLineDisplay;
  s["gfxVideoMemoryCachingLevel"]  = st.gfxVideoMemoryCachingLevel;

  // Crosshair appearance
  s["viewportCrosshairR"]          = st.viewportCrosshairR;
  s["viewportCrosshairG"]          = st.viewportCrosshairG;
  s["viewportCrosshairB"]          = st.viewportCrosshairB;
  s["viewportCrosshair3d"]          = st.viewportCrosshair3d;
  s["viewportCrosshairHairPx"]     = st.viewportCrosshairHairPx;
  s["viewportCrosshairPickHalfPxX"] = st.viewportCrosshairPickHalfPxX;
  s["viewportCrosshairPickHalfPxY"] = st.viewportCrosshairPickHalfPxY;

  // Viewport background
  s["viewportUseCustomBackground"] = st.viewportUseCustomBackground;
  s["viewportBgR"]                 = st.viewportBgR;
  s["viewportBgG"]                 = st.viewportBgG;
  s["viewportBgB"]                 = st.viewportBgB;

  // Survey display defaults for new blank drawings
  const auto& defaults = st.defaultDrawingDisplay;
  s["surveyPointCrossSpanPlottedInches"]   = defaults.surveyPointCrossSpanPlottedInches;
  s["surveyPointShowIdInViewport"]         = defaults.surveyPointShowIdInViewport;
  s["surveyPointDisplayPrecision"]         = st.surveyPointDisplayPrecision;
  s["surveyPointLabelPlottedHeightInches"] = defaults.surveyPointLabelPlottedHeightInches;
  s["surveyLabelOffsetEastPlottedIn"]      = defaults.surveyLabelOffsetEastPlottedIn;
  s["surveyLabelOffsetNorthPlottedIn"]     = defaults.surveyLabelOffsetNorthPlottedIn;
  nlohmann::json tpl;
  tpl["numberDesc"]     = defaults.surveyLabelTemplates.numberDesc;
  tpl["numberOnly"]     = defaults.surveyLabelTemplates.numberOnly;
  tpl["descOnly"]       = defaults.surveyLabelTemplates.descOnly;
  tpl["numberElev"]     = defaults.surveyLabelTemplates.numberElev;
  tpl["numberElevDesc"]      = defaults.surveyLabelTemplates.numberElevDesc;
  tpl["numberNorthEast"]    = defaults.surveyLabelTemplates.numberNorthEast;
  tpl["northEast"]          = defaults.surveyLabelTemplates.northEast;
  tpl["numberNorthEastElev"] = defaults.surveyLabelTemplates.numberNorthEastElev;
  s["surveyLabelTemplates"] = std::move(tpl);
  s["surveyLabelLeaderArrowPx"] = defaults.surveyLabelLeaderArrowPx;

  // Text / MTEXT / Dimension sizes
  s["viewportTextMinPx"]      = st.viewportTextMinPx;
  s["viewportTextMaxPx"]      = st.viewportTextMaxPx;
  s["viewportMtextMinPx"]     = st.viewportMtextMinPx;
  s["viewportMtextMaxPx"]     = st.viewportMtextMaxPx;
  s["viewportDimExtLinePx"]   = st.viewportDimExtLinePx;
  s["viewportDimDimLinePx"]   = st.viewportDimDimLinePx;
  s["viewportDimArrowScale"]  = st.viewportDimArrowScale;
  s["viewportDimTextMinPx"]   = st.viewportDimTextMinPx;
  s["viewportDimTextMaxPx"]   = st.viewportDimTextMaxPx;

  // Panel focus restoration
  s["focusedSidePanel"] = st.propertiesPanelActive ? "Properties" : "Reports";

  // Bumped when a shipped default is corrected and existing profiles must pick the new value up once
  // (see the load side). 1 = Edit Mode right-click opens the selection shortcut menu.
  s["prefsSchemaVersion"] = 1;

  s["trimState"] = st.trimState;
  {
    int tab = st.activeRibbonTab;
    if (tab == kRibbonTabSurfaceCtx)
      tab = st.ribbonTabBeforeSurfaceCtx;
    if (tab == kRibbonTabSurveyPointCtx)
      tab = st.ribbonTabBeforeSurveyPointCtx;
    s["activeRibbonTab"] = std::clamp(tab, 0, kRibbonTabCount - 1);
  }
  s["filletRadius"] = st.filletRadius;
  s["cornerTrimMode"] = st.cornerTrimMode;
  s["chamferDist1"] = st.chamferDist1;
  s["chamferDist2"] = st.chamferDist2;
  s["chamferAngle"] = st.chamferAngle;
  s["chamferMode"] = st.chamferMode;

  // Update check (REQ-077)
  s["updateCheckEnabled"]   = st.updatePrefs.enabled;
  s["updateUseBetaChannel"] = st.updatePrefs.useBetaChannel;
  s["updateSkippedVersion"] = st.updatePrefs.skippedVersion;
  s["whatsNewDismissedVersion"] = st.whatsNewDismissedVersion;

  // Right-click behavior
  s["rightClickRepeatLastCommand"] = st.rightClickRepeatLastCommand;
  s["rightClickDefaultMode"]       = static_cast<uint8_t>(st.rightClickDefaultMode);
  s["rightClickEditMode"]          = static_cast<uint8_t>(st.rightClickEditMode);
  s["rightClickCommandMode"]       = static_cast<uint8_t>(st.rightClickCommandMode);
  s["rightClickTimeSensitive"]     = st.rightClickTimeSensitive;   // REQ-084
  s["rightClickLongerClickMs"]     = st.rightClickLongerClickMs;   // REQ-084

  // Object snap
  // Undo/Redo
  s["undoHistoryMaxSize"]         = st.undoHistoryMaxSize;

  // Autosave
  s["autosaveEnabled"]            = st.autosaveEnabled;
  s["autosaveIntervalMinutes"]    = st.autosaveIntervalMinutes;

  // Floating command bar (REQ-040)
  s["cmdLineClassicDock"] = st.cmdLineClassicDock;
  s["cmdBarVisible"]      = st.cmdBarVisible;
  s["cmdBarAnchorValid"]  = st.cmdBarAnchorValid;
  s["cmdBarAnchorX"]      = st.cmdBarAnchorX;
  s["cmdBarAnchorY"]      = st.cmdBarAnchorY;
  s["cmdBarWidth"]        = st.cmdBarWidth;
  s["cmdConsoleHeight"]   = st.cmdConsoleHeight;
  s["cmdBarFadeDelaySec"] = st.cmdBarFadeDelaySec;
  s["cmdBarOpacity"]      = st.cmdBarOpacity;
  s["cmdBarHistoryLines"] = st.cmdBarHistoryLines;

  // MTEXT "Text Formatting" panel (REQ-051)
  s["mtextPanelAnchorValid"]  = st.mtextPanelAnchorValid;
  s["mtextPanelAnchorX"]      = st.mtextPanelAnchorX;
  s["mtextPanelAnchorY"]      = st.mtextPanelAnchorY;
  s["mtextPanelRulerVisible"] = st.mtextPanelRulerVisible;
  s["mtextPanelRow2Visible"]  = st.mtextPanelRow2Visible;
  s["mtextEditAutocorrectCapsLock"] = st.mtextEditAutocorrectCapsLock;
  s["mtextPanelRunColor"]     = st.mtextPanelRunColor;

  s["objectSnapEnabled"]          = st.objectSnapEnabled;
  s["objectSnapTracking"]         = st.objectSnapTracking;
  s["objectSnapEndpoint"]         = st.objectSnapEndpoint;
  s["objectSnapMidpoint"]         = st.objectSnapMidpoint;
  s["objectSnapCenter"]           = st.objectSnapCenter;
  s["objectSnapQuadrant"]         = st.objectSnapQuadrant;
  s["objectSnapStation"]          = st.objectSnapStation;
  s["objectSnapNode"]             = st.objectSnapNode;
  s["objectSnapPerpendicular"]    = st.objectSnapPerpendicular;
  s["objectSnapSurveyPoint"]      = st.objectSnapSurveyPoint;
  s["objectSnapGeometricCenter"]  = st.objectSnapGeometricCenter;
  s["viewportVisualStyle"]        = static_cast<int>(defaults.viewportVisualStyle);
  s["objectSnapIntersection"]     = st.objectSnapIntersection;
  s["objectSnapApparentIntersection"] = st.objectSnapApparentIntersection;
  s["objectSnapSurface"]              = st.objectSnapSurface;
  s["objectSnapPointCloud"]           = st.objectSnapPointCloud;
  s["objectSnap3dEnabled"]            = st.objectSnap3dEnabled;
  s["objectSnap3dVertex"]             = st.objectSnap3dVertex;
  s["objectSnap3dMidpointEdge"]       = st.objectSnap3dMidpointEdge;
  s["objectSnap3dNearestFace"]        = st.objectSnap3dNearestFace;
  s["objectSnap3dCenterFace"]         = st.objectSnap3dCenterFace;
  s["objectSnap3dKnot"]               = st.objectSnap3dKnot;
  s["objectSnap3dPerpendicular"]      = st.objectSnap3dPerpendicular;
  s["viewportSolidIsolines"]          = defaults.viewportSolidIsolines;
  s["objectSnapAperturePx"]       = st.objectSnapAperturePx;
  s["objectSnapGlyphHalfPx"]      = st.objectSnapGlyphHalfPx;
  s["gripSizePx"]                 = st.gripSizePx;

  s["displayShowRolloverTooltips"] = st.displayShowRolloverTooltips;
  j["settings"] = std::move(s);
  try {
    if (const auto dir = path.parent_path(); !dir.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
    }
    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!f)
      return false;
    f << j.dump(2);
    return f.good();
  } catch (...) {
    return false;
  }
}

TelemetryIds GetTelemetryIds() {
  TelemetryIds result;
  const auto path = UserPrefsJsonPath();
  std::ifstream f(path, std::ios::binary);
  if (!f)
    return result;

  try {
    nlohmann::json j;
    f >> j;
    if (!j.is_object())
      return result;

    if (j.contains("installId") && j["installId"].is_string())
      result.installId = j["installId"].get<std::string>();
  } catch (...) {  // NOLINT(bugprone-empty-catch): a corrupt/unreadable prefs file leaves
                   // result's install id unset, which callers already treat as "none yet".
  }

  return result;
}

bool UpdateTelemetryIds(const std::string& installId) {
  const auto path = UserPrefsJsonPath();
  nlohmann::json j = nlohmann::json::object();

  try {
    if (std::ifstream inf(path, std::ios::binary); inf)
      inf >> j;
  } catch (...) {
    j = nlohmann::json::object();
  }

  if (!j.is_object())
    j = nlohmann::json::object();

  if (!installId.empty())
    j["installId"] = installId;

  try {
    if (const auto dir = path.parent_path(); !dir.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
    }
    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!f)
      return false;
    f << j.dump(2);
    return f.good();
  } catch (...) {
    return false;
  }
}
