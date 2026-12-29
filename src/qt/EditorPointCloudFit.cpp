// The window of the Point Cloud tab's Fit Scan tool (issue #1953): the places clicked on the scan and where they belong, what would
// be left over, and the button that moves it. It is there while POINTCLOUDFIT runs and sends it the words a user would type.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "PointCloudToolWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>

#include <QCheckBox>
#include <QLabel>

#include <functional>
#include <utility>

using surfaceui::Q;

namespace {

class ScanFitWindow final : public ToolWindow {
 public:
  /// \p run gives the running command a line; \p cancel ends it.
  ScanFitWindow(AppCommandState& state, std::function<void(const QString&)> run, std::function<void()> cancel, QWidget* parent)
      : ToolWindow(parent, "scanFitWindow", "Fit Point Cloud"), m_State(state), m_Run(std::move(run)), m_Cancel(std::move(cancel)) {
    resize(560, 560);
    m_Title = new QLabel(this);
    m_Title->setObjectName("scanFitTitle");
    m_Title->setWordWrap(true);
    root->addWidget(m_Title);

    m_Pairs = tree("scanFitPairs", 6);
    m_Pairs->setHeaderLabels({"Pair", "Belongs on", "East", "North", "Up", "Off"});
    m_Pairs->header()->setStretchLastSection(false);
    m_Pairs->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_Pairs->headerItem()->setToolTip(0, "Ticked: used to fit the scan. Not ticked: only checked, so it tells how good the fit is.");
    m_Pairs->setSelectionMode(QAbstractItemView::SingleSelection);
    m_Pairs->setToolTip("How far the scan would be from where it belongs. Click a pair to go there.\nTicked pairs are used; the others only check the fit.");
    connect(m_Pairs, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
      const int pair = m_Pairs->indexOfTopLevelItem(item) + 1;
      const bool use = item->checkState(0) == Qt::Checked, used = item->data(0, Qt::UserRole).toBool();
      m_Run((use == used ? QString("SHOW ") : use ? QString("USE ") : QString("CHECK ")) + QString::number(pair));
    });
    root->addWidget(m_Pairs, 2);
    m_Report = tree("scanFitReport", 2);
    m_Report->setHeaderHidden(true);
    root->addWidget(m_Report, 3);

    m_Level = new QCheckBox("Keep it level", this);
    m_Level->setObjectName("scanFitLevel");
    m_Level->setToolTip("The scan is only moved and turned in plan: right for one from a scanner that levels itself.\nOff: it may be tipped too. That takes three pairs, or another scan.");
    connect(m_Level, &QCheckBox::clicked, this, [this](bool on) { m_Run(on ? "LEVEL ON" : "LEVEL OFF"); });
    root->addWidget(m_Level);
    auto* scans = new QHBoxLayout;
    m_Scans = button(scans, "scanFitScans", "Fit to Other Scans",
                     "Lay the scan on all the others that are shown, by their flat faces. Pairs are where it starts from.", [this] { m_Run("SCANS"); });
    scans->addWidget(new QLabel("when it is off by no more than", this));
    m_Within = length("scanFitWithin", "How far off the scan may be now, or after the pairs are used.");
    connect(m_Within, &QDoubleSpinBox::valueChanged, this, [this](double v) { m_Run("WITHIN " + Plain(v)); });
    scans->addWidget(m_Within);
    scans->addStretch();
    root->addLayout(scans);

    auto* row = new QHBoxLayout;
    m_Remove = button(row, "scanFitRemove", "Remove Pair", "Take the pair that is picked in the list out.",
                      [this] { m_Run("REMOVE " + QString::number(m_Pairs->indexOfTopLevelItem(m_Pairs->currentItem()) + 1)); });
    m_Copy = button(row, "scanFitCopy", "Copy Report", "Copy the pairs and the report, to paste into a spreadsheet.", [this] { Copy({m_Pairs, m_Report}); });
    row->addStretch();
    m_Move = button(row, "scanFitMove", "Move Scan", "Move the scan and end (Enter). Undo brings it back; its file is not changed.", [this] { m_Run(QString()); });
    button(row, "scanFitDone", "Cancel", "End without moving the scan.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  void Sync() {
    const ScanFitReview* review = ScanFitInReview(m_State);
    if (!review) return;
    Follow(m_Within, PointCloudFitReach(m_State));
    const bool working = m_State.pointCloudFitAsync != nullptr;
    const std::pair<unsigned, bool> now{review->revision, working};
    if (now == m_Shown) return;
    m_Shown = now;
    {
      const QSignalBlocker block(m_Level);
      m_Level->setChecked(m_State.pointCloudFitLevel);
    }
    for (QWidget* w : {static_cast<QWidget*>(m_Level), static_cast<QWidget*>(m_Within), static_cast<QWidget*>(m_Pairs)}) w->setEnabled(!working);
    m_Scans->setEnabled(!working && !review->waiting && !review->scan.empty());
    m_Remove->setEnabled(!working && review->shown >= 0);
    m_Copy->setEnabled(review->ready);
    m_Move->setEnabled(!working && !review->waiting && review->ready);
    const QString scan = review->scan.empty() ? QString() : "<b>" + Q(review->scan).toHtmlEscaped() + "</b><br>";
    m_Title->setText(scan + (working           ? "Laying it on the other scans..."
                             : review->waiting ? "Now click where that place belongs: a survey point, a snap, or the same place on another scan. "
                                                 "Or type a point number or X,Y,Z."
                             : review->ready   ? "The box in the drawing is where it would go. Move it, or click another place on it for one more pair."
                                               : "Click a place on the scan that you know, such as a target or a corner. Then click where it belongs."));
    ShowPairs(*review);
    m_Report->clear();
    for (const ScanFitReview::Row& r : review->report) new QTreeWidgetItem(m_Report, {Q(r.what), Q(r.found)});
    WrapReport(m_Report);
  }

  void resizeEvent(QResizeEvent* event) override {
    ToolWindow::resizeEvent(event);
    WrapReport(m_Report);
  }

  void reject() override {
    m_Cancel();
    QDialog::reject();
  }

 private:
  void ShowPairs(const ScanFitReview& review) {
    m_Pairs->clear();
    const auto text = [&](double v) { return Q(FormatLinear(v, m_State.displayLinearPrecision)); };
    for (std::size_t i = 0; i < review.pairs.size(); ++i) {
      const ScanFitPair& p = review.pairs[i];
      const ray3d::Vec3& off = review.off[i];
      QStringList cells{QString::number(i + 1), p.name.empty() ? Q(ScanPlaceText(m_State, p.to)) : Q(p.name)};
      // Without a move there is nothing left over yet.
      if (review.ready) cells += {text(off.x), text(off.y), text(off.z), text(ray3d::Length(off))};
      auto* item = new QTreeWidgetItem(m_Pairs, cells);
      item->setCheckState(0, p.used ? Qt::Checked : Qt::Unchecked);
      item->setData(0, Qt::UserRole, p.used);
      for (int c = 2; c < m_Pairs->columnCount(); ++c) item->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
    }
    if (QTreeWidgetItem* shown = m_Pairs->topLevelItem(review.shown)) m_Pairs->setCurrentItem(shown);
  }

  AppCommandState& m_State;
  std::function<void(const QString&)> m_Run;
  std::function<void()> m_Cancel;
  QLabel* m_Title;
  QTreeWidget *m_Pairs, *m_Report = nullptr;
  QCheckBox* m_Level;
  QDoubleSpinBox* m_Within;
  QPushButton *m_Scans, *m_Remove, *m_Copy, *m_Move;
  std::pair<unsigned, bool> m_Shown{0, false};  ///< what is on it, to leave it alone while that stays the same
};

}  // namespace

// Called every service tick: the window is there while the command runs.
void EditorWindow::ServicePointCloudFit() {
  TickPointCloudFit(m_State, m_Log);
  auto* window = static_cast<ScanFitWindow*>(findChild<QDialog*>("scanFitWindow"));
  if (!ScanFitInReview(m_State)) {
    delete window;
  } else if (window) {
    window->Sync();
  } else {
    window = new ScanFitWindow(m_State,
        [this](const QString& line) {
          Submit(line);
          m_Viewport->setFocus();
        },
        [this] {
          CancelActiveCommand(m_State, m_Log);
          Refresh();
        },
        this);
    ShowBesideDrawing(window, m_Viewport);
  }
}
