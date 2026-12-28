// The windows of the Point Cloud tab's Slice tool and of those that take a shape from the scan, such as Pipe and Steel (issue #1953). They stay open beside the drawing while
// the tool runs, show what it found, and send it the words a user would type.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

using surfaceui::Q;

namespace {

/// A small window beside the drawing that leaves the keyboard to it.
class ToolWindow : public QDialog {
 public:
  ToolWindow(QWidget* parent, const QString& name, const QString& title) : QDialog(parent) {
    setObjectName(name);
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_ShowWithoutActivating);
    root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);
  }

 protected:
  QPushButton* button(QBoxLayout* row, const char* name, const QString& label, const QString& tip, std::function<void()> clicked) {
    auto* b = new QPushButton(label, this);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAutoDefault(false);
    row->addWidget(b);
    connect(b, &QPushButton::clicked, this, std::move(clicked));
    return b;
  }
  QDoubleSpinBox* number(const char* name, double low, double high, const QString& tip) {
    auto* box = new QDoubleSpinBox(this);
    box->setObjectName(name);
    box->setRange(low, high);
    box->setDecimals(3);
    box->setKeyboardTracking(false);
    box->setToolTip(tip);
    return box;
  }
  QVBoxLayout* root;
};

/// In the corner of the drawing, out of the way of the next click. One the user has moved stays there.
void ShowBesideDrawing(QDialog* window, const QWidget* drawing) {
  if (!window->isVisible()) window->move(drawing->mapToGlobal(QPoint(12, 12)));
  window->show();
}

template <class Box, class Value>
void Show(Box* box, Value value) {
  const QSignalBlocker block(box);
  box->setValue(value);
}

/// What a command that takes a shape from the scan found, how well it fits, and how to draw it. The command says which
/// settings there are.
class ScanShapeWindow final : public ToolWindow {
 public:
  /// \p run gives the running command a line; \p cancel ends it.
  ScanShapeWindow(AppCommandState& state, const ScanShapeTool& tool, std::function<void(const QString&)> run, std::function<void()> cancel, QWidget* parent)
      : ToolWindow(parent, "scanShapeWindow", Q(tool.title)), m_State(state), m_Tool(tool), m_Run(std::move(run)), m_Cancel(std::move(cancel)) {
    const std::vector<ScanShapeOption> options = ScanShapeOptions(state);
    resize(410, 420);
    m_Title = new QLabel(this);
    m_Title->setObjectName("scanShapeTitle");
    m_Title->setWordWrap(true);
    root->addWidget(m_Title);
    m_Report = tree("scanShapeReport", 2);
    m_Report->setHeaderHidden(true);
    root->addWidget(m_Report, 3);
    m_Table = tree("scanShapeTable", 0);
    m_Table->hide();
    root->addWidget(m_Table, 2);

    auto* form = new QFormLayout;
    form->setVerticalSpacing(4);
    const ScanShapeSquare square = ScanShapeSquareUp(state);
    m_Square = new QCheckBox(Q(square.label), this);
    m_Square->setObjectName("scanShapeSquare");
    m_Square->setToolTip(Q(square.tip));
    connect(m_Square, &QCheckBox::clicked, this, [this](bool on) { m_Run(on ? "SQUARE" : "SCANNED"); });
    m_Tolerance = number("scanShapeTolerance", 0.01, square.most, Q(square.tip));
    m_Tolerance->setDecimals(2);
    m_Tolerance->setSingleStep(square.inFeet ? 0.05 : 0.5);
    m_Tolerance->setSuffix(square.inFeet ? QString(" ft") : QString(QChar(0x00B0)));
    connect(m_Tolerance, &QDoubleSpinBox::valueChanged, this, [this](double v) { m_Run("TOLERANCE " + QString::number(v, 'g', 6)); });
    form->addRow(m_Square, m_Tolerance);
    for (const ScanShapeOption& o : options) {
      const QString word = Q(o.word);
      if (IsSwitch(o)) {
        auto* box = new QCheckBox(Q(o.label), this);
        connect(box, &QCheckBox::clicked, this, [this, word](bool on) { m_Run(word + (on ? " ON" : " OFF")); });
        form->addRow(box);
        m_Fields.push_back(box);
      } else {
        auto* box = new QComboBox(this);
        box->setPlaceholderText("none");
        connect(box, &QComboBox::activated, this, [this, word, box](int i) { m_Run((word + " " + box->itemText(i)).trimmed()); });
        form->addRow(Q(o.label), box);
        m_Fields.push_back(box);
      }
      m_Fields.back()->setObjectName("scanShape" + (word.isEmpty() ? QString("Kind") : word));
      m_Fields.back()->setToolTip(Q(o.tip));
    }
    root->addLayout(form);

    auto* row = new QHBoxLayout;
    m_Copy = button(row, "scanShapeCopy", "Copy Table", "Copy the table, to paste into a spreadsheet.", [this] { CopyTable(); });
    m_Copy->hide();
    row->addStretch();
    m_Place = button(row, "scanShapePlace", "Place", "Add it to the drawing (Enter), then click the next one.", [this] { m_Run(QString()); });
    button(row, "scanShapeDone", "Done", "End the command. What is not placed is dropped.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  [[nodiscard]] const std::string& verb() const { return m_Tool.verb; }

  void Sync() {
    const ScanShapeReview* review = ScanShapeInReview(m_State);
    const bool working = m_State.pointCloudShapeAsync != nullptr;
    const ScanShapeSquare square = ScanShapeSquareUp(m_State);
    const std::vector<ScanShapeOption> options = ScanShapeOptions(m_State);
    std::string now = std::to_string(working) + "|" + (review ? std::to_string(review->revision) : "") + "|" + std::to_string(square.on) + "|" +
                      std::to_string(square.tolerance);
    for (const ScanShapeOption& o : options) now += "|" + o.value;
    if (now == m_Shown) return;
    m_Shown = now;
    {
      const QSignalBlocker block(m_Square);
      m_Square->setChecked(square.on);
    }
    Show(m_Tolerance, square.tolerance);
    for (std::size_t i = 0; i < options.size() && i < m_Fields.size(); ++i) ShowOption(m_Fields[i], options[i], review != nullptr);
    m_Report->clear();
    m_Table->clear();
    const bool table = review && !review->table.empty();
    m_Table->setVisible(table);
    m_Copy->setVisible(table);
    m_Place->setEnabled(review && review->why.empty());
    if (!review) {
      QString click = Q(m_Tool.click);
      click[0] = click[0].toUpper();
      m_Title->setText(working ? Q(m_Tool.working) + "..." : (click + ". " + Q(m_Tool.explain)).trimmed());
      return;
    }
    QString title = Q(review->title);
    if (!title.isEmpty()) title[0] = title[0].toUpper();
    m_Title->setText("<b>" + title.toHtmlEscaped() + "</b>" +
                     (review->why.empty() ? QString() : "<br>It cannot be placed: " + Q(review->why).toHtmlEscaped() + "."));
    for (const ScanShapeReview::Row& line : review->report) {
      auto* item = new QTreeWidgetItem(m_Report, {Q(line.what), Q(line.found)});
      item->setToolTip(1, Q(line.found));
    }
    WrapReport();
    if (table) {
      ShowTable(review->table);
      if (constexpr int kWithTable = 600; height() < kWithTable) resize(width(), kWithTable);
    }
  }

  void resizeEvent(QResizeEvent* event) override {
    ToolWindow::resizeEvent(event);
    if (m_Report) WrapReport();
  }

  void reject() override {
    m_Cancel();
    QDialog::reject();
  }

 private:
  QTreeWidget* tree(const char* name, int columns) {
    auto* t = new QTreeWidget(this);
    t->setObjectName(name);
    t->setColumnCount(columns);
    t->setRootIsDecorated(false);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->setFocusPolicy(Qt::NoFocus);
    t->setWordWrap(true);
    t->header()->setStretchLastSection(true);
    t->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    return t;
  }

  /// Makes each line of the report as high as its text needs: a tree does not do that by itself.
  void WrapReport() {
    constexpr int kMargins = 12;
    m_Report->doItemsLayout();
    const int width = m_Report->viewport()->width() - m_Report->columnWidth(0) - kMargins;
    for (int i = 0; i < m_Report->topLevelItemCount(); ++i) {
      QTreeWidgetItem* item = m_Report->topLevelItem(i);
      const QRect text = m_Report->fontMetrics().boundingRect(QRect(0, 0, std::max(width, 40), 10000), Qt::TextWordWrap, item->text(1));
      item->setSizeHint(1, QSize(0, text.height() + kMargins));
    }
  }

  static void ShowOption(QWidget* field, const ScanShapeOption& o, bool found) {
    const QSignalBlocker block(field);
    field->setEnabled(found || !o.afterFound);
    if (auto* check = qobject_cast<QCheckBox*>(field)) {
      check->setChecked(o.value == "ON");
      return;
    }
    auto* box = static_cast<QComboBox*>(field);
    QStringList choices;
    for (const std::string& c : o.choices) choices.push_back(Q(c));
    if (!o.value.empty() && !choices.contains(Q(o.value))) choices.push_back(Q(o.value));  // one that was typed
    box->clear();
    box->addItems(choices);
    box->setCurrentIndex(found || !o.afterFound ? static_cast<int>(choices.indexOf(Q(o.value))) : -1);
  }

  void ShowTable(const std::vector<std::vector<std::string>>& table) {
    const auto cells = [](const std::vector<std::string>& line) {
      QStringList out;
      for (const std::string& c : line) out.push_back(Q(c));
      return out;
    };
    m_Table->setColumnCount(static_cast<int>(table.front().size()));
    m_Table->setHeaderLabels(cells(table.front()));
    QList<QTreeWidgetItem*> items;
    for (std::size_t i = 1; i < table.size(); ++i) {
      auto* item = new QTreeWidgetItem(cells(table[i]));
      for (int c = 0; c < item->columnCount(); ++c) item->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
      items.push_back(item);
    }
    m_Table->addTopLevelItems(items);
  }

  void CopyTable() {
    const ScanShapeReview* review = ScanShapeInReview(m_State);
    if (!review) return;
    QStringList lines;
    for (const std::vector<std::string>& line : review->table) {
      QStringList cells;
      for (const std::string& c : line) cells.push_back(Q(c));
      lines.push_back(cells.join('\t'));
    }
    QGuiApplication::clipboard()->setText(lines.join('\n'));
  }

  AppCommandState& m_State;
  ScanShapeTool m_Tool;
  std::function<void(const QString&)> m_Run;
  std::function<void()> m_Cancel;
  QLabel* m_Title;
  QTreeWidget *m_Report = nullptr, *m_Table = nullptr;
  QCheckBox* m_Square;
  QDoubleSpinBox* m_Tolerance;
  std::vector<QWidget*> m_Fields;  ///< one for each option, in their order
  QPushButton *m_Copy, *m_Place;
  std::string m_Shown;  ///< what is on it, to leave it alone while that stays the same
};

/// Where the slice is and how thick. The slider moves it through the scan.
class SliceWindow final : public ToolWindow {
 public:
  /// \p run ends whatever command is active and runs the one it is given; \p moved draws the scan again.
  SliceWindow(AppCommandState& state, std::function<void(const QString&)> run, std::function<void()> moved, QWidget* parent)
      : ToolWindow(parent, "pointCloudSliceWindow", "Point Cloud Slice"), m_State(state), m_Run(std::move(run)), m_Moved(std::move(moved)) {
    setMinimumWidth(340);
    auto* starts = new QHBoxLayout;
    button(starts, "pointCloudSliceLevel", "Level", "A slice at a height: click the scan at that height.", [this] { m_Run("POINTCLOUDSLICE LEVEL"); });
    button(starts, "pointCloudSliceVertical", "Vertical", "A slice that stands on a line: click its two ends.",
           [this] { m_Run("POINTCLOUDSLICE VERTICAL"); });
    button(starts, "pointCloudSliceUcs", "Current UCS", "A slice on the plane of the current UCS.", [this] { m_Run("POINTCLOUDSLICE UCS"); });
    root->addLayout(starts);
    m_Slider = new QSlider(Qt::Horizontal, this);
    m_Slider->setObjectName("pointCloudSliceSlider");
    m_Slider->setRange(0, kSteps);
    m_Slider->setToolTip("Move the slice through the scan.");
    connect(m_Slider, &QSlider::valueChanged, this, [this](int at) {
      const pointcloud::Reach reach = PointCloudSliceReach(m_State);
      MoveTo(reach.low + (reach.high - reach.low) * at / kSteps);
    });
    root->addWidget(m_Slider);
    auto* form = new QFormLayout;
    form->setVerticalSpacing(4);
    m_Position = number("pointCloudSlicePosition", -1.0e9, 1.0e9, "Where the middle of the slice is.");
    connect(m_Position, &QDoubleSpinBox::valueChanged, this, [this](double at) { MoveTo(at - Base()); });
    auto* place = new QHBoxLayout;
    const auto step = [&](const char* name, Qt::ArrowType arrow, const QString& tip, double way) {
      auto* b = new QToolButton(this);
      b->setObjectName(name);
      b->setArrowType(arrow);
      b->setToolTip(tip);
      b->setAutoRepeat(true);
      connect(b, &QToolButton::clicked, this, [this, way] { Step(way); });
      place->addWidget(b);
      return b;
    };
    m_Back = step("pointCloudSliceBack", Qt::LeftArrow, "Back by one thickness.", -1.0);
    place->addWidget(m_Position, 1);
    m_On = step("pointCloudSliceOn", Qt::RightArrow, "On by one thickness.", 1.0);
    m_PositionLabel = new QLabel(this);
    form->addRow(m_PositionLabel, place);
    m_Thickness = number("pointCloudSliceThickness", 0.001, 1.0e6, "How thick the slice is, in drawing units.");
    m_Thickness->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    connect(m_Thickness, &QDoubleSpinBox::valueChanged, this, [this](double t) {
      SetPointCloudSliceThickness(m_State, t);
      m_Moved();
      Sync();
    });
    form->addRow("Thickness", m_Thickness);
    root->addLayout(form);
    m_Note = new QLabel(this);
    m_Note->setObjectName("pointCloudSliceNote");
    m_Note->setWordWrap(true);
    root->addWidget(m_Note);
    auto* row = new QHBoxLayout;
    row->addStretch();
    button(row, "pointCloudSliceEnd", "Close", "Show the whole scan again and go back to the UCS from before.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  void Sync() {
    const pointcloud::Slice& slice = m_State.pointCloudDisplay.slice;
    for (QWidget* w : {static_cast<QWidget*>(m_Slider), static_cast<QWidget*>(m_Position), static_cast<QWidget*>(m_Back), static_cast<QWidget*>(m_On)})
      if (w->isEnabled() != slice.on) w->setEnabled(slice.on);
    m_PositionLabel->setText(ucs::IsLevel(slice.frame) ? "Elevation" : "Distance");
    m_Note->setText(slice.on ? "Only the slice is shown and clicked, and what you draw lies on it. Close shows the whole scan again."
                             : "Choose how to slice the scan, then click it in the drawing.");
    if (!m_Thickness->hasFocus()) Show(m_Thickness, PointCloudSliceThickness(m_State));
    if (!slice.on) return;
    if (!m_Position->hasFocus()) Show(m_Position, Base() + slice.offset);
    if (const pointcloud::Reach reach = PointCloudSliceReach(m_State); !m_Slider->isSliderDown() && reach.high > reach.low)
      Show(m_Slider, static_cast<int>(std::lround(std::clamp((slice.offset - reach.low) / (reach.high - reach.low), 0.0, 1.0) * kSteps)));
  }

  void reject() override {
    if (m_State.pointCloudDisplay.slice.on) m_Run("POINTCLOUDSLICE OFF");
    QDialog::reject();
  }

 private:
  static constexpr int kSteps = 1000;

  /// What the position shown counts from: elevation 0 for a level slice, else where the slice was made.
  [[nodiscard]] double Base() const {
    const ucs::Ucs& frame = m_State.pointCloudDisplay.slice.frame;
    return ucs::IsLevel(frame) ? frame.origin.z : 0.0;
  }
  void MoveTo(double offset) {
    MovePointCloudSlice(m_State, offset);
    Show(m_Position, Base() + m_State.pointCloudDisplay.slice.offset);  // also while it has the keyboard
    m_Moved();
    Sync();
  }
  void Step(double way) { MoveTo(m_State.pointCloudDisplay.slice.offset + way * m_State.pointCloudDisplay.slice.thickness); }

  AppCommandState& m_State;
  std::function<void(const QString&)> m_Run;
  std::function<void()> m_Moved;
  QSlider* m_Slider;
  QDoubleSpinBox *m_Position, *m_Thickness;
  QToolButton *m_Back, *m_On;
  QLabel *m_PositionLabel, *m_Note;
};

}  // namespace

void EditorWindow::ShowPointCloudSlice() {
  auto* open = static_cast<SliceWindow*>(findChild<QDialog*>("pointCloudSliceWindow"));
  if (!open) {
    if (!m_State.pointCloudDisplay.slice.on && !PointCloudToolReady("Point Cloud Slice")) return;
    open = new SliceWindow(m_State, [this](const QString& command) { RunPointCloudTool(command); }, [this] { m_Viewport->update(); }, this);
  }
  ShowBesideDrawing(open, m_Viewport);
  open->raise();
}

// Called every service tick: the window of the tools that take a shape from the scan is there while one of them runs, and the
// slice's while there is one.
void EditorWindow::ServicePointCloudShapes() {
  TickScanShape(m_State, m_Log);
  auto* review = static_cast<ScanShapeWindow*>(findChild<QDialog*>("scanShapeWindow"));
  const ScanShapeTool* tool = ScanShapeToolRunning(m_State);
  if (review && (!tool || review->verb() != tool->verb)) {
    delete review;
    review = nullptr;
  }
  if (tool && !review) {
    review = new ScanShapeWindow(m_State, *tool,
        [this](const QString& line) {
          Submit(line);
          m_Viewport->setFocus();
        },
        [this] {
          CancelActiveCommand(m_State, m_Log);
          Refresh();
        },
        this);
    ShowBesideDrawing(review, m_Viewport);
  } else if (review) {
    review->Sync();
  }

  auto* slice = static_cast<SliceWindow*>(findChild<QDialog*>("pointCloudSliceWindow"));
  if (m_State.activeDrawingIdx == 0) {
    if (slice) delete slice;  // the slice is still there when its drawing is
  } else if (slice) {
    slice->Sync();
  } else if (m_State.pointCloudDisplay.slice.on) {
    ShowPointCloudSlice();
  }
}
