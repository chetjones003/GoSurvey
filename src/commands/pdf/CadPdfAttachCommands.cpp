#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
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

// ---------------------------------------------------------------------------
// PDFATTACH
// ---------------------------------------------------------------------------
void StartPdfAttachCommand(AppCommandState& st, std::vector<std::string>& log) {
  ClearPendingViewportZoom(st);
  st.selectedSurveyPointIndices.clear();
  stepengine::BeginSession(st, std::make_unique<stepengine::PdfAttachSession>(), /*recordAsLastCommand=*/false);
  st.pdfAttachDialogOpen = true;
  log.push_back("PDFATTACH — select PDF file and options in the dialog, then place the underlay.");
}

void StartPdfAttachBuild(AppCommandState& cmd, std::vector<std::string>& log) {
  std::string capturedPath = cmd.pdfAttachFilePath;
  const int capturedPage = cmd.pdfAttachSelectedPage;
  const float capturedDpi = cmd.pdfAttachRasterDpi;
  const bool capturedLines = cmd.pdfAttachSnapLines;
  const bool capturedCirc = cmd.pdfAttachSnapCircles;
  const bool capturedText = cmd.pdfAttachSnapText;
  const bool capturedSpec = cmd.pdfAttachSpecifyInsert;
  auto build = std::make_unique<AppCommandState::AsyncBuild>();
  build->specifyInsert = capturedSpec;
  auto* buildPtr = build.get();
  buildPtr->thread = std::thread([buildPtr, capturedPath = std::move(capturedPath), capturedPage, capturedDpi,
                                  capturedLines, capturedCirc, capturedText]() noexcept {
    try {
      PdfAttach_BuildToBuffer(capturedPath.c_str(), capturedPage, capturedDpi,
                              capturedLines, capturedCirc, capturedText, buildPtr->result);
    } catch (...) {
      buildPtr->result.success = false;
    }
    buildPtr->done.store(true, std::memory_order_release);
  });
  cmd.pdfAttachAsync = std::move(build);
  if (auto* sess = cmd.sessionAs<stepengine::PdfAttachSession>())
    sess->phase = stepengine::PdfAttachPhase::Building;
  log.push_back("PDFATTACH — rasterizing, please wait...");
}

static constexpr double kPointsPerInch = 72.0;

void PdfAttachPlaceAtCursor(const AppCommandState& st, double wx, double wy, PdfAttachment& att) {
  const auto* sess = st.sessionAs<stepengine::PdfAttachSession>();
  const auto phase = sess ? sess->phase : stepengine::PdfAttachPhase::WaitInsertPoint;
  const bool placed = phase == stepengine::PdfAttachPhase::WaitScaleRef ||
                      phase == stepengine::PdfAttachPhase::WaitRotationPt;
  att.insertX = placed ? st.pdfAttachInsertX : wx;
  att.insertY = placed ? st.pdfAttachInsertY : wy;
  att.scale = st.pdfAttachScale / kPointsPerInch;
  att.rotationDeg = st.pdfAttachRotDeg;
  const double dx = wx - att.insertX, dy = wy - att.insertY;
  const double distance = std::hypot(dx, dy);
  if (!(distance > 1e-9))
    return;
  if (phase == stepengine::PdfAttachPhase::WaitScaleRef && att.pageWidthPts > 0.f)
    att.scale = distance / static_cast<double>(att.pageWidthPts);
  else if (phase == stepengine::PdfAttachPhase::WaitRotationPt)
    att.rotationDeg = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
}

static void CommitPdfAttach(AppCommandState& st, std::vector<std::string>& log);

void ContinuePdfAttach(AppCommandState& st, std::vector<std::string>& log) {
  using Phase = stepengine::PdfAttachPhase;
  auto* sess = st.sessionAs<stepengine::PdfAttachSession>();
  if (!sess)
    return;
  if (sess->phase == Phase::WaitInsertPoint && st.pdfAttachSpecifyScale) {
    sess->phase = Phase::WaitScaleRef;
    log.push_back("PDFATTACH — pick how wide the sheet is, or type the drawing units one sheet inch stands for.");
  } else if (sess->phase != Phase::WaitRotationPt && st.pdfAttachSpecifyRot) {
    sess->phase = Phase::WaitRotationPt;
    log.push_back("PDFATTACH — pick the direction of the sheet's bottom edge, or type an angle.");
  } else {
    CommitPdfAttach(st, log);
  }
}

void SubmitPdfAttachInsertPoint(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  using Phase = stepengine::PdfAttachPhase;
  const auto* sess = st.sessionAs<stepengine::PdfAttachSession>();
  if (!sess || (sess->phase != Phase::WaitInsertPoint && sess->phase != Phase::WaitScaleRef &&
                sess->phase != Phase::WaitRotationPt))
    return;
  PdfAttachment placed;
  placed.pageWidthPts = st.pdfAttachPreview.pageWidthPts;
  PdfAttachPlaceAtCursor(st, wx, wy, placed);
  st.pdfAttachInsertX = placed.insertX;
  st.pdfAttachInsertY = placed.insertY;
  st.pdfAttachScale = placed.scale * kPointsPerInch;
  st.pdfAttachRotDeg = placed.rotationDeg;
  ContinuePdfAttach(st, log);
}

/// Adds the underlay at the insertion point, scale and rotation now in \p st, and ends the command.
static void CommitPdfAttach(AppCommandState& st, std::vector<std::string>& log) {
  PdfAttachment att;
  bool ok = false;

  if (st.pdfAttachPreviewReady) {
    // Reuse the attachment already built by the async path — no rebuild needed.
    att                      = std::move(st.pdfAttachPreview);
    st.pdfAttachPreviewReady = false;
    ok                       = true;
  } else {
    // Fallback: synchronous build (should rarely happen — e.g. if the user
    // somehow reaches WaitInsertPoint without the async build completing).
    ok = PdfAttach_Build(st.pdfAttachFilePath,
                          st.pdfAttachSelectedPage,
                          st.pdfAttachRasterDpi,
                          st.pdfAttachSnapLines,
                          st.pdfAttachSnapCircles,
                          st.pdfAttachSnapText,
                          att);
  }

  if (ok) {
    att.insertX     = st.pdfAttachInsertX;
    att.insertY     = st.pdfAttachInsertY;
    att.scale       = st.pdfAttachScale / kPointsPerInch;
    att.rotationDeg = st.pdfAttachRotDeg;
    const int nSnapLines   = att.snapData ? static_cast<int>(att.snapData->snapLinesFlat.size())    / 4 : 0;
    const int nSnapCircles = att.snapData ? static_cast<int>(att.snapData->snapCirclesCxCyR.size()) / 3 : 0;
    const int nSnapText    = att.snapData ? static_cast<int>(att.snapData->snapTextPos.size())      / 2 : 0;
    att.rasterDpi = st.pdfAttachRasterDpi;
    PushUndoSnapshot(st, "PDF attach");
    st.drawing.pdfAttachments.push_back(std::move(att));
    char snapMsg[128];
    std::snprintf(snapMsg, sizeof(snapMsg),
                  "PDFATTACH — placed.  Snap: %d lines, %d circles, %d text.",
                  nSnapLines, nSnapCircles, nSnapText);
    log.push_back(snapMsg);
  } else {
    log.push_back("PDFATTACH — failed to rasterize page.");
  }

  stepengine::EndSession(st);
}

void CancelPdfAttachCommand(AppCommandState& st, std::vector<std::string>& log) {
  log.push_back("PDFATTACH cancelled.");
  // If a background build is running, detach it so Cancel returns immediately.
  // The AsyncBuild owns the thread; move it out to a short-lived cleanup thread
  // that waits for the render to finish before dropping the struct.
  if (st.pdfAttachAsync) {
    auto ab = std::move(st.pdfAttachAsync); // st.pdfAttachAsync is now null
    std::thread([moved = std::move(ab)]() mutable {
      if (moved && moved->thread.joinable())
        moved->thread.join();
    }).detach();
  }
  ResetAllCadDraftTools(st);
  stepengine::EndSession(st);
}

void VectorizePdfAttachmentLines(AppCommandState& st, int pdfIndex, std::vector<std::string>& log) {
  if (pdfIndex < 0 || pdfIndex >= static_cast<int>(st.drawing.pdfAttachments.size()))
    return;
  const PdfAttachment& att = st.drawing.pdfAttachments[static_cast<size_t>(pdfIndex)];
  if (!att.snapData || att.snapData->snapLinesFlat.empty()) {
    log.push_back("Vectorize — no line snap geometry in this PDF underlay.");
    return;
  }
  const auto& snap = att.snapData->snapLinesFlat;
  PushUndoSnapshot(st, "Vectorize PDF");
  int n = 0;
  for (size_t i = 0; i + 3 < snap.size(); i += 4) {
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    PdfPageToWorld(att, snap[i], snap[i + 1], &x1, &y1);  // mirrored with the underlay
    PdfPageToWorld(att, snap[i + 2], snap[i + 3], &x2, &y2);
    // Z = 0 is correct here regardless of the UCS: a PDF underlay is a flat raster/vector
    // sheet with no elevation of its own.
    st.drawing.pushLine(CadLineRecord{x1, y1, 0.0, x2, y2, 0.0});
    ++n;
  }
  EnsureAttrCounts(st);
  // Tag newly-added lines with this underlay's layer.
  if (!att.layer.empty()) {
    const size_t total = st.drawing.lineCount();
    const size_t firstNew = total - static_cast<size_t>(n);
    for (size_t k = firstNew; k < total && k < st.drawing.userLineAttrs.size(); ++k)
      st.drawing.userLineAttrs[k].layer = att.layer;
  }
  BumpCadGpuCache(st);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "Vectorize — added %d line segment%s from PDF underlay.",
                n, n == 1 ? "" : "s");
  log.push_back(buf);
}
