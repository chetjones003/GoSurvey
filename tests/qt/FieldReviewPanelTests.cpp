// Verifies the redesigned two-column Field Review dock layout and captures optional review screenshots.

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <GoSurvey/IO/SurveyCsv.hpp>

#include "CadCommands.hpp"
#include "CompactStyle.hpp"
#include "EditorWindow.hpp"
#include "QtAppearance.hpp"

namespace {

void PumpEvents(int rounds = 4) {
  for (int i = 0; i < rounds; ++i) QCoreApplication::processEvents();
}

bool SelectIssueBySubstring(QTreeWidget* tree, const QString& needle) {
  for (int g = 0; g < tree->topLevelItemCount(); ++g) {
    auto* grp = tree->topLevelItem(g);
    if (grp->isHidden()) continue;
    for (int c = 0; c < grp->childCount(); ++c) {
      auto* child = grp->child(c);
      if (!child->isHidden() && child->text(0).contains(needle, Qt::CaseInsensitive)) {
        tree->setCurrentItem(child);
        PumpEvents();
        return true;
      }
    }
  }
  return false;
}

void SaveShots(EditorWindow& window, QDockWidget* dock, const QString& dir, const QString& stem) {
  if (dir.isEmpty()) return;
  QDir().mkpath(dir);
  PumpEvents(6);
  window.grab().save(QDir(dir).filePath(stem + "-window.png"));
  dock->grab().save(QDir(dir).filePath(stem + "-panel.png"));
}

}  // namespace

TEST_CASE("Field Review dock uses a wider two-column layout without stacking", "[qt][fieldreview-layout]") {
  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir home;
  for (const char* folder : {"APPDATA", "LOCALAPPDATA"}) qputenv(folder, home.path().toLocal8Bit());

  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  QApplication* app = qobject_cast<QApplication*>(QCoreApplication::instance());
  std::unique_ptr<QApplication> ownedApp;
  if (!app) {
    ownedApp = std::make_unique<QApplication>(argc, argv);
    app = ownedApp.get();
  }
  ApplyQtAppearance(*app, /*light=*/false);

  EditorWindow window;
  window.resize(1440, 860);
  AppCommandState& st = window.State();
  std::snprintf(st.defaultDrawingTemplatePathUtf8, sizeof(st.defaultDrawingTemplatePathUtf8), "%s",
                GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(st.activeDrawingIdx > 0);

  const std::filesystem::path qaCsv =
      std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "samples" /
      "topo-site-field-review-test.csv";
  REQUIRE(std::filesystem::exists(qaCsv));

  std::vector<std::string> log;
  std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", qaCsv.u8string().c_str());
  st.surveyImportCsvLayoutIdx = 0;
  st.surveyImportCsvSkipFirstRow = false;
  REQUIRE(SurveyCsvImportFile(st, log, /*autoF2fOverride=*/true));

  window.show();
  PumpEvents(4);
  auto* propsDock = window.findChild<QDockWidget*>("propertiesDock");
  REQUIRE(propsDock != nullptr);
  CHECK(propsDock->isVisible());

  window.Submit("FIELDREVIEW");
  PumpEvents(8);

  // Properties auto-hides when Field Review opens so the wider dock leaves canvas room.
  CHECK_FALSE(propsDock->isVisible());

  auto* dock = window.findChild<QDockWidget*>("fieldReviewDock");
  REQUIRE(dock != nullptr);
  REQUIRE(dock->isVisible());
  CHECK(dock->width() >= 540);
  if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
    CHECK(dock->width() <= 620);
  }

  auto* splitter = dock->findChild<QSplitter*>("fieldReviewSplitter");
  REQUIRE(splitter != nullptr);
  CHECK(splitter->orientation() == Qt::Horizontal);

  auto* tree = dock->findChild<QTreeWidget*>("fieldReviewTree");
  auto* fixFrame = dock->findChild<QFrame*>("fieldReviewFixFrame");
  auto* detailTitle = dock->findChild<QLabel*>("fieldReviewDetailTitle");
  auto* detailReason = dock->findChild<QLabel*>("fieldReviewDetailReason");
  auto* resDetailLabel = dock->findChild<QLabel*>("fieldReviewResolutionDetail");
  auto* applyFixBtn = dock->findChild<QPushButton*>("fieldReviewApplyFix");
  auto* rawDataBtn = dock->findChild<QPushButton*>("fieldReviewRawData");
  auto* applyResBtn = dock->findChild<QPushButton*>("fieldReviewApplyResolution");
  auto* zoomBtn = dock->findChild<QPushButton*>("fieldReviewZoom");
  auto* dismissBtn = dock->findChild<QPushButton*>("fieldReviewDismiss");
  auto* threshToggle = dock->findChild<QPushButton*>("fieldReviewThresholdsToggle");
  auto* aliasesToggle = dock->findChild<QPushButton*>("fieldReviewAliasesToggle");
  auto* applyThreshBtn = dock->findChild<QPushButton*>("fieldReviewApplyThresholds");
  auto* resetThreshBtn = dock->findChild<QPushButton*>("fieldReviewResetThresholds");
  REQUIRE((tree && fixFrame && detailTitle && detailReason && resDetailLabel && applyFixBtn && rawDataBtn &&
           applyResBtn && zoomBtn && dismissBtn && threshToggle && aliasesToggle && applyThreshBtn &&
           resetThreshBtn));

  // Wrapped inspector labels preserve height-for-width so narrowing never clips multi-line text.
  CHECK(detailTitle->sizePolicy().hasHeightForWidth());
  CHECK(detailReason->sizePolicy().hasHeightForWidth());
  CHECK(resDetailLabel->sizePolicy().hasHeightForWidth());

  // Findings tree (left) and inspector card (right) sit side by side without overlapping.
  const QPoint treeTopLeft = tree->mapTo(dock, QPoint(0, 0));
  const QPoint fixTopLeft = fixFrame->mapTo(dock, QPoint(0, 0));
  CHECK(treeTopLeft.x() + tree->width() <= fixTopLeft.x());
  CHECK(tree->height() >= 400);
  CHECK(fixFrame->height() >= 400);

  // Bottom action buttons stay inside the visible dock bounds without scrolling.
  const QRect dockRect = dock->rect();
  const QRect applyRect(applyFixBtn->mapTo(dock, QPoint(0, 0)), applyFixBtn->size());
  CHECK(dockRect.contains(applyRect));

  const char* shotDirEnv = std::getenv("GOSURVEY_FIELD_REVIEW_SHOT_DIR");
  const QString shotDir = shotDirEnv ? QString::fromUtf8(shotDirEnv) : QString();

  // 1. Unknown code selected (with candidate suggestions + Remember + Fix all)
  REQUIRE(SelectIssueBySubstring(tree, "1025"));
  CHECK(applyFixBtn->property("primaryAction").toBool());
  CHECK_FALSE(applyResBtn->isVisible());
  SaveShots(window, dock, shotDir, "01-unknown-code");

  // 2. Crossing breaklines selected (with one-click Suggested fixes; only Apply Suggested Fix is primary)
  REQUIRE(SelectIssueBySubstring(tree, "DITCH1"));
  CHECK(applyResBtn->isVisible());
  CHECK(applyResBtn->property("primaryAction").toBool());
  CHECK_FALSE(applyFixBtn->property("primaryAction").toBool());
  SaveShots(window, dock, shotDir, "02-suggested-fixes");

  // 3. Thresholds two-column drawer open: Apply and Reset defaults stay fully visible.
  threshToggle->setChecked(true);
  PumpEvents(6);
  CHECK(applyThreshBtn->isVisible());
  CHECK(resetThreshBtn->isVisible());
  const QRect applyThreshRect(applyThreshBtn->mapTo(dock, QPoint(0, 0)), applyThreshBtn->size());
  const QRect resetThreshRect(resetThreshBtn->mapTo(dock, QPoint(0, 0)), resetThreshBtn->size());
  CHECK(dockRect.contains(applyThreshRect));
  CHECK(dockRect.contains(resetThreshRect));
  SaveShots(window, dock, shotDir, "03-thresholds");

  // 4. Fixes drawer open (with a sample remembered alias, mutually closes Thresholds).
  st.drawing.fieldToFinish.library.SetAlias("EPP", "EP");
  auto* rescanBtn = dock->findChild<QPushButton*>("fieldReviewRescan");
  REQUIRE(rescanBtn != nullptr);
  rescanBtn->click();
  PumpEvents(4);
  aliasesToggle->setChecked(true);
  PumpEvents(6);
  CHECK_FALSE(threshToggle->isChecked());
  SaveShots(window, dock, shotDir, "04-fixes");

  // 5. Minimum inspector width with Raw Data visible: all footer buttons fit without clipping.
  aliasesToggle->setChecked(false);
  st.drawing.fieldToFinish.rawObservations.shots.emplace_back();
  REQUIRE(SelectIssueBySubstring(tree, "DITCH1"));
  PumpEvents(4);
  CHECK(rawDataBtn->isVisible());
  splitter->setSizes({400, 1});
  PumpEvents(6);
  const QRect frameRect = fixFrame->rect();
  for (QPushButton* btn : {applyFixBtn, rawDataBtn, zoomBtn, dismissBtn}) {
    const QRect r(btn->mapTo(fixFrame, QPoint(0, 0)), btn->size());
    CHECK(frameRect.contains(r));
    CHECK(btn->width() >= btn->minimumSizeHint().width());
  }
}
