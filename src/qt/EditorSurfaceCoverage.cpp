// Dockable Surface Coverage Map panel (issue #1870).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Terrain/surfacecoverage.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace {

QString CovUtf8(const std::string& s) {
  return QString::fromUtf8(s.c_str());
}

QString CovLinearSuffix(int insUnits) {
  switch (insUnits) {
    case 0:
    case 2:
    case 21: return QStringLiteral(" ft");
    case 1: return QStringLiteral(" in");
    case 3: return QStringLiteral(" mi");
    case 4: return QStringLiteral(" mm");
    case 5: return QStringLiteral(" cm");
    case 6: return QStringLiteral(" m");
    case 7: return QStringLiteral(" km");
    default: return QStringLiteral(" u");
  }
}

QString CovAreaSuffix(int insUnits) {
  switch (insUnits) {
    case 0:
    case 2:
    case 21: return QStringLiteral(" sq ft");
    case 1: return QStringLiteral(" sq in");
    case 3: return QStringLiteral(" sq mi");
    case 4: return QStringLiteral(" sq mm");
    case 5: return QStringLiteral(" sq cm");
    case 6: return QStringLiteral(" sq m");
    case 7: return QStringLiteral(" sq km");
    default: return QStringLiteral(" sq u");
  }
}

QString CovFormatScalar(double val, int defaultDecimals) {
  if (!std::isfinite(val)) return QStringLiteral("inf");
  const double a = std::fabs(val);
  if (a == 0.0) return QString::number(0.0, 'f', defaultDecimals);
  if (a < 1.0) return QString::number(val, 'g', 4);
  if (a < 10.0 && defaultDecimals < 2) return QString::number(val, 'f', 2);
  if (a < 100.0 && defaultDecimals < 1) return QString::number(val, 'f', 1);
  return QString::number(val, 'f', defaultDecimals);
}

QString CovFormatMetric(SurfaceCoverageMetric metric, double val, int insUnits) {
  switch (metric) {
    case SurfaceCoverageMetric::MaxEdgeLength:
    case SurfaceCoverageMetric::Circumradius:
      return CovFormatScalar(val, 1) + CovLinearSuffix(insUnits);
    case SurfaceCoverageMetric::TriangleArea:
      return CovFormatScalar(val, 0) + CovAreaSuffix(insUnits);
    case SurfaceCoverageMetric::AspectRatio:
      if (!std::isfinite(val)) return QStringLiteral("inf:1");
      return CovFormatScalar(val, (std::fabs(val) >= 100.0) ? 0 : 2) + QStringLiteral(":1");
  }
  return CovFormatScalar(val, 1);
}

QString CovFormatArea(double area, int insUnits) {
  return CovFormatScalar(area, 0) + CovAreaSuffix(insUnits);
}

QWidget* MakeColorSwatch(const QColor& color, QWidget* parent) {
  auto* box = new QFrame(parent);
  box->setFixedSize(12, 12);
  box->setStyleSheet(QStringLiteral("background:%1; border:1px solid rgba(255,255,255,90); border-radius:2px;")
                         .arg(color.name()));
  return box;
}

class SurfaceCoverageBar final : public QWidget {
public:
  explicit SurfaceCoverageBar(QWidget* parent = nullptr) : QWidget(parent) {
    setObjectName("surfaceCoverageBar");
    setFixedHeight(14);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void SetPercentages(double goodPct, double marginalPct, double poorPct, bool hasData) {
    m_Good = std::clamp(goodPct, 0.0, 100.0);
    m_Marginal = std::clamp(marginalPct, 0.0, 100.0);
    m_Poor = std::clamp(poorPct, 0.0, 100.0);
    m_HasData = hasData;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    p.setPen(QPen(dark ? QColor("#334155") : QColor("#cbd5e1"), 1.0));
    p.setBrush(dark ? QColor("#1e293b") : QColor("#e2e8f0"));
    p.drawRoundedRect(r, 4.0, 4.0);
    if (!m_HasData) return;

    const double total = m_Good + m_Marginal + m_Poor;
    if (total <= 1e-6) return;
    const double innerW = std::max(0.0, r.width() - 2.0);
    const double wGood = innerW * (m_Good / total);
    const double wMarg = innerW * (m_Marginal / total);
    const double wPoor = std::max(0.0, innerW - wGood - wMarg);

    p.setPen(Qt::NoPen);
    double x = r.left() + 1.0;
    const double y = r.top() + 1.0;
    const double h = r.height() - 2.0;
    if (wGood > 0.5) {
      p.setBrush(QColor("#22c55e"));
      p.drawRect(QRectF(x, y, wGood, h));
      x += wGood;
    }
    if (wMarg > 0.5) {
      p.setBrush(QColor("#f59e0b"));
      p.drawRect(QRectF(x, y, wMarg, h));
      x += wMarg;
    }
    if (wPoor > 0.5) {
      p.setBrush(QColor("#ef4444"));
      p.drawRect(QRectF(x, y, wPoor, h));
    }
  }

private:
  double m_Good = 0.0;
  double m_Marginal = 0.0;
  double m_Poor = 0.0;
  bool m_HasData = false;
};

struct SurfaceCoverageDockController final : public QObject {
  AppCommandState& state;
  std::vector<std::string>& log;
  EditorViewport* viewport = nullptr;
  QDockWidget* dock = nullptr;
  std::function<void()> onRefreshWindow;

  QComboBox* surfaceCombo = nullptr;
  QCheckBox* activeCheck = nullptr;
  QComboBox* metricCombo = nullptr;
  QDoubleSpinBox* goodSpin = nullptr;
  QDoubleSpinBox* poorSpin = nullptr;
  QCheckBox* excludeHullCheck = nullptr;
  QCheckBox* shadeGoodCheck = nullptr;
  SurfaceCoverageBar* bar = nullptr;

  QLabel* poorRangeLbl = nullptr;
  QLabel* poorStatsLbl = nullptr;
  QLabel* margRangeLbl = nullptr;
  QLabel* margStatsLbl = nullptr;
  QLabel* goodRangeLbl = nullptr;
  QLabel* goodStatsLbl = nullptr;
  QLabel* hullStatsLbl = nullptr;
  QLabel* summaryLbl = nullptr;
  QPushButton* legendBtn = nullptr;
  QPushButton* exportBtn = nullptr;

  SurfaceCoverageSettings settings;
  std::uint64_t selectedSurfaceId = 0;
  std::int64_t lastGpuRevision = -1;
  std::uint32_t lastDrawingUid = 0;
  int lastInsUnits = -1;
  std::uint64_t lastCoverageRevision = 0;

  SurfaceCoverageDockController(AppCommandState& st, std::vector<std::string>& lg,
                                EditorViewport* vp, QDockWidget* d, std::function<void()> refreshFn)
      : QObject(d), state(st), log(lg), viewport(vp), dock(d), onRefreshWindow(std::move(refreshFn)) {
    settings = DefaultSurfaceCoverageSettingsForDrawing(st, SurfaceCoverageMetric::MaxEdgeLength);
  }

  std::uint32_t ActiveDrawingUid() const {
    if (state.activeDrawingIdx >= 0 &&
        static_cast<std::size_t>(state.activeDrawingIdx) < state.drawingTabs.size()) {
      return state.drawingTabs[static_cast<std::size_t>(state.activeDrawingIdx)].uid;
    }
    return 0;
  }

  int FindSurfaceIndexForSelectedId() const {
    if (selectedSurfaceId == 0) return -1;
    for (std::size_t i = 0; i < state.drawing.cadSurfaces.size() && i < state.drawing.cadSurfaceAttrs.size(); ++i) {
      if (state.drawing.cadSurfaceAttrs[i].id == selectedSurfaceId) return static_cast<int>(i);
    }
    return -1;
  }

  void ConfigureThresholdSpinboxes(bool resetToDefaults) {
    const int insUnits = state.drawing.drawingInsUnits;
    const SurfaceCoverageSettings def = DefaultSurfaceCoverageSettingsForDrawing(state, settings.metric);
    if (resetToDefaults) {
      settings.goodThreshold = def.goodThreshold;
      settings.poorThreshold = def.poorThreshold;
    }

    auto chooseDecimals = [](SurfaceCoverageMetric metric, double refMin) {
      if (refMin > 0.0 && refMin < 1e-4) return 7;
      if (refMin > 0.0 && refMin < 1e-2) return 5;
      if (refMin > 0.0 && refMin < 1.0) return 4;
      if (refMin > 0.0 && refMin < 10.0) return 2;
      if (metric == SurfaceCoverageMetric::TriangleArea) return 0;
      if (metric == SurfaceCoverageMetric::AspectRatio) return 2;
      return 1;
    };

    double refMin = std::numeric_limits<double>::infinity();
    for (double v : {def.goodThreshold, def.poorThreshold, settings.goodThreshold, settings.poorThreshold}) {
      if (std::isfinite(v) && v > 0.0) refMin = std::min(refMin, v);
    }
    if (!std::isfinite(refMin)) refMin = 1.0;

    const int decimals = chooseDecimals(settings.metric, refMin);
    const double minVal = (settings.metric == SurfaceCoverageMetric::AspectRatio) ? 1.0 : 0.0;
    const double maxTarget = std::max({def.poorThreshold * 1000.0,
                                       std::isfinite(settings.goodThreshold) ? settings.goodThreshold * 10.0 : 0.0,
                                       std::isfinite(settings.poorThreshold) ? settings.poorThreshold * 10.0 : 0.0,
                                       1e12});
    const double stepGood = (settings.metric == SurfaceCoverageMetric::AspectRatio)
                                ? 0.5
                                : std::max(std::pow(10.0, -decimals), def.goodThreshold * 0.1);
    const double stepPoor = (settings.metric == SurfaceCoverageMetric::AspectRatio)
                                ? 0.5
                                : std::max(std::pow(10.0, -decimals), def.poorThreshold * 0.1);

    const QString suffix = (settings.metric == SurfaceCoverageMetric::TriangleArea)
                               ? CovAreaSuffix(insUnits)
                               : (settings.metric == SurfaceCoverageMetric::AspectRatio)
                                     ? QStringLiteral(":1")
                                     : CovLinearSuffix(insUnits);

    const QSignalBlocker b1(goodSpin);
    const QSignalBlocker b2(poorSpin);
    goodSpin->setDecimals(decimals);
    poorSpin->setDecimals(decimals);
    goodSpin->setRange(minVal, maxTarget);
    poorSpin->setRange(minVal, maxTarget);
    goodSpin->setSingleStep(stepGood);
    poorSpin->setSingleStep(stepPoor);
    goodSpin->setSuffix(suffix);
    poorSpin->setSuffix(suffix);
    goodSpin->setValue(settings.goodThreshold);
    poorSpin->setValue(settings.poorThreshold);
  }

  void PopulateSurfaceList() {
    EnsureEntityIds(state);
    const QSignalBlocker blk(surfaceCombo);
    surfaceCombo->clear();

    // Auto-pick a currently selected surface if none chosen yet.
    if (selectedSurfaceId == 0) {
      for (const SelectedEntity& sel : state.selection) {
        if (sel.type == SelectedEntity::Type::Surface && sel.index >= 0 &&
            static_cast<std::size_t>(sel.index) < state.drawing.cadSurfaceAttrs.size()) {
          selectedSurfaceId = state.drawing.cadSurfaceAttrs[static_cast<std::size_t>(sel.index)].id;
          break;
        }
      }
    }

    int targetRow = -1;
    for (std::size_t i = 0; i < state.drawing.cadSurfaces.size(); ++i) {
      const std::uint64_t sid =
          (i < state.drawing.cadSurfaceAttrs.size()) ? state.drawing.cadSurfaceAttrs[i].id : 0;
      if (sid == 0) continue;
      const auto& s = state.drawing.cadSurfaces[i];
      const int tris = s.tin ? static_cast<int>(s.tin->indices.size() / 3u) : 0;
      surfaceCombo->addItem(QStringLiteral("%1 (%2 tris)").arg(CovUtf8(s.name)).arg(tris),
                            QVariant::fromValue<qulonglong>(sid));
      if (sid == selectedSurfaceId) targetRow = surfaceCombo->count() - 1;
    }
    if (surfaceCombo->count() == 0) {
      selectedSurfaceId = 0;
      surfaceCombo->addItem(QStringLiteral("(No surfaces in drawing)"), QVariant::fromValue<qulonglong>(0));
    } else if (targetRow >= 0) {
      surfaceCombo->setCurrentIndex(targetRow);
    } else {
      surfaceCombo->setCurrentIndex(0);
      selectedSurfaceId = surfaceCombo->currentData().toULongLong();
    }
  }

  void ApplyAndRefreshReport() {
    lastGpuRevision = state.cadGpuRevision;
    lastDrawingUid = ActiveDrawingUid();
    lastInsUnits = state.drawing.drawingInsUnits;

    settings.metric = static_cast<SurfaceCoverageMetric>(metricCombo->currentData().toInt());
    settings.goodThreshold = goodSpin->value();
    settings.poorThreshold = std::max(settings.goodThreshold, poorSpin->value());
    if (poorSpin->value() < settings.goodThreshold) {
      const QSignalBlocker blk(poorSpin);
      poorSpin->setValue(settings.poorThreshold);
    }
    settings.excludeOuterHull = excludeHullCheck->isChecked();
    settings.shadeGoodTriangles = shadeGoodCheck->isChecked();

    const int si = FindSurfaceIndexForSelectedId();
    const bool showOverlay = dock && dock->isVisible() && activeCheck->isChecked() && si >= 0;
    if (showOverlay) {
      SetSurfaceCoverageOverlay(state, static_cast<std::size_t>(si), settings, true);
    } else {
      ClearSurfaceCoverageOverlay(state);
    }
    lastCoverageRevision = state.surfaceCoverage.revision;

    const int insUnits = state.drawing.drawingInsUnits;
    const QString goodStr = CovFormatMetric(settings.metric, settings.goodThreshold, insUnits);
    const QString poorStr = CovFormatMetric(settings.metric, settings.poorThreshold, insUnits);
    poorRangeLbl->setText(QStringLiteral("Poor  (> %1)").arg(poorStr));
    margRangeLbl->setText(QStringLiteral("Marginal  (%1 – %2)").arg(goodStr, poorStr));
    goodRangeLbl->setText(QStringLiteral("Good  (\u2264 %1)").arg(goodStr));

    SurfaceCoverageReport rep;
    const bool hasTin = (si >= 0) && AnalyzeSurfaceCoverage(state, static_cast<std::size_t>(si), settings, &rep) &&
                        rep.totalTriangles > 0;
    if (!hasTin) {
      bar->SetPercentages(0, 0, 0, false);
      poorStatsLbl->setText(QStringLiteral("—"));
      margStatsLbl->setText(QStringLiteral("—"));
      goodStatsLbl->setText(QStringLiteral("—"));
      hullStatsLbl->setText(QStringLiteral("—"));
      summaryLbl->setText(QStringLiteral("Build or select a TIN surface to evaluate shot coverage."));
      legendBtn->setEnabled(false);
      exportBtn->setEnabled(false);
    } else {
      bar->SetPercentages(rep.goodAreaPercent, rep.marginalAreaPercent, rep.poorAreaPercent,
                          rep.evaluatedArea > 1e-12);
      poorStatsLbl->setText(QStringLiteral("%1 tris  \u00B7  %2 (%3%)")
                                .arg(rep.poorTriangles)
                                .arg(CovFormatArea(rep.poorArea, insUnits))
                                .arg(QString::number(rep.poorAreaPercent, 'f', 1)));
      margStatsLbl->setText(QStringLiteral("%1 tris  \u00B7  %2 (%3%)")
                                .arg(rep.marginalTriangles)
                                .arg(CovFormatArea(rep.marginalArea, insUnits))
                                .arg(QString::number(rep.marginalAreaPercent, 'f', 1)));
      goodStatsLbl->setText(QStringLiteral("%1 tris  \u00B7  %2 (%3%)")
                                .arg(rep.goodTriangles)
                                .arg(CovFormatArea(rep.goodArea, insUnits))
                                .arg(QString::number(rep.goodAreaPercent, 'f', 1)));
      hullStatsLbl->setText(settings.excludeOuterHull
                                ? QStringLiteral("%1 boundary tris excluded").arg(rep.excludedHullTriangles)
                                : QStringLiteral("Included in evaluation"));
      summaryLbl->setText(
          QStringLiteral("Evaluated: <b>%1</b> tris (%2)  \u00B7  Worst: <b>%3</b>  \u00B7  Poor areas: <b>%4</b>")
              .arg(rep.evaluatedTriangles)
              .arg(CovFormatArea(rep.evaluatedArea, insUnits))
              .arg(CovFormatMetric(settings.metric, rep.worstValue, insUnits))
              .arg(rep.poorRegionCount));
      legendBtn->setEnabled(true);
      exportBtn->setEnabled(rep.poorTriangles > 0);
    }

    if (viewport) viewport->update();
  }

  void PullExternalCoverageState() {
    const auto& ov = state.surfaceCoverage;
    const QSignalBlocker bActive(activeCheck);
    activeCheck->setChecked(ov.active);
    if (ov.active && ov.surfaceId != 0) {
      selectedSurfaceId = ov.surfaceId;
      settings = ov.settings;
      const QSignalBlocker bMetric(metricCombo);
      const int mIdx = metricCombo->findData(static_cast<int>(settings.metric));
      if (mIdx >= 0) metricCombo->setCurrentIndex(mIdx);
      ConfigureThresholdSpinboxes(/*resetToDefaults=*/false);
      const QSignalBlocker bHull(excludeHullCheck);
      excludeHullCheck->setChecked(settings.excludeOuterHull);
      const QSignalBlocker bGood(shadeGoodCheck);
      shadeGoodCheck->setChecked(settings.shadeGoodTriangles);
    }
    lastCoverageRevision = ov.revision;
  }

  void SyncDrawingAndUnitsBeforeApply() {
    const std::uint32_t curUid = ActiveDrawingUid();
    const int curUnits = state.drawing.drawingInsUnits;
    const bool drawingChanged = (lastDrawingUid != curUid);
    const bool unitsChanged = (lastInsUnits != curUnits);
    const bool cliChanged = (lastCoverageRevision != state.surfaceCoverage.revision);
    const bool activeMatchesDrawing =
        state.surfaceCoverage.active &&
        (state.surfaceCoverage.drawingUid == 0u || curUid == 0u || state.surfaceCoverage.drawingUid == curUid);

    if (drawingChanged || unitsChanged) {
      if (drawingChanged) selectedSurfaceId = 0;
      if (activeMatchesDrawing) {
        PullExternalCoverageState();
      } else {
        ConfigureThresholdSpinboxes(/*resetToDefaults=*/true);
      }
      lastDrawingUid = curUid;
      lastInsUnits = curUnits;
    } else if (cliChanged) {
      PullExternalCoverageState();
    }
  }

  void HandleSync() {
    if (!dock || !dock->isVisible()) return;
    const bool drawingChanged = (lastDrawingUid != ActiveDrawingUid());
    const bool unitsChanged = (lastInsUnits != state.drawing.drawingInsUnits);
    const bool cliChanged = (lastCoverageRevision != state.surfaceCoverage.revision);
    if (drawingChanged || unitsChanged || cliChanged || lastGpuRevision != state.cadGpuRevision) {
      SyncDrawingAndUnitsBeforeApply();
      PopulateSurfaceList();
      ApplyAndRefreshReport();
    }
  }
};

}  // namespace

void EditorWindow::ShowSurfaceCoverageDock() {
  auto* dock = findChild<QDockWidget*>("surfaceCoverageDock");
  if (dock) {
    dock->show();
    dock->raise();
    if (auto* ctrl = static_cast<SurfaceCoverageDockController*>(
            dock->findChild<QObject*>("surfaceCoverageController"))) {
      ctrl->SyncDrawingAndUnitsBeforeApply();
      ctrl->PopulateSurfaceList();
      ctrl->ApplyAndRefreshReport();
    }
    return;
  }

  dock = new QDockWidget(QStringLiteral("Surface Coverage Map"), this);
  dock->setObjectName("surfaceCoverageDock");
  dock->setAllowedAreas(Qt::RightDockWidgetArea | Qt::LeftDockWidgetArea);

  auto* ctrl = new SurfaceCoverageDockController(m_State, m_Log, m_Viewport, dock, [this] { Refresh(); });
  ctrl->setObjectName("surfaceCoverageController");

  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  auto* scroll = new QScrollArea(dock);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);

  auto* panel = new QWidget(scroll);
  panel->setObjectName("surfaceCoveragePanel");
  panel->setStyleSheet(QtApplyTheme(QStringLiteral(R"(
    QWidget#surfaceCoveragePanel { background:@n2/2@; color:@n18@; }
    QFrame[scCard="true"] {
      background:@n3/1@; border:1px solid @n6/4@; border-radius:8px;
    }
    QLabel[scTitle="true"] { color:@n19@; font-size:12px; font-weight:600; }
    QLabel[scMuted="true"] { color:@n12@; font-size:11px; }
    QPushButton[scPrimary="true"] {
      background:#dc2626; border:1px solid #f87171; border-radius:5px;
      padding:6px 12px; color:#ffffff; font-weight:600;
    }
    QPushButton[scPrimary="true"]:hover { background:#b91c1c; }
    QPushButton[scPrimary="true"]:disabled { background:@n4/2@; border-color:@n6/4@; color:@n10@; }
    QPushButton[scSecondary="true"] {
      background:@n4/2@; border:1px solid @n6/4@; border-radius:5px;
      padding:6px 12px; color:@n19@; font-weight:600;
    }
    QPushButton[scSecondary="true"]:hover { background:@n5/3@; }
    QPushButton[scSecondary="true"]:disabled { color:@n10@; }
  )"), dark));

  auto* root = new QVBoxLayout(panel);
  root->setContentsMargins(10, 10, 10, 10);
  root->setSpacing(10);

  // Card 1: Surface & Metric settings
  auto* cfgCard = new QFrame(panel);
  cfgCard->setProperty("scCard", true);
  auto* cfgLay = new QFormLayout(cfgCard);
  cfgLay->setContentsMargins(10, 10, 10, 10);
  cfgLay->setSpacing(7);

  ctrl->surfaceCombo = new QComboBox(cfgCard);
  ctrl->surfaceCombo->setObjectName("surfaceCoverageSurface");
  ctrl->activeCheck = new QCheckBox(QStringLiteral("Show live coverage shading"), cfgCard);
  ctrl->activeCheck->setObjectName("surfaceCoverageActive");
  ctrl->activeCheck->setChecked(true);

  ctrl->metricCombo = new QComboBox(cfgCard);
  ctrl->metricCombo->setObjectName("surfaceCoverageMetric");
  ctrl->metricCombo->addItem(QStringLiteral("Max Edge Length"), static_cast<int>(SurfaceCoverageMetric::MaxEdgeLength));
  ctrl->metricCombo->addItem(QStringLiteral("Distance to Shot (Circumradius)"), static_cast<int>(SurfaceCoverageMetric::Circumradius));
  ctrl->metricCombo->addItem(QStringLiteral("Triangle Area"), static_cast<int>(SurfaceCoverageMetric::TriangleArea));
  ctrl->metricCombo->addItem(QStringLiteral("Aspect Ratio (Slivers)"), static_cast<int>(SurfaceCoverageMetric::AspectRatio));

  ctrl->goodSpin = new QDoubleSpinBox(cfgCard);
  ctrl->goodSpin->setObjectName("surfaceCoverageGoodSpin");
  ctrl->poorSpin = new QDoubleSpinBox(cfgCard);
  ctrl->poorSpin->setObjectName("surfaceCoveragePoorSpin");

  ctrl->excludeHullCheck = new QCheckBox(QStringLiteral("Exclude outer-hull boundary triangles"), cfgCard);
  ctrl->excludeHullCheck->setObjectName("surfaceCoverageExcludeHull");
  ctrl->excludeHullCheck->setChecked(true);

  ctrl->shadeGoodCheck = new QCheckBox(QStringLiteral("Shade Good triangles (green)"), cfgCard);
  ctrl->shadeGoodCheck->setObjectName("surfaceCoverageShadeGood");
  ctrl->shadeGoodCheck->setChecked(true);

  cfgLay->addRow(QStringLiteral("Surface:"), ctrl->surfaceCombo);
  cfgLay->addRow(QString(), ctrl->activeCheck);
  cfgLay->addRow(QStringLiteral("Metric:"), ctrl->metricCombo);
  cfgLay->addRow(QStringLiteral("Good \u2264"), ctrl->goodSpin);
  cfgLay->addRow(QStringLiteral("Poor >"), ctrl->poorSpin);
  cfgLay->addRow(QString(), ctrl->excludeHullCheck);
  cfgLay->addRow(QString(), ctrl->shadeGoodCheck);
  root->addWidget(cfgCard);

  // Card 2: Legend & Live Coverage Report
  auto* repCard = new QFrame(panel);
  repCard->setProperty("scCard", true);
  auto* repLay = new QVBoxLayout(repCard);
  repLay->setContentsMargins(10, 10, 10, 10);
  repLay->setSpacing(8);

  auto* repTitle = new QLabel(QStringLiteral("Coverage Legend & Report"), repCard);
  repTitle->setProperty("scTitle", true);
  repLay->addWidget(repTitle);

  ctrl->bar = new SurfaceCoverageBar(repCard);
  repLay->addWidget(ctrl->bar);

  auto* grid = new QGridLayout();
  grid->setHorizontalSpacing(8);
  grid->setVerticalSpacing(5);

  ctrl->poorRangeLbl = new QLabel(repCard);
  ctrl->poorStatsLbl = new QLabel(repCard);
  ctrl->poorStatsLbl->setObjectName("surfaceCoveragePoorStats");
  ctrl->poorStatsLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  ctrl->margRangeLbl = new QLabel(repCard);
  ctrl->margStatsLbl = new QLabel(repCard);
  ctrl->margStatsLbl->setObjectName("surfaceCoverageMarginalStats");
  ctrl->margStatsLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  ctrl->goodRangeLbl = new QLabel(repCard);
  ctrl->goodStatsLbl = new QLabel(repCard);
  ctrl->goodStatsLbl->setObjectName("surfaceCoverageGoodStats");
  ctrl->goodStatsLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  auto* hullLbl = new QLabel(QStringLiteral("Outer Hull"), repCard);
  hullLbl->setProperty("scMuted", true);
  ctrl->hullStatsLbl = new QLabel(repCard);
  ctrl->hullStatsLbl->setProperty("scMuted", true);
  ctrl->hullStatsLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

  grid->addWidget(MakeColorSwatch(QColor("#ef4444"), repCard), 0, 0);
  grid->addWidget(ctrl->poorRangeLbl, 0, 1);
  grid->addWidget(ctrl->poorStatsLbl, 0, 2);
  grid->addWidget(MakeColorSwatch(QColor("#f59e0b"), repCard), 1, 0);
  grid->addWidget(ctrl->margRangeLbl, 1, 1);
  grid->addWidget(ctrl->margStatsLbl, 1, 2);
  grid->addWidget(MakeColorSwatch(QColor("#22c55e"), repCard), 2, 0);
  grid->addWidget(ctrl->goodRangeLbl, 2, 1);
  grid->addWidget(ctrl->goodStatsLbl, 2, 2);
  grid->addWidget(MakeColorSwatch(QColor("#64748b"), repCard), 3, 0);
  grid->addWidget(hullLbl, 3, 1);
  grid->addWidget(ctrl->hullStatsLbl, 3, 2);
  grid->setColumnStretch(1, 1);
  repLay->addLayout(grid);

  ctrl->summaryLbl = new QLabel(repCard);
  ctrl->summaryLbl->setObjectName("surfaceCoverageSummary");
  ctrl->summaryLbl->setTextFormat(Qt::RichText);
  ctrl->summaryLbl->setWordWrap(true);
  ctrl->summaryLbl->setProperty("scMuted", true);
  repLay->addWidget(ctrl->summaryLbl);
  root->addWidget(repCard);

  // Action buttons
  ctrl->exportBtn = new QPushButton(QStringLiteral("Export Poor Boundaries (S-COVERAGE-GAP)"), panel);
  ctrl->exportBtn->setObjectName("surfaceCoverageExportBtn");
  ctrl->exportBtn->setProperty("scPrimary", true);
  ctrl->exportBtn->setToolTip(QStringLiteral("Merge contiguous poor triangles into closed polylines for the next field visit"));

  ctrl->legendBtn = new QPushButton(QStringLiteral("Place Legend Table in Drawing"), panel);
  ctrl->legendBtn->setObjectName("surfaceCoverageLegendBtn");
  ctrl->legendBtn->setProperty("scSecondary", true);

  root->addWidget(ctrl->exportBtn);
  root->addWidget(ctrl->legendBtn);
  root->addStretch(1);

  scroll->setWidget(panel);
  dock->setWidget(scroll);
  addDockWidget(Qt::RightDockWidgetArea, dock);
  if (m_ToolspaceDock && !m_ToolspaceDock->isFloating()) {
    tabifyDockWidget(m_ToolspaceDock, dock);
  }
  dock->setMinimumWidth(330);
  dock->show();
  dock->raise();
  resizeDocks({dock}, {360}, Qt::Horizontal);

  if (m_State.surfaceCoverage.active) {
    ctrl->PullExternalCoverageState();
  } else {
    ctrl->ConfigureThresholdSpinboxes(/*resetToDefaults=*/true);
  }
  ctrl->PopulateSurfaceList();

  QObject::connect(ctrl->surfaceCombo, qOverload<int>(&QComboBox::currentIndexChanged), ctrl, [ctrl](int) {
    ctrl->selectedSurfaceId = ctrl->surfaceCombo->currentData().toULongLong();
    ctrl->ApplyAndRefreshReport();
  });
  QObject::connect(ctrl->activeCheck, &QCheckBox::toggled, ctrl, [ctrl](bool) { ctrl->ApplyAndRefreshReport(); });
  QObject::connect(ctrl->metricCombo, qOverload<int>(&QComboBox::currentIndexChanged), ctrl, [ctrl](int) {
    ctrl->settings.metric = static_cast<SurfaceCoverageMetric>(ctrl->metricCombo->currentData().toInt());
    ctrl->ConfigureThresholdSpinboxes(/*resetToDefaults=*/true);
    ctrl->ApplyAndRefreshReport();
  });
  QObject::connect(ctrl->goodSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), ctrl, [ctrl](double) {
    ctrl->ApplyAndRefreshReport();
  });
  QObject::connect(ctrl->poorSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), ctrl, [ctrl](double) {
    ctrl->ApplyAndRefreshReport();
  });
  QObject::connect(ctrl->excludeHullCheck, &QCheckBox::toggled, ctrl, [ctrl](bool) { ctrl->ApplyAndRefreshReport(); });
  QObject::connect(ctrl->shadeGoodCheck, &QCheckBox::toggled, ctrl, [ctrl](bool) { ctrl->ApplyAndRefreshReport(); });

  QObject::connect(ctrl->legendBtn, &QPushButton::clicked, ctrl, [ctrl] {
    const int si = ctrl->FindSurfaceIndexForSelectedId();
    if (si >= 0 && PlaceSurfaceCoverageLegendTable(ctrl->state, static_cast<std::size_t>(si),
                                                   ctrl->settings, false, 0.0, 0.0, ctrl->log)) {
      if (ctrl->onRefreshWindow) ctrl->onRefreshWindow();
    }
  });
  QObject::connect(ctrl->exportBtn, &QPushButton::clicked, ctrl, [ctrl] {
    const int si = ctrl->FindSurfaceIndexForSelectedId();
    if (si >= 0 && ExportSurfaceCoveragePoorBoundaries(ctrl->state, static_cast<std::size_t>(si),
                                                       ctrl->settings, "S-COVERAGE-GAP", ctrl->log) > 0) {
      if (ctrl->onRefreshWindow) ctrl->onRefreshWindow();
    }
  });
  QObject::connect(dock, &QDockWidget::visibilityChanged, ctrl, [ctrl](bool visible) {
    if (visible) {
      ctrl->SyncDrawingAndUnitsBeforeApply();
      ctrl->PopulateSurfaceList();
      ctrl->ApplyAndRefreshReport();
    } else {
      ClearSurfaceCoverageOverlay(ctrl->state);
      ctrl->lastCoverageRevision = ctrl->state.surfaceCoverage.revision;
      if (ctrl->viewport) ctrl->viewport->update();
    }
  });

  ctrl->ApplyAndRefreshReport();
}

void EditorWindow::SyncSurfaceCoverageDock() {
  auto* dock = findChild<QDockWidget*>("surfaceCoverageDock");
  if (!dock) return;
  if (auto* ctrl = static_cast<SurfaceCoverageDockController*>(
          dock->findChild<QObject*>("surfaceCoverageController"))) {
    ctrl->HandleSync();
  }
}
