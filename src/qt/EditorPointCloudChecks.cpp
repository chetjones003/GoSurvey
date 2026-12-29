// The windows of the Point Cloud tab's Compare and Clash tools (issue #1953): what to check the scan against, and what was
// found. They stay open beside the drawing, and send the commands a user would type.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "PointCloudToolWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>

#include <cmath>
#include <functional>
#include <utility>

using surfaceui::Q;

namespace {

/// The state and the ways to act on it that both windows are given.
struct Tools {
  AppCommandState& state;
  std::function<void(const QString&)> run;  ///< a command, as if typed
};

class CheckWindow : public ToolWindow {
 protected:
  CheckWindow(Tools tools, QWidget* parent, const QString& name, const QString& title)
      : ToolWindow(parent, name, title), m_State(tools.state), m_Run(std::move(tools.run)) {
    m_Title = new QLabel(this);
    m_Title->setObjectName(name + "Title");
    m_Title->setWordWrap(true);
  }

  QDoubleSpinBox* length(const char* name, const QString& tip) {
    QDoubleSpinBox* box = number(name, 0.001, 1.0e6, tip);
    box->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    return box;
  }
  [[nodiscard]] QString text(double length) const { return Q(FormatLinear(length, m_State.displayLinearPrecision)); }
  static QString Plain(double length) { return QString::number(length, 'g', 10); }
  static QString Changed(bool changed) {
    return changed ? QString("<br><b>Out of date:</b> the scan or the design changed since. Run it again.") : QString();
  }
  /// Shows \p used, the length used last, when it is not what it was: after a typed command, or in another drawing. What is
  /// being set in the box stays otherwise.
  static void Follow(QDoubleSpinBox* box, double used) {
    if (box->property("used").toDouble() == used) return;
    box->setProperty("used", used);
    Show(box, used);
  }
  /// Copies the titles and rows of \p tables, to paste into a spreadsheet.
  static void Copy(std::initializer_list<const QTreeWidget*> tables) {
    QStringList lines;
    for (const QTreeWidget* table : tables) {
      const auto line = [&](const QTreeWidgetItem* item) {
        QStringList cells;
        for (int c = 0; c < table->columnCount(); ++c) cells.push_back(item->text(c));
        lines.push_back(cells.join('\t'));
      };
      line(table->headerItem());
      for (int i = 0; i < table->topLevelItemCount(); ++i) line(table->topLevelItem(i));
    }
    QGuiApplication::clipboard()->setText(lines.join('\n'));
  }

  AppCommandState& m_State;
  std::function<void(const QString&)> m_Run;
  QLabel* m_Title;
};

class CompareWindow final : public CheckWindow {
 public:
  CompareWindow(Tools tools, QWidget* parent) : CheckWindow(std::move(tools), parent, "pointCloudCompareWindow", "Compare Point Cloud") {
    resize(430, 620);
    auto* form = new QFormLayout;
    form->setVerticalSpacing(4);
    m_Against = new QComboBox(this);
    m_Against->setObjectName("pointCloudCompareAgainst");
    m_Against->setToolTip("A surface: how far above or below it each scan point is.\nSolids and pipes: how far outside or inside the nearest one. "
                          "Blocks with solids and meshes count too.\nThe selected ones are used, or all that are shown when none is selected.");
    form->addRow("Compare with", m_Against);
    m_Tolerance = length("pointCloudCompareTolerance", "Points this close or closer are green. Change it at any time.");
    connect(m_Tolerance, &QDoubleSpinBox::valueChanged, this, [this](double t) {
      if (m_State.pointCloudComparison) m_Run("POINTCLOUDCOMPARE TOLERANCE " + Plain(t));
    });
    form->addRow("Tolerance", m_Tolerance);
    m_Within = length("pointCloudCompareWithin", "Points farther than this are left grey: trees over the ground, or a building beside the pipes.");
    form->addRow("Compare within", m_Within);
    root->addLayout(form);
    root->addWidget(m_Title);
    m_Colors = tree("pointCloudCompareColors", 3);
    m_Colors->setHeaderLabels({"Color", "Points", "Percent"});
    m_Colors->setFixedHeight(m_Colors->fontMetrics().height() * 14);
    root->addWidget(m_Colors);
    m_Report = tree("pointCloudCompareReport", 2);
    m_Report->setHeaderLabels({"Result", "Value"});
    root->addWidget(m_Report, 1);

    auto* row = new QHBoxLayout;
    m_Results.push_back(button(row, "pointCloudCompareHighest", "Highest", "Go to the scan point farthest above or outside.",
                               [this] { m_Run("POINTCLOUDCOMPARE HIGHEST"); }));
    m_Results.push_back(button(row, "pointCloudCompareLowest", "Lowest", "Go to the scan point farthest below or inside.",
                               [this] { m_Run("POINTCLOUDCOMPARE LOWEST"); }));
    m_Results.push_back(button(row, "pointCloudCompareCopy", "Copy Report", "Copy the report, to paste into a spreadsheet.",
                               [this] { Copy({m_Report, m_Colors}); }));
    row->addStretch();
    m_Start = button(row, "pointCloudCompareStart", "Compare", "Read the whole scan and compare it.", [this] {
      const std::string against = m_Against->currentData().toBool() ? "SURFACE " + m_Against->currentText().toStdString() : "OBJECTS";
      m_Run("POINTCLOUDCOMPARE " + Q(StringUtil::commaField(against)) + ", TOLERANCE " + Plain(m_Tolerance->value()) + ", WITHIN " + Plain(m_Within->value()));
    });
    button(row, "pointCloudCompareClose", "Close", "End the comparison and give the scan its colors back.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  void Sync() {
    SyncAgainst();
    const auto& c = m_State.pointCloudComparison;
    const double tolerance = PointCloudCompareTolerance(m_State);
    Follow(m_Tolerance, tolerance);
    Follow(m_Within, PointCloudCompareWithin(m_State));
    m_Start->setEnabled(m_Against->count() > 0 && !m_State.pointCloudCompareAsync);
    const QString now = QString("%1|%2|%3").arg(reinterpret_cast<quintptr>(c.get())).arg(tolerance, 0, 'g', 17).arg(c && c->changed);
    if (now == m_Shown) return;
    m_Shown = now;
    m_Report->clear();
    m_Colors->clear();
    for (QPushButton* b : m_Results) b->setEnabled(c != nullptr);
    if (!c) {
      m_Title->setText("The whole scan is read and each point colored by how far off it is. The drawing is not changed.");
      return;
    }
    const auto counts = c->summary.inBands(tolerance);
    const auto bands = pointcloud::DeviationBands(tolerance);
    const auto percent = [&](std::int64_t n) {
      return Q(FormatLinear(100.0 * static_cast<double>(n) / static_cast<double>(c->summary.compared()), 1)) + " %";
    };
    m_Title->setText("<b>" + percent(counts[bands.size() / 2]) + " of the points compared are within " + text(tolerance) + "</b> of " +
                     Q(c->against()).toHtmlEscaped() + "." + Changed(c->changed));
    for (std::size_t i = bands.size(); i-- > 0;) {  // the highest on top, as they lie
      const auto& b = bands[i];
      const char* side = i > bands.size() / 2 ? c->overWord() : c->underWord();
      const double low = std::min(std::fabs(b.low), std::fabs(b.high)), high = std::max(std::fabs(b.low), std::fabs(b.high));
      const QString what = i == bands.size() / 2 ? "Within " + text(tolerance)
                           : std::isinf(high)    ? "More than " + text(low) + " " + side
                                                 : text(low) + " to " + text(high) + " " + side;
      auto* item = new QTreeWidgetItem(m_Colors, {what, QLocale().toString(static_cast<qlonglong>(counts[i])), percent(counts[i])});
      QPixmap swatch(14, 14);
      swatch.fill(QColor::fromRgbF(b.color[0], b.color[1], b.color[2]));
      item->setIcon(0, QIcon(swatch));
      for (int column : {1, 2}) item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
    }
    for (const auto& [what, value] : ScanComparisonReport(m_State, *c)) new QTreeWidgetItem(m_Report, {Q(what), Q(value)});
    WrapReport(m_Report);
  }

  void resizeEvent(QResizeEvent* event) override {
    ToolWindow::resizeEvent(event);
    WrapReport(m_Report);
  }

  void reject() override {
    if (m_State.pointCloudComparison) m_Run("POINTCLOUDCOMPARE OFF");
    QDialog::reject();
  }

 private:
  /// The surfaces of the drawing, and the objects when there are any. The choice stays while it is still there.
  void SyncAgainst() {
    std::vector<std::pair<QString, bool>> choices;  // the text, and whether it is a surface
    for (const CadSurface& s : m_State.drawing.cadSurfaces)
      if (s.tin && !s.tin->indices.empty()) choices.emplace_back(Q(s.name), true);
    if (!m_State.drawing.cadSolids.empty() || !m_State.drawing.cadPipeRuns.empty() || !m_State.drawing.cadBlockRefs.empty() ||
        !m_State.drawing.cadMeshes.empty())
      choices.emplace_back("Solids and pipes", false);
    if (choices == m_Choices) return;
    m_Choices = choices;
    const std::pair<QString, bool> was{m_Against->currentText(), m_Against->currentData().toBool()};
    m_Against->clear();
    for (const auto& [name, surface] : choices) m_Against->addItem(name, surface);
    m_Against->setPlaceholderText("nothing to compare with");
    for (std::size_t i = 0; i < choices.size(); ++i)
      if (choices[i] == was) m_Against->setCurrentIndex(static_cast<int>(i));
  }

  QComboBox* m_Against;
  std::vector<std::pair<QString, bool>> m_Choices;
  QDoubleSpinBox *m_Tolerance, *m_Within;
  QTreeWidget *m_Colors, *m_Report = nullptr;
  QPushButton* m_Start;
  std::vector<QPushButton*> m_Results;  ///< the ones that need a result
  QString m_Shown;                      ///< what is on it, to leave it alone while that stays the same
};

class ClashWindow final : public CheckWindow {
 public:
  ClashWindow(Tools tools, QWidget* parent) : CheckWindow(std::move(tools), parent, "pointCloudClashWindow", "Clashes with the Point Cloud") {
    resize(720, 420);
    auto* settings = new QHBoxLayout;
    m_Clearance = length("pointCloudClashClearance", "An object with a scan point closer than this is too close.");
    m_Overlap = length("pointCloudClashOverlap",
                       "Scan points this little inside an object are let be: a scan is never exact, and parts that touch are not a clash.");
    settings->addWidget(new QLabel("Clearance", this));
    settings->addWidget(m_Clearance);
    settings->addWidget(new QLabel("Overlap allowed", this));
    settings->addWidget(m_Overlap);
    settings->addStretch();
    m_Start = button(settings, "pointCloudClashStart", "Check", "Check the selected solids, pipes, blocks and meshes, or all that are shown when none is selected.",
                     [this] { m_Run("POINTCLOUDCLASH CLEARANCE " + Plain(m_Clearance->value()) + " OVERLAP " + Plain(m_Overlap->value())); });
    root->addLayout(settings);
    root->addWidget(m_Title);
    m_Table = tree("pointCloudClashTable", 6);
    m_Table->setHeaderLabels({"Object", "Result", "Gap", "Points inside", "Points too close", "Place"});
    m_Table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_Table->setWordWrap(false);
    m_Table->setToolTip("Click one to go to its worst place.");
    connect(m_Table, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem* item) { m_Run("POINTCLOUDCLASH SHOW " + QString::number(m_Table->indexOfTopLevelItem(item) + 1)); });
    root->addWidget(m_Table, 1);
    auto* row = new QHBoxLayout;
    m_Draw = button(row, "pointCloudClashDraw", "Draw Lines",
                    "Draw a line on the current layer at each clash and each place that is too close, from the scan to the object.",
                    [this] { m_Run("POINTCLOUDCLASH DRAW"); });
    m_Copy = button(row, "pointCloudClashCopy", "Copy Table", "Copy the table, to paste into a spreadsheet.", [this] { Copy({m_Table}); });
    row->addStretch();
    button(row, "pointCloudClashClose", "Close", "Drop the list. Lines that were drawn stay.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  void Sync() {
    const auto& c = m_State.pointCloudClashes;
    Follow(m_Clearance, PointCloudClashClearance(m_State));
    Follow(m_Overlap, PointCloudClashOverlap(m_State));
    m_Start->setEnabled(!m_State.pointCloudCompareAsync);
    const QString now = QString("%1|%2").arg(reinterpret_cast<quintptr>(c.get())).arg(c && c->changed);
    if (now != m_Shown) {
      m_Shown = now;
      Fill(c.get());
    }
    if (QTreeWidgetItem* item = c ? m_Table->topLevelItem(c->shown) : nullptr; item && !item->isSelected()) m_Table->setCurrentItem(item);
  }

  void reject() override {
    if (m_State.pointCloudClashes) m_Run("POINTCLOUDCLASH OFF");
    QDialog::reject();
  }

 private:
  using Kind = ScanClashes::Kind;

  void Fill(const ScanClashes* c) {
    m_Table->clear();
    m_Copy->setEnabled(c != nullptr);
    m_Draw->setEnabled(c && !c->changed && c->count(Kind::Clash) + c->count(Kind::TooClose) > 0);
    if (!c) {
      m_Title->setText("Lists the solids, pipes, blocks and meshes the scan runs into or comes too close to, and the closest gap of the rest. "
                       "Hide stray points first: one of them can look like a clash.");
      return;
    }
    m_Title->setText(QString("<b>%1 clash</b>, %2 closer than %3, %4 clear.")
                         .arg(c->count(Kind::Clash)).arg(c->count(Kind::TooClose)).arg(text(c->clearance))
                         .arg(c->count(Kind::Clear) + c->count(Kind::NothingNear)) +
                     (c->count(Kind::NotChecked) > 0 ? QString("<br><b>%1 not checked:</b> the shape could not be worked out.").arg(c->count(Kind::NotChecked)) : QString()) + Changed(c->changed));
    QList<QTreeWidgetItem*> items;
    for (const ScanClashes::Row& row : c->rows) {
      const bool none = row.kind == Kind::NothingNear || row.kind == Kind::NotChecked;
      const QString gap = row.kind == Kind::NotChecked ? QString() : none ? "over " + text(c->searched) : row.gap < 0.0 ? text(-row.gap) + " inside" : text(row.gap);
      auto* item = new QTreeWidgetItem({Q(c->design.objects[row.object].name), Q(ScanClashKindText(row.kind)), gap,
                                        QLocale().toString(static_cast<qlonglong>(row.inside)),
                                        QLocale().toString(static_cast<qlonglong>(row.tooClose)),
                                        none ? QString() : Q(ScanPlaceText(m_State, row.scanPoint))});
      for (int column : {2, 3, 4}) item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
      if (row.kind == Kind::Clash || row.kind == Kind::TooClose) {
        // The comparison's red and yellow.
        const auto color = pointcloud::DeviationBands(1.0)[row.kind == Kind::Clash ? 6 : 4].color;
        QPixmap swatch(10, 10);
        swatch.fill(QColor::fromRgbF(color[0], color[1], color[2]));
        item->setIcon(1, QIcon(swatch));
      }
      items.push_back(item);
    }
    m_Table->addTopLevelItems(items);
  }

  QDoubleSpinBox *m_Clearance, *m_Overlap;
  QTreeWidget* m_Table;
  QPushButton *m_Start, *m_Draw, *m_Copy;
  QString m_Shown;
};

/// Opens \p Window beside the drawing, or brings the open one up.
template <class Window>
void Open(EditorWindow* editor, const char* name, Tools tools, const QWidget* drawing) {
  auto* open = static_cast<Window*>(editor->findChild<QDialog*>(name));
  if (!open) open = new Window(std::move(tools), editor);
  ShowBesideDrawing(open, drawing);
  open->raise();
}

}  // namespace

void EditorWindow::ShowPointCloudCompare() {
  if (m_State.activeDrawingIdx == 0 || (PointCloudsWorkedOn(m_State).empty() && !m_State.pointCloudComparison)) {
    QMessageBox::information(this, "Compare Point Cloud", "The drawing shows no point clouds. Attach one first.");
    return;
  }
  Open<CompareWindow>(this, "pointCloudCompareWindow", {m_State, [this](const QString& command) { RunPointCloudTool(command); }}, m_Viewport);
}

void EditorWindow::ShowPointCloudClash() {
  if (m_State.activeDrawingIdx == 0 || (PointCloudsWorkedOn(m_State).empty() && !m_State.pointCloudClashes)) {
    QMessageBox::information(this, "Clashes with the Point Cloud", "The drawing shows no point clouds. Attach one first.");
    return;
  }
  Open<ClashWindow>(this, "pointCloudClashWindow", {m_State, [this](const QString& command) { RunPointCloudTool(command); }}, m_Viewport);
}

// Called every service tick: the windows are there while there is a result, however it was asked for.
void EditorWindow::ServicePointCloudChecks() {
  const ScanDeviations* colors = m_State.pointCloudDisplay.deviations.get();
  TickPointCloudCompare(m_State, m_Log);
  if (colors != m_State.pointCloudDisplay.deviations.get()) m_Viewport->update();
  auto* compare = static_cast<CompareWindow*>(findChild<QDialog*>("pointCloudCompareWindow"));
  auto* clash = static_cast<ClashWindow*>(findChild<QDialog*>("pointCloudClashWindow"));
  if (m_State.activeDrawingIdx == 0) {
    delete compare;
    delete clash;
    return;
  }
  if (compare) compare->Sync();
  else if (m_State.pointCloudComparison) ShowPointCloudCompare();
  if (clash) clash->Sync();
  else if (m_State.pointCloudClashes) ShowPointCloudClash();
}
