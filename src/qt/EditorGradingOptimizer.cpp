// Issues #813 and #1783: the Grading Optimization window (Home > Optimize > Grading Optimization).
//
// The window stays open beside the drawing. Its search (SearchGradingGroup) runs on a worker thread and reports every
// answer it tries: the Search chart plots each one and the views show the latest at a steady pace. When it finishes,
// the three best answers can be flipped through, and the Rules table says which rules each keeps or breaks and by
// how much. Rules, locks and drains are added with the same commands a user types (GRADINGRULE, GRADINGGROUP, DRAIN);
// Pick buttons tuck the window away while a point is clicked in the drawing. Nothing in the drawing moves until
// Apply, which goes through FinishGradingOptimization, the code path GRADINGOPTIMIZE ends in.

#include "EditorGradingOptimizerViews.hpp"
#include "EditorGradingRuleDialog.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Qt/QtTheme.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <GoSurvey/Core/StringUtil.hpp>

#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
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
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace {

using namespace gradingopt;
using GoSurvey::Terrain::GradingOptimizationPicture;

constexpr int kLiveMs = 400;  // the views show the latest answer at most this often while the search runs

QColor BrokenRuleColor() { return QColor(IsDark() ? "#ef6b64" : "#b3261e"); }

// One labelled figure in the summary strip.
struct Tile {
  QLabel* value = nullptr;
  QLabel* note = nullptr;
};

Tile MakeTile(QGridLayout* grid, int row, int col, const QString& title, QWidget* parent, int colSpan = 1) {
  auto* frame = new QFrame(parent);
  frame->setObjectName("gradingOptTile");
  auto* box = new QVBoxLayout(frame);
  box->setContentsMargins(8, 4, 8, 4);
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

/// What the window needs from the editor around it.
struct Hooks {
  std::function<bool()> readOnly;                  ///< the drawing cannot change
  std::function<void(const QString&)> submit;      ///< runs a typed command, as the command line would
  std::function<void()> refresh;                   ///< after the window changed the drawing itself
  /// Hides nothing itself: asks the view for one click, handed back in drawing-local coordinates (none on Esc).
  std::function<void(std::function<void(std::optional<ray3d::Vec3>)>)> pickPoint;
};

/// A picture of one answer, made on the worker.
struct ShownAnswer {
  std::shared_ptr<const GradingOptimizationPicture> picture;
  GradingAnswer answer;
  std::shared_ptr<const GradingDrainedAnswer> drained;  ///< ADR-0020: set when Drainage regraded it
};

class GradingOptimizerWindow final : public QDialog {
public:
  GradingOptimizerWindow(AppCommandState& state, std::vector<std::string>& log, Hooks hooks, QWidget* parent)
      : QDialog(parent), m_State(state), m_Log(log), m_Hooks(std::move(hooks)) {
    m_DrawingUid = DrawingUid();
    m_Scene.precision = state.displayLinearPrecision;
    setObjectName("gradingOptimizationDialog");
    setWindowTitle("Grading Optimization");
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    setAttribute(Qt::WA_DeleteOnClose);
    Build();
    FillLists();
    LoadGroupSettings();
    resize(1280, 820);
    setMinimumSize(1000, 640);

    m_Debounce.setSingleShot(true);
    connect(&m_Debounce, &QTimer::timeout, this, [this] { Start(); });
    m_Clock.setInterval(250);
    connect(&m_Clock, &QTimer::timeout, this, [this] { UpdateProgress(); });
    // The window stays open while the drawing is edited: a change it did not make starts the search again.
    m_Sync.setInterval(500);
    connect(&m_Sync, &QTimer::timeout, this, [this] { SyncWithDrawing(); });
    m_Signature = GradingOptimizationInputsSignature(m_State);
    m_Sync.start();
    m_Debounce.start(250);
  }

  // The worker captures `this`, so it must finish before the window goes.
  ~GradingOptimizerWindow() override { Abort(); }

private:
  // --- layout -------------------------------------------------------------------------------------------------------
  void Build() {
    const bool dark = IsDark();
    setStyleSheet(QString(R"(
      #gradingOptHeader { font-size: 16px; font-weight: 600; }
      #gradingOptSub { color: %1; }
      #gradingOptTile, #gradingOptPanel { border: 1px solid %2; border-radius: 5px; background: %3; }
      #gradingOptTileCaption { color: %1; font-size: 10px; letter-spacing: 1px; }
      #gradingOptTileValue { font-size: 14px; font-weight: 600; }
      #gradingOptTileNote { color: %1; font-size: 10px; }
    )")
                      .arg(QtNeutral(dark, 12), QtNeutral(dark, 4, 3), QtNeutral(dark, 1)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);
    auto* title = new QLabel("Grading Optimization", this);
    title->setObjectName("gradingOptHeader");
    auto* sub = new QLabel("Moves each member of a grading group, up or down and tilted where its mode allows, so cut "
                           "and fill balance (or meet your net volume) with the least earthwork, keeping your rules.",
                           this);
    sub->setObjectName("gradingOptSub");
    sub->setWordWrap(true);
    root->addWidget(title);
    root->addWidget(sub);

    auto* split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split, 1);

    // Left: the inputs, the answers, the figures, and the rules.
    auto* left = new QWidget(this);
    auto* leftBox = new QVBoxLayout(left);
    leftBox->setContentsMargins(0, 0, 6, 0);
    leftBox->setSpacing(6);
    auto* inputs = new QFrame(left);
    inputs->setObjectName("gradingOptPanel");
    auto* form = new QFormLayout(inputs);
    form->setContentsMargins(8, 6, 8, 6);
    form->setVerticalSpacing(4);
    m_Ground = new QComboBox(inputs);
    m_Ground->setToolTip("The existing ground the grading group is measured against.");
    m_Group = new QComboBox(inputs);
    m_Group->setToolTip("The members of this group move; GRADINGGROUP sets how each may move.");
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
    m_Redaylight->setToolTip("Re-run each grading's side slopes to the ground as members move, so footprints follow "
                             "and Apply moves the feature lines too.\nOff moves the group itself and keeps every "
                             "footprint where it is.");
    form->addRow(m_Redaylight);
    m_ToleranceYd3 = new QDoubleSpinBox(inputs);
    m_ToleranceYd3->setRange(0.001, 1.0e6);
    m_ToleranceYd3->setDecimals(3);
    m_ToleranceYd3->setValue(GoSurvey::Terrain::kGradingOptimizationToleranceFt3 / kCubicFeetPerCubicYard);
    m_ToleranceYd3->setSuffix(" yd³");
    m_ToleranceYd3->setToolTip("How close to the target net volume counts as met.");
    m_PondingFt = new QDoubleSpinBox(inputs);
    m_PondingFt->setRange(0.0, 10.0);
    m_PondingFt->setDecimals(2);
    m_PondingFt->setSingleStep(0.01);
    m_PondingFt->setValue(GoSurvey::Terrain::kPondingMinDepthFt);
    m_PondingFt->setSuffix(" ft");
    m_PondingFt->setToolTip("Standing water shallower than this is a puddle and is not reported.");
    m_Seconds = new QDoubleSpinBox(inputs);
    m_Seconds->setRange(1.0, 3600.0);
    m_Seconds->setDecimals(0);
    m_Seconds->setValue(30.0);
    m_Seconds->setSuffix(" s");
    m_Seconds->setToolTip("The search stops here, or sooner once more starts find nothing better, and keeps its best.");
    form->addRow("Target within ±", m_ToleranceYd3);
    form->addRow("Report water deeper than", m_PondingFt);
    form->addRow("Search for at most", m_Seconds);
    // ADR-0020: after the search, regrade each Auto infill point by point so every point drains.
    m_Drainage = new QCheckBox("Regrade infills so every point drains", inputs);
    m_Drainage->setToolTip("After the search, regrade each infill whose mode is Auto point by point, so water from "
                           "every point reaches a drain or a marked outlet, with the net still on target.\nApply "
                           "writes the points as spot elevations and draws the valleys and ridges as feature lines.");
    form->addRow(m_Drainage);
    m_SpacingFt = new QDoubleSpinBox(inputs);
    m_SpacingFt->setRange(1.0, 1000.0);
    m_SpacingFt->setDecimals(1);
    m_SpacingFt->setValue(10.0);
    m_SpacingFt->setSuffix(" ft");
    m_SpacingFt->setToolTip("How far apart the regraded points are. Closer points follow the ground better and take "
                            "longer.");
    m_Smooth = new QSlider(Qt::Horizontal, inputs);
    m_Smooth->setRange(0, 100);
    m_Smooth->setValue(50);
    m_Smooth->setToolTip("Left: least earthwork. Right: the smoothest surface, with no washboard ridges.");
    form->addRow("Point spacing", m_SpacingFt);
    form->addRow("Smoothness", m_Smooth);
    leftBox->addWidget(inputs);

    // The three best answers, to flip between before Apply.
    auto* answers = new QHBoxLayout;
    answers->setSpacing(4);
    answers->addWidget(new QLabel("Answer", left));
    m_AnswerGroup = new QButtonGroup(this);
    for (int i = 0; i < 3; ++i) {
      auto* b = new QPushButton(i == 0 ? "1 · best" : QString::number(i + 1), left);
      b->setCheckable(true);
      b->setEnabled(false);
      b->setToolTip(i == 0 ? "The best answer the search found." : "The next best answer that differs from those above.");
      m_AnswerGroup->addButton(b, i);
      answers->addWidget(b);
    }
    answers->addStretch(1);
    leftBox->addLayout(answers);

    auto* tiles = new QGridLayout;
    tiles->setSpacing(4);
    m_TileWork = MakeTile(tiles, 0, 0, "Earthwork", left);
    m_TileNet = MakeTile(tiles, 0, 1, "Net", left);
    m_TileCut = MakeTile(tiles, 1, 0, "Cut", left);
    m_TileFill = MakeTile(tiles, 1, 1, "Fill", left);
    m_TileRules = MakeTile(tiles, 2, 0, "Rules", left);
    m_TileDrainage = MakeTile(tiles, 2, 1, "Drainage", left);
    leftBox->addLayout(tiles);

    m_SideTabs = new QTabWidget(left);
    m_SideTabs->setDocumentMode(true);
    m_SideTabs->addTab(BuildRulesTab(), "Rules");
    m_SideTabs->addTab(BuildMembersTab(), "Members");
    m_SideTabs->setMinimumHeight(190);
    leftBox->addWidget(m_SideTabs, 1);
    // A window too short for the inputs scrolls them; squeezed, their rows drew over each other.
    auto* leftScroll = new QScrollArea(split);
    leftScroll->setFrameShape(QFrame::NoFrame);
    leftScroll->setWidgetResizable(true);
    leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    leftScroll->setMinimumWidth(left->minimumSizeHint().width());
    leftScroll->setWidget(left);
    split->addWidget(leftScroll);

    // Right: the 3D view and the plan on top; the section and the search below.
    auto* views = new QSplitter(Qt::Vertical, split);
    m_ViewTabs = new QTabWidget(views);
    m_ViewTabs->setDocumentMode(true);
    m_Site = MakeSiteView(m_Scene, m_ViewTabs);
    m_Plan = MakePlanView(m_Scene, m_ViewTabs);
    m_ViewTabs->addTab(m_Plan, "Plan");
    m_ViewTabs->addTab(m_Site, "3D view");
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
    split->setSizes({460, 820});

    // Footer: progress, what is happening, time left, and the actions.
    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    m_Progress = new QProgressBar(this);
    m_Progress->setRange(0, 1000);
    m_Progress->setTextVisible(false);
    m_Progress->setFixedWidth(180);
    m_Status = new QLabel(this);
    m_Status->setWordWrap(true);
    m_Eta = new QLabel(this);
    m_Eta->setObjectName("gradingOptSub");
    m_Run = new QPushButton("Run again", this);
    m_Stop = new QPushButton("Stop", this);
    m_Stop->setToolTip("Stop searching and keep the best answers found so far.");
    m_Apply = new QPushButton("Apply", this);
    m_Apply->setDefault(true);
    m_Apply->setEnabled(false);
    auto* close = new QPushButton("Close", this);
    footer->addWidget(m_Progress);
    footer->addWidget(m_Status, 1);
    footer->addWidget(m_Eta);
    footer->addSpacing(8);
    footer->addWidget(m_Run);
    footer->addWidget(m_Stop);
    footer->addWidget(m_Apply);
    footer->addWidget(close);
    root->addLayout(footer);

    connect(m_Target, &QRadioButton::toggled, m_TargetYd3, &QWidget::setEnabled);
    connect(m_Target, &QRadioButton::toggled, this, [this] { Rerun(); });
    connect(m_TargetYd3, &QDoubleSpinBox::valueChanged, this, [this] { Rerun(); });
    connect(m_Ground, &QComboBox::currentIndexChanged, this, [this] { Rerun(); });
    connect(m_Group, &QComboBox::currentIndexChanged, this, [this] {
      LoadGroupSettings();
      Rerun();
    });
    connect(m_Redaylight, &QCheckBox::toggled, this, [this] { Rerun(); });
    connect(m_ToleranceYd3, &QDoubleSpinBox::valueChanged, this, [this] { Rerun(); });
    connect(m_PondingFt, &QDoubleSpinBox::valueChanged, this, [this] { Rerun(); });
    connect(m_Seconds, &QDoubleSpinBox::valueChanged, this, [this] { Rerun(); });
    connect(m_Drainage, &QCheckBox::toggled, this, [this](bool on) {
      m_SpacingFt->setEnabled(on);
      m_Smooth->setEnabled(on);
      Rerun();
    });
    connect(m_SpacingFt, &QDoubleSpinBox::valueChanged, this, [this] { Rerun(); });
    connect(m_Smooth, &QSlider::valueChanged, this, [this] { Rerun(); });
    m_SpacingFt->setEnabled(false);
    m_Smooth->setEnabled(false);
    connect(m_AnswerGroup, &QButtonGroup::idClicked, this, [this](int id) { ShowAnswer(id); });
    connect(m_Run, &QPushButton::clicked, this, [this] { Start(); });
    connect(m_Stop, &QPushButton::clicked, this, [this] {
      m_Stop->setEnabled(false);
      if (m_Debounce.isActive()) {
        m_Debounce.stop();
        ShowStatus("Stopped.", false);
      } else {
        m_StopSearch.store(true);  // the worker hands back the best so far
        ShowStatus("Stopping; keeping the best answers so far…", false);
      }
    });
    connect(m_Apply, &QPushButton::clicked, this, [this] { Apply(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
  }

  QWidget* BuildRulesTab() {
    auto* tab = new QWidget(this);
    auto* box = new QVBoxLayout(tab);
    box->setContentsMargins(0, 4, 0, 0);
    box->setSpacing(4);
    m_Rules = new QTableWidget(0, 6, tab);
    m_Rules->setHorizontalHeaderLabels({"#", "Type", "Applies to", "Value", "Must", "Status"});
    m_Rules->verticalHeader()->setVisible(false);
    // Value and Status share what is left and elide (the tooltip has the whole rule); the rest fit their contents.
    m_Rules->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_Rules->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_Rules->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    m_Rules->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_Rules->setTextElideMode(Qt::ElideRight);
    m_Rules->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_Rules->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_Rules->setSelectionMode(QAbstractItemView::SingleSelection);
    m_Rules->setWordWrap(false);
    box->addWidget(m_Rules, 1);

    auto* edit = new QHBoxLayout;
    edit->setSpacing(4);
    auto* must = new QPushButton("Must / Should", tab);
    must->setToolTip("Switch the selected rule between Must (has to hold) and Should (kept when it can be).");
    auto* remove = new QPushButton("Remove", tab);
    auto* lock = new QPushButton("Pick lock…", tab);
    lock->setToolTip("Click a member's vertex in the drawing to hold it at its elevation. A tilting member pivots "
                     "about it.");
    auto* drain = new QPushButton("Pick drain…", tab);
    drain->setToolTip("Click where a drain goes. Water that reaches it drains away; its rim follows the grade.");
    auto* outlet = new QPushButton("Pick outlet…", tab);
    outlet->setToolTip("Click both ends of a pad edge where water may run off, such as the edge along a street.");
    auto* addButton = new QPushButton("New rule…", tab);
    addButton->setObjectName("gradingRuleNew");
    addButton->setToolTip("Pick a rule from a list and fill it in.");
    edit->addWidget(addButton);
    edit->addWidget(must);
    edit->addWidget(remove);
    edit->addStretch(1);
    box->addLayout(edit);
    auto* picks = new QHBoxLayout;
    picks->setSpacing(4);
    picks->addWidget(lock);
    picks->addWidget(drain);
    picks->addWidget(outlet);
    picks->addStretch(1);
    box->addLayout(picks);
    m_EditButtons = {addButton, must, remove, lock, drain, outlet};

    connect(addButton, &QPushButton::clicked, this, [this] { AddRule(); });
    connect(must, &QPushButton::clicked, this, [this] {
      const GradingRuleStatus* rule = SelectedRule();
      if (!rule) return;
      RunCommand("GRADINGRULE " + Group() + ", " + (rule->must ? "Should" : "Must") + ", " +
                 QString::number(rule->number));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
      if (const GradingRuleStatus* rule = SelectedRule())
        RunCommand("GRADINGRULE " + Group() + ", Remove, " + QString::number(rule->number));
    });
    connect(lock, &QPushButton::clicked, this, [this] {
      Pick("Click the member vertex to lock. Esc to cancel.",
           [this](double x, double y) { RunCommand("GRADINGGROUP " + Group() + ", Lock " + World(x, y, " ")); });
    });
    connect(drain, &QPushButton::clicked, this, [this] {
      Pick("Click where the drain goes. Esc to cancel.",
           [this](double x, double y) { RunCommand("DRAIN " + NextDrainName() + ", " + World(x, y)); });
    });
    connect(outlet, &QPushButton::clicked, this, [this] {
      Pick("Click one end of the edge water may run off. Esc to cancel.", [this](double x1, double y1) {
        Pick("Click the other end of that edge. Esc to cancel.", [this, x1, y1](double x2, double y2) {
          RunCommand("GRADINGGROUP " + Group() + ", Outlet " + World(x1, y1, " ") + " " + World(x2, y2, " "));
        });
      });
    });
    return tab;
  }

  // ADR-0019: the group's members, how each may move and how the answer on show moves it. Mode and Edge run
  // GRADINGGROUP on that member, so each change is one undo step and restarts the search.
  QWidget* BuildMembersTab() {
    m_Members = new QTableWidget(0, 4, this); m_Members->setObjectName("gradingMembers");
    m_Members->setHorizontalHeaderLabels({"Member", "Mode", "Edge", "Move"});
    m_Members->verticalHeader()->setVisible(false);
    m_Members->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_Members->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_Members->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_Members->setTextElideMode(Qt::ElideRight);
    m_Members->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_Members->setSelectionMode(QAbstractItemView::NoSelection);
    m_Members->setWordWrap(false);
    m_Members->setToolTip("Mode: how a member may move (Auto shifts a flat member and tilts a sloped one). Edge: "
                          "Slope re-runs its side slopes to the ground; Hard keeps its footprint.");
    return m_Members;
  }

  // One row per member, with its mode and edge as the drawing has them.
  void FillMembers() {
    m_Members->setRowCount(0);
    m_MemberRows.clear();
    const CadSurface* group = GroupSurface();
    if (!group) return;
    m_MemberRows = GradingGroupMemberRows(m_State, *group);
    const bool canEdit = ApplyBlockedReason().isEmpty();
    m_Members->setRowCount(static_cast<int>(m_MemberRows.size()));
    for (size_t i = 0; i < m_MemberRows.size(); ++i) {
      const GradingMemberRow& row = m_MemberRows[i];
      const int r = static_cast<int>(i);
      const QString name = QString::fromStdString(row.name);
      auto* item = new QTableWidgetItem(name);
      item->setToolTip(name);
      m_Members->setItem(r, 0, item);
      // A member whose line is gone cannot be named, so nothing about it can be set.
      QComboBox* mode = MemberCombo(kGradingModeNames, &CadGradingModeName::mode, row.mode, name, "Mode");
      mode->setEnabled(canEdit && !row.missing);
      m_Members->setCellWidget(r, 1, mode);
      // A member with no side slopes always keeps its footprint, so its edge is not a choice.
      QComboBox* edge = MemberCombo(kGradingEdgeNames, &CadGradingEdgeName::edge, row.edge, name, "Edge");
      edge->setEnabled(canEdit && !row.missing && row.hasSlopes);
      if (!row.hasSlopes) edge->setToolTip("No side slopes to re-run: it always keeps its footprint.");
      m_Members->setCellWidget(r, 2, edge);
      m_Members->setItem(r, 3, new QTableWidgetItem(QString()));
    }
  }

  // A combo of a word table's entries showing \p current; picking one runs "GRADINGGROUP g, <verb> <word>, <member>".
  template <typename Entry, size_t N, typename Value>
  QComboBox* MemberCombo(const Entry (&table)[N], Value Entry::*value, Value current, const QString& member,
                         const QString& verb) {
    auto* combo = new QComboBox(m_Members);
    for (const Entry& n : table) {
      QString label = QString::fromLatin1(n.label);
      label[0] = label[0].toUpper();
      combo->addItem(label, QString::fromLatin1(n.word));
      if (n.*value == current) combo->setCurrentIndex(combo->count() - 1);
    }
    connect(combo, &QComboBox::activated, this,
            [this, member, verb, combo] { SetMember(member, verb + " " + combo->currentData().toString()); });
    return combo;
  }

  void SetMember(const QString& member, const QString& option) {
    if (member.contains(',')) {
      ShowStatus("Rename \"" + member + "\" to remove the comma from its name, then set it here.", true);
    } else {
      RunCommand("GRADINGGROUP " + Group() + ", " + option + ", " + member);
    }
    // Shows the drawing's value again (a refused change reverts), once the combo that asked has finished its signal.
    QTimer::singleShot(0, this, [this] { FillMembers(); });
  }

  // How the answer on show moves each member, or blank before there is one.
  void ShowMemberMoves(const std::vector<std::string>& moves) {
    for (int r = 0; r < m_Members->rowCount(); ++r) {
      const QString text = static_cast<size_t>(r) < moves.size() ? QString::fromStdString(moves[static_cast<size_t>(r)])
                                                                 : QString();
      if (QTableWidgetItem* item = m_Members->item(r, 3)) {
        item->setText(text);
        item->setToolTip(text);
      }
    }
  }

  // --- the drawing ----------------------------------------------------------------------------------------------------
  std::uint64_t DrawingUid() const {
    const int i = m_State.activeDrawingIdx;
    return i >= 0 && static_cast<size_t>(i) < m_State.drawingTabs.size() ? m_State.drawingTabs[static_cast<size_t>(i)].uid
                                                                          : 0;
  }

  const CadSurface* GroupSurface() const {
    for (const CadSurface& s : m_State.drawing.cadSurfaces)
      if (s.gradingGroup && QString::fromStdString(s.name) == m_Group->currentText()) return &s;
    return nullptr;
  }

  QString Group() const { return m_Group->currentText(); }

  // Drawing-local to typed world coordinates, "x, y".
  QString World(double x, double y, const QString& sep = ", ") const {
    const int p = std::max(m_State.displayLinearPrecision, 3);
    return QString::fromStdString(FormatLinear(x + m_State.drawing.worldDocumentOriginX, p)) + sep +
           QString::fromStdString(FormatLinear(y + m_State.drawing.worldDocumentOriginY, p));
  }

  QString NextDrainName() const {
    for (int n = 1;; ++n) {
      const std::string name = "D" + std::to_string(n);
      if (std::none_of(m_State.drawing.drains.begin(), m_State.drawing.drains.end(),
                       [&name](const CadDrain& d) { return d.name == name; }))
        return QString::fromStdString(name);
    }
  }

  void FillLists() {
    QStringList grounds, groups;
    for (const CadSurface& surface : m_State.drawing.cadSurfaces) {
      if (!surface.tin) continue;
      (surface.gradingGroup ? groups : grounds).append(QString::fromStdString(surface.name));
    }
    for (auto [combo, names] : {std::pair{m_Ground, grounds}, std::pair{m_Group, groups}}) {
      QStringList now;
      for (int i = 0; i < combo->count(); ++i) now << combo->itemText(i);
      if (now == names) continue;
      const QString keep = combo->currentText();
      const QSignalBlocker block(combo);
      combo->clear();
      combo->addItems(names);
      if (const int i = combo->findText(keep); i >= 0) combo->setCurrentIndex(i);
    }
  }

  // The group's settings from its last Apply (ADR-0019), shown without starting a second run.
  void LoadGroupSettings() {
    const CadSurface* surface = GroupSurface();
    if (!surface) return;
    const CadGradingOptimizeSettings& g = surface->gradingOptimize;
    const QSignalBlocker b1(m_Redaylight), b2(m_ToleranceYd3), b3(m_PondingFt), b4(m_Seconds), b5(m_Drainage),
        b6(m_SpacingFt), b7(m_Smooth);
    m_Redaylight->setChecked(!g.rigid);
    m_ToleranceYd3->setValue(g.toleranceFt3 / kCubicFeetPerCubicYard);
    m_PondingFt->setValue(g.pondingMinDepthFt);
    m_Seconds->setValue(g.searchSeconds);
    m_Drainage->setChecked(g.drainage);
    m_SpacingFt->setValue(g.drainageSpacingFt);
    m_Smooth->setValue(static_cast<int>(std::lround(g.drainageSmoothness * 100.0)));
    m_SpacingFt->setEnabled(g.drainage);
    m_Smooth->setEnabled(g.drainage);
  }

  void SyncWithDrawing() {
    if (DrawingUid() != m_DrawingUid) {  // another drawing is active: this window was for the last one
      close();
      return;
    }
    if (m_Picking) return;
    const std::string sig = GradingOptimizationInputsSignature(m_State);
    if (sig == m_Signature) return;
    m_Signature = sig;
    FillLists();
    Rerun();
  }

  // --- rules, locks and drains: the typed commands, so each is one undo step ------------------------------------------
  void RunCommand(const QString& command) {
    if (DrawingUid() != m_DrawingUid) {
      close();
      return;
    }
    if (m_Hooks.readOnly()) {
      ShowStatus("This drawing is read-only, so its rules cannot change.", true);
      return;
    }
    if (Group().contains(',')) {
      ShowStatus("Rename the group to remove the comma from its name, then edit its rules.", true);
      return;
    }
    const size_t before = m_Log.size();
    m_Hooks.submit(command);
    // The command's own answer, so a refusal shows here and not only on the command line.
    for (size_t i = before; i < m_Log.size(); ++i)
      if (m_Log[i].find(" - ") != std::string::npos) ShowStatus(QString::fromStdString(m_Log[i]), false);
    SyncWithDrawing();
  }

  void AddRule() {
    QStringList members, lines;
    for (const GradingMemberRow& row : m_MemberRows)
      if (!row.missing) members << QString::fromStdString(row.name);
    for (const auto& line : m_State.drawing.featureLineInfo) lines << QString::fromStdString(line.name);
    if (auto parts = gradingopt::AskForGradingRule(this, members, lines)) FinishRule(std::move(*parts));
  }

  // Asks for the rule's points one after another, then adds it.
  void FinishRule(std::vector<gradingopt::RulePart> parts) {
    const auto point = std::find_if(parts.begin(), parts.end(), [](const auto& part) { return !part.prompt.isEmpty(); });
    if (point == parts.end()) {
      QStringList text;
      for (const auto& part : parts) text << part.text;
      RunCommand("GRADINGRULE " + QString::fromStdString(StringUtil::commaField(Group().toStdString())) + ", " + text.join(", "));
      return;
    }
    const auto at = point - parts.begin();
    Pick(point->prompt + " Esc to cancel.", [this, parts = std::move(parts), at](double x, double y) mutable {
      parts[static_cast<size_t>(at)] = {World(x, y), {}};
      FinishRule(std::move(parts));
    });
  }

  const GradingRuleStatus* SelectedRule() const {
    const int row = m_Rules->currentRow();
    if (row < 0 || static_cast<size_t>(row) >= m_RuleRows.size()) return nullptr;
    const GradingRuleStatus& r = m_RuleRows[static_cast<size_t>(row)];
    if (r.number <= 0) return nullptr;  // a drain's own rule or the Drainage default: change the drain or add a rule
    return &r;
  }

  // Tucks the window away for one click in the drawing, then brings it back.
  void Pick(const QString& prompt, std::function<void(double, double)> done) {
    if (!m_Hooks.pickPoint || m_Picking) return;
    m_Picking = true;
    m_Log.push_back("Grading Optimization: " + prompt.toStdString());
    if (m_Hooks.refresh) m_Hooks.refresh();
    const QRect where = geometry();
    const bool maximized = isMaximized();
    hide();
    QPointer<GradingOptimizerWindow> self(this);
    m_Hooks.pickPoint([self, where, maximized, done = std::move(done)](std::optional<ray3d::Vec3> point) {
      if (!self) return;
      self->m_Picking = false;
      if (self->DrawingUid() != self->m_DrawingUid) {
        self->close();
        return;
      }
      if (maximized) {
        self->showMaximized();
      } else {  // back where it was, at the size it was
        self->setGeometry(where);
        self->show();
        self->setGeometry(where);
      }
      self->raise();
      self->activateWindow();
      if (point) done(point->x, point->y);
      else self->ShowStatus("Pick cancelled.", false);
    });
  }

  // --- the search -----------------------------------------------------------------------------------------------------
  void Rerun() {
    ++m_RunId;
    m_StopSearch.store(true);
    m_Abort.store(true);
    m_Clock.stop();
    ResetAnswers();
    ShowRules({}, false);
    RepaintViews();
    m_Stop->setEnabled(true);
    ShowStatus("Waiting to search…", false);
    m_Debounce.start(350);
  }

  double TargetYd3() const { return m_Target->isChecked() ? m_TargetYd3->value() : 0.0; }
  // The default is used exactly when the field shows it, so the window and the typed command agree to the bit.
  double ToleranceFt3() const {
    const double defaultFt3 = GoSurvey::Terrain::kGradingOptimizationToleranceFt3;
    return std::abs(m_ToleranceYd3->value() - defaultFt3 / kCubicFeetPerCubicYard) <= 1e-9
               ? defaultFt3
               : m_ToleranceYd3->value() * kCubicFeetPerCubicYard;
  }
  CadGradingOptimizeSettings Settings() const {
    CadGradingOptimizeSettings s;
    s.toleranceFt3 = ToleranceFt3();
    s.pondingMinDepthFt = m_PondingFt->value();
    s.rigid = !m_Redaylight->isChecked();
    s.searchSeconds = m_Seconds->value();
    s.drainage = m_Drainage->isChecked();
    s.drainageSpacingFt = m_SpacingFt->value();
    s.drainageSmoothness = m_Smooth->value() / 100.0;
    return s;
  }

  void ShowStatus(const QString& text, bool warn) {
    m_Status->setText(text.left(1).toUpper() + text.mid(1));
    m_Status->setStyleSheet(warn ? "color:" + QString(QtAccentFor(IsDark()).warn) + ";" : QString());
  }

  void Abort() {
    m_StopSearch.store(true);
    m_Abort.store(true);
    if (m_Worker.joinable()) m_Worker.join();
    m_StopSearch.store(false);
    m_Abort.store(false);
  }

  void ResetAnswers() {
    m_Result = {};
    m_Answers.clear();
    m_Scene.candidates.clear();
    m_Scene.answers.clear();
    m_Scene.shownAnswer = -1;
    m_Scene.moved.reset();
    m_Scene.ponding = {};
    m_Scene.haveVolumes = false;
    m_Scene.moveNote.clear();
    m_Scene.answerLines.clear();
    m_Scene.finished = false;
    m_Apply->setEnabled(false);
    m_Progress->setValue(0);
    m_Eta->clear();
    for (QAbstractButton* b : m_AnswerGroup->buttons()) {
      b->setEnabled(false);
      b->setChecked(false);
    }
    for (Tile* t : {&m_TileWork, &m_TileNet, &m_TileCut, &m_TileFill, &m_TileRules, &m_TileDrainage}) {
      t->value->setStyleSheet({});
      t->value->setText("—");
      t->note->setText(" ");
    }
  }

  // Starts a search for the current inputs. One already going is dropped; its late messages are ignored by id.
  void Start() {
    m_Debounce.stop();
    if (DrawingUid() != m_DrawingUid) {
      close();
      return;
    }
    Abort();
    ++m_RunId;
    m_Signature = GradingOptimizationInputsSignature(m_State);
    ResetAnswers();
    FillMembers();
    const bool canEdit = !m_Hooks.readOnly();
    for (QPushButton* b : m_EditButtons) b->setEnabled(canEdit);

    const auto refuse = [this](const std::string& why) {
      m_Scene.picture.reset();
      m_Searched = {};
      m_Clock.stop();
      m_Stop->setEnabled(false);
      ShowRules({}, false);
      ShowStatus(QString::fromStdString(why), true);
      RepaintViews();
    };
    GradingOptimizationInputs in;
    std::string why;
    if (!PrepareGradingOptimization(m_State, m_Ground->currentText().toStdString(), Group().toStdString(), TargetYd3(),
                                    &in, &why)) {
      refuse(why);
      return;
    }
    // ADR-0019: every trial moves the units by their modes and locks, from sources resolved here on the UI thread.
    std::shared_ptr<const GradingOptimizationPlan> plan =
        PrepareGradingOptimizationPlan(m_State, in.groupName, !m_Redaylight->isChecked(), &why, m_Drainage->isChecked());
    if (!plan) {
      refuse(why);
      return;
    }
    m_Searched = {plan, in};
    ShowRules(UnjudgedGradingRules(*plan), false);
    ShowMarkers();
    m_Scene.targetFt3 = in.targetNetFt3;
    m_Scene.groundName = QString::fromStdString(in.groundName);
    m_Scene.groupName = QString::fromStdString(in.groupName);
    const bool needPicture = !m_Scene.picture || m_PictureGround != in.ground || m_PictureDesign != in.design;
    if (needPicture) {
      m_Scene.picture.reset();
      m_Scene.hillshade.clear();
      m_PictureGround = in.ground;
      m_PictureDesign = in.design;
    }
    ShowStatus(needPicture ? "Sampling the surfaces…" : "Searching…", false);
    m_Stop->setEnabled(true);
    m_Started.start();
    m_Clock.start();
    RepaintViews();

    const int id = m_RunId;
    const CadGradingOptimizeSettings settings = Settings();
    std::shared_ptr<const GradingOptimizationPicture> base = needPicture ? nullptr : m_Scene.picture;
    m_Worker = std::thread([this, id, in, plan, settings, base]() mutable {
      if (!base) {
        auto picture = std::make_shared<const GradingOptimizationPicture>(GoSurvey::Terrain::PictureGradingOptimization(
            in.ground->vertsXyz, in.ground->indices, in.design->vertsXyz, in.design->indices,
            GoSurvey::Terrain::kGradingOptimizationPictureCells, GoSurvey::Terrain::kGradingOptimizationSectionSamples,
            &m_Abort));
        if (picture->cols == 0) return;  // stopped while sampling
        base = picture;
        QMetaObject::invokeMethod(this, [this, id, picture] { OnPicture(id, picture); }, Qt::QueuedConnection);
      }
      // Pictures one answer on the start's raster, so the views compare it cell by cell.
      const auto picture = [&](const GradingMove& move) -> std::shared_ptr<const GradingOptimizationPicture> {
        const auto moved = BuildMovedGradingGroup(*plan, move, nullptr);
        if (!moved) return nullptr;
        auto pic = GoSurvey::Terrain::RepictureGradingDesign(*base, moved->vertsXyz, moved->indices, &m_Abort);
        if (pic.cols == 0) return nullptr;
        return std::make_shared<const GradingOptimizationPicture>(std::move(pic));
      };
      auto lastLive = std::chrono::steady_clock::now() - std::chrono::milliseconds(kLiveMs);
      std::optional<GradingAnswer> bestSoFar;
      const auto onCandidate = [&](const GradingAnswer& a) {
        Candidate c{a.cutFt3, a.fillFt3, a.mustBroken > 0, a.shouldBroken > 0, false};
        if (!bestSoFar || GradingAnswerBetter(a, *bestSoFar)) {
          bestSoFar = a;
          c.best = true;
        }
        std::shared_ptr<const GradingOptimizationPicture> live;
        if (std::chrono::steady_clock::now() - lastLive >= std::chrono::milliseconds(kLiveMs)) {
          live = picture(a.move);
          lastLive = std::chrono::steady_clock::now();
        }
        QMetaObject::invokeMethod(this, [this, id, c, live, a] { OnCandidate(id, c, live, a); }, Qt::QueuedConnection);
      };
      GradingSearchResult result =
          SearchGradingGroup(*plan, *in.ground, in.targetNetFt3, settings, &m_StopSearch, onCandidate);
      // The kept answers, judged on the fine raster as GRADINGOPTIMIZE reports them, and pictured.
      std::vector<ShownAnswer> shown;
      for (size_t n = 0; n < result.answers.size(); ++n) {
        GradingAnswer& a = result.answers[n];
        if (m_Abort.load()) return;
        if (settings.drainage) {  // ADR-0020: the answer as Apply would write it, regraded point by point
          if (!shown.empty() && m_StopSearch.load()) break;
          QMetaObject::invokeMethod(
              this, [this, id, n] { OnDraining(id, n); }, Qt::QueuedConnection);
          auto drained = std::make_shared<const GradingDrainedAnswer>(
              DrainGradingAnswer(*plan, *in.ground, a, in.targetNetFt3, settings, &m_StopSearch));
          if (m_Abort.load()) return;
          if (!shown.empty() && m_StopSearch.load() && !drained->ran) break;
          std::shared_ptr<const GradingOptimizationPicture> pic;
          if (drained->ran) {
            a = drained->answer;
            if (auto p = GoSurvey::Terrain::RepictureGradingDesign(*base, drained->tin->vertsXyz, drained->tin->indices,
                                                                   &m_Abort);
                p.cols > 0)
              pic = std::make_shared<const GradingOptimizationPicture>(std::move(p));
          }
          shown.push_back({drained->ran ? pic : picture(a.move), a, drained});
          continue;
        }
        bool ok = false;
        std::string why;
        GradingAnswer fine = JudgeGradingAnswer(*plan, *in.ground, a.move, settings.pondingMinDepthFt,
                                                GoSurvey::Terrain::kGradingOptimizationPictureCells, &ok, &why);
        if (ok) a.rules = fine.rules;
        shown.push_back({picture(a.move), a, nullptr});
      }
      if (settings.drainage) {
        std::stable_sort(shown.begin(), shown.end(), [](const ShownAnswer& a, const ShownAnswer& b) {
          return GradingDrainedBetter(*a.drained, *b.drained);
        });
        result.answers.clear();
        for (const auto& s : shown) result.answers.push_back(s.answer);
      }
      QMetaObject::invokeMethod(this, [this, id, result, shown] { OnFinished(id, result, shown); },
                                Qt::QueuedConnection);
    });
  }

  void OnPicture(int id, std::shared_ptr<const GradingOptimizationPicture> picture) {
    if (id != m_RunId || picture->cols == 0) return;
    m_Scene.picture = std::move(picture);
    m_Scene.hillshade = Hillshade(*m_Scene.picture);
    m_Scene.contourInterval = ContourInterval(*m_Scene.picture);
    m_Scene.depthScale = DepthScale(*m_Scene.picture);
    if (!m_StopSearch.load()) ShowStatus("Searching…", false);
    RepaintViews();
  }

  void OnCandidate(int id, const Candidate& c, std::shared_ptr<const GradingOptimizationPicture> live,
                   const GradingAnswer& a) {
    if (id != m_RunId) return;
    m_Scene.candidates.push_back(c);
    if (live && m_Scene.picture) {
      m_Scene.moved = std::move(live);
      ShowFigures(a, false);
      m_Site->update();
      m_Plan->update();
      m_Section->update();
    }
    if (!m_StopSearch.load())
      ShowStatus("Searching… tried " + QString::number(m_Scene.candidates.size()) + " answers; the views show the latest.",
                 false);
    m_Chart->update();
  }

  void OnDraining(int id, size_t n) {
    if (id != m_RunId) return;
    if (!m_StopSearch.load())
      ShowStatus("Regrading answer " + QString::number(n + 1) + " point by point so every point drains…", false);
  }

  void OnFinished(int id, const GradingSearchResult& result, const std::vector<ShownAnswer>& shown) {
    if (id != m_RunId) return;
    m_Clock.stop();
    m_Stop->setEnabled(false);
    m_Result = result;
    m_Result.cancelled = m_StopSearch.exchange(false) || result.cancelled;
    m_Answers = shown;
    m_Scene.finished = true;
    m_Progress->setValue(1000);
    m_Eta->setText(QString::number(result.evaluations) + " tries in " +
                   QString::number(m_Started.elapsed() / 1000.0, 'f', 1) + " s");
    if (!result.succeeded || m_Answers.empty()) {
      m_Scene.moved.reset();
      ShowStatus(QString::fromStdString(result.message.empty() ? "No answer reaches the target." : result.message),
                 true);
      RepaintViews();
      return;
    }
    // The kept answers on the chart: each is the try with its earthwork.
    m_Scene.answers.clear();
    for (const ShownAnswer& s : m_Answers) {
      int found = -1;
      for (size_t i = 0; i < m_Scene.candidates.size(); ++i)
        if (std::abs(m_Scene.candidates[i].cutFt3 - s.answer.cutFt3) < 1e-9 &&
            std::abs(m_Scene.candidates[i].fillFt3 - s.answer.fillFt3) < 1e-9) {
          found = static_cast<int>(i);
          break;
        }
      m_Scene.answers.push_back(found);
    }
    for (QAbstractButton* b : m_AnswerGroup->buttons())
      b->setEnabled(m_AnswerGroup->id(b) < static_cast<int>(m_Answers.size()));
    ShowAnswer(0);
  }

  // Shows answer \p n (0-based) of the kept ones: the views, the figures, the moves and the rules.
  void ShowAnswer(int n) {
    if (n < 0 || static_cast<size_t>(n) >= m_Answers.size()) return;
    const ShownAnswer& s = m_Answers[static_cast<size_t>(n)];
    m_Scene.shownAnswer = n;
    if (QAbstractButton* b = m_AnswerGroup->button(n)) b->setChecked(true);
    m_Scene.moved = s.picture;
    m_Scene.answerLines.clear();
    if (s.drained) {
      for (const auto& v : s.drained->valleys) m_Scene.answerLines.push_back({SceneLine::Kind::Valley, v});
      for (const auto& r : s.drained->ridges) m_Scene.answerLines.push_back({SceneLine::Kind::Ridge, r});
    }
    ShowFigures(s.answer, true, s.drained.get());
    ShowRules(s.answer.rules, true);
    ShowMemberMoves(DescribeGradingMemberMoves(*m_Searched.plan, s.answer.move, m_State.displayLinearPrecision));

    int broken = 0, brokenMust = 0;
    for (const GradingRuleStatus& r : s.answer.rules)
      if (!r.met) ++broken, brokenMust += r.must ? 1 : 0;
    const QString which = m_Answers.size() > 1 ? "Answer " + QString::number(n + 1) + " of " +
                                                     QString::number(m_Answers.size()) + ": "
                                               : QString();
    const QString result = m_Result.cancelled ? "Stopped early. " : QString();
    if (s.drained && !s.drained->ran)
      ShowStatus(result + which + QString::fromStdString(s.drained->report.empty() ? std::string() : s.drained->report.front()),
                 true);
    else if (s.drained && !s.drained->meetsNet)
      ShowStatus(result + which + "the drainage answer misses the net target.", true);
    else if (s.drained && brokenMust > 0)
      ShowStatus(result + which + "the regraded group breaks " + QString::number(brokenMust) +
                     " Must rule(s) (see Rules). You can still apply it.",
                 true);
    else if (s.drained)
      ShowStatus(result + which + "regraded so " + QString::number(s.drained->draining) + " of " +
                     QString::number(s.drained->points) + " points drain; it moves " +
                     Yd3(s.answer.cutFt3 + s.answer.fillFt3, m_Scene.precision) + " of earth. Apply to write it.",
                 s.drained->draining < s.drained->points);
    else if (s.answer.changeFt == 0.0)
      ShowStatus(result + which + "the group already meets the target as drawn. Nothing to apply.", false);
    else if (brokenMust > 0)
      ShowStatus(result + which + "no answer keeps every Must rule; this one breaks " + QString::number(brokenMust) +
                     " (see Rules). You can still apply it.",
                 true);
    else
      ShowStatus(result + which + "moves " + Yd3(s.answer.cutFt3 + s.answer.fillFt3, m_Scene.precision) +
                     " of earth" + (broken > 0 ? ", breaking " + QString::number(broken) + " Should rule(s)" : "") +
                     ". Apply to move the group.",
                 broken > 0);
    const QString blocked = ApplyBlockedReason();
    if ((s.answer.changeFt != 0.0 || s.drained) && !blocked.isEmpty()) ShowStatus(m_Status->text() + " " + blocked, true);
    const bool changes = s.drained ? s.drained->ran && s.drained->meetsNet : s.answer.changeFt != 0.0;
    m_Apply->setEnabled(changes && blocked.isEmpty());
    m_Apply->setToolTip(brokenMust > 0 ? "Apply this answer although it breaks a Must rule. One undo puts it back."
                                       : "Move the group by this answer. One undo puts it back.");
    if (m_Apply->isEnabled()) m_Apply->setFocus();
    RepaintViews();
  }

  // The figures for answer \p a; the drainage is checked only for a settled answer, and with \p drained it is how
  // many of the regraded points drain.
  void ShowFigures(const GradingAnswer& a, bool settled, const GradingDrainedAnswer* drained = nullptr) {
    const int vp = m_Scene.precision;
    m_Scene.haveVolumes = true;
    m_Scene.cutFt3 = a.cutFt3;
    m_Scene.fillFt3 = a.fillFt3;
    m_Scene.netFt3 = a.netFt3;
    m_Scene.moveNote = a.changeFt == 0.0 ? QString("as drawn")
                                         : "moved " + QString::number(a.changeFt, 'f', 2) + " ft (RMS)";
    m_TileWork.value->setText(Yd3(a.cutFt3 + a.fillFt3, vp));
    m_TileWork.note->setText("cut + fill");
    m_TileNet.value->setText(Yd3(a.netFt3, vp));
    m_TileNet.note->setText("target " + Yd3(m_Scene.targetFt3, vp));
    m_TileCut.value->setText(Yd3(a.cutFt3, vp));
    m_TileCut.note->setText("dug out");
    m_TileFill.value->setText(Yd3(a.fillFt3, vp));
    m_TileFill.note->setText("brought in");
    int met = 0, broken = 0, brokenMust = 0;
    for (const GradingRuleStatus& r : a.rules)
      r.met ? ++met : (++broken, brokenMust += r.must ? 1 : 0);
    const QString warn = "color:" + QString(QtAccentFor(IsDark()).warn) + ";";
    const QString error = QString("color:%1;").arg(BrokenRuleColor().name());
    m_TileRules.value->setText(broken == 0 ? QString::number(met) + " met" : QString::number(broken) + " broken");
    m_TileRules.value->setStyleSheet(brokenMust > 0 ? error : broken > 0 ? warn : QString());
    m_TileRules.note->setText(brokenMust > 0 ? QString::number(brokenMust) + " Must rule(s) broken"
                                             : QString::number(met) + " of " + QString::number(a.rules.size()) + " kept");
    if (!settled || !m_Scene.moved) {
      m_Scene.ponding = {};
      m_TileDrainage.value->setText("…");
      m_TileDrainage.value->setStyleSheet({});
      m_TileDrainage.note->setText("checked when the search settles");
      return;
    }
    m_Scene.ponding = GoSurvey::Terrain::FindGradingPonding(*m_Scene.moved, 0.0, m_PondingFt->value(),
                                                            GradingDrainOutletsXy(m_State));
    if (drained && drained->ran) {
      const bool all = drained->draining == drained->points;
      m_TileDrainage.value->setText(QString::number(drained->draining) + " of " + QString::number(drained->points));
      m_TileDrainage.value->setStyleSheet(all ? QString() : warn);
      m_TileDrainage.note->setText("points drain · " + QString::number(drained->valleys.size()) + " valley(s), " +
                                   QString::number(drained->ridges.size()) + " ridge(s)");
      return;
    }
    const bool wet = !m_Scene.ponding.ponds.empty();
    m_TileDrainage.value->setText(wet ? "Holds water" : "Drains");
    m_TileDrainage.value->setStyleSheet(wet ? warn : QString());
    m_TileDrainage.note->setText(wet ? PondNote(m_Scene.ponding) : "no low area on the group holds water");
  }

  // The Rules table: one row per rule, with how the answer on show fares when \p judged.
  void ShowRules(const std::vector<GradingRuleStatus>& rules, bool judged) {
    m_RuleRows = rules;
    const Palette pal = ThemePalette();
    const QColor broken = BrokenRuleColor();
    m_Rules->setRowCount(static_cast<int>(rules.size()));
    for (size_t i = 0; i < rules.size(); ++i) {
      const GradingRuleStatus& r = rules[i];
      QString status = "—";
      if (judged) status = r.met ? QString("met") : "broken: " + QString::fromStdString(r.detail);
      const QStringList cells = {r.number > 0 ? QString::number(r.number) : QString(r.type == "Drain rim" ? "drain" : "default"),
                                 QString::fromStdString(r.type),  QString::fromStdString(r.appliesTo),
                                 QString::fromStdString(r.value), r.must ? QString("Must") : QString("Should"),
                                 status};
      for (int c = 0; c < cells.size(); ++c) {
        auto* item = new QTableWidgetItem(cells[c]);
        item->setToolTip(QString::fromStdString(r.label) + (judged && !r.met ? "\n" + status : QString()));
        if (judged && !r.met && (c == 5 || c == 1)) item->setForeground(broken);
        if (judged && r.met && c == 5) item->setForeground(pal.muted);
        m_Rules->setItem(static_cast<int>(i), c, item);
      }
    }
  }

  // The rules on the views: locks, drains and the way members must fall.
  void ShowMarkers() {
    m_Scene.markers.clear();
    const CadSurface* group = GroupSurface();
    if (!group) return;
    for (const GradingLockMark& l : GradingGroupLockMarks(m_State, *group))
      m_Scene.markers.push_back({Marker::Kind::Lock, l.x, l.y, 0.0, l.wholeMember ? QString("fixed") : QString()});
    for (const GradingDrainMark& d : GradingGroupDrainMarks(m_State, *group)) {
      m_Scene.markers.push_back({Marker::Kind::Drain, d.x, d.y, 0.0, QString::fromStdString(d.name)});
      if (d.fixedRim) m_Scene.markers.push_back({Marker::Kind::Lock, d.x, d.y, 0.0, QString()});
    }
    m_Scene.ruleLines.clear();
    for (const CadGradingGroupMember& m : group->gradingMembers)
      for (const auto& o : m.outlets) {
        if (o[0] == o[2] && o[1] == o[3]) m_Scene.markers.push_back({Marker::Kind::Outlet, o[0], o[1], 0.0, "outlet"});
        else m_Scene.ruleLines.push_back({SceneLine::Kind::Outlet, {o[0], o[1], 0.0, o[2], o[3], 0.0}});
      }
    for (const CadGradingRule& r : EffectiveGradingRules(*group)) {
      if (r.kind != CadGradingRule::Kind::Fall) continue;
      double tx = r.x1, ty = r.y1;
      if (!r.drain.empty()) {
        const auto& drains = m_State.drawing.drains;
        const auto it = std::find_if(drains.begin(), drains.end(), [&r](const CadDrain& d) { return d.name == r.drain; });
        if (it == drains.end()) continue;
        tx = it->x;
        ty = it->y;
      }
      // From the middle of the member's line toward the point it must fall to.
      const int ix = FindEntityIndexById(m_State.drawing.featureLineAttrs, r.a);
      if (ix < 0 || static_cast<size_t>(ix) + 1 >= m_State.drawing.featureLineOffsets.size()) continue;
      const auto& off = m_State.drawing.featureLineOffsets;
      const auto& v = m_State.drawing.featureLineVerts;
      double cx = 0.0, cy = 0.0;
      int n = 0;
      for (int k = off[static_cast<size_t>(ix)]; k < off[static_cast<size_t>(ix) + 1]; ++k, ++n) {
        cx += v[static_cast<size_t>(k) * 3];
        cy += v[static_cast<size_t>(k) * 3 + 1];
      }
      if (n == 0) continue;
      cx /= n;
      cy /= n;
      const double deg = std::atan2(ty - cy, tx - cx) * 180.0 / 3.14159265358979323846;
      m_Scene.markers.push_back({Marker::Kind::Fall, cx, cy, deg, "falls"});
    }
  }

  void UpdateProgress() {
    if (m_Scene.finished) return;
    const double elapsed = m_Started.elapsed() / 1000.0, limit = std::max(1.0, m_Seconds->value());
    m_Progress->setValue(static_cast<int>(std::clamp(elapsed / limit, 0.02, 0.98) * 1000));
    const double left = std::max(0.0, limit - elapsed);
    m_Eta->setText(m_StopSearch.load() ? QString("Stopping…")
                                       : "at most " + QString::number(left, 'f', 0) + " s left · " +
                                             QString::number(m_Scene.candidates.size()) + " tries");
  }

  // Why Apply must stay off for this answer, or empty.
  QString ApplyBlockedReason() const {
    if (m_Hooks.readOnly()) return "This drawing is read-only, so it cannot be applied.";
    if (const CadSurface* g = GroupSurface(); g && g->dataShortcutReadOnly)
      return "This group is a data shortcut: open its source drawing to move it.";
    return {};
  }

  // ADR-0019: applies the answer on show through the same code GRADINGOPTIMIZE finishes in, as one undo step.
  void Apply() {
    if (DrawingUid() != m_DrawingUid) {
      close();
      return;
    }
    const int n = m_Scene.shownAnswer;
    if (!m_Searched.plan || n < 0 || static_cast<size_t>(n) >= m_Answers.size()) return;
    // The search ran on the drawing as it was; refuse if it has changed since.
    GradingOptimizationInputs now;
    std::string why;
    if (!PrepareGradingOptimization(m_State, m_Ground->currentText().toStdString(), Group().toStdString(), TargetYd3(),
                                    &now, &why) ||
        now.ground != m_Searched.in.ground || now.design != m_Searched.in.design ||
        GradingOptimizationInputsSignature(m_State) != m_Signature) {
      ShowStatus("The drawing changed since this search; searching again.", true);
      Start();
      return;
    }
    if (const QString blocked = ApplyBlockedReason(); !blocked.isEmpty()) {
      ShowStatus(blocked, true);
      return;
    }
    m_Log.push_back("Command: GRADINGOPTIMIZE (Grading Optimization window, answer " + std::to_string(n + 1) + ")");
    const auto& drained = m_Answers[static_cast<size_t>(n)].drained;
    FinishGradingOptimization(m_State, Group().toStdString(), *m_Searched.plan, *m_Searched.in.ground, m_Result,
                              static_cast<size_t>(n), Settings(), false, m_Log, drained ? drained->outcome.get() : nullptr);
    if (m_Hooks.refresh) m_Hooks.refresh();
    close();
  }

  void RepaintViews() {
    m_Site->update();
    m_Plan->update();
    m_Section->update();
    m_Chart->update();
  }

  void closeEvent(QCloseEvent* event) override {
    Abort();
    QDialog::closeEvent(event);
  }

  // Depth that reaches full colour: the spread of the group's depth around its own mean, as drawn.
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

  AppCommandState& m_State;
  std::vector<std::string>& m_Log;
  Hooks m_Hooks;
  std::uint64_t m_DrawingUid = 0;
  Scene m_Scene;
  QComboBox* m_Ground = nullptr;
  QComboBox* m_Group = nullptr;
  QRadioButton* m_Target = nullptr;
  QDoubleSpinBox* m_TargetYd3 = nullptr;
  QCheckBox* m_Redaylight = nullptr;
  QDoubleSpinBox* m_ToleranceYd3 = nullptr;
  QDoubleSpinBox* m_PondingFt = nullptr;
  QDoubleSpinBox* m_Seconds = nullptr;
  QCheckBox* m_Drainage = nullptr;
  QDoubleSpinBox* m_SpacingFt = nullptr;
  QSlider* m_Smooth = nullptr;
  QButtonGroup* m_AnswerGroup = nullptr;
  Tile m_TileWork, m_TileNet, m_TileCut, m_TileFill, m_TileRules, m_TileDrainage;
  QTabWidget* m_SideTabs = nullptr;
  QTableWidget* m_Rules = nullptr;
  std::vector<QPushButton*> m_EditButtons;  ///< the Rules tab's buttons that change the drawing
  QTableWidget* m_Members = nullptr;
  std::vector<GradingMemberRow> m_MemberRows;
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

  QTimer m_Debounce, m_Clock, m_Sync;
  QElapsedTimer m_Started;
  std::thread m_Worker;
  std::atomic<bool> m_StopSearch{false};  ///< ends the search; it keeps its best so far
  std::atomic<bool> m_Abort{false};       ///< drops the run altogether
  int m_RunId = 0;
  bool m_Picking = false;
  std::string m_Signature;
  struct PlanAndInputs {
    std::shared_ptr<const GradingOptimizationPlan> plan;
    GradingOptimizationInputs in;
  } m_Searched;
  std::shared_ptr<const CadTin> m_PictureGround, m_PictureDesign;
  GradingSearchResult m_Result;
  std::vector<ShownAnswer> m_Answers;
  std::vector<GradingRuleStatus> m_RuleRows;
};

}  // namespace

void EditorWindow::ShowGradingOptimizationWindow() {
  bool haveGroup = false, haveGround = false;
  for (const CadSurface& surface : m_State.drawing.cadSurfaces) {
    if (!surface.tin) continue;
    (surface.gradingGroup ? haveGroup : haveGround) = true;
  }
  if (!haveGroup || !haveGround) {
    QMessageBox::information(this, "Grading Optimization",
                             "Grading Optimization needs a built grading group and a built ground surface.\n"
                             "Create a group with GRADINGGROUP, and a ground surface from points or a file.");
    return;
  }
  if (m_GradingOptimizer) {  // one window at a time; bring it back
    m_GradingOptimizer->show();
    m_GradingOptimizer->raise();
    m_GradingOptimizer->activateWindow();
    return;
  }
  Hooks hooks;
  hooks.readOnly = [this] { return ActiveDrawingReadOnly(); };
  hooks.submit = [this](const QString& command) { Submit(command); };
  hooks.refresh = [this] { Refresh(); };
  hooks.pickPoint = [this](std::function<void(std::optional<ray3d::Vec3>)> done) {
    m_Viewport->pointPick = std::move(done);
    m_Viewport->setFocus();
  };
  auto* window = new GradingOptimizerWindow(m_State, m_Log, std::move(hooks), this);
  // A pick still waiting when the window goes must not call back into it. The view may already be gone when the
  // editor itself is closing, so it is held by a guarded pointer.
  connect(window, &QObject::destroyed, this, [viewport = QPointer<EditorViewport>(m_Viewport)] {
    if (viewport) viewport->pointPick = nullptr;
  });
  m_GradingOptimizer = window;
  window->show();
}
