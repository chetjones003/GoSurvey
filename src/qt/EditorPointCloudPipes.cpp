// The windows of the Point Cloud tab's Pipe, Flange and Slice tools (issue #1953). They stay open beside the drawing while
// the tool runs, show what it found, and send it the words a user would type.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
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

QString ClassName(CadPipePressureClass c) {
  return c == CadPipePressureClass::CS150 ? "150" : c == CadPipePressureClass::CS300 ? "300" : QString();
}

/// What POINTCLOUDPIPE or POINTCLOUDFLANGE found, how well it fits, and how to draw it.
class ScannedPipeWindow final : public ToolWindow {
 public:
  /// \p run gives the running command a line; \p cancel ends it.
  ScannedPipeWindow(AppCommandState& state, bool part, std::function<void(const QString&)> run, std::function<void()> cancel, QWidget* parent)
      : ToolWindow(parent, "pointCloudPipeWindow", part ? "Flange from Point Cloud" : "Pipe from Point Cloud"),
        m_State(state), m_Part(part), m_Run(std::move(run)), m_Cancel(std::move(cancel)) {
    resize(400, 390);
    m_Title = new QLabel(this);
    m_Title->setObjectName("pointCloudPipeTitle");
    m_Title->setWordWrap(true);
    root->addWidget(m_Title);
    m_Report = new QTreeWidget(this);
    m_Report->setObjectName("pointCloudPipeReport");
    m_Report->setColumnCount(2);
    m_Report->setHeaderHidden(true);
    m_Report->setRootIsDecorated(false);
    m_Report->setSelectionMode(QAbstractItemView::NoSelection);
    m_Report->setFocusPolicy(Qt::NoFocus);
    m_Report->setWordWrap(true);
    m_Report->header()->setStretchLastSection(true);
    m_Report->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    root->addWidget(m_Report, 1);

    auto* form = new QFormLayout;
    form->setVerticalSpacing(4);
    m_Square = new QCheckBox("Square up, within", this);
    m_Square->setObjectName("pointCloudPipeSquare");
    m_Square->setToolTip("Off: drawn exactly as scanned.\nOn: straights this close to level or plumb, and bends this close to 45 or 90\n"
                         "degrees, are drawn as if they were, at the standard size and with standard elbows. The rest stays as scanned.");
    connect(m_Square, &QCheckBox::clicked, this, [this](bool on) { m_Run(on ? "SQUARE" : "SCANNED"); });
    m_Tolerance = number("pointCloudPipeTolerance", 0.05, 20.0, "How far off a straight or a bend may be to be squared up, and to count as level, plumb, 45 or 90 in the report.");
    m_Tolerance->setDecimals(2);
    m_Tolerance->setSingleStep(0.5);
    m_Tolerance->setSuffix(QString(QChar(0x00B0)));
    connect(m_Tolerance, &QDoubleSpinBox::valueChanged, this, [this](double v) { m_Run("TOLERANCE " + QString::number(v, 'g', 6)); });
    form->addRow(m_Square, m_Tolerance);
    if (part) {
      m_Kind = new QComboBox(this);
      m_Kind->setObjectName("pointCloudFlangeKind");
      m_Kind->addItems({"Flange", "Nozzle"});
      m_Kind->setToolTip("Flange: a weld-neck flange. Nozzle: the same with a length of neck, for the side of a tank or vessel.");
      connect(m_Kind, &QComboBox::activated, this, [this](int i) { m_Run(i == 0 ? "FLANGE" : "NOZZLE"); });
      form->addRow("Place a", m_Kind);
    } else {
      m_Flanges = new QCheckBox("Add the flanges on it", this);
      m_Flanges->setObjectName("pointCloudPipeFlanges");
      m_Flanges->setToolTip("Puts a standard weld-neck flange wherever the scan has one on the pipe.");
      connect(m_Flanges, &QCheckBox::clicked, this, [this](bool on) { m_Run(on ? "FLANGES ON" : "FLANGES OFF"); });
      form->addRow(m_Flanges);
    }
    m_Size = new QComboBox(this);
    m_Size->setObjectName("pointCloudPipeSize");
    for (const CadPipeNpsEntry& entry : kCadPipeNpsTable) m_Size->addItem(QString::number(entry.nps) + "in");
    m_Size->setToolTip("The standard size nearest to what was measured. Choose another one for insulated pipe.");
    connect(m_Size, &QComboBox::activated, this, [this](int i) { m_Run("SIZE " + m_Size->itemText(i)); });
    form->addRow("Size", m_Size);
    m_Class = new QComboBox(this);
    m_Class->setObjectName("pointCloudPipeClass");
    m_Class->addItems({"150", "300"});
    m_Class->setPlaceholderText("none");
    m_Class->setToolTip("The pressure class of the flanges, by how wide they are. Choose another one if that is wrong.");
    connect(m_Class, &QComboBox::activated, this, [this](int i) { m_Run("CLASS " + m_Class->itemText(i)); });
    form->addRow("Flange class", m_Class);
    root->addLayout(form);

    auto* row = new QHBoxLayout;
    row->addStretch();
    m_Place = button(row, "pointCloudPipePlace", "Place", "Add it to the drawing (Enter), then click the next one.", [this] { m_Run(QString()); });
    button(row, "pointCloudPipeDone", "Done", "End the command. What is not placed is dropped.", [this] { reject(); });
    root->addLayout(row);
    Sync();
  }

  [[nodiscard]] bool part() const { return m_Part; }

  void Sync() {
    const ScannedPipeReview* review = PointCloudPipeInReview(m_State);
    const bool working = m_State.pointCloudPipeAsync != nullptr;
    const unsigned revision = review ? review->revision : 0;
    const Settings settings{m_State.pointCloudPipeSquare, m_State.pointCloudPipeTolerance, m_State.pointCloudPipeFlanges,
                            m_State.pointCloudFlangeNozzle};
    if (m_Shown && working == m_Working && (review != nullptr) == m_HadReview && revision == m_Revision && settings == m_Settings) return;
    m_Shown = true;
    m_Working = working;
    m_HadReview = review != nullptr;
    m_Revision = revision;
    m_Settings = settings;
    {
      const QSignalBlocker block(m_Square);
      m_Square->setChecked(settings.square);
    }
    Show(m_Tolerance, settings.tolerance);
    if (m_Flanges) {
      const QSignalBlocker block(m_Flanges);
      m_Flanges->setChecked(settings.flanges);
    }
    if (m_Kind) m_Kind->setCurrentIndex(settings.nozzle ? 1 : 0);
    m_Report->clear();
    m_Size->setCurrentIndex(review ? m_Size->findText(Q(review->nominalSize)) : -1);
    m_Class->setCurrentIndex(review ? m_Class->findText(ClassName(review->pressureClass)) : -1);
    m_Size->setEnabled(review);
    m_Class->setEnabled(review);
    m_Place->setEnabled(review && review->why.empty());
    if (!review) {
      m_Title->setText(working  ? QString("Following the pipe...")
                       : m_Part ? QString("Click a scanned flange, or the pipe next to it.")
                                : QString("Click a scanned pipe. It is followed both ways, through its bends."));
      return;
    }
    QString title = Q(review->title);
    if (!title.isEmpty()) title[0] = title[0].toUpper();
    m_Title->setText("<b>" + title.toHtmlEscaped() + "</b>" +
                     (review->why.empty() ? QString() : "<br>It cannot be placed: " + Q(review->why).toHtmlEscaped() + "."));
    for (const ScannedPipeReview::Row& line : review->report) {
      auto* item = new QTreeWidgetItem(m_Report, {Q(line.what), Q(line.found)});
      item->setToolTip(1, Q(line.found));
    }
  }

  void reject() override {
    m_Cancel();
    QDialog::reject();
  }

 private:
  struct Settings {
    bool square = false;
    double tolerance = 0.0;
    bool flanges = false, nozzle = false;
    bool operator==(const Settings& o) const {
      return square == o.square && tolerance == o.tolerance && flanges == o.flanges && nozzle == o.nozzle;
    }
  };
  AppCommandState& m_State;
  bool m_Part;
  std::function<void(const QString&)> m_Run;
  std::function<void()> m_Cancel;
  QLabel* m_Title;
  QTreeWidget* m_Report;
  QCheckBox* m_Square;
  QDoubleSpinBox* m_Tolerance;
  QCheckBox* m_Flanges = nullptr;
  QComboBox* m_Kind = nullptr;
  QComboBox *m_Size, *m_Class;
  QPushButton* m_Place;
  bool m_Shown = false, m_Working = false, m_HadReview = false;
  unsigned m_Revision = 0;
  Settings m_Settings;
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

// Called every service tick: the window of the pipe tools is there while one of them runs, and the slice's while there is one.
void EditorWindow::ServicePointCloudPipes() {
  TickPointCloudPipe(m_State, m_Log);
  auto* review = static_cast<ScannedPipeWindow*>(findChild<QDialog*>("pointCloudPipeWindow"));
  const bool part = m_State.active == CadCommandKind::PointCloudFlange;
  if (!part && m_State.active != CadCommandKind::PointCloudPipe) {
    if (review) delete review;
  } else {
    if (review && review->part() != part) {
      delete review;
      review = nullptr;
    }
    if (!review) {
      review = new ScannedPipeWindow(m_State, part,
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
    }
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
