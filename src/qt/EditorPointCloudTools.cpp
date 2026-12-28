// The dialogs of the Point Cloud tab's Ground & Surface tools (issue #1953). Each asks for a command's settings and runs
// it; the background work and its progress window are in EditorPointClouds.cpp.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include <GoSurvey/Core/StringUtil.hpp>

#include <QCompleter>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>

#include <algorithm>
#include <functional>

using surfaceui::Q;
using surfaceui::S;

namespace {

/// A small form with a note under it and OK and Cancel.
class ToolDialog final : public QDialog {
 public:
  ToolDialog(QWidget* parent, const QString& name, const QString& title, const QString& okText) : QDialog(parent) {
    setObjectName(name);
    setWindowTitle(title);
    setMinimumWidth(330);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);
    form = new QFormLayout;
    form->setVerticalSpacing(6);
    root->addLayout(form);
    note = new QLabel(this);
    note->setObjectName(name + "Note");
    note->setWordWrap(true);
    root->addWidget(note);
    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(okText);
    ok->setObjectName(name + "Ok");
    ok->setDefault(true);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  }

  /// A length in drawing units, or a percentage with \p suffix.
  QDoubleSpinBox* number(const QString& name, double value, double low, double high, const QString& tip,
                         const QString& suffix = {}) {
    auto* box = new QDoubleSpinBox(this);
    box->setObjectName(name);
    box->setDecimals(3);
    box->setRange(low, high);
    box->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    box->setValue(value);
    box->setSuffix(suffix);
    box->setToolTip(tip);
    return box;
  }

  QComboBox* choice(const QString& name, const QStringList& items, int current, const QString& tip) {
    auto* box = new QComboBox(this);
    box->setObjectName(name);
    box->addItems(items);
    box->setCurrentIndex(current);
    box->setToolTip(tip);
    return box;
  }

  QFormLayout* form;
  QLabel* note;
  QDialogButtonBox* buttons;
  QPushButton* ok;
};

constexpr double kLargestLength = 1.0e6;
constexpr double kSmallestLength = 0.001;

QString Number(double value) { return QString::number(value, 'g', 12); }

QString PercentText(double share) { return share < 0.001 ? QString("under 0.1 %") : QString("%1 %").arg(share * 100.0, 0, 'f', 1); }

QComboBox* PointsChoice(ToolDialog* dialog, const QString& name, bool groundOnly) {
  return dialog->choice(name, {"Ground only", "All points shown"}, groundOnly ? 0 : 1,
                        "Ground only uses the points of class 2, Ground. Points hidden by a clip or a class are never used.");
}

const char* PointsWord(const QComboBox* choice) { return choice->currentIndex() == 0 ? "GROUND" : "ALL"; }

/// A free surface name taken from the scan's file.
QString NameFromScan(const AppCommandState& st) {
  const auto clouds = PointCloudsWorkedOn(st);
  QString base = clouds.empty() ? QString() : QFileInfo(Q(clouds.front()->sourcePath)).completeBaseName().trimmed();
  if (base.isEmpty()) base = "Surface";
  QString name = base;
  for (int n = 2; FindSurfaceIndex(st, S(name)) >= 0; ++n) name = QString("%1 %2").arg(base).arg(n);
  return name;
}

/// A field for a point code that offers the ones already used in the drawing.
QLineEdit* CodeField(ToolDialog* dialog, const AppCommandState& st, const QString& name) {
  QSet<QString> used;
  for (const SurveyPoint& point : st.drawing.surveyPoints)
    if (!point.rawDescription.empty()) used.insert(Q(point.rawDescription));
  QStringList codes(used.begin(), used.end());
  codes.sort(Qt::CaseInsensitive);
  auto* field = new QLineEdit(Q(st.drawing.createPointsOpts.defaultDescription), dialog);
  field->setObjectName(name);
  field->setPlaceholderText("none");
  auto* completer = new QCompleter(codes, field);
  completer->setCaseSensitivity(Qt::CaseInsensitive);
  field->setCompleter(completer);
  return field;
}

}  // namespace

bool EditorWindow::PointCloudToolReady(const QString& title) {
  if (m_State.activeDrawingIdx == 0 || PointCloudsWorkedOn(m_State).empty())
    QMessageBox::information(this, title, "The drawing shows no point clouds. Attach one first.");
  else if (ActiveDrawingReadOnly())
    QMessageBox::information(this, title, "This drawing is read-only.");
  else
    return true;
  return false;
}

void EditorWindow::RunPointCloudTool(const QString& command) {
  CancelActiveCommand(m_State, m_Log);
  Submit(command);
  m_Viewport->setFocus();
}

void EditorWindow::ShowPointCloudGround() {
  if (m_ModalOpen || !PointCloudToolReady("Find Ground")) return;
  const pointcloud::GroundSettings settings = PointCloudGroundSettings(m_State);
  ToolDialog dialog(this, "pointCloudGroundDialog", "Find Ground", "Find Ground");
  auto* size = dialog.number("pointCloudGroundSize", settings.objectSize, kSmallestLength, kLargestLength,
                             "The width of the widest thing standing on the ground, such as a building or a tank, in drawing units.");
  auto* slope = dialog.number("pointCloudGroundSlope", settings.slope * 100.0, 0.1, 1000.0,
                              "Anything that rises faster than this is taken as standing on the ground.", " %");
  auto* height = dialog.number("pointCloudGroundHeight", settings.height, kSmallestLength, kLargestLength,
                               "How far a point may be above or below the ground and still be part of it, in drawing units.");
  dialog.form->addRow("Widest object", size);
  dialog.form->addRow("Steepest ground", slope);
  dialog.form->addRow("Height from ground", height);
  bool keep = false;
  if (const PointCloudGroundUse ground = PointCloudGroundInUse(m_State); ground.share > 0.0) {
    dialog.note->setText(ground.without.empty()
        ? QString("The scan has ground points already: %1 of it. Use them as they are, or find them again.").arg(PercentText(ground.share))
        : QString("%1 of the scans have no ground points yet. Find the ground in those and use the rest as they are, or find it again in all of them.")
              .arg(ground.without.size()));
    dialog.ok->setText("Find Again");
    dialog.ok->setDefault(false);
    auto* use = dialog.buttons->addButton(ground.without.empty() ? "Use These" : "Find Missing", QDialogButtonBox::AcceptRole);
    use->setObjectName("pointCloudGroundUse");
    use->setDefault(true);
    connect(use, &QPushButton::clicked, &dialog, [&keep] { keep = true; });
  } else {
    dialog.note->setText("The ground turns brown when it is found, so you can check it. Fix it by hand in the Classes window.");
  }
  m_ModalOpen = true;
  const int result = dialog.exec();
  m_ModalOpen = false;
  if (result != QDialog::Accepted) return;
  RunPointCloudTool(QString("POINTCLOUDGROUND %1 %2 %3%4")
                        .arg(Number(size->value()), Number(slope->value()), Number(height->value()), keep ? "" : " REDO"));
  // Nothing to find, so it is there to be checked now. Otherwise the window opens when the search is done.
  if (keep && !m_State.pointCloudClassifyAsync) ShowPointCloudClasses();
}

void EditorWindow::ShowPointCloudSurface(int surfaceIndex) {
  const bool existing = surfaceIndex >= 0 && surfaceIndex < static_cast<int>(m_State.drawing.cadSurfaces.size());
  const QString title = existing ? "Point Cloud Settings" : "Surface from Point Cloud";
  if (m_ModalOpen || (!existing && !PointCloudToolReady(title))) return;
  const CadSurface* surface = existing ? &m_State.drawing.cadSurfaces[static_cast<std::size_t>(surfaceIndex)] : nullptr;
  const CadSurfaceScan scan = surface ? surface->scan : PointCloudSurfaceSettings(m_State);
  const double ground = existing ? 1.0 : PointCloudGroundInUse(m_State).share;

  ToolDialog dialog(this, "pointCloudSurfaceDialog", title, existing ? "Rebuild" : "Create Surface");
  auto* name = new QLineEdit(surface ? Q(surface->name) : NameFromScan(m_State), &dialog);
  name->setObjectName("pointCloudSurfaceName");
  name->setEnabled(!existing);
  dialog.form->addRow("Name", name);
  auto* points = PointsChoice(&dialog, "pointCloudSurfacePoints", existing ? scan.groundOnly : ground > 0.0);
  dialog.form->addRow("Points", points);
  auto* thin = dialog.choice("pointCloudSurfaceThin", {"Stay within a height", "Even spacing"},
                             scan.thin == CadSurfaceScan::Thin::Tolerance ? 0 : 1,
                             "Stay within a height keeps many points where the ground bends and few where it is flat.\n"
                             "Even spacing keeps one point in every square of a grid.");
  dialog.form->addRow("Thin by", thin);
  // A new surface has only one of the two set; the other starts at the last used.
  const CadSurfaceScan last = PointCloudSurfaceSettings(m_State);
  auto* tolerance = dialog.number("pointCloudSurfaceTolerance", scan.tolerance > 0.0 ? scan.tolerance : last.tolerance, kSmallestLength,
                                  kLargestLength, "How far the surface may be above or below the scan, in drawing units.");
  auto* spacing = dialog.number("pointCloudSurfaceSpacing", scan.spacing > 0.0 ? scan.spacing : last.spacing, kSmallestLength,
                                kLargestLength, "How far apart the points kept are, in drawing units.");
  dialog.form->addRow("Height", tolerance);
  dialog.form->addRow("Spacing", spacing);
  auto* most = new QSpinBox(&dialog);
  most->setObjectName("pointCloudSurfaceMost");
  most->setRange(static_cast<int>(CadSurfaceScan::kFewestMaxPoints), static_cast<int>(CadSurfaceScan::kMostMaxPoints));
  most->setSingleStep(10'000);
  most->setGroupSeparatorShown(true);
  most->setValue(static_cast<int>(scan.maxPoints));
  most->setToolTip("The surface never has more points than this. When it gets there first, the command line tells how far off it is.");
  dialog.form->addRow("Most points", most);

  const auto sync = [&] {
    const bool even = thin->currentIndex() == 1;
    dialog.form->setRowVisible(tolerance, !even);
    dialog.form->setRowVisible(spacing, even);
    const QString typed = name->text().trimmed();
    QString why;
    if (typed.isEmpty()) why = "Give the surface a name.";
    else if (!existing && FindSurfaceIndex(m_State, S(typed)) >= 0) why = "A surface with that name already exists.";
    dialog.ok->setEnabled(why.isEmpty());
    if (why.isEmpty() && points->currentIndex() == 0 && !(ground > 0.0))
      why = "The scan seems to have no ground points yet. Use Find Ground first.";
    if (why.isEmpty())
      why = "The surface stays linked to the scan. When the scan changes it is marked out of date; Rebuild reads the scan again.";
    dialog.note->setText(why);
    dialog.adjustSize();
  };
  connect(name, &QLineEdit::textChanged, &dialog, sync);
  connect(points, &QComboBox::currentIndexChanged, &dialog, sync);
  connect(thin, &QComboBox::currentIndexChanged, &dialog, sync);
  sync();
  m_ModalOpen = true;
  const int result = dialog.exec();
  m_ModalOpen = false;
  if (result != QDialog::Accepted) return;
  const bool even = thin->currentIndex() == 1;
  RunPointCloudTool(QString("POINTCLOUDSURFACE %1, %2, %3 %4, MAX %5")
                        .arg(Q(StringUtil::commaField(S(name->text().trimmed()))), PointsWord(points), even ? "EVERY" : "WITHIN",
                             Number((even ? spacing : tolerance)->value()), QString::number(most->value())));
}

void EditorWindow::ShowPointCloudPoint() {
  if (m_ModalOpen || !PointCloudToolReady("Pick Points")) return;
  ToolDialog dialog(this, "pointCloudPointDialog", "Pick Points", "Start Picking");
  auto* code = CodeField(&dialog, m_State, "pointCloudPointCode");
  dialog.form->addRow("Code", code);
  dialog.note->setText("Click scan points in the drawing. Each becomes a numbered survey point with this code. Press Enter to finish.");
  m_ModalOpen = true;
  const int result = dialog.exec();
  m_ModalOpen = false;
  if (result != QDialog::Accepted) return;
  const QString typed = code->text().trimmed();
  RunPointCloudTool("POINTCLOUDPOINT " + (typed.isEmpty() ? QString(".") : typed));
}

void EditorWindow::ShowPointCloudGrid() {
  if (m_ModalOpen || !PointCloudToolReady("Point Grid")) return;
  ToolDialog dialog(this, "pointCloudGridDialog", "Point Grid", "Add Points");
  auto* spacing = dialog.number("pointCloudGridSpacing", PointCloudGridSpacing(m_State), kSmallestLength, kLargestLength,
                                "How far apart the grid lines are, in drawing units.");
  dialog.form->addRow("Spacing", spacing);
  auto* points = PointsChoice(&dialog, "pointCloudGridPoints", PointCloudGroundInUse(m_State).share > 0.0);
  dialog.form->addRow("Points", points);
  auto* code = CodeField(&dialog, m_State, "pointCloudGridCode");
  dialog.form->addRow("Code", code);
  dialog.note->setText("The scan point nearest each crossing of the grid becomes a numbered survey point. Where the scan has a gap, none is added.");
  m_ModalOpen = true;
  const int result = dialog.exec();
  m_ModalOpen = false;
  if (result != QDialog::Accepted) return;
  RunPointCloudTool(QString("POINTCLOUDGRID %1 %2 %3").arg(Number(spacing->value()), PointsWord(points), code->text().trimmed()).trimmed());
}
