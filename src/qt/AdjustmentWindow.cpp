#include "AdjustmentWindow.hpp"
#include "EditorWindow.hpp"
#include "TraverseActions.hpp"
#include "QtText.hpp"
#include "ProjectFiles.hpp"
#include "QtTheme.hpp"
#include "GoSurvey/Survey/TraverseReport.hpp"
#include "GoSurvey/Qt/FullPrecisionSpinBox.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/Units.hpp>
#include <QAction>
#include <QColor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGridLayout>
#include <QMenu>
#include <QMimeData>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QLabel>
#include <QApplication>
#include <QVBoxLayout>
#include <QGroupBox>
#include <set>
#include <QSaveFile>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QTimer>
#include <QCloseEvent>
#include <QStatusBar>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QTextBlock>
#include <QTextCursor>
#include <QRegularExpression>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace {
/// The weights the Settings boxes hold, in the boxes' order.
constexpr double LsaWeights::* kWeightMembers[] = {
    &LsaWeights::sigmaDistConstFt, &LsaWeights::sigmaDistPpm, &LsaWeights::sigmaAngleSec,
    &LsaWeights::sigmaAzimuthSec, &LsaWeights::sigmaZenithSec, &LsaWeights::sigmaVertConstFt,
    &LsaWeights::sigmaVertPpm, &LsaWeights::sigmaLevelFt, &LsaWeights::centeringInstrumentFt,
    &LsaWeights::centeringTargetFt, &LsaWeights::centeringVerticalFt};

constexpr int kObsRoleLeg = 0;
constexpr int kObsRoleBacksight = 1;
constexpr int kObsRoleSideShot = 2;

class ConciseDoubleSpinBox : public QDoubleSpinBox {
 public:
  using QDoubleSpinBox::QDoubleSpinBox;
 protected:
  // Every digit the value has: the box reads its own text back when Enter is pressed (issue #1908).
  QString textFromValue(double value) const override { return locale().toString(value, 'f', QLocale::FloatingPointShortest); }
};

class ConvergenceSpinBox final : public ConciseDoubleSpinBox {
 public:
  using ConciseDoubleSpinBox::ConciseDoubleSpinBox;
 protected:
  QString textFromValue(double value) const override {
    if (value > 0.0 && value < 1.e-6) return locale().toString(value, 'g', QLocale::FloatingPointShortest);
    return ConciseDoubleSpinBox::textFromValue(value);
  }
};

constexpr double kTypicalRefractionLimit = 2.0;  // 0.7.4 warns outside -2..+2.

// The traverse is in the drawing's unit; 0 when the drawing's unit has no fixed length here.
double MetersPerTraverseUnit(const AppCommandState& state) {
  return GoSurvey::Core::MetersPerInsUnit(state.drawing.drawingInsUnits,
      state.drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey);
}

void SetAdjustmentMessage(QPlainTextEdit* output, const QString& message) {
  output->setLineWrapMode(QPlainTextEdit::NoWrap);
  output->setPlainText(message);
}
}

AdjustmentWindow::AdjustmentWindow(AppCommandState& state, std::vector<std::string>& log, QWidget* parent)
    : QMainWindow(parent, Qt::Window), m_State(state), m_Log(log),
      m_Data(state.traverseData), m_Weights(state.traverseLsaWeights) {
  m_State.measureAnnotationText = MeasureQtText;
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle("GoSurvey | LSA Editor[*]");
  resize(1500, 880);
  setAcceptDrops(true);
  BuildToolbar();
  auto* splitter = new QSplitter(this);
  // Keep the Session/Settings context beside a full-width Commands/Results workspace.
  auto* contextTabs = new QTabWidget(splitter);
  contextTabs->setObjectName("adjustmentContextTabs");
  contextTabs->setDocumentMode(true);
  contextTabs->tabBar()->setDrawBase(false);
  contextTabs->tabBar()->setCursor(Qt::PointingHandCursor);
  m_ContextTabs = contextTabs;
  contextTabs->setMinimumWidth(220);
  auto* left = BuildSessionPanel(contextTabs);
  auto* workspaceTabs = new QTabWidget(splitter);
  workspaceTabs->setObjectName("adjustmentWorkspace");
  workspaceTabs->setDocumentMode(true);
  workspaceTabs->tabBar()->setDrawBase(false);
  workspaceTabs->tabBar()->setCursor(Qt::PointingHandCursor);
  m_WorkspaceTabs = workspaceTabs;
  m_CommandsPage = new AdjustmentCommandsPage(m_PreviewData, workspaceTabs);
  m_Editor = m_CommandsPage->Editor();
  m_Editor->setObjectName("adjustmentCommands");
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(state.traverseData, state.traverseLsaWeights).c_str()));
  m_SourceText = m_SavedText = m_Editor->toPlainText();
  m_Editor->setAcceptDrops(false);  // a dropped file is opened, not typed in as its address
  m_RawObsPage = BuildObservationsPage(workspaceTabs);
  workspaceTabs->addTab(m_RawObsPage, "Observations");
  m_StationsPage = new QWidget(workspaceTabs);
  m_StationsPage->setObjectName("adjustmentStationsPage");
  auto* stLayout = new QVBoxLayout(m_StationsPage);
  stLayout->setContentsMargins(4, 2, 4, 4);
  stLayout->setSpacing(6);
  auto* stBar = new QHBoxLayout();
  stBar->setSpacing(10);
  stBar->setContentsMargins(2, 2, 2, 2);
  m_LoopCheck = new QCheckBox("Closed loop", m_StationsPage);
  m_LoopCheck->setObjectName("adjustmentLoopCheck");
  m_LoopCheck->setToolTip("Mark traverse as closing back onto the starting station");
  stBar->addWidget(m_LoopCheck);
  m_EndControlCheck = new QCheckBox("Tie end point", m_StationsPage);
  m_EndControlCheck->setObjectName("adjustmentEndControlCheck");
  m_EndControlCheck->setToolTip("Hold known coordinates on the final station (ENDPOINT) — edit its E, N, Z directly in the table below");
  stBar->addWidget(m_EndControlCheck);
  stBar->addWidget(new QLabel("Ref bearing:", m_StationsPage));
  m_StartBearingEdit = new QLineEdit(m_StationsPage);
  m_StartBearingEdit->setObjectName("adjustmentStartBearingEdit");
  m_StartBearingEdit->setPlaceholderText("DMS or decimal \u00B0 (blank = none)");
  m_StartBearingEdit->setMaximumWidth(180);
  stBar->addWidget(m_StartBearingEdit);
  stBar->addStretch(1);
  auto* stHint = new QLabel("Edit start / end / control coordinates inline.", m_StationsPage);
  stHint->setStyleSheet("font-size: 11px; color: palette(mid);");
  stBar->addWidget(stHint);
  stLayout->addLayout(stBar);
  m_StationsTable = new QTableWidget(m_StationsPage);
  m_StationsTable->setObjectName("adjustmentStationsTable");
  m_StationsTable->setColumnCount(8);
  m_StationsTable->setAlternatingRowColors(true);
  m_StationsTable->setShowGrid(false);
  m_StationsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_StationsTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_StationsTable->verticalHeader()->setVisible(false);
  m_StationsTable->verticalHeader()->setDefaultSectionSize(26);
  m_StationsTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  m_StationsTable->horizontalHeader()->setStretchLastSection(true);
  stLayout->addWidget(m_StationsTable, 1);
  connect(m_LoopCheck, &QCheckBox::toggled, this, [this](bool on) {
    if (m_SyncingStations || IsBusy()) return;
    QString err;
    if (!ParseEditor(err)) return;
    m_Data.isClosedLoop = on;
    if (on) m_Data.hasEndCoordinates = false;
    CommitEdit(on ? QString("Closed the loop") : QString("Opened the loop"));
  });
  connect(m_EndControlCheck, &QCheckBox::toggled, this, [this](bool on) {
    if (m_SyncingStations || IsBusy()) return;
    QString err;
    if (!ParseEditor(err)) return;
    m_Data.hasEndCoordinates = on;
    if (on) {
      m_Data.isClosedLoop = false;
      if (!m_PreviewData.legs.empty() && m_PreviewData.legs.back().computed &&
          m_Data.endEasting == 0.0 && m_Data.endNorthing == 0.0 && m_Data.endElevation == 0.0) {
        m_Data.endEasting = m_PreviewData.legs.back().computedEasting;
        m_Data.endNorthing = m_PreviewData.legs.back().computedNorthing;
        m_Data.endElevation = m_PreviewData.legs.back().computedElevation;
      }
    }
    CommitEdit(on ? QString("Held the end point") : QString("Freed the end point"));
  });
  connect(m_StartBearingEdit, &QLineEdit::editingFinished, this, [this] {
    if (m_SyncingStations || IsBusy()) return;
    QString err;
    if (!ParseEditor(err)) return;
    const QString txt = m_StartBearingEdit->text().trimmed();
    if (txt.isEmpty()) {
      if (!m_Data.hasStartBearing) return;
      m_Data.hasStartBearing = false;
      m_Data.startBearingDeg = 0.0;
      m_Data.startBearingBuf.clear();
    } else {
      double deg = 0.0;
      if (!TraverseParseAngle(txt.toUtf8().toStdString(), &deg) || !std::isfinite(deg)) {
        statusBar()->showMessage("Invalid reference bearing angle.");
        RefreshStationsTable();
        return;
      }
      deg = TraverseNormBearing(deg);
      if (m_Data.hasStartBearing && std::abs(m_Data.startBearingDeg - deg) < 1e-9) return;
      m_Data.hasStartBearing = true;
      m_Data.startBearingDeg = deg;
      m_Data.startBearingBuf = TraverseFormatBearing(deg);
    }
    CommitEdit("Changed the reference bearing");
  });
  connect(m_StationsTable, &QTableWidget::cellChanged, this, [this](int row, int col) { OnStationCellEdited(row, col); });
  connect(m_StationsTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
    if (m_SyncingStations || !m_ResultPlan || row < 0) return;
    if (auto* item = m_StationsTable->item(row, 0))
      m_ResultPlan->SetHighlightedStation(item->data(Qt::UserRole).toInt());
  });
  workspaceTabs->addTab(m_StationsPage, "Stations");
  workspaceTabs->addTab(m_CommandsPage, "Commands");
  m_RawSourcePage = new QWidget(workspaceTabs);
  m_RawSourcePage->setObjectName("adjustmentRawSourcePage");
  auto* srcLayout = new QVBoxLayout(m_RawSourcePage);
  srcLayout->setContentsMargins(4, 2, 4, 4);
  srcLayout->setSpacing(6);
  auto* srcBar = new QHBoxLayout();
  srcBar->setSpacing(6);
  srcBar->setContentsMargins(2, 2, 2, 2);
  srcBar->addWidget(new QLabel("Imported raw file:", m_RawSourcePage));
  m_RawSourceSelector = new QComboBox(m_RawSourcePage);
  m_RawSourceSelector->setObjectName("adjustmentRawSourceSelector");
  srcBar->addWidget(m_RawSourceSelector, 1);
  srcLayout->addLayout(srcBar);
  m_RawSourceView = new AdjustmentCodeEdit(m_RawSourcePage);
  m_RawSourceView->setObjectName("adjustmentRawSourceView");
  m_RawSourceView->setReadOnly(true);
  m_RawSourceView->setLineWrapMode(QPlainTextEdit::NoWrap);
  srcLayout->addWidget(m_RawSourceView, 1);
  connect(m_RawSourceSelector, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
    if (!m_RawSourceView) return;
    if (idx < 0 || static_cast<std::size_t>(idx) >= m_Data.rawSourceFiles.size()) {
      m_RawSourceView->setPlainText("// Import a raw file (.fbk, .rw5, .jxl, .dat) to inspect its verbatim contents here.");
      return;
    }
    m_RawSourceView->setPlainText(QString::fromUtf8(m_Data.rawSourceFiles[static_cast<std::size_t>(idx)].content.c_str()));
  });
  workspaceTabs->addTab(m_RawSourcePage, "Raw source");
  auto* results = new QTabWidget(workspaceTabs);
  m_ResultsTabs = results;
  results->setObjectName("adjustmentResults");
  results->setDocumentMode(true);
  results->tabBar()->setDrawBase(false);
  results->tabBar()->setCursor(Qt::PointingHandCursor);
  workspaceTabs->addTab(results, "Results");
  auto* reportPage = new QWidget(results);
  auto* reportLayout = new QVBoxLayout(reportPage);
  reportLayout->setContentsMargins(4, 2, 4, 4);
  reportLayout->setSpacing(6);
  auto* reportActions = new QHBoxLayout();
  reportActions->setSpacing(6);
  reportActions->setContentsMargins(2, 2, 2, 2);
  auto* reportHeading = new QLabel("Adjustment report", reportPage);
  reportHeading->setObjectName("adjustmentReportHeading");
  reportActions->addWidget(reportHeading);
  reportActions->addStretch(1);
  auto* exportTxt = new QPushButton("Export TXT…", reportPage);
  exportTxt->setObjectName("issue915ExportTxt");
  auto* exportRtf = new QPushButton("Export RTF…", reportPage);
  exportRtf->setObjectName("issue915ExportRtf");
  auto* exportPdf = new QPushButton("Export PDF…", reportPage);
  exportPdf->setObjectName("issue915ExportPdf");
  reportActions->addWidget(exportTxt);
  reportActions->addWidget(exportRtf);
  reportActions->addWidget(exportPdf);
  reportLayout->addLayout(reportActions);
  m_Output = new QPlainTextEdit(reportPage);
  m_Output->setObjectName("adjustmentOutput");
  m_Output->setReadOnly(true);
  m_Output->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  m_Output->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  {
    QFont reportFont(QStringLiteral("Cascadia Mono"));
    reportFont.setStyleHint(QFont::Monospace);
    reportFont.setPointSizeF(9.0);
    if (!reportFont.exactMatch()) reportFont.setFamily(QStringLiteral("Consolas"));
    m_Output->setFont(reportFont);
  }
  m_Output->document()->setDocumentMargin(10);
  m_ReportHighlighter = CreateAdjustmentReportHighlighter(m_Output->document());
  m_Output->setMinimumWidth(280);
  SetAdjustmentMessage(m_Output, "Import observations or enter GoSurvey traverse commands, then run adjustment.");
  reportLayout->addWidget(m_Output, 1);
  results->addTab(reportPage, "Report");
  connect(exportTxt, &QPushButton::clicked, this, [this] { ExportReportAs("txt"); });
  connect(exportRtf, &QPushButton::clicked, this, [this] { ExportReportAs("rtf"); });
  connect(exportPdf, &QPushButton::clicked, this, [this] { ExportReportAs("pdf"); });
  m_Coordinates = new QTableWidget(results);
  m_Coordinates->setObjectName("adjustmentCoordinates");
  m_Coordinates->setColumnCount(7);
  m_Coordinates->setHorizontalHeaderLabels({"Station", "Easting", "Northing", "Elevation", "\u0394E", "\u0394N", "1\u03C3 Ellipse"});
  m_Residuals = new QTableWidget(results);
  m_Residuals->setObjectName("adjustmentResiduals");
  m_Residuals->setColumnCount(6);
  m_Residuals->setHorizontalHeaderLabels({"Measurement", "From", "To", "Residual", "Std. residual", "Flag"});
  for (auto* table : {m_Coordinates, m_Residuals}) {
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(26);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
  }
  results->addTab(m_Coordinates, "Adjusted coordinates");
  auto* residualsPage = new QWidget(results);
  auto* residualsLayout = new QVBoxLayout(residualsPage);
  residualsLayout->setContentsMargins(4, 2, 4, 4);
  residualsLayout->setSpacing(6);
  auto* residualsBar = new QHBoxLayout();
  residualsBar->setContentsMargins(2, 0, 2, 0);
  residualsBar->setSpacing(10);
  m_ResidualNote = new QLabel(residualsPage);
  m_ResidualNote->setObjectName("adjustmentResidualNote");
  m_ResidualNote->setWordWrap(true);
  residualsBar->addWidget(m_ResidualNote, 1);
  m_SortResidualsCheck = new QCheckBox("Largest residuals first", residualsPage);
  m_SortResidualsCheck->setObjectName("adjustmentSortResiduals");
  m_SortResidualsCheck->setChecked(true);
  m_SortResidualsCheck->setToolTip("Sort by largest |Std. residual| so potential blunders surface at the top");
  m_FlaggedOnlyCheck = new QCheckBox("Flagged (> 3\u03C3) only", residualsPage);
  m_FlaggedOnlyCheck->setObjectName("adjustmentFlaggedOnly");
  residualsBar->addWidget(m_SortResidualsCheck);
  residualsBar->addWidget(m_FlaggedOnlyCheck);
  residualsLayout->addLayout(residualsBar);
  residualsLayout->addWidget(m_Residuals, 1);
  connect(m_SortResidualsCheck, &QCheckBox::toggled, this, [this] { RefreshResidualsTable(); });
  connect(m_FlaggedOnlyCheck, &QCheckBox::toggled, this, [this] { RefreshResidualsTable(); });
  connect(m_Residuals, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { JumpFromResidualRow(row); });
  results->addTab(residualsPage, "Residuals");
  m_PlanDock = BuildPlanPanel(splitter);
  contextTabs->addTab(left, "Session");
  auto* settingsScroll = new QScrollArea(contextTabs);
  settingsScroll->setObjectName("adjustmentSettingsPane");
  settingsScroll->setWidgetResizable(true);
  settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* settingsPage = new QWidget(settingsScroll);
  settingsPage->setStyleSheet("QComboBox, QAbstractSpinBox { padding-top:1px; padding-bottom:1px; min-height:18px; }");
  auto* settingsLayout = new QVBoxLayout(settingsPage);
  settingsLayout->setContentsMargins(6, 4, 6, 8);
  settingsLayout->setSpacing(8);
  m_SettingsStatus = new QLabel(settingsPage);
  m_SettingsStatus->setObjectName("issue915SettingsStatus");
  m_SettingsStatus->setWordWrap(false);
  m_SettingsStatus->setMinimumWidth(0);
  m_SettingsStatus->setMaximumWidth(260);
  m_SettingsStatus->hide();
  settingsLayout->addWidget(BuildReductionOptions(settingsPage));
  auto* projectOptions = new QGroupBox("Project options", settingsPage);
  auto* projectForm = new QFormLayout(projectOptions);
  constexpr int settingsLabelWidth = 190;
  projectForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  projectForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  projectForm->setVerticalSpacing(2);
  m_SettingsAdjustmentType = new QComboBox(projectOptions);
  m_SettingsAdjustmentType->setObjectName("issue915AdjustmentType");
  m_SettingsAdjustmentType->addItems({"2D", "3D"});
  auto* adjustmentTypeLabel = new QLabel("Adjustment type", projectOptions);
  adjustmentTypeLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(adjustmentTypeLabel, m_SettingsAdjustmentType);
  m_SettingsMaxIterations = new QSpinBox(projectOptions);
  m_SettingsMaxIterations->setObjectName("issue915MaxIterations");
  m_SettingsMaxIterations->setFixedHeight(22);
  m_SettingsMaxIterations->setRange(1, std::numeric_limits<int>::max());
  auto* maxIterationsLabel = new QLabel("Maximum iterations", projectOptions);
  maxIterationsLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(maxIterationsLabel, m_SettingsMaxIterations);
  auto* convergence = new ConvergenceSpinBox(projectOptions);
  convergence->setObjectName("issue915ConvergenceLimit");
  convergence->setDecimals(12); convergence->setRange(1.e-12, 1.0);
  convergence->setMinimumHeight(24);
  convergence->setFixedHeight(22);
  auto* convergenceLabel = new QLabel("Convergence limit", projectOptions);
  convergenceLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(convergenceLabel, convergence);
  auto* refraction = new ConciseDoubleSpinBox(projectOptions);
  refraction->setObjectName("issue915RefractionCoefficient");
  refraction->setDecimals(12); refraction->setRange(0.0, 1.0);
  refraction->setFixedHeight(22);
  refraction->setToolTip("Least-squares observation weighting. This is separate from the traverse curvature correction k above.");
  auto* refractionLabel = new QLabel("LSA refraction coefficient", projectOptions);
  refractionLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(refractionLabel, refraction);
  settingsLayout->addWidget(projectOptions);
  auto* instrumentOptions = new QGroupBox("Instrument standard errors", settingsPage);
  auto* instrumentForm = new QFormLayout(instrumentOptions);
  instrumentForm->setContentsMargins(6, 7, 6, 7);
  instrumentForm->setVerticalSpacing(2);
  instrumentForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  instrumentForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  struct SettingsField { const char* name; const char* label; double LsaWeights::* member; double minimum; double maximum; bool linear; };
  const SettingsField settingsFields[] = {
      {"issue915DistanceConstant", "Distance constant", &LsaWeights::sigmaDistConstFt, 0.000001, 1000, true},
      {"issue915DistancePpm", "Distance ppm", &LsaWeights::sigmaDistPpm, 0, 100000, false},
      {"issue915AngleSigma", "Angle (arc-sec)", &LsaWeights::sigmaAngleSec, 0.000001, 3600, false},
      {"issue915AzimuthSigma", "Azimuth / bearing (arc-sec)", &LsaWeights::sigmaAzimuthSec, 0.000001, 3600, false},
      {"issue915ZenithSigma", "Zenith (arc-sec)", &LsaWeights::sigmaZenithSec, 0.000001, 3600, false},
      {"issue915ElevationConstant", "Elevation constant", &LsaWeights::sigmaVertConstFt, 0.000001, 1000, true},
      {"issue915ElevationPpm", "Elevation ppm", &LsaWeights::sigmaVertPpm, 0, 100000, false},
      {"issue915LevelSigma", "Differential level run", &LsaWeights::sigmaLevelFt, 0.000001, 1000, true},
      {"issue915InstrumentCentering", "Instrument centering", &LsaWeights::centeringInstrumentFt, 0, 1000, true},
      {"issue915TargetCentering", "Target centering", &LsaWeights::centeringTargetFt, 0, 1000, true},
      {"issue915VerticalCentering", "Vertical centering", &LsaWeights::centeringVerticalFt, 0, 1000, true},
  };
  for (const auto& field : settingsFields) {
    auto* editor = new ConciseDoubleSpinBox(instrumentOptions);
    editor->setObjectName(field.name);
    editor->setDecimals(12);
    editor->setRange(field.minimum, field.maximum);
    editor->setFixedHeight(22);
    QString label = QString::fromUtf8(field.label);
    if (field.linear) label += " (" + UnitSuffix() + ")";
    auto* fieldLabel = new QLabel(label, instrumentOptions);
    fieldLabel->setMinimumWidth(settingsLabelWidth);
    instrumentForm->addRow(fieldLabel, editor);
    m_SettingsWeightEditors.push_back(editor);
  }
  settingsLayout->addWidget(instrumentOptions);
  auto* settingsButtons = new QHBoxLayout();
  settingsButtons->addWidget(m_SettingsStatus, 1);
  settingsButtons->addStretch(1);
  auto* discardSettings = new QPushButton("Discard edits", settingsPage);
  discardSettings->setObjectName("issue915DiscardSettings");
  auto* applySettings = new QPushButton("Apply settings", settingsPage);
  applySettings->setObjectName("issue915ApplySettings");
  applySettings->setDefault(true);
  applySettings->setAutoDefault(true);
  settingsButtons->addWidget(discardSettings);
  settingsButtons->addWidget(applySettings);
  settingsLayout->addLayout(settingsButtons);
  settingsLayout->addStretch(1);
  settingsScroll->setWidget(settingsPage);
  contextTabs->addTab(settingsScroll, "Settings");
  connect(discardSettings, &QPushButton::clicked, this, [this] { ResetSettingsDraft(); });
  connect(applySettings, &QPushButton::clicked, this, [this] { ApplySettingsDraft(); });
  const auto refreshDraftActions = [this] { UpdateSettingsDraftActions(); };
  connect(m_SettingsAdjustmentType, qOverload<int>(&QComboBox::currentIndexChanged), this, refreshDraftActions);
  connect(m_SettingsMaxIterations, qOverload<int>(&QSpinBox::valueChanged), this, refreshDraftActions);
  connect(convergence, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  connect(refraction, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  for (auto* editor : m_SettingsWeightEditors)
    connect(editor, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  ResetSettingsDraft();
  // After the boxes' own note of an edit, which typing the number already shown also is.
  for (auto* editor : instrumentOptions->findChildren<QLineEdit*>()) connect(editor, &QLineEdit::textEdited, this, refreshDraftActions);
  for (auto* editor : projectOptions->findChildren<QLineEdit*>()) connect(editor, &QLineEdit::textEdited, this, refreshDraftActions);
  splitter->insertWidget(0, contextTabs);
  m_Editor->setMinimumWidth(280);
  m_Editor->setLineWrapMode(QPlainTextEdit::NoWrap);
  m_Editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  splitter->setSizes({240, 850, 400});
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 4);
  splitter->setStretchFactor(2, 2);
  connect(contextTabs, &QTabWidget::currentChanged, this, [this, splitter](int index) {
    if (splitter->width() <= 0) return;
    const int contextWidth = index == 1 ? 400 : 240;
    const int planWidth = (m_PlanDock && m_PlanDock->isVisible()) ? std::max(240, splitter->sizes().value(2, 330)) : 0;
    splitter->setSizes({contextWidth, std::max(360, splitter->width() - contextWidth - planWidth), planWidth});
  });
  auto* central = new QWidget(this);
  auto* centralLayout = new QVBoxLayout(central);
  centralLayout->setContentsMargins(0, 0, 0, 0);
  centralLayout->setSpacing(0);
  m_Dashboard = new LsaDashboard(central);
  m_Dashboard->setObjectName("adjustmentDashboard");
  m_Dashboard->legClicked = [this](int leg) { ShowSetup(leg == m_SelectedSetup ? -1 : leg); };
  m_Dashboard->runClicked = [this] { Calculate(); };
  m_Dashboard->fitClicked = [this] {
    m_WorkspaceTabs->setCurrentWidget(m_ResultsTabs);
    m_ResultsTabs->setCurrentIndex(m_ResultsTabs->count() - 1);
  };
  centralLayout->addWidget(m_Dashboard);
  auto* workspaceFrame = new QWidget(central);
  auto* workspaceFrameLayout = new QVBoxLayout(workspaceFrame);
  workspaceFrameLayout->setContentsMargins(8, 6, 8, 6);
  workspaceFrameLayout->setSpacing(0);
  workspaceFrameLayout->addWidget(splitter, 1);
  centralLayout->addWidget(workspaceFrame, 1);
  setCentralWidget(central);
  m_Toast = new LsaToast(central);
  m_Toast->undo = [this] { StepEdits(true); };
  setStyleSheet(AdjustmentChromeStyle(!qApp->property("cadLightTheme").toBool()));
  m_TextStatus = new QLabel(this);
  m_TextStatus->setObjectName("adjustmentTextStatus");
  statusBar()->addPermanentWidget(m_TextStatus, 1);
  m_ValidateTimer = new QTimer(this);
  m_ValidateTimer->setSingleShot(true);
  m_ValidateTimer->setInterval(300);
  connect(m_ValidateTimer, &QTimer::timeout, this, [this] { ValidateNow(); });
  m_AutoAdjustTimer = new QTimer(this);
  m_AutoAdjustTimer->setSingleShot(true);
  m_AutoAdjustTimer->setInterval(250);
  connect(m_AutoAdjustTimer, &QTimer::timeout, this, [this] {
    if (IsBusy() || m_TextStatusIsError) return;
    m_AutoTriggeredRun = true;
    Calculate();
  });
  const auto palette = AdjustmentPalette(!qApp->property("cadLightTheme").toBool());
  m_Editor->SetPalette(palette);
  if (m_RawSourceView) m_RawSourceView->SetPalette(palette);
  m_ResultPlan->SetPalette(palette);
  RefreshRawSourceView();
  m_Poll = new QTimer(this);
  // Results are derived and tied to a particular drawing/session. Reopening the
  // editor requires a fresh solve before accepting or committing them.
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  m_Poll->setInterval(20);
  connect(m_Poll, &QTimer::timeout, this, [this] { PollCalculation(); });
  connect(m_Editor, &QPlainTextEdit::textChanged, this, [this] {
    SyncOptionsFromText();
    InvalidateResult();
    setWindowModified(HasUnsavedChanges());
    m_ValidateTimer->start();  // REQ-431 clause 3: check once the typing pauses
    RefreshPreview();          // any earlier result no longer matches the text
  });
  SyncOptionsFromText();
  SetBusy(false);
  ValidateNow();
  ResetEdits();
}

void AdjustmentWindow::BuildToolbar() {
  auto* toolbar = addToolBar("Adjustment");
  toolbar->setObjectName("adjustmentToolbar");
  toolbar->setMovable(false);
  toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
  toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toolbar->setIconSize(QSize(16, 16));
  toolbar->setStyleSheet(AdjustmentToolbarStyle(!qApp->property("cadLightTheme").toBool()));
  const auto add = [&](const char* icon, const QString& text, const QString& tip, const char* name, std::function<void()> run) {
    auto* action = toolbar->addAction(CadCommandIcon(icon), text, this, std::move(run));
    action->setObjectName(name);
    action->setProperty("cadIcon", icon);
    action->setToolTip(tip);
    return action;
  };
  auto* menu = new QMenu(this);
  menu->addAction("Open or import…", QKeySequence::Open, this, [this] { Import(); });
  menu->addAction("Save", QKeySequence::Save, this, [this] { Save(); });
  menu->addAction("Save as…", QKeySequence::SaveAs, this, [this] { Save(true); });
  menu->addSeparator();
  menu->addAction("Export report…", this, [this] { ExportReport(); });
  addActions(menu->actions());  // so their shortcuts work with the menu closed
  auto* file = new QToolButton(toolbar);
  file->setObjectName("adjustmentFileButton");
  file->setText("File");
  file->setMenu(menu);
  file->setPopupMode(QToolButton::InstantPopup);
  toolbar->addWidget(file);
  add("file-import.svg", "Import", "Add raw files, or open a saved traverse. You can also drop files on this window.", "adjustmentImportAction", [this] { Import(); });
  add("file-save.svg", "Save", "Save the traverse (Ctrl+S)", "adjustmentSaveAction", [this] { Save(); });
  toolbar->addSeparator();
  m_UndoAction = add("undo.svg", "Undo", {}, "adjustmentUndoAction", [this] { StepEdits(true); });
  m_UndoAction->setShortcut(QKeySequence::Undo);
  m_RedoAction = add("redo.svg", "Redo", {}, "adjustmentRedoAction", [this] { StepEdits(false); });
  m_RedoAction->setShortcut(QKeySequence::Redo);
  for (auto* action : {m_UndoAction, m_RedoAction})
    static_cast<QToolButton*>(toolbar->widgetForAction(action))->setToolButtonStyle(Qt::ToolButtonIconOnly);
  toolbar->addSeparator();
  m_RunAction = add("adjust.svg", "Run adjustment", "Run the least-squares adjustment (F5)", "adjustmentRunAction", [this] { Calculate(); });
  m_RunAction->setShortcut(QKeySequence(Qt::Key_F5));
  auto* run = toolbar->widgetForAction(m_RunAction);
  run->setObjectName("adjustmentRunButton");
  run->setCursor(Qt::PointingHandCursor);
  m_StopAction = toolbar->addAction("Stop", this, [this] {
    if (m_CancelRequested) m_CancelRequested->store(true, std::memory_order_release);
    m_StopAction->setEnabled(false);
    SetAdjustmentMessage(m_Output, "Stopping adjustment...");
    statusBar()->showMessage("Stopping adjustment...");
  });
  m_StopAction->setObjectName("stopAdjustmentAction");
  m_StopAction->setToolTip("Stop the running adjustment");
  m_DimMode = new LsaChipBar({"2D", "3D"}, toolbar);
  m_DimMode->setObjectName("adjustmentDimMode");
  m_DimMode->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0);
  m_DimMode->Chip(0)->setToolTip("Adjust easting and northing only. Heights cannot upset it, which helps to find a bad HI or rod height.");
  m_DimMode->Chip(1)->setToolTip("Adjust easting, northing and elevation with zeniths, HI and rod heights.");
  m_DimMode->changed = [this](int index) {
    const bool is3D = index == 1;
    if (m_Weights.adjustmentIs3D == is3D) return;
    QString error;
    if (IsBusy() || !ParseEditor(error)) { SyncDimensionChips(); return; }
    const LsaWeights was = m_Weights;
    m_Weights.adjustmentIs3D = is3D;
    m_State.traverseLsaWeights = m_Weights;
    RefreshUneditedSettings(was);
    CommitEdit(is3D ? "Adjusting in 3D" : "Adjusting in 2D");
  };
  auto* spacedDims = new QWidget(toolbar);
  auto* dims = new QHBoxLayout(spacedDims);
  dims->setContentsMargins(8, 0, 8, 0);
  dims->setSpacing(12);
  dims->addWidget(m_DimMode);
  m_AutoAdjustCheck = new QCheckBox("Auto-adjust", spacedDims);
  m_AutoAdjustCheck->setObjectName("adjustmentAutoAdjust");
  m_AutoAdjustCheck->setChecked(true);
  m_AutoAdjustCheck->setToolTip("After the first run, adjust again on every edit and stay on this tab");
  dims->addWidget(m_AutoAdjustCheck);
  toolbar->addWidget(spacedDims);
  toolbar->addSeparator();
  m_AcceptAction = toolbar->addAction("Accept", this, [this] {
    QString error; if (!AcceptResult(error)) QMessageBox::warning(this, "Accept result", error);
  });
  m_AcceptAction->setToolTip("Keep the adjusted coordinates as this traverse's result");
  m_CommitAction = toolbar->addAction("Commit to drawing", this, [this] { CommitToDrawing(); });
  m_CommitAction->setToolTip("Place the stations in the drawing");
  auto* stretch = new QWidget(toolbar);
  stretch->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  toolbar->addWidget(stretch);
  m_PlanToggleAction = toolbar->addAction("Plan");
  m_PlanToggleAction->setObjectName("adjustmentPlanToggleAction");
  m_PlanToggleAction->setCheckable(true);
  m_PlanToggleAction->setChecked(true);
  m_PlanToggleAction->setToolTip("Show or hide the plan");
  connect(m_PlanToggleAction, &QAction::toggled, this, [this](bool visible) { if (m_PlanDock) m_PlanDock->setVisible(visible); });
  add("settings.svg", "Settings", "Weights, reductions and limits of the adjustment", "adjustmentEditSettingsAction", [this] { ShowSettings(); });
}

QWidget* AdjustmentWindow::BuildSessionPanel(QWidget* parent) {
  auto* panel = new QWidget(parent);
  panel->setObjectName("adjustmentLeftPanel");
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setSpacing(4);
  const auto title = [&](const QString& text, QWidget* owner, QVBoxLayout* into) {
    auto* label = new QLabel(text, owner);
    label->setObjectName("adjustmentPanelTitle");
    label->setContentsMargins(4, 4, 0, 0);
    into->addWidget(label);
    return label;
  };
  const auto list = [&](const char* name, QStyledItemDelegate* painter) {
    auto* view = new QListWidget(panel);
    view->setObjectName(name);
    view->setItemDelegate(painter);
    view->setMouseTracking(true);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    return view;
  };
  title("Setups", panel, layout);
  m_SetupList = list("adjustmentSetupList", new LsaSetupDelegate(panel));
  connect(m_SetupList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { ShowSetup(item->data(Qt::UserRole).toInt()); });
  layout->addWidget(m_SetupList, 3);
  m_ReviewTitle = title("Review", panel, layout);
  m_ReviewTitle->setToolTip("What in the observations is worth a second look, worst first. Click one to go to its shots.");
  m_FindingList = list("adjustmentFindings", new LsaFindingDelegate(panel));
  // Refilled by the click it handles, so the item is read first and acted on once the list is done with it.
  connect(m_FindingList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
    const int finding = item->data(Qt::UserRole).toInt();
    QTimer::singleShot(0, this, [this, finding] { OnFindingClicked(finding); });
  });
  layout->addWidget(m_FindingList, 3);
  auto* files = new QWidget(panel);
  auto* filesLayout = new QVBoxLayout(files);
  filesLayout->setContentsMargins(0, 0, 0, 0);
  filesLayout->setSpacing(2);
  title("Files", files, filesLayout);
  m_ImportedFiles = new QListWidget(files);
  m_ImportedFiles->setObjectName("issue913ImportedFiles");
  m_ImportedFiles->setMaximumHeight(m_ImportedFiles->fontMetrics().height() * 3 + 14);
  filesLayout->addWidget(m_ImportedFiles);
  layout->addWidget(files);
  RefreshImportedFiles();
  title("Summary", panel, layout);
  m_Summary = new QLabel(panel);
  m_Summary->setObjectName("adjustmentSummary");
  m_Summary->setContentsMargins(4, 0, 4, 4);
  m_Summary->setWordWrap(true);
  m_Summary->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  layout->addWidget(m_Summary);
  return panel;
}

QWidget* AdjustmentWindow::BuildObservationsPage(QWidget* parent) {
  auto* page = new QWidget(parent);
  page->setObjectName("adjustmentRawObservationsPage");
  auto* pageLayout = new QVBoxLayout(page);
  pageLayout->setContentsMargins(4, 2, 4, 4);
  m_ObservationPages = new QStackedWidget(page);
  pageLayout->addWidget(m_ObservationPages);

  auto* empty = new QWidget(m_ObservationPages);
  empty->setObjectName("adjustmentEmpty");
  empty->setAttribute(Qt::WA_StyledBackground, true);
  auto* emptyLayout = new QVBoxLayout(empty);
  emptyLayout->addStretch(2);
  const auto line = [&](const QString& text, const char* name) {
    auto* label = new QLabel(text, empty);
    label->setObjectName(name);
    label->setAlignment(Qt::AlignCenter);
    emptyLayout->addWidget(label);
    return label;
  };
  m_EmptyTitle = line("Drop raw files here", "adjustmentEmptyTitle");
  line("Trimble JobXML (.jxl, .xml)  ·  Carlson .rw5  ·  Autodesk .fbk  ·  STAR*NET .dat", "adjustmentEmptyNote");
  emptyLayout->addSpacing(8);
  auto* choose = new QPushButton("Choose files…", empty);
  connect(choose, &QPushButton::clicked, this, [this] { Import(); });
  emptyLayout->addWidget(choose, 0, Qt::AlignCenter);
  emptyLayout->addSpacing(8);
  m_EmptyHint = line("Or type traverse commands in the Commands tab.", "adjustmentEmptyNote");
  emptyLayout->addStretch(3);
  m_ObservationPages->addWidget(empty);

  auto* shots = new QWidget(m_ObservationPages);
  auto* layout = new QVBoxLayout(shots);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  m_ObservationPages->addWidget(shots);
  auto* bar = new QHBoxLayout();
  bar->setSpacing(6);
  bar->setContentsMargins(2, 2, 2, 0);
  m_ShotBar = new QStackedWidget(shots);
  m_ShotBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  bar->addWidget(m_ShotBar, 1);
  const auto button = [&](const QString& text, const char* name, const QString& tip, QWidget* owner, std::function<void()> run) {
    auto* made = new QPushButton(text, owner);
    made->setObjectName(name);
    made->setToolTip(tip);
    connect(made, &QPushButton::clicked, this, std::move(run));
    return made;
  };
  auto* filterScroll = new QScrollArea(m_ShotBar);
  filterScroll->setFrameShape(QFrame::NoFrame);
  filterScroll->setWidgetResizable(true);
  filterScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  filterScroll->setStyleSheet("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }");
  auto* filterRow = new QWidget(filterScroll);
  auto* filterLayout = new QHBoxLayout(filterRow);
  filterLayout->setContentsMargins(0, 0, 0, 0);
  m_RawObsFilter = new LsaChipBar({"All", "Legs", "Backsights", "Ties", "Side / check", "Omitted", "Z ignored", "Suspect"}, filterRow);
  m_RawObsFilter->setObjectName("adjustmentRawFilter");
  m_RawObsFilter->Chip(7)->setToolTip("Shots the review points at");
  m_RawObsFilter->changed = [this](int) { RefreshRawObservations(); };
  filterLayout->addWidget(m_RawObsFilter);
  filterLayout->addStretch(1);
  filterScroll->setWidget(filterRow);
  filterScroll->setFixedHeight(m_RawObsFilter->sizeHint().height() + 8);
  m_ShotBar->addWidget(filterScroll);
  auto* actionRow = new QWidget(m_ShotBar);
  auto* actionLayout = new QHBoxLayout(actionRow);
  actionLayout->setContentsMargins(0, 0, 0, 0);
  actionLayout->setSpacing(5);
  m_SelectedCount = new QLabel(actionRow);
  m_SelectedCount->setObjectName("adjustmentSelectedCount");
  actionLayout->addWidget(m_SelectedCount);
  actionLayout->addSpacing(4);
  m_OmitSelectedBtn = button("Omit", "adjustmentOmitSelected", "Leave these shots out without deleting them", actionRow, [this] { BatchSetObservationFlag(false, false); });
  m_IncludeSelectedBtn = button("Include", "adjustmentIncludeSelected", "Put these shots back in use", actionRow, [this] { BatchSetObservationFlag(false, true); });
  m_EditShotsButton = new QPushButton("Edit shots", actionRow);
  auto* editMenu = new QMenu(m_EditShotsButton);
  m_EditShotsButton->setMenu(editMenu);
  editMenu->addAction("Ignore Z", this, [this] { BatchSetObservationFlag(true, false); });
  editMenu->addAction("Use Z", this, [this] { BatchSetObservationFlag(true, true); });
  editMenu->addSeparator();
  editMenu->addAction("Instrument height (HI)…", this, [this] { BatchPromptObservationValue(0); });
  editMenu->addAction("Rod height (HT)…", this, [this] { BatchPromptObservationValue(1); });
  editMenu->addAction("Prism constant (PC)…", this, [this] { BatchPromptObservationValue(2); });
  editMenu->addSeparator();
  m_ViewRawSourceAction = editMenu->addAction("Jump to raw source", this, [this] {
    if (const auto* key = m_RawObservations->item(m_RawObservations->currentRow(), 0))
      JumpToRawSourceLine(key->data(Qt::UserRole + 4).toInt(), key->data(Qt::UserRole + 8).toInt());
  });
  m_RemoveRawObsAction = editMenu->addAction("Remove selected shots", this, [this] { RemoveSelectedRawObservation(); });
  m_RemoveRawObsAction->setObjectName("adjustmentRemoveRawObs");
  for (QPushButton* each : {m_OmitSelectedBtn, m_IncludeSelectedBtn, m_EditShotsButton})
    actionLayout->addWidget(each);
  actionLayout->addWidget(button("Clear", "adjustmentClearSelection", "Select nothing", actionRow, [this] { m_RawObservations->clearSelection(); }));
  actionLayout->addStretch(1);
  m_ShotBar->addWidget(actionRow);
  m_EnableAllObsButton = button("Restore all", "adjustmentEnableAllObs", "Put every omitted shot and ignored zenith back in use", shots, [this] { EnableAllObservations(); });
  bar->addWidget(m_EnableAllObsButton);
  m_AngleFormat = new QComboBox(shots);
  m_AngleFormat->setObjectName("adjustmentAngleFormat");
  m_AngleFormat->addItems({"DMS", "Decimal °"});
  m_AngleFormat->setToolTip("How angles are shown. You can type either.");
  bar->addWidget(m_AngleFormat);
  m_AddRawObsButton = button("+ Add shot", "adjustmentAddRawObs", "Add the missing face of the selected set, or a new set", shots, [this] { AddRawObservation(); });
  bar->addWidget(m_AddRawObsButton);
  layout->addLayout(bar);
  auto* readingGuide = new QLabel("Dots show how far each reading is from its round mean. Repeated heights and prism values are dimmed.", shots);
  readingGuide->setObjectName("adjustmentGuide");
  readingGuide->setWordWrap(true);
  layout->addWidget(readingGuide);

  auto* tables = new QSplitter(Qt::Vertical, shots);
  m_RawObservations = new QTableWidget(tables);
  m_RawObservations->setObjectName("adjustmentRawObservations");
  m_RawObservations->setColumnCount(14);
  m_RawObservations->setItemDelegate(new LsaShotDelegate(m_RawObservations));
  m_RawObservations->setShowGrid(false);
  m_RawObservations->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_RawObservations->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_RawObservations->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_RawObservations->verticalHeader()->setVisible(false);
  m_RawObservations->verticalHeader()->setDefaultSectionSize(29);
  m_RawObservations->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  for (int column : {0, 1}) m_RawObservations->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
  m_RawObservations->setColumnWidth(0, 34);
  m_RawObservations->setColumnWidth(1, 48);
  m_RawObservations->horizontalHeader()->setStretchLastSection(false);  // it would squeeze the last column; scroll instead
  m_LegReductionTable = new QTableWidget(tables);
  m_LegReductionTable->setObjectName("adjustmentLegReductions");
  m_LegReductionTable->setColumnCount(8);
  m_LegReductionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_LegReductionTable->setAlternatingRowColors(true);
  m_LegReductionTable->setShowGrid(false);
  m_LegReductionTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_LegReductionTable->setSelectionMode(QAbstractItemView::SingleSelection);
  m_LegReductionTable->verticalHeader()->setVisible(false);
  m_LegReductionTable->verticalHeader()->setDefaultSectionSize(24);
  m_LegReductionTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  m_LegReductionTable->horizontalHeader()->setStretchLastSection(true);
  tables->setSizes({460, 140});
  tables->setStretchFactor(0, 5);
  tables->setStretchFactor(1, 1);
  layout->addWidget(tables, 1);

  connect(m_AngleFormat, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    RefreshOptionsBar();
    RefreshRawObservations();
  });
  connect(m_RawObservations, &QTableWidget::cellClicked, this, [this](int row, int) { OnShotClicked(row); });
  connect(m_RawObservations, &QTableWidget::itemSelectionChanged, this, [this] { if (!m_SyncingRawTable) UpdateShotActions(); });
  connect(m_RawObservations, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
    const auto* key = m_RawObservations->item(row, 0);
    if (const int source = key && col == 13 ? key->data(Qt::UserRole + 4).toInt() : 0; source > 0)
      JumpToRawSourceLine(source, key->data(Qt::UserRole + 8).toInt());
  });
  connect(m_RawObservations, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
    if (m_SyncingRawTable || row < 0) return;
    if (const auto* key = m_RawObservations->item(row, 0); key && ShotAt(row).role >= 0)
      m_ResultPlan->SetHighlightedLeg(key->data(Qt::UserRole + 5).toInt(), key->data(Qt::UserRole + 7).toInt());
  });
  connect(m_LegReductionTable, &QTableWidget::cellClicked, this, [this](int row, int) { ShowSetup(row); });
  connect(m_RawObservations, &QTableWidget::cellChanged, this, [this](int row, int col) { OnRawObservationEdited(row, col); });
  return page;
}

QWidget* AdjustmentWindow::BuildPlanPanel(QWidget* parent) {
  auto* panel = new QWidget(parent);
  panel->setObjectName("adjustmentPlanDock");
  panel->setAttribute(Qt::WA_StyledBackground, true);
  panel->setMinimumWidth(260);
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(6, 5, 6, 6);
  layout->setSpacing(5);
  m_ResultPlan = new AdjustmentPlanView(panel);
  m_ResultPlan->setObjectName("adjustmentResultPlan");
  m_ResultPlan->SetUnitLabel(QString::fromUtf8(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits)));
  m_ResultPlan->sightClicked = [this](int from, int to) { ShowSight(from, to); };
  m_ResultPlan->stationClicked = [this](int station) { ShowStation(station); };
  m_ResultPlan->sightNote = [this](int from, int to) { return SightNote(from, to); };
  auto* layers = new QHBoxLayout();
  layers->setSpacing(4);
  const auto toggle = [&](const QString& text, const QString& tip, void (AdjustmentPlanView::*show)(bool)) {
    auto* chip = new QPushButton(text, panel);
    chip->setCheckable(true);
    chip->setChecked(true);
    chip->setProperty("chip", true);
    chip->setToolTip(tip);
    connect(chip, &QPushButton::toggled, this, [this, show](bool on) { (m_ResultPlan->*show)(on); });
    layers->addWidget(chip);
  };
  toggle("Side shots", "Show the dashed side shots, check shots and tie sightings", &AdjustmentPlanView::SetShowSideShots);
  toggle("Ellipses", "Error ellipses, after an adjustment", &AdjustmentPlanView::SetShowEllipses);
  toggle("Shifts", "How far the adjustment moved each station, drawn larger than life", &AdjustmentPlanView::SetShowShifts);
  toggle("Labels", "Station and leg labels", &AdjustmentPlanView::SetShowLabels);
  layers->addStretch(1);
  auto* bar = new QHBoxLayout();
  bar->setSpacing(4);
  auto* title = new QLabel("Plan", panel);
  title->setObjectName("adjustmentPlanTitle");
  bar->addWidget(title);
  bar->addStretch(1);
  auto* replay = new QPushButton("Replay", panel);
  replay->setObjectName("adjustmentReplay");
  replay->setToolTip("Replay station movement from the raw traverse to the adjusted result");
  connect(replay, &QPushButton::clicked, this, [this] { m_ResultPlan->PlaySettle(1600); });
  bar->addWidget(replay);
  auto* fit = new QPushButton("Fit view", panel);
  fit->setToolTip("Show the whole traverse (or double-click the plan)");
  connect(fit, &QPushButton::clicked, this, [this] { m_ResultPlan->ZoomExtents(); });
  bar->addWidget(fit);
  layout->addLayout(bar);
  layout->addLayout(layers);
  auto* key = new QLabel("Solid: traverse legs   ·   Dashed: side / check shots\n"
                         "Red: review finding   ·   Orange: highlighted sight", panel);
  key->setObjectName("adjustmentGuide");
  key->setWordWrap(true);
  layout->addWidget(key);
  layout->addWidget(m_ResultPlan, 1);
  return panel;
}

// REQ-431 clause 3: read the text without touching the working traverse, the results or any file.
void AdjustmentWindow::ValidateNow() {
  m_ValidateTimer->stop();
  TraverseData data;
  LsaWeights weights = m_Weights;
  std::string reason;
  if (ParseTraverseCommandText(m_Editor->toPlainText().toUtf8().toStdString(), data, weights, reason)) {
    // With the same options as the adjustment, so the summary's misclosure is the report's.
    KeepTraverseMetadataFromPrevious(data, m_Data);
    if (const double metersPerUnit = MetersPerTraverseUnit(m_State); metersPerUnit > 0.0) data.metersPerUnit = metersPerUnit;
    if (data.applyScaleFactor) (void)ResolveTraverseScaleFactor(m_State, data.scaleFactorKind, &data.scaleFactor);
    ComputeTraverse(data);
    m_PreviewData = std::move(data);
    m_CommandsPage->SetValidation(0, {});
    m_TextStatus->setText("Traverse commands are valid.");
    m_TextStatus->setStyleSheet({});
    m_TextStatusIsError = false;
    RefreshReview();
    RefreshRawObservations();
    RefreshStationsTable();
    RefreshSetups();
  } else {
    const QString message = AddAdjustmentDirectiveSuggestion(QString::fromUtf8(reason.c_str()));
    int line = 0;
    QString detail = message;
    if (message.startsWith("line ")) {
      const int colon = static_cast<int>(message.indexOf(':'));
      line = message.mid(5, colon - 5).toInt();
      if (colon > 0) detail = message.mid(colon + 1).trimmed();
    }
    m_CommandsPage->SetValidation(line, detail);
    m_TextStatus->setText("Parse error \u2014 " + message);
    m_TextStatus->setStyleSheet("color:" + m_Editor->Palette().error.name());
    m_TextStatusIsError = true;
  }
  RefreshPreview();
}

void AdjustmentWindow::RefreshPreview() {
  const bool current = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  m_ResultPlan->SetTraverse(m_PreviewData, current ? &m_State.traverseLsaResult : nullptr);
  RefreshFilesAndSummary();
  RefreshDashboard();
}

void AdjustmentWindow::RefreshFilesAndSummary() {
  setWindowTitle(m_Path.isEmpty() ? QString("GoSurvey | LSA Editor[*]") : QString("GoSurvey | LSA Editor - %1[*]").arg(QFileInfo(m_Path).fileName()));
  const auto& data = m_PreviewData;
  std::set<int> ids;  // a loop's last foresight is the start monument, so it counts once
  if (!data.legs.empty() || data.networkStations.empty()) ids.insert(data.startStationId);
  for (const auto& leg : data.legs) ids.insert(leg.stationId);
  for (const auto& station : data.networkStations) ids.insert(station.id);
  const int stations = static_cast<int>(ids.size());
  const TraverseBracedInfo braced = AnalyzeBracedTraverse(data);
  QStringList lines{braced.braceStationCount > 0
      ? QString("%1 traverse stations \u00B7 %2 tie points").arg(stations).arg(braced.braceStationCount)
      : QString("Stations: %1").arg(stations)};
  if (data.closureValid) {
    lines << QString("Misclosure: %1").arg(QString::fromStdString(FormatLinear(data.closureLinear, 4)));
    lines << (data.closureLinear > 1e-6 ? QString("Precision: 1:%1").arg(QString::fromStdString(FormatLinear(data.closurePrecision, 0)))
                                        : QString("Precision: perfect"));
  } else if (braced.canAdjustAsNetwork) {
    lines << QString("Braced traverse (%1 backsight readings along prior legs)").arg(braced.reciprocalBacksightCount);
  } else if (!HasNetwork(data)) {
    lines << "Open traverse (no closure or brace ties).";
  }
  const auto& result = m_State.traverseLsaResult;
  if (m_State.traverseLsaComputed && result.ok) {
    lines << QString("Std dev of unit weight: %1").arg(QString::fromStdString(FormatLinear(result.refStdDev, 4)));
    lines << QString("Redundancy: %1").arg(result.redundancy);
  } else if (m_State.traverseLsaComputed) {
    lines << "LSA: " + QString::fromUtf8(result.message.c_str());
  } else {
    lines << "Run adjustment for the standard deviation and redundancy.";
  }
  m_Summary->setText(lines.join('\n'));
}

void AdjustmentWindow::InvalidateResult() {
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  m_AcceptAction->setEnabled(false); m_CommitAction->setEnabled(false);
}

QString AdjustmentWindow::UnitSuffix() const {
  const QString unit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  return unit.isEmpty() ? QString("drawing units") : unit;
}

/// Curvature + refraction, and the ground-to-grid scale factor (REQ-401). The scale option IS the command text's
/// `#SCALE` line, so the boxes and the text are kept in step both ways; curvature and refraction survive re-reading the text.
QWidget* AdjustmentWindow::BuildReductionOptions(QWidget* parent) {
  auto* box = new QGroupBox("Reductions", parent);
  auto* form = new QGridLayout(box);
  form->setContentsMargins(6, 7, 6, 7);
  form->setVerticalSpacing(4);
  form->setColumnStretch(0, 1);
  m_UnitsLabel = new QLabel(box);
  m_UnitsLabel->setObjectName("adjustmentUnits");
  m_UnitsLabel->setToolTip("Lengths here use the drawing's unit, set in Drawing Settings or with UNITS.");
  form->addWidget(m_UnitsLabel, 0, 0, 1, 2);
  m_CurvRefr = new QCheckBox("Curvature + refraction", box);
  m_CurvRefr->setObjectName("adjustmentCurvRefr");
  m_CurvRefr->setChecked(m_Data.applyCurvRefCorr);
  m_CurvRefr->setToolTip("Apply the combined earth curvature + atmospheric refraction correction\n"
                         "C = (1 - k) * D^2 / (2R) to each leg's elevation difference.\n"
                         "Off = plain trigonometry.");
  form->addWidget(m_CurvRefr, 1, 0);
  m_RefractionK = new ConciseDoubleSpinBox(box);
  m_RefractionK->setObjectName("adjustmentRefractionK");
  m_RefractionK->setDecimals(12);
  m_RefractionK->setRange(-1000.0, 1000.0);
  m_RefractionK->setSingleStep(0.01);
  m_RefractionK->setPrefix("k ");
  FillBox(*m_RefractionK, m_Data.refractionCoeff);
  m_RefractionK->setToolTip("Refraction coefficient k (typical range -2 to +2).\n0.14 = average atmospheric conditions (default).");
  form->addWidget(m_RefractionK, 1, 1);
  m_RefractionWarning = new QLabel("k outside the typical -2..+2 range", box);
  m_RefractionWarning->setObjectName("adjustmentRefractionWarning");
  m_RefractionWarning->setStyleSheet("color:" + QString(QtAccentFor(!qApp->property("cadLightTheme").toBool()).warn) + ";");
  form->addWidget(m_RefractionWarning, 2, 0, 1, 2);
  m_ScaleCheck = new QCheckBox("Scale factor", box);
  m_ScaleCheck->setObjectName("adjustmentScaleFactor");
  m_ScaleCheck->setToolTip("Reduce each leg's horizontal distance from ground to grid using the active\n"
                           "drawing's coordinate system (Drawing Settings > Transformation tab).\n"
                           "Off by default; existing traverses are unaffected unless turned on.");
  form->addWidget(m_ScaleCheck, 3, 0);
  m_ScaleKind = new QComboBox(box);
  m_ScaleKind->setObjectName("adjustmentScaleKind");
  m_ScaleKind->addItems({"Combined", "Grid only"});
  m_ScaleKind->setToolTip("Combined: grid scale factor x elevation/sea-level factor, as resolved by the\n"
                          "Transformation tab's reference point.\n"
                          "Grid only: the map-projection grid scale factor alone, ignoring elevation/sea-level\n"
                          "reduction even if the Transformation tab has it enabled.");
  form->addWidget(m_ScaleKind, 3, 1);
  m_ScaleReadout = new QLabel(box);
  m_ScaleReadout->setObjectName("adjustmentScaleReadout");
  m_ScaleReadout->setWordWrap(true);
  form->addWidget(m_ScaleReadout, 4, 0, 1, 2);
  auto curvChanged = [this] {
    if (m_SyncingOptions) return;
    ApplyOptionsToData();
    InvalidateResult();
    RefreshOptionsBar();
    ValidateNow();  // the summary's misclosure follows the options
  };
  connect(m_CurvRefr, &QCheckBox::toggled, this, curvChanged);
  connect(m_RefractionK, &QDoubleSpinBox::valueChanged, this, curvChanged);
  connect(m_ScaleCheck, &QCheckBox::toggled, this, [this] { if (!m_SyncingOptions) WriteScaleDirective(); });
  connect(m_ScaleKind, &QComboBox::currentIndexChanged, this, [this] { if (!m_SyncingOptions) WriteScaleDirective(); });
  return box;
}

// The `#SCALE` line is the source of truth for the scale option; mirror it into the bar.
void AdjustmentWindow::SyncOptionsFromText() {
  const QStringList lines = m_Editor->toPlainText().split('\n');
  const int at = FindTraverseScaleLine(lines);
  bool on = false, grid = false;
  if (at >= 0) {
    QString text = lines[at].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    const QStringList tokens = text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    on = tokens.size() > 1 && tokens[1].compare("ON", Qt::CaseInsensitive) == 0;
    grid = tokens.size() > 2 && tokens[2].compare("GRID", Qt::CaseInsensitive) == 0;
  }
  m_SyncingOptions = true;
  m_ScaleCheck->setChecked(on);
  m_ScaleKind->setCurrentIndex(grid ? 1 : 0);
  m_SyncingOptions = false;
  RefreshOptionsBar();
}

// Bar -> text: rewrite (or add) the `#SCALE` line in place so the rest of the text is untouched.
void AdjustmentWindow::WriteScaleDirective() {
  const QString directive = QString("#SCALE %1 %2").arg(m_ScaleCheck->isChecked() ? "ON" : "OFF",
                                                       m_ScaleKind->currentIndex() == 1 ? "GRID" : "COMBINED");
  const QStringList lines = m_Editor->toPlainText().split('\n');
  const int at = FindTraverseScaleLine(lines);
  QTextDocument* document = m_Editor->document();
  QTextCursor cursor(document);
  cursor.beginEditBlock();
  if (at >= 0) {
    cursor.setPosition(document->findBlockByNumber(at).position());
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cursor.insertText(directive);
  } else {
    const int insert = TraverseScaleInsertLine(lines);
    if (insert < document->blockCount()) {
      cursor.setPosition(document->findBlockByNumber(insert).position());
      cursor.insertText(directive + "\n");
    } else {
      cursor.movePosition(QTextCursor::End);
      cursor.insertText((document->isEmpty() ? QString() : QString("\n")) + directive);
    }
  }
  cursor.endEditBlock();
}

void AdjustmentWindow::ApplyOptionsToData() {
  m_Data.applyCurvRefCorr = m_CurvRefr->isChecked();
  m_Data.refractionCoeff = UneditedOr(m_Data.refractionCoeff, *m_RefractionK);
  if (const double metersPerUnit = MetersPerTraverseUnit(m_State); metersPerUnit > 0.0) m_Data.metersPerUnit = metersPerUnit;
}

// Refreshes everything the bar shows that depends on the drawing or on the other fields. A factor
// that no longer matches the solved one makes that result stale.
void AdjustmentWindow::RefreshOptionsBar() {
  int unitIndex = 2;  // Feet, the fallback default (REQ-357).
  for (int i = 0; i < kDrawingUnitCount; ++i)
    if (kDrawingUnitCodes[i] == m_State.drawing.drawingInsUnits) unitIndex = i;
  m_UnitsLabel->setText(QString("Units: ") + kDrawingUnitNames[unitIndex]);
  const QString unit = UnitSuffix();
  m_CommandsPage->SetUnitLabel(unit);
  const bool useDms = !m_AngleFormat || m_AngleFormat->currentIndex() == 0;
  const QString angUnit = useDms ? QString("DMS") : QString("\u00B0");
  m_Coordinates->setHorizontalHeaderLabels({
      "Station", "Easting (" + unit + ")", "Northing (" + unit + ")", "Elevation (" + unit + ")",
      "\u0394E (" + unit + ")", "\u0394N (" + unit + ")", "1\u03C3 Ellipse (" + unit + ")"});
  if (m_StationsTable) {
    m_StationsTable->setHorizontalHeaderLabels({
        "Station", "Role", "Easting (" + unit + ")", "Northing (" + unit + ")", "Elevation (" + unit + ")",
        "Constraints", "Adjusted (" + unit + ")", "Shift (" + unit + ")"});
  }
  if (m_RawObservations) {
    m_RawObservations->setHorizontalHeaderLabels({
        "Use", "Use Z", "Type", "From \u2192 To", "Set", "Face", "Hz (" + angUnit + ")",
        "Slope (" + unit + ")", "Zenith (" + angUnit + ")", "Inst. ht", "Rod ht", "Prism",
        "BS circle", "Fit / source"});
    const QStringList tips = {
        "Include the shot in the calculation. An omitted shot stays in the table.",
        "Use the vertical reading in a 3D adjustment. Clearing this keeps the direction and distance in use.",
        "BS is backsight, Leg is foresight, Chk is check shot, Tie is a point shared by setups, and Side is a side shot.",
        "Occupied station → sighted point.",
        "Set number for repeated observations to this point.",
        "F1 and F2 are telescope face 1 and face 2.",
        "Horizontal circle reading recorded by the instrument.",
        "Slope distance before the prism correction.",
        "Vertical circle reading. A level sight reads 90° on face 1.",
        "Instrument height (HI) above the occupied mark in " + unit + ".",
        "Rod or target height (HT) above the sighted mark in " + unit + ".",
        "Prism constant (PC) in " + unit + ". This correction is added to the slope distance.",
        "Backsight circle used to turn the raw horizontal reading into an angle.",
        "Largest standardized residual for the whole sight after adjustment. Before adjustment, this shows the raw file line. Double-click to open that line."
    };
    for (int i = 0; i < tips.size(); ++i)
      m_RawObservations->horizontalHeaderItem(i)->setToolTip(tips[i]);
  }
  if (m_LegReductionTable) {
    m_LegReductionTable->setHorizontalHeaderLabels({
        "Leg", "Leg shots", "Backsights", "Turned angle (" + angUnit + ")",
        "Distance (" + unit + ")", "Zenith (" + angUnit + ")", "HI / HT / PC", "Leg spreads"});
    m_LegReductionTable->horizontalHeaderItem(7)->setToolTip(
        "Spread among repeated foresight readings for this leg. The dashboard also checks the backsight at each setup.");
  }
  m_ResidualNote->setText("Angle residuals are in arc-seconds; distance, vertical and GPS residuals are in " + unit +
                          ". A flag appears when the standardized residual exceeds 3.");
  m_RefractionK->setEnabled(m_CurvRefr->isChecked());
  m_RefractionWarning->setVisible(m_CurvRefr->isChecked() && std::fabs(m_RefractionK->value()) > kTypicalRefractionLimit);
  const bool scaleOn = m_ScaleCheck->isChecked();
  m_ScaleKind->setEnabled(scaleOn);
  m_ScaleReadout->setVisible(scaleOn);
  if (!scaleOn) return;
  double factor = 1.0;
  const std::string reason = ResolveTraverseScaleFactor(m_State,
      m_ScaleKind->currentIndex() == 1 ? TraverseData::ScaleFactorKind::GridOnly : TraverseData::ScaleFactorKind::Combined, &factor);
  if (reason.empty()) {
    m_ScaleReadout->setStyleSheet({});
    m_ScaleReadout->setText(QString("k = %1").arg(QString::fromStdString(FormatLinear(factor, 6))));
  } else {
    m_ScaleReadout->setStyleSheet("color:" + QString(QtAccentFor(!qApp->property("cadLightTheme").toBool()).warn) + ";");
    m_ScaleReadout->setText("(" + QString::fromUtf8(reason.c_str()) + ")");
    factor = 1.0;
  }
  if (m_State.traverseLsaComputed && factor != m_Data.scaleFactor && !IsBusy()) {
    InvalidateResult();
    SetBusy(false);
  }
}

// Resolves the drawing's ground->grid factor into the traverse (REQ-401 sections 3 and 5). When
// the drawing cannot supply one, the traverse stays unscaled and the reason is returned for display.
QString AdjustmentWindow::ApplyResolvedScale() {
  m_Data.scaleFactor = 1.0;
  if (!m_Data.applyScaleFactor) return {};
  double factor = 1.0;
  const std::string reason = ResolveTraverseScaleFactor(m_State, m_Data.scaleFactorKind, &factor);
  if (!reason.empty()) return QString::fromUtf8(reason.c_str());
  m_Data.scaleFactor = factor;
  return {};
}

void AdjustmentWindow::changeEvent(QEvent* event) {
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange) {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    if (auto* toolbar = findChild<QToolBar*>("adjustmentToolbar"))
      toolbar->setStyleSheet(AdjustmentToolbarStyle(dark));
    const QString chromeStyle = AdjustmentChromeStyle(dark);
    if (styleSheet() != chromeStyle) setStyleSheet(chromeStyle);
    const auto palette = AdjustmentPalette(dark);
    if (m_Editor) m_Editor->SetPalette(palette);
    if (m_RawSourceView) m_RawSourceView->SetPalette(palette);
    if (m_ReportHighlighter) m_ReportHighlighter->rehighlight();
    if (m_ResultPlan) m_ResultPlan->SetPalette(palette);
    if (m_TextStatus && m_TextStatusIsError)
      m_TextStatus->setStyleSheet("color:" + palette.error.name());
    if (m_RefractionWarning) m_RefractionWarning->setStyleSheet("color:" + QString(QtAccentFor(dark).warn) + ";");
    if (m_Residuals) {
      const QColor warning(QtAccentFor(dark).warn);
      for (int row = 0; row < m_Residuals->rowCount(); ++row) {
        const auto* flag = m_Residuals->item(row, 5);
        if (!flag || flag->text().isEmpty()) continue;
        for (int column = 0; column < m_Residuals->columnCount(); ++column)
          if (auto* item = m_Residuals->item(row, column)) item->setForeground(warning);
      }
    }
    for (auto* action : findChildren<QAction*>())
      if (action->property("cadIcon").isValid())
        action->setIcon(CadCommandIcon(action->property("cadIcon").toString()));
    RefreshOptionsBar();
    RefreshDashboard();
    RefreshRawObservations();
    m_Toast->Restyle();
    UpdateSettingsDraftActions();
  }
  // The drawing's units or coordinate system may have changed while another window was in front.
  if (event->type() == QEvent::ActivationChange && isActiveWindow()) RefreshOptionsBar();
}

void AdjustmentWindow::Import() {
  if (IsBusy()) return;
  const QStringList paths = QFileDialog::getOpenFileNames(this, "Import observations", {},
      "Survey observations (*.gstrav *.gsdat *.gstc *.fbk *.dat *.rw5 *.jxl *.xml);;All files (*)");
  if (!paths.isEmpty()) OpenPaths(paths);
}

namespace {
bool IsRawTraverseFile(const QString& path) {
  const QString suffix = QFileInfo(path).suffix().toLower();
  return suffix == "fbk" || suffix == "dat" || suffix == "rw5" || suffix == "jxl" || suffix == "xml";
}

bool HasImportedNetwork(const TraverseData& data) {
  return !data.networkStations.empty() || !data.networkAngles.empty() || !data.networkDists.empty() ||
         !data.networkAzimuths.empty() || !data.networkElevDiffs.empty() || !data.networkZeniths.empty() ||
         !data.networkDirections.empty();
}
}  // namespace

/// Raw files add to the traverse; a saved one replaces it.
void AdjustmentWindow::OpenPaths(const QStringList& paths) {
  if (IsBusy()) { statusBar()->showMessage("Wait for the adjustment to finish first."); return; }
  if (std::all_of(paths.begin(), paths.end(), IsRawTraverseFile)) {
    QStringList failures;
    if (ImportFiles(paths, failures) == 0 && !failures.isEmpty()) QMessageBox::warning(this, "Import observations", failures.join("\n"));
    return;
  }
  if (paths.size() > 1) { QMessageBox::information(this, "Open traverse", "Open one saved traverse at a time."); return; }
  if (!ConfirmDiscard()) return;
  QString error;
  if (!LoadFile(paths.front(), error)) QMessageBox::warning(this, "Open traverse", error);
}

void AdjustmentWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls() && !IsBusy()) event->acceptProposedAction();
}

void AdjustmentWindow::dropEvent(QDropEvent* event) {
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls()) if (url.isLocalFile()) paths << url.toLocalFile();
  if (paths.isEmpty()) return;
  event->acceptProposedAction();
  OpenPaths(paths);
}

bool AdjustmentWindow::LoadFile(const QString& path, QString& reason) {
  if (IsBusy()) { reason = "An adjustment is running."; return false; }
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (IsRawTraverseFile(path)) {
    QStringList failures;
    if (ImportFiles({path}, failures) > 0) return true;
    reason = failures.join("\n");
    return false;
  }
  TraverseData data;
  LsaWeights weights;  // not the open job's: a file reads the same whatever was open before it
  std::string error;
  const QByteArray utf8 = path.toUtf8();
  bool ok = false;
  if (suffix == "gstrav") ok = LoadTraverseDataFile(utf8.toStdString(), data, weights, error);
  else {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) ok = ParseTraverseCommandText(file.readAll().toStdString(), data, weights, error);
    else error = file.errorString().toUtf8().toStdString();
  }
  if (!ok) { reason = QString::fromUtf8(error.c_str()); return false; }
  // A job saved in another drawing's unit comes in as this drawing's, the same lengths on the ground.
  if (suffix == "gstrav" && data.unitKnown) {
    const double factor = TraverseConvertImportedUnits(data, MetersPerTraverseUnit(m_State));
    for (double* length : {&weights.sigmaDistConstFt, &weights.sigmaVertConstFt, &weights.sigmaLevelFt, &weights.centeringInstrumentFt,
                           &weights.centeringTargetFt, &weights.centeringVerticalFt})
      *length *= factor;
    if (factor != 1.0)
      m_Log.push_back("TRAVERSE — the job was saved in another unit; its lengths were converted to this drawing's (1 unit = " +
                      FormatLinear(factor, 6) + " here).");
  }
  data.unitKnown = true;
  m_Data = data; m_Weights = weights;
  ResetSettingsDraft();  // or Apply would store the last job's settings in this one (issue #1908)
  m_SyncingOptions = true;
  m_CurvRefr->setChecked(data.applyCurvRefCorr);
  FillBox(*m_RefractionK, data.refractionCoeff);
  m_SyncingOptions = false;
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(data, weights).c_str()));
  m_SourceText = m_SavedText = m_Editor->toPlainText();
  m_Path = suffix == "gstrav" || suffix == "gstc" || suffix == "gsdat" ? path : QString{};
  m_Imported = m_Path.isEmpty();
  if (suffix == "gstrav") m_State.traverseFilePath = path.toUtf8().toStdString();
  else if (suffix == "gsdat") m_State.traverseGsdatFilePath = path.toUtf8().toStdString();
  m_Coordinates->setRowCount(0); m_Residuals->setRowCount(0);
    SetAdjustmentMessage(m_Output, "Loaded " + path + "\nSave as .gstrav to retain raw measurement sets.");
  ForgetView();
  RefreshImportedFiles();
  RefreshRawSourceView();
  setWindowModified(HasUnsavedChanges());
  ValidateNow();
  ResetEdits();
  if (m_ResultPlan) m_ResultPlan->ZoomExtents();
  return true;
}

/// Another job is on screen, so nothing picked or folded in the last one applies.
void AdjustmentWindow::ForgetView() {
  m_SelectedSetup = -1;
  m_CollapsedSetups.clear();
  m_FitHistory.clear();
}

int AdjustmentWindow::ImportFiles(const QStringList& paths, QStringList& failures) {
  failures.clear();
  if (paths.isEmpty()) return 0;
  if (IsBusy()) { failures.push_back("An adjustment is running."); return 0; }
  QString parseError;
  if (!ParseEditor(parseError)) { failures.push_back(parseError); return 0; }

  int importedCount = 0;
  std::size_t totalLegs = 0;
  for (const QString& path : paths) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    const QByteArray utf8 = path.toUtf8();
    TraverseData imported;
    std::string reason;
    bool ok = false;
    const char* format = "raw traverse";
    if (suffix == "fbk") { ok = ImportTraverseMeasurements("fbk", utf8.constData(), imported, reason); format = "FBK"; }
    else if (suffix == "dat") { ok = ImportTraverseMeasurements("dat", utf8.constData(), imported, reason); format = "STAR*NET"; }
    else if (suffix == "rw5") { ok = ImportTraverseMeasurements("rw5", utf8.constData(), imported, reason); format = "RW5"; }
    else if (suffix == "jxl" || suffix == "xml") { ok = ImportTraverseMeasurements("jxl", utf8.constData(), imported, reason); format = "JobXML"; }
    else reason = "Unsupported raw traverse file type.";

    if (ok && (HasImportedNetwork(m_Data) ||
               (HasImportedNetwork(imported) && (!m_Data.legs.empty() || !m_Data.sideShots.empty() || !m_Data.gpsVectors.empty())))) {
      ok = false;
      reason = "Import network observations into an empty session. The current observations have been kept.";
    }

    if (!ok) {
      const QString message = QString("%1 — %2").arg(path, QString::fromUtf8(reason.c_str()));
      failures.push_back(message);
      m_ImportedFiles->parentWidget()->show();
      auto* item = new QListWidgetItem("Failed · " + QFileInfo(path).fileName() + " — " + QString::fromUtf8(reason.c_str()), m_ImportedFiles);
      item->setForeground(QColor(176, 55, 48));
      item->setToolTip(message);
      m_Log.push_back("TRAVERSE — " + std::string(format) + " import failed (" + utf8.toStdString() + "): " + reason);
      continue;
    }

    const double drawingUnit = MetersPerTraverseUnit(m_State);
    TraverseConvertImportedUnits(imported, drawingUnit);
    if (!(drawingUnit > 0.0))
      m_Log.push_back("TRAVERSE — this drawing has no unit, so the traverse's lengths are in feet. Set one with UNITS before "
                      "importing to get them in that unit.");
    {
      QFile rawFile(path);
      if (rawFile.open(QIODevice::ReadOnly)) {
        TraverseData::RawSourceFile src;
        src.path = utf8.toStdString();
        src.format = format;
        src.content = rawFile.readAll().toStdString();
        imported.rawSourceFiles.push_back(std::move(src));
      }
    }
    const std::size_t importedLegs = imported.legs.size();
    TraverseAppendImported(m_Data, std::move(imported));
    m_Data.importedFiles.push_back(utf8.toStdString());
    totalLegs += importedLegs;
    ++importedCount;
    auto* item = new QListWidgetItem(QString("%1  ·  %2").arg(QFileInfo(path).fileName()).arg(importedLegs == 1 ? QString("1 setup") : QString("%1 setups").arg(importedLegs)), m_ImportedFiles);
    item->setForeground(QColor(34, 120, 78));
    item->setToolTip(path);
    m_Log.push_back("TRAVERSE — imported " + std::string(format) + " (" + std::to_string(importedLegs) + " legs): " + utf8.toStdString());
  }

  if (importedCount == 0) return 0;
  m_Path.clear();
  m_Imported = true;
  m_Coordinates->setRowCount(0);
  m_Residuals->setRowCount(0);
  SetAdjustmentMessage(m_Output, QString("Imported %1 file(s), %2 leg(s).\nSave as .gstrav to retain raw measurement sets.")
      .arg(importedCount).arg(totalLegs));
  ForgetView();
  RefreshRawSourceView();
  CommitEdit(importedCount == 1 ? "Imported " + QFileInfo(QString::fromUtf8(m_Data.importedFiles.back().c_str())).fileName()
                                : QString("Imported %1 files").arg(importedCount));
  if (HasShots(m_PreviewData)) m_WorkspaceTabs->setCurrentWidget(m_RawObsPage);
  if (m_ResultPlan) m_ResultPlan->ZoomExtents();
  statusBar()->showMessage(QString("Imported %1 raw file(s)%2.").arg(importedCount)
      .arg(failures.isEmpty() ? QString{} : QString("; %1 failed — see Files").arg(failures.size())));
  return importedCount;
}

void AdjustmentWindow::RefreshImportedFiles() {
  m_ImportedFiles->clear();
  m_ImportedFiles->parentWidget()->setVisible(!m_Data.importedFiles.empty());
  for (const std::string& path : m_Data.importedFiles) {
    auto* item = new QListWidgetItem(QFileInfo(QString::fromUtf8(path.c_str())).fileName(), m_ImportedFiles);
    item->setToolTip(QString::fromUtf8(path.c_str()));
  }
}

void AdjustmentWindow::RefreshStationsTable() {
  if (!m_StationsTable) return;
  m_SyncingStations = true;
  if (m_LoopCheck) m_LoopCheck->setChecked(m_PreviewData.isClosedLoop);
  if (m_EndControlCheck) {
    m_EndControlCheck->setChecked(m_PreviewData.hasEndCoordinates);
    m_EndControlCheck->setEnabled(!IsBusy() && !m_PreviewData.legs.empty());
  }
  if (m_StartBearingEdit && !m_StartBearingEdit->hasFocus()) {
    const bool useDms = !m_AngleFormat || m_AngleFormat->currentIndex() == 0;
    m_StartBearingEdit->setText(m_PreviewData.hasStartBearing ? FormatAngleDisplay(m_PreviewData.startBearingDeg, useDms) : QString());
  }
  m_StationsTable->setRowCount(0);
  const bool hasLsa = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  const auto& res = m_State.traverseLsaResult;
  auto lookupAdj = [&](int sid, double* e, double* n, double* z, bool* hasZ) -> bool {
    if (!hasLsa) return false;
    for (std::size_t i = 0; i < res.stationIds.size(); ++i) {
      if (res.stationIds[i] != sid) continue;
      *e = res.adjEasting[i]; *n = res.adjNorthing[i];
      *hasZ = TraverseAdjustmentHasElevations(res) && i < res.adjElevation.size();
      *z = *hasZ ? res.adjElevation[i] : 0.0;
      return true;
    }
    return false;
  };
  auto appendStationRow = [&](int sid, int kind, int netIdx, const QString& role,
                              double e, double n, double z, bool hasZ, const QString& fixStr, bool editableCoords) {
    const int row = m_StationsTable->rowCount();
    m_StationsTable->insertRow(row);
    double ae = 0, an = 0, az = 0;
    bool hasAz = false;
    const bool gotAdj = lookupAdj(sid, &ae, &an, &az, &hasAz);
    const QString adjStr = gotAdj
        ? (hasAz ? QString("%1, %2, %3").arg(FormatTableNumber(ae, 4), FormatTableNumber(an, 4), FormatTableNumber(az, 4))
                 : QString("%1, %2").arg(FormatTableNumber(ae, 4), FormatTableNumber(an, 4)))
        : QStringLiteral("--");
    const QString shiftStr = gotAdj
        ? (hasAz ? QString("%1, %2, %3").arg(FormatTableNumber(ae - e, 4), FormatTableNumber(an - n, 4), FormatTableNumber(az - z, 4))
                 : QString("%1, %2").arg(FormatTableNumber(ae - e, 4), FormatTableNumber(an - n, 4)))
        : QStringLiteral("--");
    const QStringList cells = {
        FormatStationLabel(m_PreviewData, sid), role,
        FormatTableNumber(e, 4), FormatTableNumber(n, 4), hasZ ? FormatTableNumber(z, 4) : QStringLiteral("--"),
        fixStr, adjStr, shiftStr};
    for (int col = 0; col < cells.size(); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      if (col == 0) {
        item->setData(Qt::UserRole, sid);
        item->setData(Qt::UserRole + 1, kind);
        item->setData(Qt::UserRole + 2, netIdx);
      }
      const bool canEdit = editableCoords && (col >= 2 && col <= 4);
      if (!canEdit) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
      m_StationsTable->setItem(row, col, item);
    }
  };
  std::set<int> listed;
  if (!m_PreviewData.legs.empty() || m_PreviewData.networkStations.empty()) {
    listed.insert(m_PreviewData.startStationId);
    appendStationRow(m_PreviewData.startStationId, 0, -1, "Start (Control)",
                     m_PreviewData.startEasting, m_PreviewData.startNorthing, m_PreviewData.startElevation, true, "Fixed (E, N, Z)", true);
  }
  // Include first-setup backsight monument when it has measured backsight observations.
  if (!m_PreviewData.legs.empty()) {
    const TraverseLeg& leg0 = m_PreviewData.legs.front();
    if (leg0.backsightStationId != 0 && !listed.count(leg0.backsightStationId) && !leg0.backsightRawSets.empty() && m_PreviewData.hasStartBearing) {
      double hdSum = 0.0, dzSum = 0.0; int cnt = 0;
      const double sc = m_PreviewData.applyScaleFactor ? m_PreviewData.scaleFactor : 1.0;
      for (const TraverseMeasSet& ms : leg0.backsightRawSets) {
        auto acc = [&](bool has, bool en, double sd, double va, bool hpc, double pc, bool hht, double ht) {
          if (!has || !en || sd <= 0.0) return;
          const double csd = sd + (hpc ? pc : 0.0), vr = va * (3.14159265358979323846 / 180.0);
          hdSum += csd * std::sin(vr) * sc;
          dzSum += csd * std::cos(vr) + ((leg0.hasInstrumentHeight && hht) ? (leg0.instrumentHeight - ht) : 0.0);
          ++cnt;
        };
        acc(ms.hasF1 && ms.f1HasZenith, ms.f1Enabled, ms.f1Sd, ms.f1VaDec, ms.hasF1PrismConstant, ms.f1PrismConstant, ms.hasF1TargetHeight, ms.f1TargetHeight);
        acc(ms.hasF2 && ms.f2HasZenith, ms.f2Enabled, ms.f2Sd, 360.0 - ms.f2VaDec, ms.hasF2PrismConstant, ms.f2PrismConstant, ms.hasF2TargetHeight, ms.f2TargetHeight);
      }
      if (cnt > 0) {
        listed.insert(leg0.backsightStationId);
        const double azR = m_PreviewData.startBearingDeg * (3.14159265358979323846 / 180.0);
        appendStationRow(leg0.backsightStationId, 5, -1, "Backsight (Az ref)",
                         m_PreviewData.startEasting + (hdSum / cnt) * std::sin(azR),
                         m_PreviewData.startNorthing + (hdSum / cnt) * std::cos(azR),
                         m_PreviewData.startElevation + (dzSum / cnt), true, "Free (Az fixed)", false);
      }
    }
  }
  for (std::size_t li = 0; li < m_PreviewData.legs.size(); ++li) {
    const TraverseLeg& leg = m_PreviewData.legs[li];
    if (!listed.insert(leg.stationId).second) continue;
    const bool isEnd = m_PreviewData.hasEndCoordinates && (li + 1 == m_PreviewData.legs.size());
    const double e = isEnd ? m_PreviewData.endEasting : leg.computedEasting;
    const double n = isEnd ? m_PreviewData.endNorthing : leg.computedNorthing;
    const double z = isEnd ? m_PreviewData.endElevation : leg.computedElevation;
    appendStationRow(leg.stationId, isEnd ? 4 : 1, static_cast<int>(li), isEnd ? "End control" : "Traverse",
                     e, n, z, true, isEnd ? "Fixed (E, N, Z)" : "Free (LSA)", isEnd);
  }
  for (std::size_t ni = 0; ni < m_PreviewData.networkStations.size(); ++ni) {
    const NetworkStation& ns = m_PreviewData.networkStations[ni];
    if (!listed.insert(ns.id).second) continue;
    auto fixTag = [](const NetworkComponent& c) {
      return !c.present ? QString("-") : (c.fix == NetworkFix::Fixed ? QString("!") : (c.fix == NetworkFix::Free ? QString("*") : FormatTableNumber(c.stdError, 3)));
    };
    appendStationRow(ns.id, 2, static_cast<int>(ni), "Control",
                     ns.easting.value, ns.northing.value, ns.elevation.value, ns.elevation.present,
                     QString("%1 / %2 / %3").arg(fixTag(ns.easting), fixTag(ns.northing), fixTag(ns.elevation)), true);
  }
  // Group side shots by canonical base name so brace ties (observed from >= 2 setups) appear once as "Brace tie".
  struct SideGroup { int canonId = 0; std::set<int> setups; double sumE = 0, sumN = 0, sumZ = 0; int cnt = 0; bool hasZ = false; bool isCheck = false; };
  std::vector<std::string> groupOrder;
  std::unordered_map<std::string, SideGroup> sideGroups;
  for (const TraverseSideShot& ss : m_PreviewData.sideShots) {
    const std::string base = CanonicalTraverseBaseName(m_PreviewData, ss.stationId, QString::fromUtf8(ss.description.c_str())).toStdString();
    const std::string key = base.empty() ? std::to_string(ss.stationId) : base;
    if (!sideGroups.count(key)) groupOrder.push_back(key);
    SideGroup& g = sideGroups[key];
    if (g.canonId == 0) g.canonId = ss.stationId;
    g.setups.insert(ss.atStationId);
    g.sumE += ss.computedEasting; g.sumN += ss.computedNorthing; g.sumZ += ss.computedElevation;
    ++g.cnt;
    g.hasZ = g.hasZ || ss.hasVertAngle;
    g.isCheck = g.isCheck || ss.isCheckShot;
  }
  for (const std::string& key : groupOrder) {
    const SideGroup& g = sideGroups[key];
    if (!listed.insert(g.canonId).second) continue;
    const bool isBrace = g.setups.size() >= 2;
    const double inv = 1.0 / static_cast<double>(std::max(1, g.cnt));
    appendStationRow(g.canonId, 3, -1,
                     isBrace ? QString("Brace tie (%1 setups)").arg(g.setups.size())
                             : (g.isCheck ? QStringLiteral("Check") : QStringLiteral("Side shot")),
                     g.sumE * inv, g.sumN * inv, g.sumZ * inv, g.hasZ,
                     isBrace ? QStringLiteral("Free (LSA)") : QStringLiteral("Radial (no redundancy)"), false);
  }
  m_SyncingStations = false;
}

void AdjustmentWindow::OnStationCellEdited(int row, int col) {
  if (m_SyncingStations || IsBusy() || !m_StationsTable || col < 2 || col > 4) return;
  QString err;
  if (!ParseEditor(err)) { RefreshStationsTable(); return; }
  auto* key = m_StationsTable->item(row, 0);
  auto* cell = m_StationsTable->item(row, col);
  if (!key || !cell) return;
  bool ok = false;
  const double v = cell->text().trimmed().toDouble(&ok);
  if (!ok || !std::isfinite(v)) { statusBar()->showMessage("Coordinate must be a valid number."); RefreshStationsTable(); return; }
  const int kind = key->data(Qt::UserRole + 1).toInt();
  const int netIdx = key->data(Qt::UserRole + 2).toInt();
  if (kind == 0) {
    if (col == 2) m_Data.startEasting = v;
    else if (col == 3) m_Data.startNorthing = v;
    else if (col == 4) m_Data.startElevation = v;
  } else if (kind == 4) {
    m_Data.hasEndCoordinates = true;
    if (col == 2) m_Data.endEasting = v;
    else if (col == 3) m_Data.endNorthing = v;
    else if (col == 4) m_Data.endElevation = v;
  } else if (kind == 2 && netIdx >= 0 && static_cast<std::size_t>(netIdx) < m_Data.networkStations.size()) {
    NetworkStation& ns = m_Data.networkStations[static_cast<std::size_t>(netIdx)];
    if (col == 2) { ns.easting.value = v; ns.easting.present = true; }
    else if (col == 3) { ns.northing.value = v; ns.northing.present = true; }
    else if (col == 4) { ns.elevation.value = v; ns.elevation.present = true; }
  } else return;
  CommitEdit("Changed a coordinate");
}

void AdjustmentWindow::TriggerAutoAdjustIfEnabled() {
  if (!m_HasEverSolved || !m_AutoAdjustCheck || !m_AutoAdjustCheck->isChecked() || !m_AutoAdjustTimer) return;
  if (m_TextStatusIsError) return;
  if (!CanAdjust()) return;
  m_AutoAdjustTimer->start();
}

void AdjustmentWindow::JumpFromResidualRow(int row) {
  if (!m_Residuals || !m_RawObservations || !m_WorkspaceTabs || !m_RawObsPage || row < 0) return;
  auto* fromItem = m_Residuals->item(row, 1);
  auto* toItem = m_Residuals->item(row, 2);
  if (!fromItem || !toItem) return;
  const int targetFrom = fromItem->data(Qt::UserRole).toInt();
  const int targetTo = toItem->data(Qt::UserRole).toInt();
  const auto* kind = m_Residuals->item(row, 0);
  if (HasNetwork(m_PreviewData) && kind && ShowNetworkLine(targetFrom, targetTo, kind->text())) return;
  ShowSight(targetFrom, targetTo);
}

void AdjustmentWindow::OnRawObservationEdited(int row, int col) {
  if (m_SyncingRawTable || IsBusy() || !m_RawObservations) return;
  if (col == 2 || col == 3 || col == 13) return;
  QString parseError;
  if (!ParseEditor(parseError)) {
    statusBar()->showMessage("Fix command syntax before editing raw observations: " + parseError);
    RefreshRawObservations();
    return;
  }
  auto* keyItem = m_RawObservations->item(row, 0);
  auto* editedItem = m_RawObservations->item(row, col);
  if (!keyItem || !editedItem || col >= 13) return;

  const int roleKind = keyItem->data(Qt::UserRole).toInt();
  const std::size_t parentIdx = static_cast<std::size_t>(keyItem->data(Qt::UserRole + 1).toULongLong());
  const std::size_t setIdx = static_cast<std::size_t>(keyItem->data(Qt::UserRole + 2).toULongLong());
  const bool isF2 = keyItem->data(Qt::UserRole + 3).toBool();

  std::vector<TraverseMeasSet>* setsPtr = nullptr;
  TraverseLeg* legPtr = nullptr;
  TraverseSideShot* sidePtr = nullptr;
  if (roleKind == kObsRoleLeg && parentIdx < m_Data.legs.size()) {
    legPtr = &m_Data.legs[parentIdx];
    setsPtr = &legPtr->rawSets;
  } else if (roleKind == kObsRoleBacksight && parentIdx < m_Data.legs.size()) {
    legPtr = &m_Data.legs[parentIdx];
    setsPtr = &legPtr->backsightRawSets;
  } else if (roleKind == kObsRoleSideShot && parentIdx < m_Data.sideShots.size()) {
    sidePtr = &m_Data.sideShots[parentIdx];
    setsPtr = &sidePtr->rawSets;
  }
  if (!setsPtr || setIdx >= setsPtr->size()) {
    RefreshRawObservations();
    return;
  }

  TraverseMeasSet& ms = (*setsPtr)[setIdx];
  const QString text = editedItem->text().trimmed();
  const bool nowUsed = editedItem->checkState() == Qt::Checked;

  auto reject = [&](const QString& why) {
    statusBar()->showMessage(why);
    RefreshRawObservations();
  };
  auto parseFiniteDouble = [&](double* out) -> bool {
    bool ok = false;
    const double v = text.toDouble(&ok);
    if (!ok || !std::isfinite(v)) return false;
    *out = v;
    return true;
  };
  auto parseAngle = [&](double* out) -> bool {
    double deg = 0.0;
    if (!TraverseParseAngle(text.toUtf8().toStdString(), &deg) || !std::isfinite(deg)) return false;
    *out = deg;
    return true;
  };

  switch (col) {
    case 0: {  // Use (On/Off) checkbox
      bool& cur = isF2 ? ms.f2Enabled : ms.f1Enabled;
      if (nowUsed == cur) return;
      cur = nowUsed;
      break;
    }
    case 1: {  // Use Z (vertical) checkbox
      bool& cur = isF2 ? ms.f2UseZ : ms.f1UseZ;
      if (nowUsed == cur) return;
      cur = nowUsed;
      break;
    }
    case 4: {  // Set number
      bool ok = false;
      const int newSetNo = text.toInt(&ok);
      if (!ok || newSetNo <= 0) { reject("Set number must be a positive integer."); return; }
      const int oldSetNo = ms.setNo > 0 ? ms.setNo : static_cast<int>(setIdx) + 1;
      if (newSetNo == oldSetNo) { ms.setNo = newSetNo; break; }
      TraverseMeasSet* dest = nullptr;
      for (TraverseMeasSet& candidate : *setsPtr) {
        if (candidate.setNo == newSetNo) { dest = &candidate; break; }
      }
      if (dest && ((isF2 && dest->hasF2) || (!isF2 && dest->hasF1))) {
        reject(QString("Set %1 already has an %2 observation.").arg(newSetNo).arg(isF2 ? "F2" : "F1"));
        return;
      }
      if (!dest) {
        TraverseMeasSet added;
        added.setNo = newSetNo;
        setsPtr->push_back(added);
        dest = &setsPtr->back();
      }
      TraverseMeasSet& src = (*setsPtr)[setIdx];
      if (src.sourceFileIndex >= 0) dest->sourceFileIndex = src.sourceFileIndex;
      if (isF2) {
        dest->hasF2 = true; dest->f2Enabled = src.f2Enabled; dest->f2UseZ = src.f2UseZ; dest->f2SourceLine = src.f2SourceLine;
        dest->f2HasZenith = src.f2HasZenith;
        dest->hasF2InstrumentHeight = src.hasF2InstrumentHeight; dest->f2InstrumentHeight = src.f2InstrumentHeight;
        dest->f2HzDec = src.f2HzDec; dest->f2VaDec = src.f2VaDec; dest->f2Sd = src.f2Sd;
        dest->hasF2TargetHeight = src.hasF2TargetHeight; dest->f2TargetHeight = src.f2TargetHeight;
        dest->hasF2PrismConstant = src.hasF2PrismConstant; dest->f2PrismConstant = src.f2PrismConstant;
        src.hasF2 = false;
      } else {
        dest->hasF1 = true; dest->f1Enabled = src.f1Enabled; dest->f1UseZ = src.f1UseZ; dest->f1SourceLine = src.f1SourceLine;
        dest->f1HasZenith = src.f1HasZenith;
        dest->hasF1InstrumentHeight = src.hasF1InstrumentHeight; dest->f1InstrumentHeight = src.f1InstrumentHeight;
        dest->f1HzDec = src.f1HzDec; dest->f1VaDec = src.f1VaDec; dest->f1Sd = src.f1Sd;
        dest->hasF1TargetHeight = src.hasF1TargetHeight; dest->f1TargetHeight = src.f1TargetHeight;
        dest->hasF1PrismConstant = src.hasF1PrismConstant; dest->f1PrismConstant = src.f1PrismConstant;
        src.hasF1 = false;
      }
      if (!src.hasF1 && !src.hasF2) setsPtr->erase(setsPtr->begin() + static_cast<std::ptrdiff_t>(setIdx));
      break;
    }
    case 5: {  // Face
      const QString upper = text.toUpper();
      if (upper != "F1" && upper != "F2") { reject("Face must be F1 or F2."); return; }
      const bool targetF2 = (upper == "F2");
      if (targetF2 == isF2) break;
      if (targetF2) {
        if (ms.hasF2) { reject(QString("Set %1 already has an F2 observation.").arg(ms.setNo)); return; }
        ms.hasF2 = true; ms.f2Enabled = ms.f1Enabled; ms.f2UseZ = ms.f1UseZ; ms.f2SourceLine = ms.f1SourceLine;
        ms.f2HasZenith = ms.f1HasZenith;
        ms.hasF2InstrumentHeight = ms.hasF1InstrumentHeight; ms.f2InstrumentHeight = ms.f1InstrumentHeight;
        ms.f2HzDec = ms.f1HzDec; ms.f2VaDec = ms.f1VaDec; ms.f2Sd = ms.f1Sd;
        ms.hasF2TargetHeight = ms.hasF1TargetHeight; ms.f2TargetHeight = ms.f1TargetHeight;
        ms.hasF2PrismConstant = ms.hasF1PrismConstant; ms.f2PrismConstant = ms.f1PrismConstant;
        ms.hasF1 = false;
      } else {
        if (ms.hasF1) { reject(QString("Set %1 already has an F1 observation.").arg(ms.setNo)); return; }
        ms.hasF1 = true; ms.f1Enabled = ms.f2Enabled; ms.f1UseZ = ms.f2UseZ; ms.f1SourceLine = ms.f2SourceLine;
        ms.f1HasZenith = ms.f2HasZenith;
        ms.hasF1InstrumentHeight = ms.hasF2InstrumentHeight; ms.f1InstrumentHeight = ms.f2InstrumentHeight;
        ms.f1HzDec = ms.f2HzDec; ms.f1VaDec = ms.f2VaDec; ms.f1Sd = ms.f2Sd;
        ms.hasF1TargetHeight = ms.hasF2TargetHeight; ms.f1TargetHeight = ms.f2TargetHeight;
        ms.hasF1PrismConstant = ms.hasF2PrismConstant; ms.f1PrismConstant = ms.f2PrismConstant;
        ms.hasF2 = false;
      }
      break;
    }
    case 6: {  // Hz circle
      double deg = 0.0;
      if (!parseAngle(&deg)) { reject("Invalid horizontal circle reading."); return; }
      (isF2 ? ms.f2HzDec : ms.f1HzDec) = TraverseNormBearing(deg);
      break;
    }
    case 7: {  // Slope distance
      double sd = 0.0;
      if (!text.isEmpty() && (!parseFiniteDouble(&sd) || sd < 0.0)) { reject("Slope distance must be a non-negative number."); return; }
      (isF2 ? ms.f2Sd : ms.f1Sd) = sd;
      break;
    }
    case 8: {  // Zenith angle
      double va = 0.0;
      if (!text.isEmpty() && !parseAngle(&va)) { reject("Invalid zenith angle."); return; }
      (isF2 ? ms.f2HasZenith : ms.f1HasZenith) = !text.isEmpty();
      (isF2 ? ms.f2VaDec : ms.f1VaDec) = va;
      break;
    }
    case 9: {  // Instrument height
      double hi = 0.0;
      if (!text.isEmpty() && !parseFiniteDouble(&hi)) { reject("Instrument height must be a number."); return; }
      (isF2 ? ms.hasF2InstrumentHeight : ms.hasF1InstrumentHeight) = !text.isEmpty();
      (isF2 ? ms.f2InstrumentHeight : ms.f1InstrumentHeight) = hi;
      break;
    }
    case 10: {  // Target / rod height
      if (text.isEmpty()) {
        if (isF2) { ms.hasF2TargetHeight = false; ms.f2TargetHeight = 0.0; }
        else { ms.hasF1TargetHeight = false; ms.f1TargetHeight = 0.0; }
      } else {
        double ht = 0.0;
        if (!parseFiniteDouble(&ht)) { reject("Target/rod height must be a number."); return; }
        if (isF2) { ms.hasF2TargetHeight = true; ms.f2TargetHeight = ht; }
        else { ms.hasF1TargetHeight = true; ms.f1TargetHeight = ht; }
      }
      break;
    }
    case 11: {  // Prism constant (supports optional 'mm' suffix)
      if (text.isEmpty()) {
        if (isF2) { ms.hasF2PrismConstant = false; ms.f2PrismConstant = 0.0; }
        else { ms.hasF1PrismConstant = false; ms.f1PrismConstant = 0.0; }
      } else {
        double pc = 0.0;
        if (!ParseLength(text, true, &pc)) { reject("Prism constant must be a number, such as -0.1 or -17mm."); return; }
        if (isF2) { ms.hasF2PrismConstant = true; ms.f2PrismConstant = pc; }
        else { ms.hasF1PrismConstant = true; ms.f1PrismConstant = pc; }
      }
      break;
    }
    case 12: {  // BS circle
      if (roleKind == kObsRoleBacksight) return;
      if (text.isEmpty()) {
        if (legPtr) { legPtr->hasBacksightCircle = false; legPtr->backsightCircleDeg = 0.0; }
        else if (sidePtr) { sidePtr->hasBacksightCircle = false; sidePtr->backsightCircleDeg = 0.0; }
      } else {
        double deg = 0.0;
        if (!parseAngle(&deg)) { reject("Invalid backsight circle angle."); return; }
        if (legPtr) { legPtr->backsightCircleDeg = TraverseNormBearing(deg); legPtr->hasBacksightCircle = true; }
        else if (sidePtr) { sidePtr->backsightCircleDeg = TraverseNormBearing(deg); sidePtr->hasBacksightCircle = true; }
      }
      break;
    }
    default:
      return;
  }

  ReduceParent(roleKind, parentIdx);
  const char* const names[] = {nowUsed ? "Included 1 shot" : "Omitted 1 shot", nowUsed ? "Using Z on 1 shot" : "Ignoring Z on 1 shot", "", "",
                               "Changed a set number", "Changed a face", "Changed a direction", "Changed a distance", "Changed a zenith",
                               "Changed the HI", "Changed a rod height", "Changed a prism constant", "Changed a backsight circle"};
  CommitEdit(names[col]);
}

void AdjustmentWindow::AddRawObservation() {
  if (IsBusy()) return;
  QString parseError;
  if (!ParseEditor(parseError)) {
    statusBar()->showMessage("Fix command syntax before adding raw observations: " + parseError);
    return;
  }
  if (m_Data.legs.empty()) {
    statusBar()->showMessage("Declare a leg with STN in Commands before adding raw observations.");
    return;
  }
  int roleKind = kObsRoleLeg;
  std::size_t parentIdx = m_Data.legs.size() - 1;
  bool pairF2OnSelectedSet = false;
  std::size_t selectedSetIdx = 0;
  std::vector<TraverseMeasSet>* setsPtr = &m_Data.legs[parentIdx].rawSets;

  if (m_RawObservations && m_RawObservations->currentRow() >= 0) {
    if (auto* keyItem = m_RawObservations->item(m_RawObservations->currentRow(), 0)) {
      const int selRole = keyItem->data(Qt::UserRole).toInt();
      const std::size_t selParent = static_cast<std::size_t>(keyItem->data(Qt::UserRole + 1).toULongLong());
      const std::size_t selSet = static_cast<std::size_t>(keyItem->data(Qt::UserRole + 2).toULongLong());
      std::vector<TraverseMeasSet>* candidate = nullptr;
      if (selRole == kObsRoleLeg && selParent < m_Data.legs.size()) candidate = &m_Data.legs[selParent].rawSets;
      else if (selRole == kObsRoleBacksight && selParent < m_Data.legs.size()) candidate = &m_Data.legs[selParent].backsightRawSets;
      else if (selRole == kObsRoleSideShot && selParent < m_Data.sideShots.size()) candidate = &m_Data.sideShots[selParent].rawSets;
      if (candidate) {
        roleKind = selRole;
        parentIdx = selParent;
        setsPtr = candidate;
        if (selSet < setsPtr->size() && (*setsPtr)[selSet].hasF1 && !(*setsPtr)[selSet].hasF2) {
          pairF2OnSelectedSet = true;
          selectedSetIdx = selSet;
        }
      }
    }
  }

  if (pairF2OnSelectedSet) {
    TraverseMeasSet& ms = (*setsPtr)[selectedSetIdx];
    ms.hasF2 = true;
    ms.f2Enabled = true;
    ms.f2HzDec = TraverseNormBearing(ms.f1HzDec + 180.0);
    ms.f2VaDec = 360.0 - ms.f1VaDec;
    ms.f2Sd = ms.f1Sd;
    ms.hasF2TargetHeight = ms.hasF1TargetHeight;
    ms.f2TargetHeight = ms.f1TargetHeight;
    ms.hasF2PrismConstant = ms.hasF1PrismConstant;
    ms.f2PrismConstant = ms.f1PrismConstant;
  } else {
    int maxSet = 0;
    for (const TraverseMeasSet& existing : *setsPtr) maxSet = std::max(maxSet, existing.setNo);
    TraverseMeasSet ms;
    ms.setNo = maxSet + 1;
    ms.hasF1 = true;
    ms.f1Enabled = true;
    if (roleKind == kObsRoleLeg) {
      const TraverseLeg& leg = m_Data.legs[parentIdx];
      ms.f1HzDec = leg.hasHorizAngle ? TraverseNormBearing(leg.horizAngleDeg + (leg.hasBacksightCircle ? leg.backsightCircleDeg : 0.0)) : 0.0;
      ms.f1Sd = leg.hasSlopeDist ? leg.slopeDist : 0.0;
      ms.f1VaDec = (leg.hasVertAngle && leg.isZenithAngle) ? leg.vertAngleDeg : 90.0;
    } else if (roleKind == kObsRoleBacksight) {
      const TraverseLeg& leg = m_Data.legs[parentIdx];
      ms.f1HzDec = leg.hasBacksightCircle ? leg.backsightCircleDeg : 0.0;
      ms.f1VaDec = 90.0;
    } else if (roleKind == kObsRoleSideShot) {
      const TraverseSideShot& ss = m_Data.sideShots[parentIdx];
      ms.f1HzDec = ss.hasHorizAngle ? TraverseNormBearing(ss.horizAngleDeg + (ss.hasBacksightCircle ? ss.backsightCircleDeg : 0.0)) : 0.0;
      ms.f1Sd = ss.hasSlopeDist ? ss.slopeDist : 0.0;
      ms.f1VaDec = (ss.hasVertAngle && ss.isZenithAngle) ? ss.vertAngleDeg : 90.0;
    }
    setsPtr->push_back(ms);
  }
  ReduceParent(roleKind, parentIdx);
  CommitEdit(pairF2OnSelectedSet ? "Added an F2 shot" : "Added a shot");
}

void AdjustmentWindow::Calculate() {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) { SetAdjustmentMessage(m_Output, error); return; }
  ApplyOptionsToData();
  m_ScaleNote = ApplyResolvedScale();
  RefreshOptionsBar();
  m_ResultDrawingUid = m_State.activeDrawingIdx > 0 ? m_State.drawingTabs[m_State.activeDrawingIdx].uid : 0;
  m_CancelRequested = std::make_shared<std::atomic<bool>>(false);
  SetBusy(true);
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  const auto cancelRequested = m_CancelRequested;
  m_Work = std::async(std::launch::async, [data = m_Data, weights = m_Weights, cancelRequested]() mutable {
    ComputeTraverse(data);
    auto result = ComputeTraverseLeastSquares(data, weights, cancelRequested.get());
    return std::make_pair(std::move(data), std::move(result));
  });
  SetAdjustmentMessage(m_Output, "Computing adjustment...");
  RefreshDashboard();
  m_Poll->start();
}

void AdjustmentWindow::PollCalculation() {
  if (!m_Work.valid() || m_Work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  m_Poll->stop();
  bool wasAuto = false;
  try {
    auto completed = m_Work.get();
    const bool cancelled = (m_CancelRequested && m_CancelRequested->load(std::memory_order_acquire)) || completed.second.cancelled;
    m_CancelRequested.reset();
    if (cancelled) {
      m_State.traverseLsaComputed = false;
      m_State.traverseLsaAccepted = false;
      SetAdjustmentMessage(m_Output, "Adjustment cancelled. No partial results were kept.");
      m_Log.push_back("TRAVERSE: adjustment cancelled; no partial results were kept.");
      SetBusy(false);
      ValidateNow();
      return;
    }
    m_Data = std::move(completed.first);
    m_State.traverseLsaResult = std::move(completed.second);
    m_State.traverseData = m_Data;
    m_State.traverseLsaWeights = m_Weights;
    m_State.traverseLsaComputed = true;
    wasAuto = m_AutoTriggeredRun;
    if (m_State.traverseLsaResult.ok) m_FitHistory.push_back(m_State.traverseLsaResult.refStdDev);
    PresentResult();
  } catch (const std::exception& error) {
    m_CancelRequested.reset();
    m_State.traverseLsaComputed = false;
    SetAdjustmentMessage(m_Output, QString("TRAVERSE: adjustment failed: ") + QString::fromUtf8(error.what()));
    m_Log.push_back("TRAVERSE: adjustment failed: " + std::string(error.what()));
  }
  SetBusy(false);
  ValidateNow();  // the plan and summary take the finished result
  if (!m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) return;
  m_ResultPlan->PlaySettle(wasAuto ? 600 : 1100);
  if (wasAuto && m_FitBefore > 0.0)
    m_Toast->SetText(QString("%1  \u00B7  fit %2 \u2192 %3").arg(m_ToastText, FormatTableNumber(m_FitBefore, 2),
                                                             FormatTableNumber(m_State.traverseLsaResult.refStdDev, 2)));
}

void AdjustmentWindow::PresentResult() {
  m_HasEverSolved = true;
  const bool keepCurrentTab = m_AutoTriggeredRun;
  m_AutoTriggeredRun = false;
  if (!keepCurrentTab && m_WorkspaceTabs && m_ResultsTabs) m_WorkspaceTabs->setCurrentWidget(m_ResultsTabs);
  const auto& result = m_State.traverseLsaResult;
  m_State.traverseLsaAccepted = false;
  m_Log.push_back(result.message);
  QString report = QString::fromUtf8(traverserpt::BuildReportText(m_Data, m_Weights, result, "",
      CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits)).c_str());
  if (!m_ScaleNote.isEmpty()) report = "Scale factor not applied (computed unscaled): " + m_ScaleNote + "\n\n" + report;
  m_Output->setLineWrapMode(QPlainTextEdit::NoWrap);
  m_Output->setPlainText(report);
  QTextCursor resultsHeading = m_Output->document()->find("Adjustment Results");
  if (!resultsHeading.isNull()) {
    resultsHeading.clearSelection();
    m_Output->setTextCursor(resultsHeading);
    m_Output->centerCursor();
  }
  m_Coordinates->setRowCount(static_cast<int>(result.stationIds.size()));
  for (int row = 0; row < static_cast<int>(result.stationIds.size()); ++row) {
    const int sid = result.stationIds[row];
    double unadjE = 0.0, unadjN = 0.0;
    bool hasUnadj = false;
    // A network has no starting station of its own: every point's first position is in networkStations.
    if (sid == m_Data.startStationId && !HasNetwork(m_Data)) { unadjE = m_Data.startEasting; unadjN = m_Data.startNorthing; hasUnadj = true; }
    else {
      for (const TraverseLeg& l : m_Data.legs) {
        if (l.stationId == sid && l.computed) { unadjE = l.computedEasting; unadjN = l.computedNorthing; hasUnadj = true; break; }
      }
      if (!hasUnadj) {
        for (const NetworkStation& ns : m_Data.networkStations) {
          if (ns.id == sid && ns.easting.present && ns.northing.present) {
            unadjE = ns.easting.value; unadjN = ns.northing.value; hasUnadj = true; break;
          }
        }
      }
    }
    const QString dEStr = hasUnadj ? FormatTableNumber(result.adjEasting[row] - unadjE, 4) : QStringLiteral("--");
    const QString dNStr = hasUnadj ? FormatTableNumber(result.adjNorthing[row] - unadjN, 4) : QStringLiteral("--");
    QString ellStr = QStringLiteral("--");
    if (static_cast<std::size_t>(row) < result.stationSemiMajorFt.size() &&
        static_cast<std::size_t>(row) < result.stationSemiMinorFt.size() &&
        static_cast<std::size_t>(row) < result.stationEllipseAzimuthDeg.size()) {
      const double a = result.stationSemiMajorFt[row];
      const double b = result.stationSemiMinorFt[row];
      if (a > 1e-9 || b > 1e-9)
        ellStr = QString("%1 \u00D7 %2 @ %3\u00B0").arg(FormatTableNumber(a, 4), FormatTableNumber(b, 4), FormatTableNumber(result.stationEllipseAzimuthDeg[row], 1));
      else
        ellStr = QStringLiteral("Fixed");
    }
    const QStringList cells = {FormatStationLabel(m_Data, sid),
        QString::fromStdString(FormatLinear(result.adjEasting[row], 4)), QString::fromStdString(FormatLinear(result.adjNorthing[row], 4)),
        TraverseAdjustmentHasElevations(result) && row < static_cast<int>(result.adjElevation.size()) ?
          QString::fromStdString(FormatLinear(result.adjElevation[row], 4)) : "--",
        dEStr, dNStr, ellStr};
    for (int col = 0; col < cells.size(); ++col) m_Coordinates->setItem(row, col, new QTableWidgetItem(cells[col]));
  }
  RefreshResidualsTable();
}

void AdjustmentWindow::RefreshResidualsTable() {
  if (!m_Residuals) return;
  const auto& result = m_State.traverseLsaResult;
  if (!m_State.traverseLsaComputed || !result.ok) {
    m_Residuals->setRowCount(0);
    return;
  }
  const bool sortLargest = m_SortResidualsCheck && m_SortResidualsCheck->isChecked();
  const bool flaggedOnly = m_FlaggedOnlyCheck && m_FlaggedOnlyCheck->isChecked();
  std::vector<std::size_t> order;
  order.reserve(result.measResiduals.size());
  int flaggedCount = 0;
  for (std::size_t i = 0; i < result.measResiduals.size(); ++i) {
    if (result.measResiduals[i].flagged) ++flaggedCount;
    if (!flaggedOnly || result.measResiduals[i].flagged) order.push_back(i);
  }
  if (sortLargest) {
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return std::abs(result.measResiduals[a].stdResidual) > std::abs(result.measResiduals[b].stdResidual);
    });
  }
  if (m_ResidualNote) {
    m_ResidualNote->setText(QString("%1 obs \u00B7 DoF %2 \u00B7 \u03C3\u2080 = %3 \u00B7 %4 flagged (> 3\u03C3). "
                                    "Double-click any row to jump to its observation. Angles/zeniths in arc-sec; distances in %5.")
                                .arg(result.observations).arg(result.redundancy)
                                .arg(FormatTableNumber(result.refStdDev, 3))
                                .arg(flaggedCount).arg(UnitSuffix()));
  }
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QColor warning(QtAccentFor(dark).warn);
  m_Residuals->setRowCount(static_cast<int>(order.size()));
  for (int row = 0; row < static_cast<int>(order.size()); ++row) {
    const auto& residual = result.measResiduals[order[static_cast<std::size_t>(row)]];
    const int fromId = LsaSightFrom(residual);
    const QString fromLbl = fromId > 0 ? FormatStationLabel(m_Data, fromId) : QStringLiteral("--");
    const QStringList cells = {QString::fromUtf8(LsaMeasKindName(residual.kind)),
        fromLbl, FormatStationLabel(m_Data, residual.toStationId),
        QString::number(residual.residual, 'g', 6), QString::number(residual.stdResidual, 'f', 3),
        residual.flagged ? "> 3 sigma" : ""};
    for (int col = 0; col < cells.size(); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      if (col == 1) item->setData(Qt::UserRole, fromId);
      if (col == 2) item->setData(Qt::UserRole, residual.toStationId);
      if (col == 3 || col == 4) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
      if (residual.flagged) item->setForeground(warning);
      m_Residuals->setItem(row, col, item);
    }
  }
}

void AdjustmentWindow::SaveText() {
  Save(true);
}

AdjustmentWindow::~AdjustmentWindow() {
  if (!m_Work.valid()) return;
  try { m_Work.wait(); }
  catch (const std::exception& error) { qWarning() << "Adjustment worker wait failed during shutdown:" << error.what(); }
}

bool AdjustmentWindow::HasUnsavedChanges() const {
  return m_Imported || m_Editor->toPlainText() != m_SavedText;
}

bool AdjustmentWindow::ParseEditor(QString& error) {
  if (m_Editor->toPlainText() == m_SourceText) return true;
  TraverseData data;
  LsaWeights weights = m_Weights;
  std::string reason;
  if (!ParseTraverseCommandText(m_Editor->toPlainText().toUtf8().toStdString(), data, weights, reason)) {
    error = AddAdjustmentDirectiveSuggestion(QString::fromUtf8(reason.c_str())); return false;
  }
  KeepTraverseMetadataFromPrevious(data, m_Data);
  const LsaWeights was = m_Weights;
  m_Data = std::move(data); m_Weights = weights;
  RefreshUneditedSettings(was);
  m_SourceText = m_Editor->toPlainText();
  RecordEdit("Typed commands");
  return true;
}

bool AdjustmentWindow::SaveFile(const QString& path, QString& error) {
  if (IsBusy()) { error = "An adjustment is running."; return false; }
  if (!ParseEditor(error)) return false;
  ApplyOptionsToData();
  ApplyResolvedScale();  // keep the saved factor current; an unresolvable one is saved as 1.0
  if (QFileInfo(path).suffix().compare("gstrav", Qt::CaseInsensitive) == 0) {
    std::string reason;
    if (!SaveTraverseDataFile(path.toUtf8().toStdString(), m_Data, m_Weights, reason)) {
      error = QString::fromUtf8(reason.c_str()); return false;
    }
  } else {
    QSaveFile file(path);
    const QByteArray text = m_Editor->toPlainText().toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
      error = file.errorString(); return false;
    }
  }
  m_Path = path; m_Imported = false;
  m_State.traverseData = m_Data; m_State.traverseLsaWeights = m_Weights;
  if (QFileInfo(path).suffix().compare("gstrav", Qt::CaseInsensitive) == 0)
    m_State.traverseFilePath = path.toUtf8().toStdString();
  else m_State.traverseGsdatFilePath = path.toUtf8().toStdString();
  m_SavedText = m_Editor->toPlainText(); setWindowModified(false);
  const int tab = m_State.activeDrawingIdx;
  if (tab > 0) {
    const auto uid = m_State.drawingTabs[tab].projectUid;
    for (const auto& project : m_State.openProjects)
      if (project.uid == uid && !project.readOnly && projfiles::IsInsideProject(project.project, std::filesystem::path(path.toStdWString())))
        TrackProjectFile(m_State, uid, path.toUtf8().toStdString(), m_Log);
  }
  statusBar()->showMessage("Saved " + path);
  RefreshFilesAndSummary();
  return true;
}

bool AdjustmentWindow::Save(bool saveAs) {
  if (IsBusy()) return false;
  QString path = m_Path;
  if (saveAs || path.isEmpty()) {
    QString filter = "Traverse session (*.gstrav)";
    path = QFileDialog::getSaveFileName(this, "Save traverse", path,
        "Traverse session (*.gstrav);;Command text (*.gsdat)", &filter);
    if (path.isEmpty()) return false;
    if (QFileInfo(path).suffix().isEmpty()) path += filter.contains("gstrav") ? ".gstrav" : ".gsdat";
  }
  QString error;
  if (!SaveFile(path, error)) { QMessageBox::warning(this, "Save traverse", error); return false; }
  return true;
}

bool AdjustmentWindow::ConfirmDiscard() {
  if (!HasUnsavedChanges()) return true;
  const auto answer = QMessageBox::question(this, "Unsaved traverse", "Save the changes to this traverse?",
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  return answer == QMessageBox::Discard || (answer == QMessageBox::Save && Save());
}

void AdjustmentWindow::closeEvent(QCloseEvent* event) {
  if (IsBusy()) { statusBar()->showMessage("Stop the adjustment and wait for it to stop before closing."); event->ignore(); return; }
  if (!ConfirmDiscard()) { event->ignore(); return; }
  event->accept();
}

void AdjustmentWindow::SetBusy(bool busy) {
  m_Editor->setReadOnly(busy);
  if (m_RawObservations)
    m_RawObservations->setEditTriggers(busy ? QAbstractItemView::NoEditTriggers
                                            : (QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed));
  UpdateShotActions();
  UpdateUndoActions();
  if (m_LoopCheck) m_LoopCheck->setEnabled(!busy);
  if (m_EndControlCheck) m_EndControlCheck->setEnabled(!busy && !m_PreviewData.legs.empty());
  if (m_DimMode) m_DimMode->setEnabled(!busy);
  if (m_StartBearingEdit) m_StartBearingEdit->setEnabled(!busy);
  if (m_StationsTable)
    m_StationsTable->setEditTriggers(busy ? QAbstractItemView::NoEditTriggers
                                          : (QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed));
  UpdateSettingsDraftActions();
  m_RunAction->setEnabled(!busy);
  m_StopAction->setEnabled(busy && m_CancelRequested && !m_CancelRequested->load(std::memory_order_acquire));
  const bool solved = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  m_AcceptAction->setEnabled(!busy && solved && !m_State.traverseLsaAccepted);
  m_CommitAction->setEnabled(!busy && solved);
  for (const char* name : {"issue915ExportTxt", "issue915ExportRtf", "issue915ExportPdf"})
    if (auto* exportButton = findChild<QPushButton*>(name)) exportButton->setEnabled(!busy && solved);
}

bool AdjustmentWindow::AcceptResult(QString& error) {
  if (IsBusy() || !m_State.traverseLsaComputed || m_Editor->toPlainText() != m_SourceText) {
    error = "Run an adjustment for the current observations first."; return false;
  }
  std::string reason;
  if (!AcceptTraverseAdjustment(m_Data, m_State.traverseLsaResult, reason)) {
    error = QString::fromUtf8(reason.c_str()); return false;
  }
  m_State.traverseData = m_Data; m_State.traverseLsaAccepted = true;
  m_Log.push_back("TRAVERSE: accepted least-squares adjustment.");
  SetBusy(false);
  statusBar()->showMessage("Adjustment accepted. Commit to drawing to place adjusted stations.");
  RefreshPreview();
  return true;
}

int AdjustmentWindow::CommitToDrawing() {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok || m_Editor->toPlainText() != m_SourceText) return 0;
  const auto activeUid = m_State.activeDrawingIdx > 0 ? m_State.drawingTabs[m_State.activeDrawingIdx].uid : 0;
  if (activeUid != m_ResultDrawingUid) {
    QMessageBox::warning(this, "Commit traverse", "The active drawing changed. Select the original drawing before committing this adjustment.");
    return 0;
  }
  const int count = CommitTraverseToDrawing(m_State, m_Data,
      m_State.traverseLsaAccepted ? &m_State.traverseLsaResult : nullptr, m_Log);
  if (drawingChanged) drawingChanged();
  if (count == 0) {  // REQ-431 clause 7: say why nothing was placed
    const QString why = m_Log.empty() ? QString("No points were placed.") : QString::fromUtf8(m_Log.back().c_str());
    QMessageBox::warning(this, "Commit traverse", why);
    return 0;
  }
  statusBar()->showMessage(QString("Committed %1 points to the drawing.").arg(count));
  return count;
}

void AdjustmentWindow::ExportReport() {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    QMessageBox::information(this, "Export report", "Run a successful adjustment first."); return;
  }
  QString filter = "Text report (*.txt)";
  QString path = QFileDialog::getSaveFileName(this, "Export report", {},
      "Text report (*.txt);;Rich text (*.rtf);;PDF (*.pdf)", &filter);
  if (path.isEmpty()) return;
  if (QFileInfo(path).suffix().isEmpty()) path += filter.contains("pdf") ? ".pdf" : filter.contains("rtf") ? ".rtf" : ".txt";
  QString error;
  if (!ExportReportFile(path, error)) QMessageBox::warning(this, "Export report", error);
}

bool AdjustmentWindow::ExportReportFile(const QString& path, QString& error) {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    error = "Run a successful adjustment before exporting its report.";
    return false;
  }
  const auto report = traverserpt::BuildReportText(m_Data, m_Weights, m_State.traverseLsaResult, "",
      CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  const auto utf8 = path.toUtf8().toStdString();
  const auto suffix = QFileInfo(path).suffix().toLower();
  std::string reason;
  const bool ok = ExportTraverseReport(suffix.toStdString(), utf8, report, reason);
  if (!ok) {
    error = reason.empty() ? "Choose a .txt, .rtf, or .pdf report file." : QString::fromUtf8(reason.c_str());
    return false;
  }
  return true;
}

void AdjustmentWindow::ExportReportAs(const QString& extension) {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    QMessageBox::information(this, "Export report", "Run a successful adjustment first.");
    return;
  }
  const QString ext = extension.toLower();
  const QString filter = ext == "pdf" ? "PDF report (*.pdf)" :
      ext == "rtf" ? "Rich text report (*.rtf)" : "Text report (*.txt)";
  QString path = QFileDialog::getSaveFileName(this, "Export " + ext.toUpper() + " report", {}, filter);
  if (path.isEmpty()) return;
  if (QFileInfo(path).suffix().isEmpty()) path += "." + ext;
  QString error;
  if (!ExportReportFile(path, error)) QMessageBox::warning(this, "Export report", error);
}

void AdjustmentWindow::SyncDimensionChips() { m_DimMode->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0); }

void AdjustmentWindow::ShowSettings() {
  if (m_ContextTabs) m_ContextTabs->setCurrentIndex(1);
}

/// The text changed the settings from \p was: the boxes follow, but for those with an edit not applied yet.
void AdjustmentWindow::RefreshUneditedSettings(const LsaWeights& was) {
  const auto follow = [](QDoubleSpinBox* box, double before, double now) {
    if (box && UneditedOr(before, *box) == before) FillBox(*box, now);
  };
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    follow(m_SettingsWeightEditors[i], was.*kWeightMembers[i], m_Weights.*kWeightMembers[i]);
  follow(findChild<QDoubleSpinBox*>("issue915ConvergenceLimit"), was.convergenceLimit, m_Weights.convergenceLimit);
  follow(findChild<QDoubleSpinBox*>("issue915RefractionCoefficient"), was.refractionCoefficient, m_Weights.refractionCoefficient);
  if (m_SettingsMaxIterations && m_SettingsMaxIterations->value() == was.maxIterations)
    m_SettingsMaxIterations->setValue(m_Weights.maxIterations);
  if (m_SettingsAdjustmentType && m_SettingsAdjustmentType->currentIndex() == (was.adjustmentIs3D ? 1 : 0))
    m_SettingsAdjustmentType->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0);
  UpdateSettingsDraftActions();
}

void AdjustmentWindow::ResetSettingsDraft() {
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    FillBox(*m_SettingsWeightEditors[i], m_Weights.*kWeightMembers[i]);
  if (m_SettingsAdjustmentType) m_SettingsAdjustmentType->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0);
  SyncDimensionChips();
  if (m_SettingsMaxIterations) m_SettingsMaxIterations->setValue(m_Weights.maxIterations);
  if (auto* editor = findChild<QDoubleSpinBox*>("issue915ConvergenceLimit")) FillBox(*editor, m_Weights.convergenceLimit);
  if (auto* editor = findChild<QDoubleSpinBox*>("issue915RefractionCoefficient")) FillBox(*editor, m_Weights.refractionCoefficient);
  if (m_SettingsStatus) { m_SettingsStatus->clear(); m_SettingsStatus->hide(); }
  UpdateSettingsDraftActions();
}

bool AdjustmentWindow::SettingsDraftIsDirty() const {
  const auto* convergence = findChild<QDoubleSpinBox*>("issue915ConvergenceLimit");
  const auto* refraction = findChild<QDoubleSpinBox*>("issue915RefractionCoefficient");
  if (!m_SettingsAdjustmentType || !m_SettingsMaxIterations || !convergence || !refraction ||
      m_SettingsAdjustmentType->currentIndex() != (m_Weights.adjustmentIs3D ? 1 : 0) ||
      m_SettingsMaxIterations->value() != m_Weights.maxIterations ||
      UneditedOr(m_Weights.convergenceLimit, *convergence) != m_Weights.convergenceLimit ||
      UneditedOr(m_Weights.refractionCoefficient, *refraction) != m_Weights.refractionCoefficient)
    return true;
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    if (UneditedOr(m_Weights.*kWeightMembers[i], *m_SettingsWeightEditors[i]) != m_Weights.*kWeightMembers[i]) return true;
  return false;
}

void AdjustmentWindow::UpdateSettingsDraftActions() {
  const bool dirty = SettingsDraftIsDirty();
  if (auto* apply = findChild<QPushButton*>("issue915ApplySettings")) apply->setEnabled(dirty && !IsBusy());
  if (auto* discard = findChild<QPushButton*>("issue915DiscardSettings")) discard->setEnabled(dirty && !IsBusy());
  if (m_SettingsStatus) {
    m_SettingsStatus->setProperty("settingsDraftDirty", dirty);
    if (dirty) {
      const auto& accent = QtAccentFor(!qApp->property("cadLightTheme").toBool());
      const bool dark = !qApp->property("cadLightTheme").toBool();
      m_SettingsStatus->setStyleSheet(QString("color:%1; background:%2; border:1px solid %3; border-radius:4px; padding:3px 7px; font-weight:600;")
          .arg(dark ? accent.link : QStringLiteral("#623500"),
               dark ? accent.tint : QStringLiteral("#fff0d8"),
               dark ? accent.strong : QString(QtAccentFor(dark).strong)));
    }
  }
  if (!m_SettingsStatus) return;
  if (dirty && (m_SettingsStatus->isHidden() || m_SettingsStatus->text().startsWith("Settings applied"))) {
    m_SettingsStatus->setText("Unapplied changes");
    m_SettingsStatus->show();
  } else if (!dirty && m_SettingsStatus->text() == "Unapplied changes") {
    m_SettingsStatus->clear();
    m_SettingsStatus->hide();
    m_SettingsStatus->setStyleSheet({});
  }
}

void AdjustmentWindow::ApplySettingsDraft() {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) {
    m_SettingsStatus->setText("Settings were not applied: " + error);
    m_SettingsStatus->show();
    return;
  }
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    m_Weights.*kWeightMembers[i] = UneditedOr(m_Weights.*kWeightMembers[i], *m_SettingsWeightEditors[i]);
  m_Weights.adjustmentIs3D = m_SettingsAdjustmentType->currentIndex() == 1;
  SyncDimensionChips();
  m_Weights.maxIterations = m_SettingsMaxIterations->value();
  m_Weights.convergenceLimit = UneditedOr(m_Weights.convergenceLimit, *findChild<QDoubleSpinBox*>("issue915ConvergenceLimit"));
  m_Weights.refractionCoefficient = UneditedOr(m_Weights.refractionCoefficient, *findChild<QDoubleSpinBox*>("issue915RefractionCoefficient"));
  m_State.traverseData = m_Data;
  m_State.traverseLsaWeights = m_Weights;
  CommitEdit("Changed the settings");
  m_SettingsStatus->setText("Settings applied. Save .gstrav to keep them.");
  m_SettingsStatus->show();
  SetAdjustmentMessage(m_Output, "Settings changed. Run the adjustment to update the report and plot.");
  UpdateSettingsDraftActions();
}

bool AdjustmentWindow::RunSmokeChecks(QString& error) {
  Calculate();
  if (m_Work.valid()) m_Work.wait();
  PollCalculation();
  const auto& result = m_State.traverseLsaResult;
  if (!result.ok || result.adjClosureLinear >= 0.001 || m_Coordinates->rowCount() == 0 || m_Residuals->rowCount() == 0) {
    error = "Qt adjustment editor failed its closed-loop solve: " + QString::fromUtf8(result.message.c_str());
    return false;
  }
  return true;
}
