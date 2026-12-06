// Issue #813: the Grading Optimization window (Home > Optimize > Grading Optimization).
//
// The solver runs on a worker thread and reports every volume computation it makes. The window plays those steps
// back in order in the views of EditorGradingOptimizerViews.cpp (a 3D view, a plan, a section and a chart of the
// search), with a step table, progress and an estimate of the time left. The pad glides between steps so each move can be followed. Nothing in
// the drawing changes until Apply, which submits GRADINGOPTIMIZE for the same ground, group and target, so the
// typed command and the window share one undoable code path.

#include "EditorGradingOptimizerViews.hpp"
#include "EditorWindow.hpp"
#include "QtAccent.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

namespace {

using namespace gradingopt;
using GoSurvey::Terrain::GradingOptimizationPhase;
using GoSurvey::Terrain::GradingOptimizationPicture;
using GoSurvey::Terrain::GradingOptimizationResult;
using GoSurvey::Terrain::GradingOptimizationStep;

constexpr int kGlideMs = 420;  // how long the pad takes to move to a new step
constexpr int kDwellMs = 360;  // how long a step stays still before the next one

double EaseInOut(double t) {
  t = std::clamp(t, 0.0, 1.0);
  return t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow(-2.0 * t + 2.0, 3.0) / 2.0;
}

// One labelled figure in the summary strip.
struct Tile {
  QLabel* value = nullptr;
  QLabel* note = nullptr;
};

Tile MakeTile(QGridLayout* grid, int row, int col, const QString& title, QWidget* parent, int colSpan = 1) {
  auto* frame = new QFrame(parent);
  frame->setObjectName("gradingOptTile");
  auto* box = new QVBoxLayout(frame);
  box->setContentsMargins(10, 6, 10, 6);
  box->setSpacing(0);
  auto* caption = new QLabel(title.toUpper(), frame);
  caption->setObjectName("gradingOptTileCaption");
  Tile tile;
  tile.value = new QLabel("—", frame);
  tile.value->setObjectName("gradingOptTileValue");
  tile.note = new QLabel(" ", frame);
  tile.note->setObjectName("gradingOptTileNote");
  box->addWidget(caption);
  box->addWidget(tile.value);
  box->addWidget(tile.note);
  grid->addWidget(frame, row, col, 1, colSpan);
  return tile;
}

class GradingOptimizerWindow final : public QDialog {
public:
  // \p readOnly: the drawing cannot change, so the window solves and shows but never applies.
  GradingOptimizerWindow(const AppCommandState& state, const QStringList& grounds, const QStringList& groups,
                         bool readOnly, QWidget* parent)
      : QDialog(parent), m_State(state), m_ReadOnly(readOnly) {
    m_Scene.precision = state.displayLinearPrecision;
    setObjectName("gradingOptimizationDialog");
    setWindowTitle("Grading Optimization");
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    Build(grounds, groups);
    LoadGroupSettings();
    resize(1240, 800);
    setMinimumSize(980, 620);

    m_Tick.setInterval(16);
    connect(&m_Tick, &QTimer::timeout, this, [this] { Tick(); });
    m_Debounce.setSingleShot(true);
    m_Debounce.setInterval(350);
    connect(&m_Debounce, &QTimer::timeout, this, [this] { Start(); });
    QTimer::singleShot(250, this, [this] { Start(); });
  }

  // The worker captures `this`, so it must finish before the window goes: StopWorker joins it.
  ~GradingOptimizerWindow() override { StopWorker(); }

  [[nodiscard]] QString Command() const { return m_Command; }

private:
  void Build(const QStringList& grounds, const QStringList& groups) {
    const Palette pal = ThemePalette();
    setStyleSheet(QString(R"(
      #gradingOptHeader { font-size: 17px; font-weight: 600; }
      #gradingOptSub { color: %1; }
      #gradingOptTile, #gradingOptPanel { border: 1px solid %2; border-radius: 6px; background: %3; }
      #gradingOptTileCaption { color: %1; font-size: 10px; letter-spacing: 1px; }
      #gradingOptTileValue { font-size: 16px; font-weight: 600; }
      #gradingOptTileNote { color: %1; font-size: 10px; }
      #gradingOptStatus { color: %4; }
    )")
                      .arg(pal.muted.name(), pal.grid.name(), pal.canvas.name(), pal.text.name()));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* header = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    titles->setSpacing(0);
    auto* title = new QLabel("Grading Optimization", this);
    title->setObjectName("gradingOptHeader");
    auto* sub = new QLabel("Raise or lower a whole grading group by one amount until its cut and fill balance, "
                           "or until it brings in the net volume you set. Side slopes re-run to the ground as it "
                           "moves, so footprints follow.",
                           this);
    sub->setObjectName("gradingOptSub");
    sub->setWordWrap(true);
    titles->addWidget(title);
    titles->addWidget(sub);
    header->addLayout(titles, 1);
    root->addLayout(header);

    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    // Left: the inputs, the figures and the step table.
    auto* left = new QWidget(split);
    auto* leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 6, 0);
    leftBox->setSpacing(8);
    auto* inputs = new QFrame(left);
    inputs->setObjectName("gradingOptPanel");
    auto* form = new QFormLayout(inputs);
    form->setContentsMargins(10, 8, 10, 8);
    m_Ground = new QComboBox(inputs);
    m_Ground->addItems(grounds);
    m_Ground->setToolTip("The existing ground the grading group is measured against.");
    m_Group = new QComboBox(inputs);
    m_Group->addItems(groups);
    m_Group->setToolTip("Every member of this group moves up or down by the same amount.");
    form->addRow("Ground surface", m_Ground);
    form->addRow("Grading group", m_Group);
    auto* balance = new QRadioButton("Balance cut and fill", inputs);
    m_Target = new QRadioButton("Target net volume", inputs);
    balance->setChecked(true);
    m_TargetYd3 = new QDoubleSpinBox(inputs);
    m_TargetYd3->setRange(-1.0e9, 1.0e9);
    m_TargetYd3->setDecimals(2);
    m_TargetYd3->setSuffix(" yd³");
    m_TargetYd3->setEnabled(false);
    m_TargetYd3->setToolTip("Fill minus cut. Positive brings material in; negative leaves material over.");
    form->addRow(balance);
    form->addRow(m_Target, m_TargetYd3);
    m_Redaylight = new QCheckBox("Re-daylight side slopes", inputs);
    m_Redaylight->setChecked(true);
    m_Redaylight->setToolTip("Re-run each grading's side slopes to the ground as the group moves, so footprints "
                             "follow and Apply moves the feature lines too.\nOff moves the group as one rigid piece "
                             "and keeps every footprint where it is.");
    form->addRow(m_Redaylight);
    m_ToleranceYd3 = new QDoubleSpinBox(inputs);
    m_ToleranceYd3->setRange(0.001, 1.0e6);
    m_ToleranceYd3->setDecimals(3);
    m_ToleranceYd3->setValue(GoSurvey::Terrain::kGradingOptimizationToleranceFt3 / kCubicFeetPerCubicYard);
    m_ToleranceYd3->setSuffix(" yd³");
    m_ToleranceYd3->setToolTip("How close to the target net volume counts as met. A looser tolerance stops sooner.");
    m_PondingFt = new QDoubleSpinBox(inputs);
    m_PondingFt->setRange(0.0, 10.0);
    m_PondingFt->setDecimals(2);
    m_PondingFt->setSingleStep(0.01);
    m_PondingFt->setValue(GoSurvey::Terrain::kPondingMinDepthFt);
    m_PondingFt->setSuffix(" ft");
    m_PondingFt->setToolTip("Standing water shallower than this is a puddle and is not reported.");
    form->addRow("Target within ±", m_ToleranceYd3);
    form->addRow("Report water deeper than", m_PondingFt);
    leftBox->addWidget(inputs);

    auto* tiles = new QGridLayout;
    tiles->setSpacing(6);
    m_TileOffset = MakeTile(tiles, 0, 0, "Elevation change", left);
    m_TileNet = MakeTile(tiles, 0, 1, "Net", left);
    m_TileCut = MakeTile(tiles, 1, 0, "Cut", left);
    m_TileFill = MakeTile(tiles, 1, 1, "Fill", left);
    m_TileError = MakeTile(tiles, 2, 0, "Off target", left);
    m_TileStep = MakeTile(tiles, 2, 1, "Step", left);
    m_TileDrainage = MakeTile(tiles, 3, 0, "Drainage", left, 2);
    leftBox->addLayout(tiles);

    m_Table = new QTableWidget(0, 5, left);
    m_Table->setHorizontalHeaderLabels({"#", "Phase", "Change (ft)", "Net (yd³)", "Off (yd³)"});
    m_Table->verticalHeader()->setVisible(false);
    m_Table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_Table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_Table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_Table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_Table->setSelectionMode(QAbstractItemView::SingleSelection);
    leftBox->addWidget(m_Table, 1);
    split->addWidget(left);

    // Right: the 3D view and the plan on top; the section and the search below.
    auto* views = new QSplitter(Qt::Vertical, split);
    m_ViewTabs = new QTabWidget(views);
    m_ViewTabs->setDocumentMode(true);
    m_Site = MakeSiteView(m_Scene, m_ViewTabs);
    m_Plan = MakePlanView(m_Scene, m_ViewTabs);
    m_ViewTabs->addTab(m_Site, "3D view");
    m_ViewTabs->addTab(m_Plan, "Plan");
    auto* lower = new QSplitter(Qt::Horizontal, views);
    m_Section = MakeSectionView(m_Scene, lower);
    m_Chart = MakeSearchView(m_Scene, lower);
    lower->addWidget(m_Section);
    lower->addWidget(m_Chart);
    views->addWidget(m_ViewTabs);
    views->addWidget(lower);
    views->setStretchFactor(0, 3);
    views->setStretchFactor(1, 2);
    split->addWidget(views);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({360, 860});

    // Footer: progress, what is happening, time left, and the actions.
    auto* footer = new QHBoxLayout;
    footer->setSpacing(10);
    m_Progress = new QProgressBar(this);
    m_Progress->setRange(0, 1000);
    m_Progress->setTextVisible(false);
    m_Progress->setFixedWidth(220);
    m_Status = new QLabel(this);
    m_Status->setObjectName("gradingOptStatus");
    m_Eta = new QLabel(this);
    m_Eta->setObjectName("gradingOptSub");
    m_Run = new QPushButton("Run again", this);
    m_Stop = new QPushButton("Stop", this);
    m_Apply = new QPushButton("Apply", this);
    m_Apply->setDefault(true);
    m_Apply->setEnabled(false);
    m_Apply->setToolTip(m_ReadOnly ? "This drawing is read-only: the window shows the result but cannot apply it."
                                   : "Move the group by the change found. One undo puts it back.");
    auto* close = new QPushButton("Close", this);
    footer->addWidget(m_Progress);
    footer->addWidget(m_Status, 1);
    footer->addWidget(m_Eta);
    footer->addSpacing(12);
    footer->addWidget(m_Run);
    footer->addWidget(m_Stop);
    footer->addWidget(m_Apply);
    footer->addWidget(close);
    root->addLayout(footer);

    connect(m_Target, &QRadioButton::toggled, m_TargetYd3, &QWidget::setEnabled);
    // An edit makes the result on screen stale, so Apply goes off at once, not when the new run starts.
    const auto rerun = [this] {
      m_Apply->setEnabled(false);
      m_Debounce.start();
    };
    connect(m_Target, &QRadioButton::toggled, this, rerun);
    connect(m_TargetYd3, &QDoubleSpinBox::valueChanged, this, rerun);
    connect(m_Ground, &QComboBox::currentIndexChanged, this, rerun);
    connect(m_Group, &QComboBox::currentIndexChanged, this, [this, rerun] {
      LoadGroupSettings();
      rerun();
    });
    connect(m_Redaylight, &QCheckBox::toggled, this, rerun);
    connect(m_ToleranceYd3, &QDoubleSpinBox::valueChanged, this, rerun);
    connect(m_PondingFt, &QDoubleSpinBox::valueChanged, this, rerun);
    connect(m_Run, &QPushButton::clicked, this, [this] { Start(); });
    connect(m_Stop, &QPushButton::clicked, this, [this] {
      StopWorker();
      m_Queue.clear();
      m_Tick.stop();
      ShowStatus("Stopped. Nothing in the drawing changed.", false);
      m_Eta->clear();
      m_Stop->setEnabled(false);
      m_Apply->setEnabled(false);
    });
    connect(m_Apply, &QPushButton::clicked, this, [this] {
      m_Command = "GRADINGOPTIMIZE " + m_Ground->currentText() + ", " + m_Group->currentText() + ", " +
                  QString::number(TargetYd3(), 'g', 17) + (m_Redaylight->isChecked() ? ", Redaylight" : ", Rigid");
      // Every setting is spelled out: a setting left out would come from the group's last Apply, not this window.
      m_Command += ", Tolerance " + QString::number(m_ToleranceYd3->value(), 'f', m_ToleranceYd3->decimals()) +
                   ", Ponding " + QString::number(m_PondingFt->value(), 'f', m_PondingFt->decimals());
      accept();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
  }

  // The group's settings from its last Apply (ADR-0017), shown without starting a second run.
  void LoadGroupSettings() {
    for (const CadSurface& surface : m_State.drawing.cadSurfaces) {
      if (!surface.gradingGroup || QString::fromStdString(surface.name) != m_Group->currentText()) continue;
      const CadGradingOptimizeSettings& g = surface.gradingOptimize;
      const QSignalBlocker b1(m_Redaylight), b2(m_ToleranceYd3), b3(m_PondingFt);
      m_Redaylight->setChecked(!g.rigid);
      m_ToleranceYd3->setValue(g.toleranceFt3 / kCubicFeetPerCubicYard);
      m_PondingFt->setValue(g.pondingMinDepthFt);
      return;
    }
  }

  double TargetYd3() const { return m_Target->isChecked() ? m_TargetYd3->value() : 0.0; }
  // The default is used exactly when the field shows it, so the window and the typed command agree to the bit.
  double ToleranceFt3() const {
    const double defaultFt3 = GoSurvey::Terrain::kGradingOptimizationToleranceFt3;
    return std::abs(m_ToleranceYd3->value() - defaultFt3 / kCubicFeetPerCubicYard) <= 1e-9
               ? defaultFt3
               : m_ToleranceYd3->value() * kCubicFeetPerCubicYard;
  }

  void ShowStatus(const QString& text, bool warn) {
    m_Status->setText(text);
    m_Status->setStyleSheet(warn ? "color:" + QString(QtAccentFor(IsDark()).warn) + ";" : QString());
  }

  void StopWorker() {
    m_Cancel.store(true);
    if (m_Worker.joinable()) m_Worker.join();
    m_Cancel.store(false);
  }

  // Starts a run for the current inputs. A run already going is stopped; its late messages are ignored by id.
  void Start() {
    m_Debounce.stop();
    StopWorker();
    ++m_RunId;
    m_Queue.clear();
    m_Scene.steps.clear();
    m_Scene.offset = 0.0;
    m_Scene.finished = false;
    m_SolverDone = false;
    m_Gliding = false;
    m_Finalized = false;
    m_EvalMs = 0.0;
    m_SettledAt = -1e9;
    m_GlideStart = 0.0;
    m_Table->setRowCount(0);
    m_Scene.ponding = {};
    for (Tile* t : {&m_TileOffset, &m_TileNet, &m_TileCut, &m_TileFill, &m_TileError, &m_TileStep, &m_TileDrainage}) {
      t->value->setStyleSheet({});
      t->value->setText("—");
      t->note->setText(" ");
    }
    m_Apply->setEnabled(false);
    m_Progress->setValue(0);
    m_Eta->clear();

    m_FinalPicture.reset();

    const auto refuse = [this](const std::string& why) {
      m_Scene.picture.reset();
      m_Tick.stop();
      m_Stop->setEnabled(false);
      ShowStatus(QString::fromStdString(why), true);
      RepaintViews();
    };
    GradingOptimizationInputs in;
    std::string why;
    if (!PrepareGradingOptimization(m_State, m_Ground->currentText().toStdString(),
                                    m_Group->currentText().toStdString(), TargetYd3(), &in, &why)) {
      refuse(why);
      return;
    }
    // ADR-0017: every trial moves the members by their modes and edges, from sources resolved here on the UI thread.
    const std::shared_ptr<const GradingOptimizationPlan> plan =
        PrepareGradingOptimizationPlan(m_State, in.groupName, !m_Redaylight->isChecked(), &why);
    if (!plan) {
      refuse(why);
      return;
    }
    m_Scene.targetFt3 = in.targetNetFt3;
    m_Scene.toleranceFt3 = ToleranceFt3();
    m_Scene.groundName = QString::fromStdString(in.groundName);
    m_Scene.groupName = QString::fromStdString(in.groupName);
    const bool needPicture = !m_Scene.picture || m_PictureGround != in.ground || m_PictureDesign != in.design;
    if (needPicture) {
      m_Scene.picture.reset();
      m_Scene.hillshade.clear();
      m_PictureGround = in.ground;
      m_PictureDesign = in.design;
    }
    ShowStatus(needPicture ? "Sampling the surfaces…" : "Solving…", false);
    m_Stop->setEnabled(true);
    m_Clock.start();
    m_Tick.start();
    RepaintViews();

    const int id = m_RunId;
    const double toleranceFt3 = m_Scene.toleranceFt3;
    m_Worker = std::thread([this, id, in, needPicture, plan, toleranceFt3] {
      if (needPicture) {
        auto picture = std::make_shared<const GradingOptimizationPicture>(GoSurvey::Terrain::PictureGradingOptimization(
            in.ground->vertsXyz, in.ground->indices, in.design->vertsXyz, in.design->indices,
            GoSurvey::Terrain::kGradingOptimizationPictureCells, GoSurvey::Terrain::kGradingOptimizationSectionSamples,
            &m_Cancel));
        if (picture->cols == 0) return;  // stopped while sampling
        QMetaObject::invokeMethod(this, [this, id, picture] { OnPicture(id, picture); }, Qt::QueuedConnection);
      }
      const auto t0 = std::chrono::steady_clock::now();
      const auto ms = [t0] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      };
      const auto onStep = [this, id, &ms](const GradingOptimizationStep& step) {
        const double at = ms();
        QMetaObject::invokeMethod(this, [this, id, step, at] { OnStep(id, step, at); }, Qt::QueuedConnection);
      };
      const GradingOptimizationResult result =
          OptimizeGradingGroup(*plan, *in.ground, in.targetNetFt3, toleranceFt3, &m_Cancel, onStep);
      const double total = ms();
      if (result.succeeded && result.elevationOffset != 0.0) {
        // Footprints and Fixed members do not follow a plain shift, so picture the group where the search left it.
        // Its elevations are held back by the offset, because every view draws the design at its own elevation plus
        // the step's offset.
        if (const auto moved = BuildMovedGradingGroup(*plan, result.elevationOffset, nullptr)) {
          auto picture = std::make_shared<GradingOptimizationPicture>(GoSurvey::Terrain::PictureGradingOptimization(
              in.ground->vertsXyz, in.ground->indices, moved->vertsXyz, moved->indices,
              GoSurvey::Terrain::kGradingOptimizationPictureCells,
              GoSurvey::Terrain::kGradingOptimizationSectionSamples, &m_Cancel));
          if (picture->cols == 0) return;  // stopped while sampling
          const auto back = static_cast<float>(result.elevationOffset);
          for (float& z : picture->designZ) z -= back;
          for (double& z : picture->sectionDesignZ) z -= result.elevationOffset;
          std::shared_ptr<const GradingOptimizationPicture> held = std::move(picture);
          QMetaObject::invokeMethod(this, [this, id, held] { OnFinalPicture(id, held); }, Qt::QueuedConnection);
        }
      }
      QMetaObject::invokeMethod(this, [this, id, result, total] { OnFinished(id, result, total); },
                                Qt::QueuedConnection);
    });
  }

  void OnPicture(int id, std::shared_ptr<const GradingOptimizationPicture> picture) {
    if (id != m_RunId || picture->cols == 0) return;
    m_Scene.picture = std::move(picture);
    m_Scene.hillshade = Hillshade(*m_Scene.picture);
    m_Scene.contourInterval = ContourInterval(*m_Scene.picture);
    ShowStatus("Solving…", false);
    RepaintViews();
  }

  // The moved group, shown once the last step settles so the steps before it play on the footprint they started from.
  void OnFinalPicture(int id, std::shared_ptr<const GradingOptimizationPicture> picture) {
    if (id == m_RunId) m_FinalPicture = std::move(picture);
  }

  void OnStep(int id, const GradingOptimizationStep& step, double solverMs) {
    if (id != m_RunId) return;
    m_EvalMs = solverMs / (step.index + 1);  // index is 0-based: step k is computation k + 1
    m_Queue.push_back(step);
  }

  void OnFinished(int id, const GradingOptimizationResult& result, double solverMs) {
    if (id != m_RunId) return;
    m_SolverDone = true;
    m_Result = result;
    m_SolverMs = solverMs;
    m_Stop->setEnabled(false);
  }

  // Plays the queued steps: each glides in, then holds; the run is finished when the last step has settled.
  void Tick() {
    const double now = m_Clock.elapsed();
    if (m_Gliding) {
      const double t = (now - m_GlideStart) / kGlideMs;
      m_Scene.offset = m_GlideFrom + (m_GlideTo - m_GlideFrom) * EaseInOut(t);
      if (t >= 1.0) {
        m_Scene.offset = m_GlideTo;
        m_Gliding = false;
        m_SettledAt = now;
        ShowDrainage();
      }
      m_Site->update();
      m_Plan->update();
      m_Section->update();
    } else if (!m_Queue.empty() && m_Scene.picture && now - m_SettledAt >= (m_Scene.steps.empty() ? 0 : kDwellMs)) {
      ShowStep(m_Queue.front());
      m_Queue.pop_front();
      m_GlideFrom = m_Scene.offset;
      m_GlideTo = m_Scene.steps.back().elevationOffset;
      m_GlideStart = now;
      m_Gliding = true;
      m_Scene.ponding = {};  // the water from the last position no longer applies
    } else if (m_Queue.empty() && m_SolverDone && !m_Finalized && now - m_SettledAt >= kDwellMs / 2) {
      Finish();
    }
    UpdateProgress(now);
  }

  void ShowStep(const GradingOptimizationStep& step) {
    m_Scene.steps.push_back(step);
    if (m_Scene.steps.size() == 1) m_Scene.depthScale = DepthScale(*m_Scene.picture);
    const int p = m_State.displayLinearPrecision;
    const Palette pal = ThemePalette();
    const int row = m_Table->rowCount();
    m_Table->insertRow(row);
    const QStringList cells = {QString::number(step.index), PhaseName(step.phase), Signed(step.elevationOffset, p),
                               Signed(step.volumes.netFt3 / kCubicFeetPerCubicYard, m_Scene.precision),
                               Signed(step.errorFt3 / kCubicFeetPerCubicYard, m_Scene.precision)};
    for (int c = 0; c < cells.size(); ++c) {
      auto* item = new QTableWidgetItem(cells[c]);
      item->setTextAlignment(c >= 2 ? (Qt::AlignRight | Qt::AlignVCenter) : (Qt::AlignLeft | Qt::AlignVCenter));
      if (c == 1) item->setForeground(PhaseColor(step.phase, pal));
      m_Table->setItem(row, c, item);
    }
    m_Table->selectRow(row);
    m_Table->scrollToItem(m_Table->item(row, 0));

    m_TileOffset.value->setText(Signed(step.elevationOffset, p) + " ft");
    m_TileOffset.note->setText(step.elevationOffset > 0 ? "raise the group" : step.elevationOffset < 0 ? "lower the group" : "where it is now");
    m_TileNet.value->setText(Yd3(step.volumes.netFt3, m_Scene.precision));
    const double netYd3 = step.volumes.netFt3 / kCubicFeetPerCubicYard;
    m_TileNet.note->setText(Signed(netYd3, m_Scene.precision) == QString::number(0.0, 'f', m_Scene.precision) ? "balanced" : netYd3 > 0 ? "net fill: bring material in"
                                                                               : "net cut: material left over");
    m_TileCut.value->setText(Yd3(step.volumes.cutFt3, m_Scene.precision));
    m_TileCut.note->setText(QString::number(step.volumes.cutAreaFt2, 'f', 0) + " ft² in cut");
    m_TileFill.value->setText(Yd3(step.volumes.fillFt3, m_Scene.precision));
    m_TileFill.note->setText(QString::number(step.volumes.fillAreaFt2, 'f', 0) + " ft² in fill");
    m_TileError.value->setText(Yd3(std::abs(step.errorFt3), m_Scene.precision));
    m_TileError.note->setText("target " + Yd3(m_Scene.targetFt3, m_Scene.precision));
    m_TileStep.value->setText(QString::number(step.index));
    m_TileStep.note->setText(PhaseName(step.phase).toLower());
    ShowStatus(Describe(step), false);
    m_Chart->update();
  }

  QString Describe(const GradingOptimizationStep& step) const {
    const int p = m_State.displayLinearPrecision;
    switch (step.phase) {
      case GradingOptimizationPhase::Start:
        return "Step 0 · Measuring the group where it is now.";
      case GradingOptimizationPhase::Estimate:
        return "Step " + QString::number(step.index) + " · Estimating from the overlap area: try " +
               Signed(step.elevationOffset, p) + " ft.";
      case GradingOptimizationPhase::Bracket:
        return "Step " + QString::number(step.index) + " · Widening the search to " + Signed(step.elevationOffset, p) +
               " ft.";
      case GradingOptimizationPhase::Narrow:
        return "Step " + QString::number(step.index) + " · Narrowing between " + Signed(step.bracketLow, p) +
               " and " + Signed(step.bracketHigh, p) + " ft.";
    }
    return {};
  }

  // Where water would stand with the pad where it now sits.
  void ShowDrainage() {
    if (!m_Scene.picture) return;
    m_Scene.ponding = GoSurvey::Terrain::FindGradingPonding(*m_Scene.picture, m_Scene.offset, m_PondingFt->value());
    const bool wet = !m_Scene.ponding.ponds.empty();
    m_TileDrainage.value->setText(wet ? "Holds water" : "Drains");
    m_TileDrainage.value->setStyleSheet(wet ? "color:" + QString(QtAccentFor(IsDark()).warn) + ";" : QString());
    m_TileDrainage.note->setText(wet ? PondNote(m_Scene.ponding) : "no low area touching the group holds water");
    RepaintViews();
  }

  void Finish() {
    m_Finalized = true;
    m_Scene.finished = true;
    if (m_FinalPicture) {
      m_Scene.picture = std::move(m_FinalPicture);
      m_Scene.hillshade = Hillshade(*m_Scene.picture);
      m_PictureDesign.reset();  // the picture now shows the moved group, so the next run samples afresh
      ShowDrainage();
    }
    m_Tick.stop();
    m_Progress->setValue(1000);
    const int p = m_State.displayLinearPrecision;
    const QString timing = QString::number(m_Result.evaluations) + " volume computations in " +
                           QString::number(m_SolverMs, 'f', m_SolverMs < 10 ? 1 : 0) + " ms";
    if (!m_Result.succeeded) {
      ShowStatus(QString::fromStdString(m_Result.message), true);
      m_Eta->clear();
      RepaintViews();
      return;
    }
    const double off = m_Result.elevationOffset;
    const QString goal = m_Target->isChecked() ? "Target reached" : "Balanced";
    ShowStatus(off == 0.0 ? "Already on target. Nothing to apply."
                          : goal + ": " + (off > 0 ? "raise" : "lower") + " the group " +
                                QString::number(std::abs(off), 'f', p) + " ft. Apply to move it.",
               false);
    if (!m_Scene.ponding.ponds.empty())
      ShowStatus(m_Status->text() + " Warning: it holds water in " +
                     PondNote(m_Scene.ponding).section(" · ", 0, 0) + ".",
                 true);
    m_Eta->setText(timing);
    const QString blocked = ApplyBlockedReason();
    if (off != 0.0 && !blocked.isEmpty()) ShowStatus(m_Status->text() + " " + blocked, true);
    m_Apply->setEnabled(off != 0.0 && blocked.isEmpty());
    if (m_Apply->isEnabled()) m_Apply->setFocus();
    RepaintViews();
  }

  // Why Apply must stay off for this result, or empty. Apply submits "GRADINGOPTIMIZE <ground>, <group>, <target>", so
  // a comma in either name would split it in the wrong place.
  QString ApplyBlockedReason() const {
    if (m_ReadOnly) return "This drawing is read-only, so it cannot be applied.";
    for (const CadSurface& surface : m_State.drawing.cadSurfaces)
      if (surface.dataShortcutReadOnly && QString::fromStdString(surface.name) == m_Group->currentText())
        return "This group is a data shortcut: open its source drawing to move it.";
    if (m_Ground->currentText().contains(',') || m_Group->currentText().contains(','))
      return "Rename the surface to remove the comma from its name, then apply.";
    return {};
  }

  void UpdateProgress(double now) {
    if (m_Finalized) return;
    double progress = 0.02;
    const auto& steps = m_Scene.steps;
    if (!steps.empty()) {
      // Error falls geometrically as the search closes in, so measure progress on a log scale.
      const double first = std::max(std::abs(steps.front().errorFt3), 1e-9);
      const double tol = m_Scene.toleranceFt3;
      const double current = std::max(std::abs(steps.back().errorFt3), tol);
      progress = first <= tol ? 0.95 : std::clamp(std::log(first / current) / std::log(first / tol), 0.04, 0.95);
    }
    m_Progress->setValue(static_cast<int>(progress * 1000));
    // Time left: the steps still to play, plus one more volume computation while the solver is still working.
    double leftMs = static_cast<double>(m_Queue.size()) * (kGlideMs + kDwellMs);
    if (m_Gliding) leftMs += std::max(0.0, kGlideMs - (now - m_GlideStart)) + kDwellMs;
    if (!m_SolverDone) leftMs += std::max(m_EvalMs, 1.0) + kGlideMs + kDwellMs;
    m_Eta->setText(leftMs < 150 ? QString("Finishing…") : "About " + QString::number(leftMs / 1000.0, 'f', 1) + " s left");
  }

  void RepaintViews() {
    m_Site->update();
    m_Plan->update();
    m_Section->update();
    m_Chart->update();
  }

  // Depth that reaches full colour: the spread of the pad's depth around its own mean at the first step.
  static double DepthScale(const GradingOptimizationPicture& pic) {
    double sum = 0.0;
    int n = 0;
    for (size_t k = 0; k < pic.groundZ.size(); ++k)
      if (std::isfinite(pic.groundZ[k]) && std::isfinite(pic.designZ[k])) {
        sum += pic.designZ[k] - pic.groundZ[k];
        ++n;
      }
    if (n == 0) return 1.0;
    const double mean = sum / n;
    double spread = 0.0;
    for (size_t k = 0; k < pic.groundZ.size(); ++k)
      if (std::isfinite(pic.groundZ[k]) && std::isfinite(pic.designZ[k]))
        spread = std::max(spread, std::abs(pic.designZ[k] - pic.groundZ[k] - mean));
    return std::max(0.25, spread);
  }

  // About a dozen contours across the ground's relief in view, at a round interval.
  static double ContourInterval(const GradingOptimizationPicture& pic) {
    float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
    for (const float z : pic.groundZ)
      if (std::isfinite(z)) {
        lo = std::min(lo, z);
        hi = std::max(hi, z);
      }
    return hi > lo ? NiceStep(static_cast<double>(hi - lo), 12) : 0.0;
  }

  // Light from the north-west at 45 degrees, relief exaggerated so gentle sites still read.
  static std::vector<float> Hillshade(const GradingOptimizationPicture& pic) {
    std::vector<float> shade(pic.groundZ.size(), std::numeric_limits<float>::quiet_NaN());
    const double cw = (pic.x1 - pic.x0) / pic.cols, ch = (pic.y1 - pic.y0) / pic.rows;
    const auto z = [&](int c, int r) {
      c = std::clamp(c, 0, pic.cols - 1);
      r = std::clamp(r, 0, pic.rows - 1);
      return pic.groundZ[static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c)];
    };
    const double lx = -0.5, ly = 0.5, lz = 0.7071;
    for (int r = 0; r < pic.rows; ++r)
      for (int c = 0; c < pic.cols; ++c) {
        const float here = z(c, r);
        if (!std::isfinite(here)) continue;
        float e = z(c + 1, r), w = z(c - 1, r), n = z(c, r + 1), s = z(c, r - 1);
        if (!std::isfinite(e)) e = here;
        if (!std::isfinite(w)) w = here;
        if (!std::isfinite(n)) n = here;
        if (!std::isfinite(s)) s = here;
        const double dzdx = 3.0 * (e - w) / (2 * cw), dzdy = 3.0 * (n - s) / (2 * ch);
        const double len = std::sqrt(dzdx * dzdx + dzdy * dzdy + 1.0);
        const double light = (-dzdx * lx - dzdy * ly + lz) / len;
        shade[static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c)] =
            static_cast<float>(std::clamp(light, 0.0, 1.0));
      }
    return shade;
  }

  const AppCommandState& m_State;
  const bool m_ReadOnly;
  Scene m_Scene;
  QComboBox* m_Ground = nullptr;
  QComboBox* m_Group = nullptr;
  QRadioButton* m_Target = nullptr;
  QDoubleSpinBox* m_TargetYd3 = nullptr;
  QCheckBox* m_Redaylight = nullptr;
  QDoubleSpinBox* m_ToleranceYd3 = nullptr;
  QDoubleSpinBox* m_PondingFt = nullptr;
  Tile m_TileOffset, m_TileNet, m_TileCut, m_TileFill, m_TileError, m_TileStep, m_TileDrainage;
  QTableWidget* m_Table = nullptr;
  QTabWidget* m_ViewTabs = nullptr;
  QWidget* m_Site = nullptr;
  QWidget* m_Plan = nullptr;
  QWidget* m_Section = nullptr;
  QWidget* m_Chart = nullptr;
  QProgressBar* m_Progress = nullptr;
  QLabel* m_Status = nullptr;
  QLabel* m_Eta = nullptr;
  QPushButton* m_Run = nullptr;
  QPushButton* m_Stop = nullptr;
  QPushButton* m_Apply = nullptr;
  QString m_Command;

  QTimer m_Tick, m_Debounce;
  QElapsedTimer m_Clock;
  std::thread m_Worker;
  std::atomic<bool> m_Cancel{false};
  int m_RunId = 0;
  std::shared_ptr<const CadTin> m_PictureGround, m_PictureDesign;
  std::shared_ptr<const GradingOptimizationPicture> m_FinalPicture;
  std::deque<GradingOptimizationStep> m_Queue;
  bool m_SolverDone = false, m_Gliding = false, m_Finalized = false;
  double m_GlideFrom = 0.0, m_GlideTo = 0.0, m_GlideStart = 0.0, m_SettledAt = -1e9;
  double m_EvalMs = 0.0, m_SolverMs = 0.0;
  GradingOptimizationResult m_Result;
};

}  // namespace

QString EditorWindow::RunGradingOptimizationDialog() {
  QStringList groups, grounds;
  for (const CadSurface& surface : m_State.drawing.cadSurfaces) {
    if (!surface.tin) continue;
    (surface.gradingGroup ? groups : grounds).append(QString::fromStdString(surface.name));
  }
  if (groups.isEmpty() || grounds.isEmpty()) {
    QMessageBox::information(this, "Grading Optimization",
                             "Grading Optimization needs a built grading group and a built ground surface.\n"
                             "Create a group with GRADINGGROUP, and a ground surface from points or a file.");
    return {};
  }
  GradingOptimizerWindow window(m_State, grounds, groups, ActiveDrawingReadOnly(), this);
  if (window.exec() != QDialog::Accepted) return {};
  return window.Command();
}
