// The Properties panel (issue #891; REQ-024 / REQ-057 / REQ-101).
//
// What each field means, what is refused and what one undo step covers live in the shared
// `propedit` services (and CadApplyLayer/Color/Linetype/Lineweight/TransparencyToSelection), which
// This file contains the Qt widgets around those shared services.
#include "EditorWindow.hpp"
#include "EditorChrome.hpp"
#include "EditorViewport.hpp"
#include <GoSurvey/Qt/PropertiesSection.hpp>
#include <GoSurvey/Qt/QtTheme.hpp>
#include "TopographicArtwork.hpp"
#include <QApplication>
#include <QPainter>

#include "GoSurvey/Survey/AlignmentDesign.hpp"
#include <GoSurvey/Survey/FieldReview.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include "CadColor.hpp"
#include "CadCoordinateFrame.hpp"
#include "CadLinetype.hpp"
#include "CadPropertyEdit.hpp"
#include "DimensionStyle.hpp"
#include "MultileaderStyle.hpp"
#include "GoSurvey/Document/CadUiStyleWidgets.hpp"
#include <GoSurvey/Core/AngleFormat.hpp>
#include <GoSurvey/Geometry/brep.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Core/NumFormat.hpp>

#include <QColorDialog>
#include <QTimer>
#include <cstdio>
#include <QCheckBox>
#include <QComboBox>
#include <QListView>
#include <QListWidget>
#include <QToolButton>
#include <QDockWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QInputDialog>
#include <QLineEdit>
#include <QPixmap>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QScrollArea>
#include <QResizeEvent>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

class TerrainPropertiesBody final : public QWidget {
 protected:
  void paintEvent(QPaintEvent* event) override {
    QPainter bg(this);
    const bool light = qApp->property("cadLightTheme").toBool();
    bg.fillRect(rect(), QColor(QtNeutral(!light, 3, 1)));
    bg.end();
    QWidget::paintEvent(event);
    if (light) return;
    QPainter painter(this);
    const qreal artHeight = width() * 220.0 / 300.0;
    qtArtwork::DrawTerrainContours(painter, QRectF(0, height() - artHeight, width(), artHeight), false, 0.85);
  }
};

class AdaptivePropertiesScrollArea final : public QScrollArea {
public:
  using QScrollArea::QScrollArea;
  void UpdateRowWidths() {
    // Let Qt show the thumb only when this content actually overflows. Always-on created a
    // full-track thumb in wide palettes with only a few rows, which looked like a broken control.
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    const int vw = std::max(viewport()->width(), 180);
    const int labelWidth = std::clamp(static_cast<int>(vw * 0.40), 68, 114);
    for (auto* label : findChildren<QLabel*>("propertiesRowLabel"))
      label->setFixedWidth(labelWidth);
  }
protected:
  void resizeEvent(QResizeEvent* event) override {
    QScrollArea::resizeEvent(event);
    UpdateRowWidths();
  }
};

QString Text(const std::string& text) { return QString::fromUtf8(text.c_str()); }

/// Commits when it loses focus; Ctrl+Enter also commits. No Q_OBJECT: a callback, not a signal.
class ContentEdit final : public QPlainTextEdit {
public:
  using QPlainTextEdit::QPlainTextEdit;
  std::function<void()> committed;
protected:
  void focusOutEvent(QFocusEvent* event) override {
    QPlainTextEdit::focusOutEvent(event);
    if (committed) committed();
  }
  void keyPressEvent(QKeyEvent* event) override {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        (event->modifiers() & Qt::ControlModifier)) {
      if (committed) committed();
      return;
    }
    QPlainTextEdit::keyPressEvent(event);
  }
};

constexpr const char* kVaries = "*varies*";

QString Merge(const QStringList& values) {
  if (values.isEmpty()) return QString::fromUtf8("\xE2\x80\x94");
  for (const auto& value : values) if (value != values.front()) return kVaries;
  return values.front();
}

// QWidget::isAncestorOf stops at window boundaries, and a combo's popup list is its own window, so
// walk the parent chain by hand to ask "does this widget belong to the Properties panel?".
bool BelongsToPanel(const QWidget* panel, const QWidget* widget) {
  for (; widget; widget = widget->parentWidget())
    if (widget == panel) return true;
  return false;
}

// The scales an annotative object is drawn at, as one line ("1" = 20', 1" = 40'"). Empty = every scale.
QString AnnotationObjectScaleText(const std::vector<CadAnnotationScale>& drawingScales,
                                  const std::vector<std::string>& names) {
  QStringList labels;
  for (const auto& scale : drawingScales)
    if (names.empty() || std::find(names.begin(), names.end(), scale.name) != names.end())
      labels << QString::fromUtf8(scale.name.c_str());
  return labels.join(", ");
}

// AutoCAD's Annotation Object Scale window (#1624): the object's scale list, Add... from the drawing's
// scales, and Delete. The last scale cannot be deleted. Returns true with \p names set (empty when the
// object keeps every drawing scale) when OK changed the list.
bool EditAnnotationObjectScales(QWidget* parent, const std::vector<CadAnnotationScale>& drawingScales,
                                std::vector<std::string>* names) {
  std::vector<std::string> list;
  for (const auto& scale : drawingScales)
    if (names->empty() || std::find(names->begin(), names->end(), scale.name) != names->end())
      list.push_back(scale.name);

  QDialog dialog(parent);
  dialog.setObjectName("annotationObjectScaleDialog");
  dialog.setWindowTitle("Annotation Object Scale");
  auto* outer = new QVBoxLayout(&dialog);
  auto* group = new QFrame(&dialog);
  group->setFrameShape(QFrame::StyledPanel);
  auto* groupLayout = new QVBoxLayout(group);
  groupLayout->addWidget(new QLabel("Object Scale List", group));
  auto* row = new QHBoxLayout();
  groupLayout->addLayout(row);
  auto* scales = new QListWidget(group);
  scales->setObjectName("annotationObjectScaleList");
  scales->setSelectionMode(QAbstractItemView::ExtendedSelection);
  scales->setMinimumSize(260, 140);
  row->addWidget(scales, 1);
  auto* buttons = new QVBoxLayout();
  row->addLayout(buttons);
  auto* add = new QPushButton("Add...", group);
  add->setObjectName("annotationObjectScaleAdd");
  auto* remove = new QPushButton("Delete", group);
  remove->setObjectName("annotationObjectScaleDelete");
  buttons->addWidget(add);
  buttons->addWidget(remove);
  buttons->addStretch(1);
  auto* ratio = new QLabel(group);
  groupLayout->addWidget(ratio);
  outer->addWidget(group);
  auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  outer->addWidget(box);
  QObject::connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  const auto find = [&](const std::string& name) -> const CadAnnotationScale* {
    for (const auto& scale : drawingScales) if (scale.name == name) return &scale;
    return nullptr;
  };
  const auto fill = [&] {
    scales->clear();
    for (const auto& name : list) scales->addItem(QString::fromUtf8(name.c_str()));
    if (scales->count()) scales->setCurrentRow(0);
  };
  const auto sync = [&] {
    const auto selected = scales->selectedItems();
    remove->setEnabled(!selected.isEmpty() && selected.size() < scales->count());
    const CadAnnotationScale* scale = scales->currentItem()
        ? find(scales->currentItem()->text().toUtf8().toStdString()) : nullptr;
    ratio->setText(scale ? QString("1 paper unit = %1 drawing units")
                               .arg(static_cast<double>(CadAnnotationScaleModelUnitsPerPlottedInch(*scale)), 0, 'g', 6)
                         : QString());
    add->setEnabled(list.size() < drawingScales.size());
  };
  QObject::connect(scales, &QListWidget::itemSelectionChanged, &dialog, sync);
  QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
    for (auto* item : scales->selectedItems()) {
      const std::string name = item->text().toUtf8().toStdString();
      if (list.size() > 1) list.erase(std::remove(list.begin(), list.end(), name), list.end());
    }
    fill();
    sync();
  });
  QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
    QDialog picker(&dialog);
    picker.setObjectName("annotationObjectScaleAddDialog");
    picker.setWindowTitle("Add Scales to Object");
    auto* layout = new QVBoxLayout(&picker);
    layout->addWidget(new QLabel("Scale List", &picker));
    auto* candidates = new QListWidget(&picker);
    candidates->setObjectName("annotationObjectScaleCandidates");
    candidates->setSelectionMode(QAbstractItemView::ExtendedSelection);
    candidates->setMinimumSize(240, 220);
    for (const auto& scale : drawingScales)
      if (std::find(list.begin(), list.end(), scale.name) == list.end())
        candidates->addItem(QString::fromUtf8(scale.name.c_str()));
    layout->addWidget(candidates);
    auto* pickerButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &picker);
    layout->addWidget(pickerButtons);
    QObject::connect(pickerButtons, &QDialogButtonBox::accepted, &picker, &QDialog::accept);
    QObject::connect(pickerButtons, &QDialogButtonBox::rejected, &picker, &QDialog::reject);
    QObject::connect(candidates, &QListWidget::itemDoubleClicked, &picker, &QDialog::accept);
    if (picker.exec() != QDialog::Accepted) return;
    for (auto* item : candidates->selectedItems()) list.push_back(item->text().toUtf8().toStdString());
    // Keep the drawing's own scale order.
    std::vector<std::string> ordered;
    for (const auto& scale : drawingScales)
      if (std::find(list.begin(), list.end(), scale.name) != list.end()) ordered.push_back(scale.name);
    list = std::move(ordered);
    fill();
    sync();
  });
  fill();
  sync();
  dialog.adjustSize();
  if (dialog.exec() != QDialog::Accepted) return false;
  std::vector<std::string> result = list.size() == drawingScales.size() ? std::vector<std::string>{} : list;
  if (result == *names) return false;
  *names = std::move(result);
  return true;
}

// A non-editable combo ignores setCurrentText for text that is not an item, and would silently show
// its first entry instead. Add the value (a placeholder, or a layer absent from the table) first.
void ShowComboText(QComboBox* combo, const QString& text) {
  if (combo->findText(text) < 0) combo->insertItem(0, text);
  combo->setCurrentText(text);
}

}  // namespace

void EditorWindow::BuildPropertiesPanel() {
  auto* propertiesScroll = new AdaptivePropertiesScrollArea(this);
  m_PropertiesScroll = propertiesScroll;
  m_PropertiesScroll->setObjectName("propertiesPanel");
  m_PropertiesScroll->setWidgetResizable(true);
  m_PropertiesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_PropertiesScroll->setFrameShape(QFrame::NoFrame);
  m_PropertiesScroll->setMinimumWidth(220);
}

void EditorWindow::RefreshProperties() {
  if (!m_PropertiesScroll) return;
  const auto& st = m_State;
  // Rebuild only when something the panel shows has changed, so a field being typed into is never
  // pulled out from under the user by an unrelated refresh.
  std::uint64_t fp = 1469598103934665603ull;
  auto mix = [&fp](std::uint64_t v) { fp = (fp ^ v) * 1099511628211ull; };
  for (const auto& e : st.selection) { mix(static_cast<std::uint64_t>(e.type)); mix(static_cast<std::uint64_t>(e.index)); }
  for (int i : st.selectedSurveyPointIndices) {
    mix(static_cast<std::uint64_t>(i) + 977);
    if (i >= 0 && static_cast<size_t>(i) < st.drawing.surveyPoints.size()) {
      const auto& pt = st.drawing.surveyPoints[static_cast<size_t>(i)];
      mix(static_cast<std::uint64_t>(pt.id));
      mix(static_cast<std::uint64_t>(std::llround(pt.easting * 1e4)));
      mix(static_cast<std::uint64_t>(std::llround(pt.northing * 1e4)));
      mix(static_cast<std::uint64_t>(std::llround(pt.elevation * 1e4)));
      mix(static_cast<std::uint64_t>(pt.labelStyle));
      mix(std::hash<std::string>{}(pt.layer + '\n' + pt.styleName + '\n' + pt.labelStyleName + '\n' +
                                   pt.description + '\n' + pt.rawDescription));
    }
  }
  mix(st.drawing.surveyPointStyles.size());
  mix(st.drawing.surveyPointLabelStyles.size());
  mix(st.drawing.fieldPhotos.size());
  for (int i : st.selectedViewports) mix(static_cast<std::uint64_t>(i) + 4099);
  for (const PaperEntityRef& r : st.selectedPaperEntities) {
    mix(static_cast<std::uint64_t>(r.type) + 8191); mix(static_cast<std::uint64_t>(r.index));
  }
  mix(static_cast<std::uint64_t>(st.activeSpaceIndex + 2)); mix(static_cast<std::uint64_t>(st.floatingViewportIndex + 2));
  mix(st.cadGpuRevision); mix(static_cast<std::uint64_t>(st.displayLinearPrecision));
  mix(static_cast<std::uint64_t>(st.angleDisplayType)); mix(static_cast<std::uint64_t>(st.angleDisplayPrecision)); mix(st.angleDisplayClockwise ? 1u : 0u); mix(std::hash<double>{}(st.angleDisplayBaseDeg));
  mix(qApp->property("cadLightTheme").toBool() ? 1u : 0u);
  mix(static_cast<std::uint64_t>(std::llround(st.drawing.worldDocumentOriginX * 1000))); mix(static_cast<std::uint64_t>(std::llround(st.drawing.worldDocumentOriginY * 1000)));
  mix(st.drawing.annotationScales.size());
  mix(st.drawing.drawingLayerTable.size()); mix(static_cast<std::uint64_t>(st.activeDrawingIdx));
  mix(st.sectionPlaneSelected ? 1u : 0u);
  mix(st.viewportSectionClip ? 1u : 0u);
  mix(st.viewportSectionClipFrameValid ? 1u : 0u);
  mix(st.viewportSectionClipFlip ? 1u : 0u);
  mix(static_cast<std::uint64_t>(std::llround(st.viewportSectionClipOffset * 1e6)));
  const auto& sectionFrame = st.viewportSectionClipFrameValid ? st.viewportSectionClipFrame : st.activeUcs;
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.origin.x * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.origin.y * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.origin.z * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.zAxis.x * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.zAxis.y * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(sectionFrame.zAxis.z * 1e6)));
  mix(st.viewportSectionClipExtent.valid ? 1u : 0u);
  mix(static_cast<std::uint64_t>(std::llround(st.viewportSectionClipExtent.halfU * 1e6)));
  mix(static_cast<std::uint64_t>(std::llround(st.viewportSectionClipExtent.halfV * 1e6)));
  mix(qHash(m_PropertiesNote));
  // A selected alignment's own fields change without a geometry revision (criteria, name, station) - REQ-501.1.
  for (const auto& e : st.selection) {
    if (e.type != SelectedEntity::Type::Alignment || e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.alignments.size())
      continue;
    const alignment::Alignment& al = st.drawing.alignments[static_cast<size_t>(e.index)];
    mix(std::hash<std::string>{}(al.name + '\n' + al.description + '\n' + al.layer + '\n' + al.style + '\n' + al.checkSetName));
    mix(static_cast<std::uint64_t>(std::llround(al.startingStation * 1e6)));
    mix(al.equations.size());
    mix(al.designSpeeds.size());
    mix(st.drawing.alignmentCheckSets.size());
  }
  if (fp == m_PropertiesFingerprint && m_PropertiesScroll->widget()) return;
  if (auto* popup = QApplication::activePopupWidget(); popup && BelongsToPanel(m_PropertiesScroll, popup))
    return; // Keep an open layer/scale list alive until Qt finishes handling its input.
  m_PropertiesFingerprint = fp;

  auto* body = new TerrainPropertiesBody;
  body->setAutoFillBackground(false);
  body->setObjectName("propertiesBody");
  body->setMinimumWidth(0);
  body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  const bool darkTheme = !qApp->property("cadLightTheme").toBool();
  m_PropertiesScroll->setStyleSheet(QtApplyTheme(darkTheme ? QString::fromLatin1(R"(
    QScrollArea#propertiesPanel {
      background: @n3@;
      border: 0;
    }
    QScrollArea#propertiesPanel > QWidget > QWidget {
      background: @n3@;
    }
    QScrollArea#propertiesPanel QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 1px 4px 0;
    }
    QScrollArea#propertiesPanel QScrollBar::handle:vertical {
      background: @scroll@;
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QScrollArea#propertiesPanel QScrollBar::handle:vertical:hover {
      background: @scrollHover@;
    }
    QScrollArea#propertiesPanel QScrollBar::add-line:vertical,
    QScrollArea#propertiesPanel QScrollBar::sub-line:vertical,
    QScrollArea#propertiesPanel QScrollBar::add-page:vertical,
    QScrollArea#propertiesPanel QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
  )") : QString::fromLatin1(R"(
    QScrollArea#propertiesPanel {
      background: @n1@;
      border: 0;
    }
    QScrollArea#propertiesPanel > QWidget > QWidget {
      background: @n1@;
    }
    QScrollArea#propertiesPanel QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 1px 4px 0;
    }
    QScrollArea#propertiesPanel QScrollBar::handle:vertical {
      background: @scroll@;
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QScrollArea#propertiesPanel QScrollBar::handle:vertical:hover {
      background: @scrollHover@;
    }
    QScrollArea#propertiesPanel QScrollBar::add-line:vertical,
    QScrollArea#propertiesPanel QScrollBar::sub-line:vertical,
    QScrollArea#propertiesPanel QScrollBar::add-page:vertical,
    QScrollArea#propertiesPanel QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
  )"), darkTheme));
  body->setStyleSheet(PropertiesCardStyle("#propertiesBody", darkTheme) + QtApplyTheme(QString::fromLatin1(R"(
    #propertiesBody QLineEdit, #propertiesBody QComboBox {
      min-height:22px; padding:2px 7px; border:1px solid @n6/4@; border-radius:5px;
      background:@n2/1@; color:@n19@; font-size:11px;
    }
    #propertiesBody QAbstractSpinBox {
      min-height:22px; padding:2px 22px 2px 7px; border:1px solid @n6/4@; border-radius:5px;
      background:@n2/1@; color:@n19@; font-size:11px;
    }
    #propertiesBody QComboBox { padding-right:22px; }
    #propertiesBody QComboBox::drop-down { width:20px; border:0; background:transparent; }
    #propertiesBody QLineEdit[propertiesAxisField="true"] { border-top-left-radius:0; border-bottom-left-radius:0; }
    #propertiesBody QLineEdit:hover, #propertiesBody QComboBox:hover, #propertiesBody QAbstractSpinBox:hover { border-color:@n8@; }
    #propertiesBody QLineEdit:focus, #propertiesBody QComboBox:focus, #propertiesBody QComboBox:on, #propertiesBody QAbstractSpinBox:focus { border-color:@strong@; }
    #propertiesBody QLineEdit:disabled, #propertiesBody QComboBox:disabled, #propertiesBody QAbstractSpinBox:disabled { color:@n11@; background:@n4/2@; border-color:@n5/3@; }
    #propertiesBody QPlainTextEdit { border:1px solid @n6/4@; border-radius:5px; background:@n2/1@; color:@n19@; padding:4px 6px; font-size:11px; }
    #propertiesBody QPlainTextEdit:focus { border-color:@strong@; }
    #propertiesBody QPushButton { border-radius:5px; padding:3px 10px; min-height:24px; font-size:11px; }
    #propertiesBody QPushButton[f2fAction="true"] {
      background:@n4/2@; border:1px solid @n7/4@; color:@n19@; font-weight:500; padding:4px 10px; min-height:26px;
    }
    #propertiesBody QPushButton[f2fAction="true"]:hover { background:@n5/3@; border-color:@n9@; }
    #propertiesBody QPushButton[f2fAction="true"]:disabled { color:@n11@; background:@n3/1@; border-color:@n5/3@; }
    #propertiesBody QLabel[f2fCaption="true"] { color:@n12@; font-size:11px; }
    #propertiesBody QLabel[f2fPill="locked"] {
      background:rgba(242, 155, 68, 34); color:@strong@; border:1px solid rgba(242, 155, 68, 105);
      border-radius:9px; padding:1px 8px; font-size:10.5px; font-weight:600;
    }
    #propertiesBody QLabel[f2fPill="matched"] {
      background:rgba(62, 166, 102, 34); color:#5ec985; border:1px solid rgba(94, 201, 133, 95);
      border-radius:9px; padding:1px 8px; font-size:10.5px; font-weight:600;
    }
    #propertiesBody QLabel[f2fPill="warn"] {
      background:rgba(242, 155, 68, 38); color:@strong@; border:1px solid rgba(242, 155, 68, 115);
      border-radius:9px; padding:1px 8px; font-size:10.5px; font-weight:600;
    }
    #propertiesBody QLabel[f2fPill="muted"] {
      background:@n4/2@; color:@n13@; border:1px solid @n6/4@;
      border-radius:9px; padding:1px 8px; font-size:10.5px; font-weight:600;
    }
    #propertiesBody QLabel[f2fCodeTag="true"] {
      background:@n4/2@; color:@n19@; border:1px solid @n6/4@;
      border-radius:5px; padding:1px 7px; font-size:11px; font-weight:600;
    }
  )"), darkTheme));
  auto* root = new QVBoxLayout(body);
  root->setContentsMargins(8, 8, 8, 10);
  root->setSpacing(6);
  const int precision = st.displayLinearPrecision;
  auto fmt = [precision](double v) { return QString::fromStdString(FormatLinear(v, precision)); };

  // --- selection summary ------------------------------------------------------------------------
  // A survey point and its linked MTEXT label are one logical Survey Point to the user, so filter
  // out annotations belonging to currently selected survey points before classifying CAD selection.
  auto isLinkedToSelectedSurveyPoint = [&](const SelectedEntity& e) -> bool {
    if (e.type != SelectedEntity::Type::Annotation || e.index < 0 ||
        static_cast<size_t>(e.index) >= st.drawing.cadAnnotations.size())
      return false;
    const int ptId = st.drawing.cadAnnotations[static_cast<size_t>(e.index)].surveyPointLabelForId;
    if (ptId < 0) return false;
    for (int spIdx : st.selectedSurveyPointIndices) {
      if (spIdx >= 0 && static_cast<size_t>(spIdx) < st.drawing.surveyPoints.size() &&
          st.drawing.surveyPoints[static_cast<size_t>(spIdx)].id == ptId)
        return true;
    }
    return false;
  };
  std::vector<SelectedEntity> effectiveSelection;
  effectiveSelection.reserve(st.selection.size());
  for (const auto& e : st.selection) {
    if (!isLinkedToSelectedSurveyPoint(e)) effectiveSelection.push_back(e);
  }
  int nLine = 0, nCirc = 0, nText = 0, nOther = 0, nSurface = 0, nAlignment = 0;
  const int nSectionPlane = st.sectionPlaneSelected ? 1 : 0;
  const int nSurveyPts = static_cast<int>(st.selectedSurveyPointIndices.size());
  for (const auto& e : effectiveSelection) {
    if (e.type == SelectedEntity::Type::LineSeg) ++nLine;
    else if (e.type == SelectedEntity::Type::Circle) ++nCirc;
    else if (e.type == SelectedEntity::Type::Annotation) ++nText;
    else {
      ++nOther;
      if (e.type == SelectedEntity::Type::Surface) ++nSurface;
      if (e.type == SelectedEntity::Type::Alignment) ++nAlignment;
    }
  }
  // On a sheet the selection is the sheet's own objects.
  const std::vector<PaperEntityRef> sheetSelection =
      CadViewIsSheet(st) ? st.selectedPaperEntities : std::vector<PaperEntityRef>{};
  const int total = static_cast<int>(effectiveSelection.size() + sheetSelection.size()) + nSectionPlane;
  const int displayTotal = total + nSurveyPts;
  const bool onlySurveyPoints = (total == 0 && nSurveyPts > 0);
  const auto typeName = [](SelectedEntity::Type type) -> const char* {
    switch (type) {
      case SelectedEntity::Type::Solid: return "3D solid";
      case SelectedEntity::Type::PipeRun: return "Pipe run";
      case SelectedEntity::Type::PositionMarker: return "Position marker";
      case SelectedEntity::Type::Multileader: return "Multileader";
      case SelectedEntity::Type::Spline: return "Spline";
      case SelectedEntity::Type::Point: return "CAD point";
      case SelectedEntity::Type::Alignment: return "Alignment";
      case SelectedEntity::Type::Polyline: return "Polyline";
      case SelectedEntity::Type::Arc: return "Arc";
      case SelectedEntity::Type::Ellipse: return "Ellipse";
      case SelectedEntity::Type::PdfUnderlay: return "PDF underlay";
      case SelectedEntity::Type::FilledRegion: return "Filled region";
      case SelectedEntity::Type::Mesh: return "Mesh";
      case SelectedEntity::Type::FeatureLine: return "Feature line";
      case SelectedEntity::Type::Surface: return "TIN surface";
      case SelectedEntity::Type::Table: return "Table";
      case SelectedEntity::Type::BlockRef: return "Block reference";
      case SelectedEntity::Type::PointCloud: return "Point cloud";
      default: return "Object";
    }
  };
  // The icon that stands for a type on the ribbon, so the panel and the tool that draws it look related.
  const auto typeIcon = [](SelectedEntity::Type type) -> const char* {
    switch (type) {
      case SelectedEntity::Type::LineSeg: return "draw-line";
      case SelectedEntity::Type::Circle: return "draw-circle";
      case SelectedEntity::Type::Arc: return "draw-arc";
      case SelectedEntity::Type::Ellipse: return "draw-ellipse";
      case SelectedEntity::Type::Polyline: return "draw-polyline";
      case SelectedEntity::Type::Spline: return "draw-spline";
      case SelectedEntity::Type::Annotation: return "mtext";
      case SelectedEntity::Type::Multileader: return "multileader";
      case SelectedEntity::Type::Table: return "table";
      case SelectedEntity::Type::FilledRegion: return "draw-hatch";
      case SelectedEntity::Type::Alignment: return "alignment";
      case SelectedEntity::Type::FeatureLine: return "feature-line";
      case SelectedEntity::Type::Surface: return "surface-tin";
      case SelectedEntity::Type::PipeRun: return "pipe-network";
      case SelectedEntity::Type::PositionMarker: return "location";
      case SelectedEntity::Type::Point: return "param-point";
      case SelectedEntity::Type::PointCloud: return "survey-points";
      case SelectedEntity::Type::BlockRef: return "block-insert";
      case SelectedEntity::Type::PdfUnderlay: return "file-pdf";
      default: return "solid-box";
    }
  };
  using SheetType = PaperEntityRef::Type;
  struct SheetKind { const char *name, *icon; };
  const auto sheetKind = [](SheetType type) -> SheetKind {
    switch (type) {
      case SheetType::Line: return {"Line", "draw-line"};
      case SheetType::Text: return {"Text", "mtext"};
      case SheetType::Circle: return {"Circle", "draw-circle"};
      case SheetType::Arc: return {"Arc", "draw-arc"};
      case SheetType::Ellipse: return {"Ellipse", "draw-ellipse"};
      case SheetType::Polyline: return {"Polyline", "draw-polyline"};
      case SheetType::Block: return {"Block reference", "block-insert"};
      case SheetType::Leader: return {"Multileader", "multileader"};
      case SheetType::Table: return {"Table", "table"};
      case SheetType::Spline: return {"Spline", "draw-spline"};
      case SheetType::Point: return {"CAD point", "param-point"};
    }
    return {"Object", "select"};
  };
  QString title = "No selection";
  QString detail = "Click an object in the drawing to see and change its properties.";
  QString icon = "select";
  if (displayTotal > 0) {
    detail = displayTotal == 1 ? QString("1 object selected") : QString("%1 objects selected").arg(displayTotal);
    if (!sheetSelection.empty()) {
      const auto sheetType = sheetSelection.front().type;
      const bool same = std::all_of(sheetSelection.begin(), sheetSelection.end(),
                                    [&](const PaperEntityRef& r) { return r.type == sheetType; });
      title = same ? QString::fromLatin1(sheetKind(sheetType).name) : QStringLiteral("Mixed selection");
      icon = same ? sheetKind(sheetType).icon : "select";
    }
    const int kinds = (nLine > 0) + (nCirc > 0) + (nText > 0) + (nOther > 0) + (nSectionPlane > 0) + (nSurveyPts > 0);
    if (!effectiveSelection.empty()) icon = typeIcon(effectiveSelection.front().type);
    if (onlySurveyPoints) {
      title = nSurveyPts == 1 ? "Survey point" : "Survey points";
      icon = "survey-point-single";
    } else if (kinds > 1) {
      QStringList parts;
      if (nSurveyPts) parts << QString("Survey point %1").arg(nSurveyPts);
      if (nLine) parts << QString("Line %1").arg(nLine);
      if (nCirc) parts << QString("Circle %1").arg(nCirc);
      if (nText) parts << QString("Text %1").arg(nText);
      if (nOther) parts << QString("Other %1").arg(nOther);
      if (nSectionPlane) parts << "Section plane";
      title = "Mixed selection";
      detail += "\n" + parts.join(", ");
      icon = "select";
    }
    else if (nLine) title = nLine == 1 ? "Line" : "Lines";
    else if (nCirc) title = nCirc == 1 ? "Circle" : "Circles";
    else if (nText) title = nText == 1 ? "Text" : "Annotations";
    else if (nSectionPlane && total == 1) { title = "Section plane"; icon = "section-plane"; }
    else if (!effectiveSelection.empty()) {
      const auto type = effectiveSelection.front().type;
      const bool sameType = std::all_of(effectiveSelection.begin(), effectiveSelection.end(),
                                       [type](const SelectedEntity& e) { return e.type == type; });
      title = sameType ? QString::fromLatin1(typeName(type)) : QStringLiteral("Mixed selection");
      if (!sameType) icon = "select";
    }
  }
  AddPropertiesSummary(body, root, icon, title, detail);
  auto* note = new QLabel(m_PropertiesNote, body);
  note->setObjectName("propertiesNote");
  note->setWordWrap(true);
  QtSetTone(note, "error");
  note->setVisible(!m_PropertiesNote.isEmpty());
  root->addWidget(note);

  if (total == 0 && st.selectedSurveyPointIndices.empty() && FillViewportProperties(body, root)) {
    root->addStretch(1);
    if (auto* old = m_PropertiesScroll->takeWidget()) old->deleteLater();
    m_PropertiesScroll->setWidget(body);
    static_cast<AdaptivePropertiesScrollArea*>(m_PropertiesScroll)->UpdateRowWidths();
    return;
  }
  if (total == 0 && st.selectedSurveyPointIndices.empty()) {
    auto* selectInDrawing = new QPushButton("Select in drawing area", body);
    selectInDrawing->setObjectName("propertiesSelectInDrawingAction");
    selectInDrawing->setCursor(Qt::PointingHandCursor);
    selectInDrawing->setToolTip("Move focus to the drawing area, then click an object to view its properties.");
    connect(selectInDrawing, &QPushButton::clicked, this, [this] {
      if (!m_Viewport) return;
      m_Viewport->setFocus(Qt::OtherFocusReason);
      if (m_CommandBar)
        m_CommandBar->Append("Click an object in the drawing area to view its properties.");
    });
    root->addWidget(selectInDrawing);
    root->addStretch(1);
    if (auto* old = m_PropertiesScroll->takeWidget()) old->deleteLater();
    m_PropertiesScroll->setWidget(body);
    static_cast<AdaptivePropertiesScrollArea*>(m_PropertiesScroll)->UpdateRowWidths();
    return;
  }

  // --- section / row builders -------------------------------------------------------------------
  auto section = [&](const QString& title, const char* name) {
    static const QHash<QString, QString> kIcons = {
        {"propertiesGeneral", "layers"},           {"propertiesAnnotationScale", "scale-list"},
        {"propertiesGeometry", "param-xy"},        {"propertiesDerived", "measure-distance"},
        {"propertiesObjectDetails", "properties"}, {"propertiesPipe", "pipe-network"},
        {"propertiesSectionPlane", "section-plane"},
        {"propertiesGrading", "grading"},          {"propertiesSurface", "surface-tin"},
        {"propertiesSpline", "draw-spline"},       {"propertiesAlignment", "alignment"},
        {"propertiesFieldToFinish", "layers"},
        {"propertiesSurveyPointStyles", "text"},   {"propertiesSurveyPoint", "survey-point-single"}};
    return AddPropertiesSection(body, root, title, name, kIcons.value(name, "properties"));
  };
  auto addRow = [&](QVBoxLayout* grid, const QString& label, QWidget* field, char axis = 0) {
    auto* row = new QWidget(grid->parentWidget());
    auto* outer = new QHBoxLayout(row);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(6);
    auto* caption = new QLabel(label, row);
    caption->setObjectName("propertiesRowLabel");
    const int vw = std::max(m_PropertiesScroll->viewport()->width(), 180);
    caption->setFixedWidth(std::clamp(static_cast<int>(vw * 0.40), 68, 114));
    caption->setWordWrap(true);
    outer->addWidget(caption);
    auto* fieldRow = new QHBoxLayout();
    fieldRow->setContentsMargins(0, 0, 0, 0); fieldRow->setSpacing(4);
    if (axis) {  // X/Y/Z badge on coordinate fields, as in the 0.7.4 panel (REQ-081)
      auto* badge = new QLabel(QString(QChar(axis)), row);
      badge->setAlignment(Qt::AlignCenter);
      badge->setFixedWidth(18);
      // Joined to the left edge of its field: one control, not two.
      badge->setStyleSheet(QtAxisBadgeRules(axis, darkTheme));
      field->setProperty("propertiesAxisField", true);
      fieldRow->setSpacing(0);
      fieldRow->addWidget(badge);
    }
    field->setMinimumWidth(0);
    field->setSizePolicy(QSizePolicy::Ignored, field->sizePolicy().verticalPolicy());
    if (auto* combo = qobject_cast<QComboBox*>(field)) {
      combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
      combo->setMinimumContentsLength(4);
    } else if (auto* lbl = qobject_cast<QLabel*>(field)) {
      lbl->setWordWrap(true);
    }
    fieldRow->addWidget(field, 1);
    outer->addLayout(fieldRow, 1);
    grid->addWidget(row);
    return row;
  };
  // REQ-501.1: an editable Properties field. Committing runs ALIGNMENTPROPS, so validation and undo match the command line.
  // The panel is rebuilt on the next event-loop turn, not inside the edit's own signal.
  auto editableAlignmentField = [&](QVBoxLayout* grid, const QString& label, const QString& value, const char* name,
                                    const char* field, const std::string& alignmentName) {
    auto* edit = new QLineEdit(value, body);
    edit->setObjectName(name);
    QObject::connect(edit, &QLineEdit::editingFinished, body, [this, edit, field, alignmentName, value]() {
      if (edit->text() == value) return;  // a station is shown rounded: leaving it alone must not round the alignment
      const std::string command = "ALIGNMENTPROPS " + alignmentName + ", " + field + ", " + edit->text().toUtf8().toStdString();
      char buf[1024];
      std::snprintf(buf, sizeof buf, "%s", command.c_str());
      std::vector<std::string> out;
      ProcessCommandLineSubmit(buf, sizeof buf, m_State, out);
      for (const std::string& line : out) m_Log.push_back(line);
      QTimer::singleShot(0, this, [this]() { RefreshProperties(); });
    });
    addRow(grid, label, edit);
  };
  auto readOnly = [&](QVBoxLayout* grid, const QString& label, const QString& value, const char* name) {
    auto* text = new QLabel(value, body);
    text->setObjectName(name);
    text->setProperty("propertiesReadOnly", true);
    text->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    text->setMinimumHeight(24);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setToolTip("Calculated value · read-only");
    addRow(grid, label, text);
  };

  // Apply an outcome: say what was refused or corrected, then redraw from the drawing.
  auto finish = [this](const propedit::Outcome& outcome) {
    m_PropertiesNote = QString::fromStdString(outcome.message);
    if (!outcome.message.empty()) m_Log.push_back("PROPERTIES — " + outcome.message);
    m_PropertiesFingerprint = ~0ull;
    QTimer::singleShot(0, this, [this] { Refresh(); });
  };
  // A numeric field: commits on Enter/focus-out when its text really changed; an unparsable entry
  // is refused with a message and the field goes back to the drawing's value.
  // blankClears (issue #1676): an emptied field means "no override" and applies 0.
  auto numberField = [&](const char* name, const QString& shown, std::function<propedit::Outcome(double)> apply,
                         bool enabled = true, bool blankClears = false) {
    auto* edit = new QLineEdit(shown, body);
    edit->setObjectName(name);
    edit->setEnabled(enabled);
    edit->setAlignment(Qt::AlignRight);
    connect(edit, &QLineEdit::editingFinished, edit, [edit, shown, apply, finish, blankClears] {
      const QString typed = edit->text().trimmed();
      if (typed == shown) return;
      if (typed.isEmpty() && blankClears) { finish(apply(0.0)); return; }
      bool ok = false;
      const double value = typed.toDouble(&ok);
      if (!ok) { finish({propedit::Result::Rejected, "Enter a number."}); return; }
      finish(apply(value));
    });
    return edit;
  };

  // --- General (CAD entities; skipped when only survey points are selected) ---------------------
  const bool none = total == 0;
  if (!onlySurveyPoints) {
  const auto general = propedit::ReadGeneralAttrs(st);
  auto* generalRows = section("General", "propertiesGeneral");
  if (effectiveSelection.size() == 1 &&
      (effectiveSelection.front().type == SelectedEntity::Type::Annotation ||
       effectiveSelection.front().type == SelectedEntity::Type::Multileader)) {
    const int annotationIndex = effectiveSelection.front().index;
    const bool multileader = effectiveSelection.front().type == SelectedEntity::Type::Multileader;
    const CadAnnotation* annotationPtr = nullptr;
    if (annotationIndex >= 0) {
      if (multileader && annotationIndex < static_cast<int>(st.drawing.cadMultileaders.size()))
        annotationPtr = &st.drawing.cadMultileaders[static_cast<size_t>(annotationIndex)].label;
      else if (!multileader && annotationIndex < static_cast<int>(st.drawing.cadAnnotations.size()))
        annotationPtr = &st.drawing.cadAnnotations[static_cast<size_t>(annotationIndex)];
    }
    if (annotationPtr) {
      const CadAnnotation& annotation = *annotationPtr;
      const auto kind = annotation.kind;
      const bool dimension = kind == CadAnnotation::Kind::DimAligned || kind == CadAnnotation::Kind::DimLinear ||
                             kind == CadAnnotation::Kind::DimAngular;
      if (kind == CadAnnotation::Kind::Text || kind == CadAnnotation::Kind::Mtext || dimension) {
        std::string currentStyle = annotation.styleName;
        if (dimension && !annotation.ovFont) currentStyle = CadDimensionStyleForAnnotation(st, annotation).textFont;
        if (multileader && !annotation.ovFont) {
          const auto& leader = st.drawing.cadMultileaders[static_cast<size_t>(annotationIndex)];
          if (const auto* style = MultileaderStyles::Find(st.drawing.multileaderStyles, leader.styleName))
            currentStyle = style->textFont;
        }
        auto* style = new ElidedComboBox(body);
        style->setObjectName("propTextStyle");
        int current = 0;
        for (size_t i = 0; i < st.drawing.textStyles.size(); ++i) {
          const auto& item = st.drawing.textStyles[i];
          style->addItem(Text(item.name));
          if (item.name == currentStyle) current = static_cast<int>(i);
        }
        style->setCurrentIndex(current);
        style->setEnabled(!ActiveDrawingReadOnly());
        addRow(generalRows, "Text style", style);
        connect(style, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, annotationIndex, multileader, dimension](int index) {
          if (ActiveDrawingReadOnly()) return;
          if (index < 0 || index >= static_cast<int>(m_State.drawing.textStyles.size())) return;
          CadAnnotation* targetPtr = nullptr;
          if (multileader && annotationIndex >= 0 && annotationIndex < static_cast<int>(m_State.drawing.cadMultileaders.size()))
            targetPtr = &m_State.drawing.cadMultileaders[static_cast<size_t>(annotationIndex)].label;
          else if (!multileader && annotationIndex >= 0 && annotationIndex < static_cast<int>(m_State.drawing.cadAnnotations.size()))
            targetPtr = &m_State.drawing.cadAnnotations[static_cast<size_t>(annotationIndex)];
          if (!targetPtr) return;
          CadAnnotation& target = *targetPtr;
          const TextStyle& selectedStyle = m_State.drawing.textStyles[static_cast<size_t>(index)];
          PushUndoSnapshot(m_State, "Change text style");
          ApplyCadAnnotationTextStyle(target, selectedStyle, multileader || dimension);
          BumpCadGpuCache(m_State);
          QTimer::singleShot(0, this, [this] { Refresh(); });
        });
      }
      if (dimension) {
        auto* style = new ElidedComboBox(body);
        style->setObjectName("propDimensionStyle");
        int current = 0;
        for (size_t i = 0; i < st.drawing.dimensionStyles.size(); ++i) {
          style->addItem(Text(st.drawing.dimensionStyles[i].name));
          if (st.drawing.dimensionStyles[i].name == annotation.dimensionStyleName) current = static_cast<int>(i);
        }
        style->setCurrentIndex(current);
        style->setEnabled(!ActiveDrawingReadOnly());
        addRow(generalRows, "Dimension style", style);
        connect(style, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, annotationIndex](int index) {
          if (ActiveDrawingReadOnly()) return;
          if (index < 0 || index >= static_cast<int>(m_State.drawing.dimensionStyles.size()) || annotationIndex < 0 ||
              annotationIndex >= static_cast<int>(m_State.drawing.cadAnnotations.size())) return;
          CadAnnotation& target = m_State.drawing.cadAnnotations[static_cast<size_t>(annotationIndex)];
          const DimensionStyle& selectedStyle = m_State.drawing.dimensionStyles[static_cast<size_t>(index)];
          if (target.dimensionStyleName == selectedStyle.name) return;
          PushUndoSnapshot(m_State, "Change dimension style");
          target.dimensionStyleName = selectedStyle.name;
          target.dimOverrides = {};  // the new style applies in full, as in AutoCAD
          DimensionStyles::BakeTextOntoDimension(target, selectedStyle);
          CadDimRefreshMeasurementText(&target, selectedStyle, CadAngleDisplaySettings(m_State));
          BumpCadGpuCache(m_State);
          QTimer::singleShot(0, this, [this] { Refresh(); });
        });
      }
    }
  }
  if (effectiveSelection.size() == 1 && effectiveSelection.front().type == SelectedEntity::Type::Multileader) {
    const int leaderIndex = effectiveSelection.front().index;
    if (leaderIndex >= 0 && leaderIndex < static_cast<int>(st.drawing.cadMultileaders.size())) {
      auto* style = new ElidedComboBox(body);
      style->setObjectName("propMultileaderStyle");
      int current = 0;
      for (size_t i = 0; i < st.drawing.multileaderStyles.size(); ++i) {
        style->addItem(Text(st.drawing.multileaderStyles[i].name));
        if (st.drawing.multileaderStyles[i].name == st.drawing.cadMultileaders[static_cast<size_t>(leaderIndex)].styleName)
          current = static_cast<int>(i);
      }
      style->setCurrentIndex(current);
      style->setEnabled(!ActiveDrawingReadOnly());
      addRow(generalRows, "Multileader style", style);
      connect(style, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, leaderIndex](int index) {
        if (ActiveDrawingReadOnly()) return;
        if (index < 0 || index >= static_cast<int>(m_State.drawing.multileaderStyles.size()) || leaderIndex < 0 ||
            leaderIndex >= static_cast<int>(m_State.drawing.cadMultileaders.size())) return;
        CadMultileader& leader = m_State.drawing.cadMultileaders[static_cast<size_t>(leaderIndex)];
        const MultileaderStyle& selectedStyle = m_State.drawing.multileaderStyles[static_cast<size_t>(index)];
        if (leader.styleName == selectedStyle.name) return;
        PushUndoSnapshot(m_State, "Change multileader style");
        leader.styleName = selectedStyle.name;
        MultileaderStyles::BakeOntoMultileaderLabel(leader.label, selectedStyle);
        BumpCadGpuCache(m_State);
        QTimer::singleShot(0, this, [this] { Refresh(); });
      });
    }
  }
  auto pickCombo = [&](const char* name, const QStringList& items, int current, bool mixed, std::function<void(int)> chosen) {
    auto* combo = new ElidedComboBox(body);
    combo->setObjectName(name);
    if (mixed) combo->addItem("(varies)");
    combo->addItems(items);
    combo->setCurrentIndex(mixed ? 0 : std::max(0, current));
    combo->setEnabled(!none && general.count > 0);
    if (none) { combo->clear(); combo->addItem(QString::fromUtf8("\xE2\x80\x94")); }
    const int offset = mixed ? 1 : 0;
    connect(combo, &QComboBox::activated, combo, [chosen, offset](int index) { if (index >= offset) chosen(index - offset); });
    return combo;
  };
  {
    QStringList layers;
    for (const auto& layer : st.drawing.drawingLayerTable) layers.append(Text(layer.name));
    auto* layer = new ElidedComboBox(body);
    layer->setObjectName("propLayer");
    layer->setView(new QListView(layer));
    layer->setMaxVisibleItems(14);
    layer->view()->setMinimumWidth(260);
    if (general.layerMixed) layer->addItem("(varies)");
    layer->addItems(layers);
    ShowComboText(layer, none ? QString::fromUtf8("\xE2\x80\x94") : general.layerMixed ? "(varies)" : Text(general.layer));
    layer->setEnabled(!none && general.count > 0);
    // An alignment keeps its layer on itself, not in the entity attributes: show it and set it with ALIGNMENTPROPS.
    const bool oneAlignment = st.selection.size() == 1 && total == 1 && nAlignment == 1 && st.selection[0].index >= 0 &&
                              static_cast<size_t>(st.selection[0].index) < st.drawing.alignments.size();
    const std::string alignmentName = oneAlignment ? st.drawing.alignments[static_cast<size_t>(st.selection[0].index)].name : std::string();
    if (oneAlignment) {
      ShowComboText(layer, Text(st.drawing.alignments[static_cast<size_t>(st.selection[0].index)].layer));
      layer->setEnabled(true);
    }
    connect(layer, &QComboBox::textActivated, layer, [this, finish, alignmentName](const QString& value) {
      const QString name = value.trimmed();
      if (name.isEmpty() || name == "(varies)") return;
      if (!alignmentName.empty()) {  // the panel is rebuilt by the command, so not inside this combo's own signal
        const QString command = Text(("ALIGNMENTPROPS " + alignmentName + ", LAYER, " + name.toUtf8().toStdString()).c_str());
        QTimer::singleShot(0, this, [this, command] { Submit(command); });
        return;
      }
      const int n = CadApplyLayerToSelection(m_State, name.toUtf8().toStdString());
      if (n > 0) m_Log.push_back("LAYER — " + std::to_string(n) + " object(s) moved to layer \"" + name.toStdString() + "\".");
      finish({});
    });
    addRow(generalRows, "Layer", layer);

    QStringList colors; int colorIndex = -1;
    for (int i = 0; i < kNamedColorCount; ++i) {
    colors.append(kNamedColors[i].storage);
      if (!general.colorMixed && CadColorStorageMatches(general.color, kNamedColors[i].storage)) colorIndex = i;
    }
    if (!general.colorMixed && colorIndex < 0 && !general.color.empty()) { colors.append(Text(general.color)); colorIndex = static_cast<int>(colors.size()) - 1; }
    colors.append("More colors...");
    auto* color = pickCombo("propColor", colors, colorIndex, general.colorMixed, [this, finish, colors, general](int index) {
      std::string storage = colors.at(index).toStdString();
      if (colors.at(index) == "More colors...") {
        storage = general.colorMixed ? std::string("ByLayer") : general.color;
        if (!EditorWindow::PickCadColor(this, "Object color", &storage, true)) { finish({}); return; }
      }
      if (CadApplyColorToSelection(m_State, storage) > 0) m_Log.push_back("COLOR — set to " + storage + ".");
      finish({});
    });
    auto makeSwatch = [darkTheme](const QColor& c) {
      QPixmap swatch(14, 14);
      swatch.fill(Qt::transparent);
      QPainter p(&swatch);
      p.setRenderHint(QPainter::Antialiasing, true);
      p.setPen(QPen(darkTheme ? QColor(255, 255, 255, 75) : QColor(24, 34, 46, 75), 1.0));
      p.setBrush(c);
      p.drawRoundedRect(QRectF(1.0, 1.0, 12.0, 12.0), 3.0, 3.0);
      return QIcon(swatch);
    };
    for (int i = 0; i < kNamedColorCount; ++i)
      color->setItemText(i + (general.colorMixed ? 1 : 0), kNamedColors[i].label);
    for (int i = 0; i < color->count(); ++i) {
      const int named = i - (general.colorMixed ? 1 : 0);
      if (named >= 0 && named < kNamedColorCount && !none) {
        color->setItemIcon(i, makeSwatch(named == 0 ? QColor(Qt::gray)
            : QColor::fromRgbF(kNamedColors[named].r, kNamedColors[named].g, kNamedColors[named].b)));
      } else if (named >= kNamedColorCount && named < colors.size() - 1) {
        const QColor custom(colors.at(named));
        if (custom.isValid()) {
          color->setItemIcon(i, makeSwatch(custom));
          color->setItemText(i, QStringLiteral("Custom"));
        }
      }
    }
    addRow(generalRows, "Color", color);

    QStringList linetypes; int linetypeIndex = -1;
    for (int i = 0; i < kEntityLinetypeCount; ++i) {
      linetypes.append(kEntityLinetypeLabels[i]);
      if (!general.linetypeMixed && CadCanonicalLinetypeNameForDxf(general.linetype) == CadCanonicalLinetypeNameForDxf(kEntityLinetypeStorage[i])) linetypeIndex = i;
    }
    if (!general.linetypeMixed && linetypeIndex < 0 && !general.linetype.empty()) { linetypes.append(Text(general.linetype)); linetypeIndex = static_cast<int>(linetypes.size()) - 1; }
    addRow(generalRows, "Linetype", pickCombo("propLinetype", linetypes, linetypeIndex, general.linetypeMixed, [this, finish](int index) {
      if (index < kEntityLinetypeCount) (void)CadApplyLinetypeToSelection(m_State, kEntityLinetypeStorage[index]);
      finish({});
    }));

    QStringList weights;
    for (int i = 0; i < kUiLineweightPresetCount; ++i) {
      char label[96]; SnprintLineweightPresetLabel(label, sizeof(label), kUiLineweightMmPresets[i], false); weights.append(label);
    }
    addRow(generalRows, "Lineweight", pickCombo("propLineweight", weights, LineweightPresetIndexFromMm(general.lineweightMm), general.lineweightMixed, [this, finish](int index) {
      (void)CadApplyLineweightToSelection(m_State, kUiLineweightMmPresets[index]);
      finish({});
    }));

    static const char* const kTransparencyLabels[] = {"By Layer", "0 %", "25 %", "50 %", "75 %", "90 %", "100 %"};
    QStringList transparencies;
    for (int i = 0; i < kUiTransparencyPresetCount; ++i) transparencies.append(kTransparencyLabels[i]);
    int transparencyIndex = 0;
    if (general.transparency >= 0.f) {
      float best = 1e9f;
      for (int i = 1; i < kUiTransparencyPresetCount; ++i) {
        const float d = std::fabs(general.transparency - kUiTransparencyPresets[i]);
        if (d < best) { best = d; transparencyIndex = i; }
      }
    }
    addRow(generalRows, "Transparency", pickCombo("propTransparency", transparencies, transparencyIndex, general.transparencyMixed, [this, finish](int index) {
      (void)CadApplyTransparencyToSelection(m_State, kUiTransparencyPresets[index]);
      finish({});
    }));
  }

  // --- Annotation scale (issue #901): the annotative flag and per-object visible scales ----
  if (effectiveSelection.size() == 1) {
    const auto selected = effectiveSelection.front();
    const int index = selected.index;
    bool* annotativeFlag = nullptr;
    std::vector<std::string>* visibleScaleNames = nullptr;
    auto bind = [&](auto& items) {
      if (index < 0 || index >= static_cast<int>(items.size())) return;
      annotativeFlag = &items[static_cast<size_t>(index)].annotative;
      visibleScaleNames = &items[static_cast<size_t>(index)].annotativeVisibleScaleNames;
    };
    switch (selected.type) {
      case SelectedEntity::Type::Annotation: bind(m_State.drawing.cadAnnotations); break;
      case SelectedEntity::Type::FilledRegion: bind(m_State.drawing.cadFilledRegions); break;
      case SelectedEntity::Type::BlockRef: bind(m_State.drawing.cadBlockRefs); break;
      case SelectedEntity::Type::Multileader: bind(m_State.drawing.cadMultileaders); break;
      default: break;
    }
    if (annotativeFlag && visibleScaleNames) {
      auto* annotationRows = section("Annotation scale", "propertiesAnnotationScale");
      auto* annotative = new QCheckBox("Annotative", body);
      annotative->setObjectName("propertyAnnotative");
      annotative->setChecked(*annotativeFlag);
      addRow(annotationRows, "Annotative", annotative);
      connect(annotative, &QCheckBox::toggled, this, [this, annotativeFlag](bool enabled) {
        if (*annotativeFlag == enabled) return;
        PushUndoSnapshot(m_State, "Annotative property");
        *annotativeFlag = enabled;
        BumpCadGpuCache(m_State);
        Refresh();
      });
      // AutoCAD's "Annotative scale" row (#1624): the object's scales, and a button opening the
      // Annotation Object Scale window to add or delete them.
      auto* scaleField = new QWidget(body);
      auto* scaleLayout = new QHBoxLayout(scaleField);
      scaleLayout->setContentsMargins(0, 0, 0, 0);
      scaleLayout->setSpacing(2);
      auto* scaleText = new QLineEdit(AnnotationObjectScaleText(st.drawing.annotationScales, *visibleScaleNames), scaleField);
      scaleText->setObjectName("propertyAnnotationScales");
      scaleText->setReadOnly(true);
      scaleText->setToolTip(scaleText->text());
      scaleText->setCursorPosition(0);
      auto* scaleButton = new QToolButton(scaleField);
      scaleButton->setObjectName("propertyAnnotationScalesEdit");
      scaleButton->setText(QString::fromUtf8("\xE2\x80\xA6"));
      scaleButton->setToolTip("Annotation Object Scale");
      scaleLayout->addWidget(scaleText, 1);
      scaleLayout->addWidget(scaleButton);
      const bool scalesEditable = *annotativeFlag && !st.drawing.annotationScales.empty() && !ActiveDrawingReadOnly();
      scaleText->setEnabled(scalesEditable);
      scaleButton->setEnabled(scalesEditable);
      addRow(annotationRows, "Annotative scale", scaleField);
      connect(scaleButton, &QToolButton::clicked, this, [this, visibleScaleNames] {
        if (ActiveDrawingReadOnly()) return;
        std::vector<std::string> names = *visibleScaleNames;
        if (!EditAnnotationObjectScales(this, m_State.drawing.annotationScales, &names)) return;
        PushUndoSnapshot(m_State, "Annotative object scales");
        *visibleScaleNames = std::move(names);
        BumpCadGpuCache(m_State);
        m_PropertiesFingerprint = ~0ull;
        QTimer::singleShot(0, this, [this] { Refresh(); });
      });
    }
  }

  // --- Geometry ---------------------------------------------------------------------------------
  auto* geometryRows = section("Geometry", "propertiesGeometry");
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  const auto angle = CadAngleDisplaySettings(st);
  auto bearing = [&angle](double dx, double dy) {  // clockwise from north, [0, 360)
    double degrees = std::atan2(dx, dy) * (180.0 / 3.14159265358979323846);
    if (degrees < 0.0) degrees += 360.0;
    return QString::fromStdString(FormatBearing(degrees, angle));
  };
  std::vector<SelectedEntity> lines, circles, texts;
  for (const auto& e : effectiveSelection) {
    if (e.type == SelectedEntity::Type::LineSeg) lines.push_back(e);
    else if (e.type == SelectedEntity::Type::Circle) circles.push_back(e);
    else if (e.type == SelectedEntity::Type::Annotation) texts.push_back(e);
  }
  const bool pure = nOther == 0 && ((lines.size() == effectiveSelection.size()) || (circles.size() == effectiveSelection.size()) || (texts.size() == effectiveSelection.size()));
  const size_t lineCount = st.drawing.lineCount(), circleCount = st.drawing.circleCount();
  if (!sheetSelection.empty()) {
    const PaperEntityRef ref = sheetSelection.front();
    PaperLayout* sheet = ActivePaperGeometryTarget(m_State);
    const CadAnnotation* ann = sheet && sheetSelection.size() == 1 ? PaperEntityText(*sheet, ref) : nullptr;
    const bool editable = !ActiveDrawingReadOnly();
    if (ann && ref.type == PaperEntityRef::Type::Text) {
      using F = propedit::TextField;
      auto number = [&](const char* label, const char* name, F field, const QString& shown, char axis = 0) {
        addRow(geometryRows, label, numberField(name, shown, [this, ref, field](double value) {
          return propedit::SetSheetTextNumber(m_State, ref, field, value);
        }, editable), axis);
      };
      number("Sheet X (in)", "propSheetTextX", F::InsertionX, QString::asprintf("%.4f", ann->insX), 'X');
      number("Sheet Y (in)", "propSheetTextY", F::InsertionY, QString::asprintf("%.4f", ann->insY), 'Y');
      number("Text height (in)", "propSheetTextHeight", F::PlottedHeightInches,
             QString::asprintf("%.4f", ann->plottedHeightInches));
    }
    if (ann) {
      auto* content = new ContentEdit(body);
      content->setObjectName("propSheetTextContent");
      content->setPlainText(Text(ann->text));
      content->setFixedHeight(84);
      content->setEnabled(editable);
      const QString original = Text(ann->text);
      content->committed = [this, content, ref, original, finish] {
        const QString typed = content->toPlainText();
        if (typed == original) return;
        finish(propedit::SetSheetTextContent(m_State, ref, typed.toUtf8().toStdString()));
      };
      addRow(geometryRows, "Content", content);
    }
  } else if (none && st.selectedSurveyPointIndices.empty()) {
    for (const char* label : {"Start X", "Start Y", "End X", "End Y"}) {
      auto* dash = new QLabel(QString::fromUtf8("\xE2\x80\x94"), body);
      dash->setEnabled(false);
      addRow(geometryRows, label, dash);
    }
  } else if (nAlignment > 0 && nAlignment == total) {  // REQ-487: an alignment's geometry is edited with grips and its table
    auto* note = new QLabel("Alignment geometry: see the Alignment section below, drag its grips, or open the Alignment Layout table (EDITALIGNMENT).", body);
    note->setObjectName("propertiesAlignmentGeometryNote");
    note->setWordWrap(true);
    geometryRows->addWidget(note);
  } else if (!pure) {
    // Keep the shared geometry editor reserved for homogeneous line/circle/text selections;
    // object-specific, read-only geometry is reported below for every other entity kind.
    if (st.selection.size() > 1) {
      auto* mixed = new QLabel("Mixed object types — geometry is read-only here. Edit General above, or select only lines, circles, or text.", body);
      mixed->setObjectName("propertiesMixedNote");
      mixed->setWordWrap(true);
      geometryRows->addWidget(mixed);
      if (lines.size()) readOnly(geometryRows, "Lines", QString::number(lines.size()), "propMixedLines");
      if (circles.size()) readOnly(geometryRows, "Circles", QString::number(circles.size()), "propMixedCircles");
      if (texts.size()) readOnly(geometryRows, "Annotations", QString::number(texts.size()), "propMixedAnnotations");
      if (nOther) readOnly(geometryRows, "Other objects", QString::number(nOther), "propMixedOther");
    }
  } else if (lines.size() == 1 && static_cast<size_t>(lines[0].index) < lineCount) {
    const int i = lines[0].index;
    const CadLineRecord v = st.drawing.line(static_cast<size_t>(i));
    using F = propedit::LineField;
    struct Item { const char* label; const char* name; F field; double shown; char axis; };
    const Item items[] = {
        {"Start X", "propLineStartX", F::StartX, v.x0 + ox, 'X'}, {"Start Y", "propLineStartY", F::StartY, v.y0 + oy, 'Y'},
        {"Start Z", "propLineStartZ", F::StartZ, v.z0, 'Z'},     {"End X", "propLineEndX", F::EndX, v.x1 + ox, 'X'},
        {"End Y", "propLineEndY", F::EndY, v.y1 + oy, 'Y'},       {"End Z", "propLineEndZ", F::EndZ, v.z1, 'Z'}};
    for (const auto& item : items) {
      addRow(geometryRows, item.label, numberField(item.name, fmt(item.shown), [this, i, f = item.field](double value) {
        return propedit::SetLineField(m_State, i, f, value);
      }), item.axis);
    }
    const QString linUnit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(st.drawing.drawingInsUnits));
    const auto withUnit = [&](double val) {
      const QString s = QLocale().toString(DisplayRounded(val, st.displayLinearPrecision), 'f', std::clamp(st.displayLinearPrecision, 0, 8));
      return linUnit.isEmpty() ? s : s + QStringLiteral(" ") + linUnit;
    };
    const double dx = v.x1 - v.x0, dy = v.y1 - v.y0, dz = v.z1 - v.z0;
    const double horizontal = std::hypot(dx, dy);
    auto* derived = section("Derived", "propertiesDerived");
    readOnly(derived, "Length", withUnit(horizontal), "propDerivedLength");
    if (dz != 0.0) {
      readOnly(derived, "Length (slope)", withUnit(std::sqrt(dx * dx + dy * dy + dz * dz)), "propDerivedSlope");
      readOnly(derived, "Rise", withUnit(dz), "propDerivedRise");
      if (horizontal > 1e-6) readOnly(derived, "Grade", QString::fromStdString(FormatLinear(dz / horizontal * 100.0, 2)) + "%", "propDerivedGrade");
    }
    readOnly(derived, "Rotation rel. north", bearing(dx, dy), "propDerivedBearing");
  } else if (circles.size() == 1 && static_cast<size_t>(circles[0].index) < circleCount) {
    const int i = circles[0].index;
    const CadCircleRecord v = st.drawing.circle(static_cast<size_t>(i));
    using F = propedit::CircleField;
    struct Item { const char* label; const char* name; F field; double shown; char axis; };
    const Item items[] = {
        {"Center X", "propCircleCenterX", F::CenterX, v.cx + ox, 'X'}, {"Center Y", "propCircleCenterY", F::CenterY, v.cy + oy, 'Y'},
        {"Center Z", "propCircleCenterZ", F::CenterZ, v.cz, 'Z'},     {"Radius", "propCircleRadius", F::Radius, v.r, 0}};
    for (const auto& item : items) {
      addRow(geometryRows, item.label, numberField(item.name, fmt(item.shown), [this, i, f = item.field](double value) {
        return propedit::SetCircleField(m_State, i, f, value);
      }), item.axis);
    }
    constexpr double kPi = 3.14159265358979323846;
    const QString linUnit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(st.drawing.drawingInsUnits));
    const QString areaUnit = linUnit == QStringLiteral("ft") ? QStringLiteral("sq ft")
        : linUnit == QStringLiteral("in") ? QStringLiteral("sq in")
        : linUnit.isEmpty() ? QString() : linUnit + QString::fromUtf8("\xC2\xB2");
    const auto withUnit = [&](double val, const QString& u) {
      const QString s = QLocale().toString(DisplayRounded(val, st.displayLinearPrecision), 'f', std::clamp(st.displayLinearPrecision, 0, 8));
      return u.isEmpty() ? s : s + QStringLiteral(" ") + u;
    };
    auto* derived = section("Derived", "propertiesDerived");
    readOnly(derived, "Diameter", withUnit(2 * v.r, linUnit), "propDerivedDiameter");
    readOnly(derived, "Circumference", withUnit(2 * kPi * v.r, linUnit), "propDerivedCircumference");
    readOnly(derived, "Area", withUnit(kPi * v.r * v.r, areaUnit), "propDerivedArea");
  } else if (texts.size() == 1 && static_cast<size_t>(texts[0].index) < st.drawing.cadAnnotations.size()) {
    const int i = texts[0].index;
    const CadAnnotation& ann = st.drawing.cadAnnotations[static_cast<size_t>(i)];
    using F = propedit::TextField;
    const char* kind = ann.kind == CadAnnotation::Kind::Text ? "TEXT" : ann.kind == CadAnnotation::Kind::Mtext ? "MTEXT"
        : ann.kind == CadAnnotation::Kind::DimAligned ? "DIMALIGNED" : ann.kind == CadAnnotation::Kind::DimLinear ? "DIMLINEAR"
        : ann.kind == CadAnnotation::Kind::DimAngular ? "DIMANGULAR" : "TABLE";
    readOnly(geometryRows, "Kind", kind, "propTextKind");
    auto number = [&](const char* label, const char* name, F field, const QString& shown, char axis = 0) {
      addRow(geometryRows, label, numberField(name, shown, [this, i, field](double value) {
        return propedit::SetTextNumber(m_State, i, field, value);
      }), axis);
    };
    const bool dimension = ann.kind == CadAnnotation::Kind::DimAligned || ann.kind == CadAnnotation::Kind::DimLinear ||
                           ann.kind == CadAnnotation::Kind::DimAngular;
    const propedit::DimDerivedSizes dimSizes =
        dimension ? propedit::ReadDimensionSizes(m_State, ann) : propedit::DimDerivedSizes{};
    if (CadAnnotationTilted(ann)) {
      // A tilted TEXT or MTEXT (issue #1700) keeps its own plane's coordinates: show where its
      // insertion stands. Move it with MOVE; the fields edit text in plan.
      const ray3d::Vec3 at = CadAnnotationPlaneToLocal(ann, ann.insX, ann.insY);
      readOnly(geometryRows, "Insertion X", fmt(at.x + ox), "propTextInsertionX");
      readOnly(geometryRows, "Insertion Y", fmt(at.y + oy), "propTextInsertionY");
      readOnly(geometryRows, "Insertion Z", fmt(at.z), "propTextInsertionZ");
      readOnly(geometryRows, "Plane normal",
               QString::asprintf("%.4f, %.4f, %.4f", static_cast<double>(ann.nx), static_cast<double>(ann.ny),
                                 static_cast<double>(ann.nz)),
               "propTextNormal");
    } else {
      number("Insertion X", "propTextInsertionX", F::InsertionX, fmt((dimension ? dimSizes.labelX : ann.insX) + ox), 'X');
      number("Insertion Y", "propTextInsertionY", F::InsertionY, fmt((dimension ? dimSizes.labelY : ann.insY) + oy), 'Y');
      number("Insertion Z", "propTextInsertionZ", F::InsertionZ, fmt(ann.insZ), 'Z');
    }
    if (dimension) {
      // Issue #1676: one-off sizes in model units, the same at every annotation scale. Blank = style.
      auto overrideField = [&](const char* label, const char* name, F field, double value) {
        auto* edit = numberField(name, value > 0.0 ? fmt(value) : QString(), [this, i, field](double typed) {
          return propedit::SetTextNumber(m_State, i, field, typed);
        }, true, true);
        edit->setPlaceholderText("By style");
        edit->setToolTip(
            "Model units. Stays this size at every annotation scale. Clear the field to follow the dimension style.");
        addRow(geometryRows, label, edit);
      };
      overrideField("Text height", "propDimTextHeight", F::DimTextHeightModel, ann.dimTextHeightModel);
      overrideField("Arrow size", "propDimArrowSize", F::DimArrowSizeModel, ann.dimArrowSizeModel);
    } else {
      number("Plotted height (in)", "propTextHeight", F::PlottedHeightInches, QString::asprintf("%.4f", static_cast<double>(ann.plottedHeightInches)));
    }
    if (CadAnnotationTilted(ann))  // an angle in its own plane, not a bearing (issue #1700)
      readOnly(geometryRows, "Rotation in its plane",
               QString::asprintf("%.2f", static_cast<double>(ann.rotationRad) * 180.0 / 3.14159265358979323846),
               "propTextRotation");
    else if (ann.kind == CadAnnotation::Kind::Text || ann.kind == CadAnnotation::Kind::Mtext)
      number("Rotation (CW from N)", "propTextRotation", F::RotationBearingDeg,
             QString::asprintf("%.2f", static_cast<double>(BearingCwNorthDegFromMathAngleRad(ann.rotationRad))));
    if (ann.kind == CadAnnotation::Kind::Mtext) {
      number("Box width", "propTextFrameWidth", F::FrameWidth, fmt(CadMtextFrameWidth(ann)));
    }
    if (ann.kind != CadAnnotation::Kind::Table) {
      auto* content = new ContentEdit(body);
      content->setObjectName("propTextContent");
      content->setPlainText(Text(ann.text));
      content->setFixedHeight(84);
      const QString original = Text(ann.text);
      content->committed = [this, content, i, original, finish] {
        const QString typed = content->toPlainText();
        if (typed == original) return;
        finish(propedit::SetTextContent(m_State, i, typed.toUtf8().toStdString()));
      };
      addRow(geometryRows, "Content", content);
    }
    auto* derived = section("Derived", "propertiesDerived");
    if (dimension) {
      // What is drawn right now: the dimension's own scale (issue #1676), overrides included.
      readOnly(derived, "Model text height", fmt(dimSizes.textHeightModel) + " model units", "propDerivedTextHeight");
      readOnly(derived, "Model arrow size", fmt(dimSizes.arrowSizeModel) + " model units", "propDerivedArrowSize");
    } else {
      readOnly(derived, "Model text height", fmt(CadAnnotationHeightWorld(ann, m_State.drawing.modelUnitsPerPlottedInch)) + " model units", "propDerivedTextHeight");
    }
    if (ann.kind == CadAnnotation::Kind::Mtext) {
      readOnly(derived, "Box width", fmt(std::fabs(ann.boxMaxX - ann.boxMinX)), "propDerivedBoxWidth");
      readOnly(derived, "Box height", fmt(std::fabs(ann.boxMaxY - ann.boxMinY)), "propDerivedBoxHeight");
    }
  } else if (!lines.empty() && lines.size() == effectiveSelection.size()) {
    QStringList start, end, length, bear;
    for (const auto& e : lines) {
      if (static_cast<size_t>(e.index) >= lineCount) continue;
      const CadLineRecord v = st.drawing.line(static_cast<size_t>(e.index));
      start.append(fmt(v.x0 + ox) + ", " + fmt(v.y0 + oy)); end.append(fmt(v.x1 + ox) + ", " + fmt(v.y1 + oy));
      length.append(fmt(std::hypot(v.x1 - v.x0, v.y1 - v.y0))); bear.append(bearing(v.x1 - v.x0, v.y1 - v.y0));
    }
    readOnly(geometryRows, "Start point", Merge(start), "propMultiStart");
    readOnly(geometryRows, "End point", Merge(end), "propMultiEnd");
    readOnly(geometryRows, "Length", Merge(length), "propMultiLength");
    readOnly(geometryRows, "Rotation rel. north", Merge(bear), "propMultiBearing");
  } else if (!circles.empty() && circles.size() == effectiveSelection.size()) {
    QStringList center, radius, diameter, circumference, area;
    constexpr double kPi = 3.14159265358979323846;
    for (const auto& e : circles) {
      if (static_cast<size_t>(e.index) >= circleCount) continue;
      const CadCircleRecord v = st.drawing.circle(static_cast<size_t>(e.index));
      center.append(fmt(v.cx + ox) + ", " + fmt(v.cy + oy)); radius.append(fmt(v.r)); diameter.append(fmt(2 * v.r));
      circumference.append(fmt(2 * kPi * v.r)); area.append(fmt(kPi * v.r * v.r));
    }
    readOnly(geometryRows, "Center", Merge(center), "propMultiCenter");
    readOnly(geometryRows, "Radius", Merge(radius), "propMultiRadius");
    readOnly(geometryRows, "Diameter", Merge(diameter), "propMultiDiameter");
    readOnly(geometryRows, "Circumference", Merge(circumference), "propMultiCircumference");
    readOnly(geometryRows, "Area", Merge(area), "propMultiArea");
  } else if (!texts.empty()) {
    QStringList x, y, height, rotation;
    for (const auto& e : texts) {
      if (static_cast<size_t>(e.index) >= st.drawing.cadAnnotations.size()) continue;
      const CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(e.index)];
      x.append(fmt(a.insX + ox)); y.append(fmt(a.insY + oy));
      height.append(QString::asprintf("%.4f", static_cast<double>(a.plottedHeightInches)));
      rotation.append(QString::fromStdString(FormatBearing(BearingCwNorthDegFromMathAngleRad(a.rotationRad), angle)));
    }
    readOnly(geometryRows, "Insertion X", Merge(x), "propMultiInsertionX");
    readOnly(geometryRows, "Insertion Y", Merge(y), "propMultiInsertionY");
    readOnly(geometryRows, "Plotted height (in)", Merge(height), "propMultiTextHeight");
    readOnly(geometryRows, "Rotation rel. north", Merge(rotation), "propMultiRotation");
    auto* hint = new QLabel("Select a single TEXT or MTEXT to edit content and box here.", body);
    hint->setWordWrap(true);
    geometryRows->addWidget(hint);
  }
  if (!effectiveSelection.empty() && std::all_of(effectiveSelection.begin(), effectiveSelection.end(), [](const auto& e) {
        return e.type == SelectedEntity::Type::PipeRun;
      })) {
    std::vector<int> runs;
    for (const auto& e : effectiveSelection) runs.push_back(e.index);
    auto* pipeRows = section("Pipe", "propertiesPipe");
    AddPipeRunProperties(runs, body, [&](const QString& label, QWidget* field) { addRow(pipeRows, label, field); });
  }
  if (nOther > 0) {
    auto* details = section("Object details", "propertiesObjectDetails");
    QMap<QString, int> counts;
    for (const auto& e : effectiveSelection) if (e.type != SelectedEntity::Type::LineSeg &&
        e.type != SelectedEntity::Type::Circle && e.type != SelectedEntity::Type::Annotation)
      ++counts[QString::fromLatin1(typeName(e.type))];
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
      readOnly(details, it.key(), QString("%1 selected").arg(it.value()), "propObjectKind");
    if (effectiveSelection.size() == 1) {
      const auto& e = effectiveSelection.front();
      const int i = e.index;
      readOnly(details, "Object index", QString::number(i + 1), "propObjectIndex");
      const auto valid = [i](size_t n) { return i >= 0 && static_cast<size_t>(i) < n; };
      if (e.type == SelectedEntity::Type::Polyline && valid(st.drawing.userPolylineOffsets.size() - (st.drawing.userPolylineOffsets.empty() ? 0u : 1u))) {
        const int first = st.drawing.userPolylineOffsets[static_cast<size_t>(i)], last = st.drawing.userPolylineOffsets[static_cast<size_t>(i + 1)];
        readOnly(details, "Vertices", QString::number(std::max(0, last - first)), "propPolylineVertices");
        const bool closed = valid(st.drawing.userPolylineClosed.size()) && st.drawing.userPolylineClosed[static_cast<size_t>(i)];
        readOnly(details, "Closed", closed ? "Yes" : "No", "propPolylineClosed");
        if (last > first && static_cast<size_t>(last) <= st.drawing.vertexCount()) {
          double lo = st.drawing.vertex(first).z, hi = lo;
          for (int v = first; v < last; ++v) { const double z = st.drawing.vertex(v).z; lo = std::min(lo, z); hi = std::max(hi, z); }
          readOnly(details, "Elevation range", fmt(lo) + " to " + fmt(hi), "propPolylineElevation");
          const int vertexCount = last - first;
          const int segmentCount = std::max(0, vertexCount - 1) + (closed && vertexCount > 1 ? 1 : 0);
          double planLength = 0.0, spatialLength = 0.0;
          for (int seg = 0; seg < segmentCount; ++seg) {
            const int va = first + seg;
            const int vb = seg == vertexCount - 1 ? first : va + 1;
            const size_t a = static_cast<size_t>(va), b = static_cast<size_t>(vb);
            const double x0 = st.drawing.vertex(a).x, y0 = st.drawing.vertex(a).y, z0 = st.drawing.vertex(a).z;
            const double x1 = st.drawing.vertex(b).x, y1 = st.drawing.vertex(b).y, z1 = st.drawing.vertex(b).z;
            const double bulge = static_cast<size_t>(va) < st.drawing.userPolylineVertsBulge.size()
                ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(va)] : 0.0;
            const double segmentPlan = BulgeSegmentLength(x0, y0, x1, y1, bulge);
            planLength += segmentPlan;
            spatialLength += std::hypot(segmentPlan, z1 - z0);
          }
          readOnly(details, "Plan length", fmt(planLength), "propPolylinePlanLength");
          readOnly(details, "Spatial length", fmt(spatialLength), "propPolylineSpatialLength");
          if (closed) {
            const auto& bulge = st.drawing.userPolylineVertsBulge;
            const size_t from = static_cast<size_t>(first);
            const double area = SignedPlanArea(&st.drawing.userPolylineVerts[from * 3], static_cast<size_t>(vertexCount),
                                               from < bulge.size() ? &bulge[from] : nullptr,
                                               from < bulge.size() ? bulge.size() - from : 0);
            readOnly(details, "Area", fmt(std::fabs(area)), "propPolylineArea");
          }
        }
      } else if (e.type == SelectedEntity::Type::FeatureLine && valid(st.drawing.featureLineInfo.size())) {
        const auto& fl = st.drawing.featureLineInfo[static_cast<size_t>(i)];
        readOnly(details, "Name", Text(fl.name), "propFeatureLineName");
        readOnly(details, "Description", Text(fl.description), "propFeatureLineDescription");
        if (!fl.relativeSurfaceName.empty())
          readOnly(details, "Source relative surface", Text(fl.relativeSurfaceName), "propFeatureLineRelativeSurface");
        if (valid(st.drawing.featureLineOffsets.size() - (st.drawing.featureLineOffsets.empty() ? 0u : 1u))) {
          const int first = st.drawing.featureLineOffsets[static_cast<size_t>(i)], last = st.drawing.featureLineOffsets[static_cast<size_t>(i + 1)];
          const int vertexCount = std::max(0, last - first);
          const bool closed = valid(st.drawing.featureLineClosed.size()) && st.drawing.featureLineClosed[static_cast<size_t>(i)];
          readOnly(details, "Vertices", QString::number(vertexCount), "propFeatureLineVertices");
          readOnly(details, "Closed", closed ? "Yes" : "No", "propFeatureLineClosed");
          if (vertexCount > 0 && static_cast<size_t>(last) <= st.drawing.featureLineVerts.size() / 3) {
            double lo = st.drawing.featureLineVerts[static_cast<size_t>(first) * 3 + 2], hi = lo;
            double planLength = 0.0, spatialLength = 0.0;
            const int segmentCount = std::max(0, vertexCount - 1) + (closed && vertexCount > 1 ? 1 : 0);
            for (int seg = 0; seg < segmentCount; ++seg) {
              const int va = first + seg, vb = seg == vertexCount - 1 ? first : va + 1;
              const size_t a = static_cast<size_t>(va) * 3, b = static_cast<size_t>(vb) * 3;
              const double dz = st.drawing.featureLineVerts[b + 2] - st.drawing.featureLineVerts[a + 2];
              const double horizontal = BulgeSegmentLength(
                  st.drawing.featureLineVerts[a], st.drawing.featureLineVerts[a + 1],
                  st.drawing.featureLineVerts[b], st.drawing.featureLineVerts[b + 1], fl.bulgeAt(seg));
              planLength += horizontal;
              spatialLength += std::hypot(horizontal, dz);
            }
            for (int v = first; v < last; ++v) {
              const double z = st.drawing.featureLineVerts[static_cast<size_t>(v) * 3 + 2];
              lo = std::min(lo, z); hi = std::max(hi, z);
            }
            readOnly(details, "Elevation range", fmt(lo) + " to " + fmt(hi), "propFeatureLineElevation");
            readOnly(details, "Plan length", fmt(planLength), "propFeatureLinePlanLength");
            readOnly(details, "Spatial length", fmt(spatialLength), "propFeatureLineSpatialLength");
          }
        }
      } else if (e.type == SelectedEntity::Type::Arc && valid(st.drawing.userArcs.size())) {
        const auto& a = st.drawing.userArcs[static_cast<size_t>(i)];
        readOnly(details, "Center", fmt(a.cx + ox) + ", " + fmt(a.cy + oy) + ", " + fmt(a.z), "propArcCenter");
        readOnly(details, "Radius", fmt(a.r), "propArcRadius");
        readOnly(details, "Sweep", fmt(std::fabs(a.sweepRad) * 180.0 / 3.14159265358979323846) + "°", "propArcSweep");
        readOnly(details, "Length", fmt(a.r * std::fabs(static_cast<double>(a.sweepRad))), "propArcLength");
      } else if (e.type == SelectedEntity::Type::Ellipse && valid(st.drawing.userEllipses.size())) {
        const auto& a = st.drawing.userEllipses[static_cast<size_t>(i)];
        readOnly(details, "Center", fmt(a.cx + ox) + ", " + fmt(a.cy + oy) + ", " + fmt(a.z), "propEllipseCenter");
        const double major = std::hypot(a.majVx, a.majVy), minor = major * a.ratio;
        readOnly(details, "Major radius", fmt(major), "propEllipseMajor");
        readOnly(details, "Minor radius", fmt(minor), "propEllipseMinor");
        readOnly(details, "Axis ratio", fmt(a.ratio), "propEllipseRatio");
        constexpr double kPi = 3.14159265358979323846;
        readOnly(details, "Major-axis rotation", fmt(std::atan2(a.majVy, a.majVx) * 180.0 / kPi) + "°", "propEllipseRotation");
        readOnly(details, "Sweep", fmt(std::fabs(static_cast<double>(a.sweepRad)) * 180.0 / kPi) + "°", "propEllipseSweep");
        readOnly(details, "Length", fmt(propedit::PlanLength(st.drawing, e).value_or(0.0)), "propEllipseLength");
        const double area = EllipseIsFullTurn(a) ? kPi * major * minor
            : 0.5 * major * minor * (std::fabs(static_cast<double>(a.sweepRad)) - std::sin(std::fabs(static_cast<double>(a.sweepRad))));
        readOnly(details, EllipseIsFullTurn(a) ? "Area" : "Arc segment area", fmt(area), "propEllipseArea");
      } else if (e.type == SelectedEntity::Type::PipeRun && valid(st.drawing.cadPipeRuns.size())) {
        const auto& p = st.drawing.cadPipeRuns[static_cast<size_t>(i)];
        readOnly(details, "Name", Text(p.name), "propPipeRunName");
        readOnly(details, "Route vertices", QString::number(p.vertsXyz.size() / 3), "propPipeRunVertices");
        double routeLength = 0.0;
        for (size_t v = 3; v + 2 < p.vertsXyz.size(); v += 3)
          routeLength += std::hypot(std::hypot(p.vertsXyz[v] - p.vertsXyz[v - 3], p.vertsXyz[v + 1] - p.vertsXyz[v - 2]),
                                    p.vertsXyz[v + 2] - p.vertsXyz[v - 1]);
        readOnly(details, "Route length", fmt(routeLength), "propPipeRunLength");
      } else if (e.type == SelectedEntity::Type::Point && valid(st.drawing.cadPoints.size())) {
        const auto& p = st.drawing.cadPoints[static_cast<size_t>(i)];
        readOnly(details, "Position", fmt(p.x + ox) + ", " + fmt(p.y + oy) + ", " + fmt(p.z), "propCadPointPosition");
      } else if (e.type == SelectedEntity::Type::Solid && valid(st.drawing.cadSolids.size()) && st.drawing.cadSolids[static_cast<size_t>(i)]) {
        const auto& solid = *st.drawing.cadSolids[static_cast<size_t>(i)];
        readOnly(details, "Vertices", QString::number(solid.vertices.size()), "propSolidVertices");
        readOnly(details, "Edges", QString::number(solid.edges.size()), "propSolidEdges");
        readOnly(details, "Faces", QString::number(solid.faces.size()), "propSolidFaces");
        // The kernel's bounds, not a walk over the vertices: a cylinder's only vertices sit on its
        // seam, so vertices alone collapse a round solid to a zero-width range (#1793).
        const brep::Bounds bb = brep::ComputeBounds(solid);
        if (bb.valid) {
          const double lo[3]{bb.mn.x, bb.mn.y, bb.mn.z};
          const double hi[3]{bb.mx.x, bb.mx.y, bb.mx.z};
          readOnly(details, "Bounds X", fmt(lo[0] + ox) + " to " + fmt(hi[0] + ox), "propSolidBoundsX");
          readOnly(details, "Bounds Y", fmt(lo[1] + oy) + " to " + fmt(hi[1] + oy), "propSolidBoundsY");
          readOnly(details, "Bounds Z", fmt(lo[2]) + " to " + fmt(hi[2]), "propSolidBoundsZ");
        }
      } else if (e.type == SelectedEntity::Type::Mesh && valid(st.drawing.cadMeshes.size()) && st.drawing.cadMeshes[static_cast<size_t>(i)]) {
        const auto& mesh = *st.drawing.cadMeshes[static_cast<size_t>(i)];
        readOnly(details, "Source", Text(mesh.sourceName), "propMeshSource");
        readOnly(details, "Vertices", QString::number(mesh.vertexCount()), "propMeshVertices");
        readOnly(details, "Triangles", QString::number(mesh.triangleCount()), "propMeshTriangles");
        if (mesh.vertsXyz.size() >= 3) {
          float lo[3]{mesh.vertsXyz[0], mesh.vertsXyz[1], mesh.vertsXyz[2]}, hi[3]{lo[0], lo[1], lo[2]};
          for (size_t v = 3; v + 2 < mesh.vertsXyz.size(); v += 3)
            for (int axis = 0; axis < 3; ++axis) { lo[axis] = std::min(lo[axis], mesh.vertsXyz[v + static_cast<size_t>(axis)]); hi[axis] = std::max(hi[axis], mesh.vertsXyz[v + static_cast<size_t>(axis)]); }
          readOnly(details, "Bounds X", fmt(lo[0] + ox) + " to " + fmt(hi[0] + ox), "propMeshBoundsX");
          readOnly(details, "Bounds Y", fmt(lo[1] + oy) + " to " + fmt(hi[1] + oy), "propMeshBoundsY");
          readOnly(details, "Bounds Z", fmt(lo[2]) + " to " + fmt(hi[2]), "propMeshBoundsZ");
        }
      } else if (e.type == SelectedEntity::Type::BlockRef && valid(st.drawing.cadBlockRefs.size())) {
        const auto& block = st.drawing.cadBlockRefs[static_cast<size_t>(i)];
        readOnly(details, "Definition", Text(block.defName), "propBlockDefinition");
        readOnly(details, "Insertion", fmt(block.xf.x + ox) + ", " + fmt(block.xf.y + oy) + ", " + fmt(block.xf.z), "propBlockInsertion");
        readOnly(details, "Scale X / Y / Z", fmt(block.xf.sx) + " / " + fmt(block.xf.sy) + " / " + fmt(block.xf.sz), "propBlockScale");
        readOnly(details, "Rotation Z", fmt(block.xf.rotZ * 180.0 / 3.14159265358979323846) + "°", "propBlockRotation");
        readOnly(details, "Attributes", QString::number(block.attributes.size()), "propBlockAttributes");
      } else if (e.type == SelectedEntity::Type::Table && valid(st.drawing.cadTables.size())) {
        const auto& table = st.drawing.cadTables[static_cast<size_t>(i)];
        readOnly(details, "Rows × columns", QString("%1 × %2").arg(CadTableRowCount(table)).arg(table.cols), "propTableSize");
        // Where it stands: a tilted table keeps plane coordinates (issue #1700).
        const ray3d::Vec3 tableAt = CadTablePlaneToLocal(table, table.insX, table.insY);
        readOnly(details, "Insertion", fmt(tableAt.x + ox) + ", " + fmt(tableAt.y + oy) + ", " + fmt(tableAt.z), "propTableInsertion");
        readOnly(details, "Width × height", fmt(table.width) + " × " + fmt(table.height), "propTableDimensions");
        readOnly(details, "Style", table.styleName.empty() ? QString("Standard") : Text(table.styleName), "propTableStyle");
      } else if (e.type == SelectedEntity::Type::FilledRegion && valid(st.drawing.cadFilledRegions.size())) {
        const auto& region = st.drawing.cadFilledRegions[static_cast<size_t>(i)];
        readOnly(details, "Boundary loops", QString::number(region.loopStart.size()), "propRegionLoops");
        readOnly(details, "Boundary vertices", QString::number(region.vertsXyz.size() / 3), "propRegionVertices");
        readOnly(details, "Pattern", region.isSolid() ? QString("SOLID") : Text(region.patternName), "propRegionPattern");
      } else if (e.type == SelectedEntity::Type::Multileader && valid(st.drawing.cadMultileaders.size())) {
        const auto& leader = st.drawing.cadMultileaders[static_cast<size_t>(i)];
        readOnly(details, "Branches", QString::number(CadMultileaderBranchCount(leader)), "propMleaderBranches");
        readOnly(details, "Path vertices", QString::number(leader.pathXyz.size() / 3), "propMleaderVertices");
        readOnly(details, "Text", Text(leader.label.text), "propMleaderText");
        readOnly(details, "Style", Text(leader.styleName), "propMleaderStyle");
      } else if (e.type == SelectedEntity::Type::PdfUnderlay && valid(st.drawing.pdfAttachments.size())) {
        const auto& pdf = st.drawing.pdfAttachments[static_cast<size_t>(i)];
        readOnly(details, "File", Text(pdf.filePath), "propPdfFile");
        readOnly(details, "Page", QString::number(pdf.pageIndex + 1), "propPdfPage");
        readOnly(details, "Insertion", fmt(pdf.insertX + ox) + ", " + fmt(pdf.insertY + oy), "propPdfInsertion");
        // AutoCAD shows a mirrored underlay as a negative X scale (issue #1700).
        readOnly(details, "Scale", pdf.mirrored ? fmt(-pdf.scale * 72.0) + " (X), " + fmt(pdf.scale * 72.0) + " (Y)" : fmt(pdf.scale * 72.0),
                 "propPdfScale");
        readOnly(details, "Rotation", fmt(pdf.rotationDeg) + "°", "propPdfRotation");
        readOnly(details, "Page size", fmt(pdf.pageWidthPts * pdf.scale) + " × " + fmt(pdf.pageHeightPts * pdf.scale), "propPdfDimensions");
      } else if (e.type == SelectedEntity::Type::PointCloud && valid(st.drawing.cadPointClouds.size()) && st.drawing.cadPointClouds[static_cast<size_t>(i)]) {
        const auto& cloud = *st.drawing.cadPointClouds[static_cast<size_t>(i)];
        readOnly(details, "Source", Text(cloud.sourcePath), "propCloudSource");
        readOnly(details, "Points", QString::number(cloud.totalPointCount), "propCloudPoints");
        if (cloud.view) readOnly(details, "Points shown", "about " + QString::number(PointCloudShownCount(cloud)), "propCloudPointsShown");
        readOnly(details, "Preview points", QString::number(cloud.pointCount()), "propCloudPreviewPoints");
      } else if (e.type == SelectedEntity::Type::PositionMarker && valid(st.drawing.cadPositionMarkers.size())) {
        const auto& marker = st.drawing.cadPositionMarkers[static_cast<size_t>(i)];
        readOnly(details, "Position", fmt(marker.x + ox) + ", " + fmt(marker.y + oy) + ", " + fmt(marker.z), "propPositionMarkerPosition");
        // Degrees, not drawing units: two decimals of a degree would be off by thousands of feet.
        readOnly(details, "Latitude / longitude", QString::number(marker.latitudeDeg, 'f', 9) + ", " + QString::number(marker.longitudeDeg, 'f', 9),
                 "propPositionMarkerLatLong");
        readOnly(details, "Label", Text(marker.label.text), "propPositionMarkerLabel");
      }
    }
  }
  // Dedicated Field-to-Finish section for any managed F2F polyline(s) or symbol(s) in the selection.
  {
    std::vector<std::string> f2fKeys;
    for (const auto& e : effectiveSelection) {
      if (e.index < 0) continue;
      if (e.type == SelectedEntity::Type::Polyline &&
          static_cast<size_t>(e.index) < st.drawing.userPolylineAttrs.size()) {
        const std::string& k = st.drawing.userPolylineAttrs[static_cast<size_t>(e.index)].fieldToFinishKey;
        if (!k.empty()) f2fKeys.push_back(k);
      } else if (e.type == SelectedEntity::Type::BlockRef &&
                 static_cast<size_t>(e.index) < st.drawing.cadBlockRefAttrs.size()) {
        const std::string& k = st.drawing.cadBlockRefAttrs[static_cast<size_t>(e.index)].fieldToFinishKey;
        if (!k.empty()) f2fKeys.push_back(k);
      } else if (e.type == SelectedEntity::Type::Annotation &&
                 static_cast<size_t>(e.index) < st.drawing.cadAnnotationAttrs.size()) {
        const std::string& k = st.drawing.cadAnnotationAttrs[static_cast<size_t>(e.index)].fieldToFinishKey;
        if (!k.empty()) f2fKeys.push_back(k);
      }
    }
    if (!f2fKeys.empty()) {
      namespace f2f = GoSurvey::Survey::f2f;
      auto* f2fRows = section("Field-to-Finish", "propertiesFieldToFinish");

      auto* statusRow = new QWidget(body);
      auto* statusLay = new QHBoxLayout(statusRow);
      statusLay->setContentsMargins(0, 0, 0, 2);
      statusLay->setSpacing(6);
      auto* statusPill = new QLabel(
          f2fKeys.size() == 1 ? QStringLiteral("Live \u00B7 Locked")
                              : QString("Live \u00B7 %1 locked").arg(f2fKeys.size()),
          statusRow);
      statusPill->setProperty("f2fPill", "locked");
      statusLay->addWidget(statusPill);
      statusLay->addStretch(1);

      if (f2fKeys.size() == 1) {
        const f2f::ParsedFieldToFinishKey parsed = f2f::ParseFieldToFinishKey(f2fKeys.front());
        const f2f::FieldCodeEntry* entry = st.drawing.fieldToFinish.library.Find(parsed.code);
        auto* codeTag = new QLabel(Text(parsed.displayName.empty() ? f2fKeys.front() : parsed.displayName), statusRow);
        codeTag->setProperty("f2fCodeTag", true);
        codeTag->setToolTip("Internal key: " + Text(f2fKeys.front()));
        statusLay->addWidget(codeTag);
        f2fRows->addWidget(statusRow);

        QString featureText = Text(parsed.displayName.empty() ? f2fKeys.front() : parsed.displayName);
        if (entry && !entry->fullDescription.empty()) {
          featureText += QString::fromUtf8(" \u2014 ") + Text(entry->fullDescription);
        }
        auto* keyLabel = new QLabel(featureText, body);
        keyLabel->setObjectName("propFieldToFinishKey");
        keyLabel->setProperty("propertiesReadOnly", true);
        keyLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        keyLabel->setWordWrap(true);
        keyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        keyLabel->setToolTip("Managed Field-to-Finish key: " + Text(f2fKeys.front()));
        addRow(f2fRows, parsed.isSymbol ? "Symbol" : "Feature", keyLabel);

        QString ruleText;
        if (parsed.isCurveLabel) {
          ruleText = "Arc label";
        } else if (parsed.isUtilityPipe) {
          ruleText = "Utility pipe";
        } else if (parsed.isUtilityArrow) {
          ruleText = "Utility flow arrow";
        } else if (parsed.isUtilityLabel) {
          ruleText = "Utility pipe label";
        } else if (parsed.isUtilitySymbol) {
          ruleText = "Utility structure symbol";
        } else if (parsed.isTreeSymbol) {
          ruleText = "Tree symbol";
        } else if (parsed.isTreeCanopy) {
          ruleText = "Tree canopy circle";
        } else if (parsed.isTreeLabel) {
          ruleText = "Tree label";
        } else if (parsed.isSymbol) {
          ruleText = "Point symbol";
        } else if (entry) {
          ruleText = entry->breakline ? (entry->connect3d ? "3D breakline" : "2D breakline")
                                      : (entry->connect3d ? "3D linework" : "2D linework");
        } else {
          ruleText = "Linework";
        }
        readOnly(f2fRows, "Rule", ruleText, "propFieldToFinishRule");
        if (parsed.anchorPointId > 0) {
          readOnly(f2fRows, parsed.isSymbol ? "Source shot" : "Start shot",
                   QString("Pt %1").arg(parsed.anchorPointId), "propFieldToFinishShot");
        }
      } else {
        f2fRows->addWidget(statusRow);
        readOnly(f2fRows, "Managed items", QString::number(f2fKeys.size()), "propFieldToFinishKey");
      }

      auto* caption = new QLabel(
          "Driven by survey point codes. Edit point codes or detach to draft freely.", body);
      caption->setProperty("f2fCaption", true);
      caption->setWordWrap(true);
      f2fRows->addWidget(caption);

      auto* detachBtn = new QPushButton(
          f2fKeys.size() == 1 ? QStringLiteral("Detach from Field-to-Finish")
                              : QString("Detach %1 from Field-to-Finish").arg(f2fKeys.size()),
          body);
      detachBtn->setObjectName("propFieldToFinishDetach");
      detachBtn->setProperty("f2fAction", true);
      detachBtn->setCursor(Qt::PointingHandCursor);
      detachBtn->setToolTip("Convert managed Field-to-Finish geometry into ordinary editable CAD objects (F2FDETACH).");
      detachBtn->setEnabled(!ActiveDrawingReadOnly());
      connect(detachBtn, &QPushButton::clicked, detachBtn, [this, finish] {
        DetachSelectedFieldToFinishEntities(m_State, &m_Log);
        finish({});
      });
      f2fRows->addWidget(detachBtn);

      auto* linksRow = new QWidget(body);
      auto* linksLay = new QHBoxLayout(linksRow);
      linksLay->setContentsMargins(0, 0, 0, 0);
      linksLay->setSpacing(6);
      auto* libBtn = new QPushButton("Code Library\u2026", linksRow);
      libBtn->setObjectName("propFieldToFinishLibrary");
      libBtn->setCursor(Qt::PointingHandCursor);
      libBtn->setMinimumWidth(0);
      connect(libBtn, &QPushButton::clicked, libBtn, [this] { Submit("F2FLIBRARY"); });
      auto* reviewBtn = new QPushButton("Field Review", linksRow);
      reviewBtn->setObjectName("propFieldToFinishReview");
      reviewBtn->setCursor(Qt::PointingHandCursor);
      reviewBtn->setMinimumWidth(0);
      connect(reviewBtn, &QPushButton::clicked, reviewBtn, [this] { Submit("FIELDREVIEW"); });
      linksLay->addWidget(libBtn, 1);
      linksLay->addWidget(reviewBtn, 1);
      f2fRows->addWidget(linksRow);
    }
  }
  if (st.sectionPlaneSelected) {
    auto* planeRows = section("Section plane", "propertiesSectionPlane");
    const auto& frame = st.viewportSectionClipFrameValid ? st.viewportSectionClipFrame : st.activeUcs;
    readOnly(planeRows, "Status", st.viewportSectionClip ? "Active" : "Off", "propSectionPlaneStatus");
    readOnly(planeRows, "Frame", st.viewportSectionClipFrameValid ? "Face-defined" : "Current UCS", "propSectionPlaneFrame");
    readOnly(planeRows, "Origin", fmt(frame.origin.x + ox) + ", " +
        fmt(frame.origin.y + oy) + ", " + fmt(frame.origin.z), "propSectionPlaneOrigin");
    readOnly(planeRows, "Normal", fmt(frame.zAxis.x) + ", " +
        fmt(frame.zAxis.y) + ", " + fmt(frame.zAxis.z), "propSectionPlaneNormal");
    readOnly(planeRows, "Offset", fmt(st.viewportSectionClipOffset), "propSectionPlaneOffset");
    readOnly(planeRows, "Flipped", st.viewportSectionClipFlip ? "Yes" : "No", "propSectionPlaneFlipped");
    if (st.viewportSectionClipExtent.valid) {
      readOnly(planeRows, "Extent", "Custom", "propSectionPlaneExtent");
      readOnly(planeRows, "Width × height", fmt(2.0 * st.viewportSectionClipExtent.halfU) + " × " +
          fmt(2.0 * st.viewportSectionClipExtent.halfV), "propSectionPlaneDimensions");
    } else {
      readOnly(planeRows, "Extent", "Model bounds", "propSectionPlaneExtent");
    }
  }
  if (st.selection.size() == 1 && st.selection.front().type == SelectedEntity::Type::FeatureLine) {
    const int index = st.selection.front().index;
    if (index >= 0 && static_cast<size_t>(index) < st.drawing.featureLineInfo.size() &&
        st.drawing.featureLineInfo[static_cast<size_t>(index)].grading) {
      const auto& grading = *st.drawing.featureLineInfo[static_cast<size_t>(index)].grading;
      auto* rows = section("Grading criteria", "propertiesGrading");
      const int baseline = FindEntityIndexById(st.drawing.featureLineAttrs, grading.baselineId);
      const QString baselineName = baseline >= 0 && static_cast<size_t>(baseline) < st.drawing.featureLineInfo.size()
          ? Text(st.drawing.featureLineInfo[static_cast<size_t>(baseline)].name) : QString("Missing baseline");
      readOnly(rows, "Baseline", baselineName, "propGradingBaseline");
      static const QStringList targets{"Surface", "Distance", "Absolute elevation", "Relative elevation"};
      readOnly(rows, "Target kind", targets.value(static_cast<int>(grading.target)), "propGradingTargetKind");
      QString targetValue = fmt(grading.targetValue);
      if (grading.target == CadGradingDefinition::Target::Surface) {
        const int si = FindSurfaceIndexById(st, grading.surfaceId);
        targetValue = si >= 0 ? Text(st.drawing.cadSurfaces[static_cast<size_t>(si)].name) : QString("Missing surface");
      }
      readOnly(rows, "Target", targetValue, "propGradingTarget");
      if (grading.target == CadGradingDefinition::Target::Distance)
        readOnly(rows, "Distance grade (%)", fmt(grading.distanceGradePercent), "propGradingDistanceGrade");
      readOnly(rows, "Cut slope (H:V)", fmt(grading.cutRun) + ":1", "propGradingCutSlope");
      readOnly(rows, "Fill slope (H:V)", fmt(grading.fillRun) + ":1", "propGradingFillSlope");
      if (static_cast<size_t>(index) < st.drawing.featureLineClosed.size() && !st.drawing.featureLineClosed[static_cast<size_t>(index)])
        readOnly(rows, "Open side", grading.sideLeft ? "Left" : "Right", "propGradingOpenSide");
    }
  }

  // A single TIN surface: read-only, as in 0.7.4 -- every figure is derived from the triangulation or the
  // definition, so an editable copy here would be a second source of truth the next rebuild overwrites.
  int surfaceCount = 0;
  size_t surfaceIndex = 0;
  for (const auto& e : st.selection)
    if (e.type == SelectedEntity::Type::Surface && ++surfaceCount == 1) surfaceIndex = static_cast<size_t>(e.index);
  if (surfaceCount == 1 && surfaceIndex < st.drawing.cadSurfaces.size()) {
    const CadSurface& surface = st.drawing.cadSurfaces[surfaceIndex];
    auto* rows = section("Surface", "propertiesSurface");
    readOnly(rows, "Name", Text(surface.name), "propSurfaceName");
    if (surface.gradingGroup) {
      QStringList members;
      for (const auto& member : surface.gradingMembers) {
        const int fi = FindEntityIndexById(st.drawing.featureLineAttrs, member.gradingId);
        const QString name = fi >= 0 && static_cast<size_t>(fi) < st.drawing.featureLineInfo.size()
            ? Text(st.drawing.featureLineInfo[static_cast<size_t>(fi)].name) : QString("Missing grading");
        members << name + (member.infill ? " (infill)" : "");
      }
      readOnly(rows, "Grading group", "Yes", "propSurfaceGradingGroup");
      readOnly(rows, "Members", members.join(", "), "propSurfaceGradingMembers");
    }
    readOnly(rows, "Points", QString::number(surface.vertexCount()), "propSurfacePoints");
    readOnly(rows, "Triangles", QString::number(surface.triangleCount()), "propSurfaceTriangles");
    if (surface.tin && surface.tin->vertsXyz.size() >= 3) {
      double lo = surface.tin->vertsXyz[2], hi = lo;
      for (size_t i = 2; i < surface.tin->vertsXyz.size(); i += 3) {
        lo = std::min(lo, surface.tin->vertsXyz[i]);
        hi = std::max(hi, surface.tin->vertsXyz[i]);
      }
      readOnly(rows, "Elevation range", fmt(lo) + " to " + fmt(hi), "propSurfaceElevation");
    } else {
      readOnly(rows, "Elevation range", QString::fromUtf8("\xE2\x80\x94"), "propSurfaceElevation");
    }
    readOnly(rows, "Definition", QString("%1 group(s), %2 file(s), %3 breakline(s), %4 boundary(ies)")
                                     .arg(surface.sourcePointGroups.size()).arg(surface.sourcePointFiles.size())
                                     .arg(surface.breaklines.size()).arg(surface.boundaries.size()) +
                                     (surface.scan.linked() ? QString(", point cloud") : QString()), "propSurfaceDefinition");
    if (surface.fieldToFinishBreaklines || surface.fieldToFinishPoints) {
      QString f2fFeed = (surface.fieldToFinishBreaklines && surface.fieldToFinishPoints)
                            ? "Breaklines & ground points (live)"
                            : (surface.fieldToFinishBreaklines ? "Breaklines (live)" : "Ground points (live)");
      readOnly(rows, "Field-to-Finish", f2fFeed, "propSurfaceFieldToFinish");
    }
    // REQ-086: a surface showing an older triangulation than its definition describes must SAY so.
    if (surface.lastBuildIncomplete)
      readOnly(rows, "Status", QString::fromUtf8("out of date \xE2\x80\x94 ") + Text(surface.lastBuildMessage), "propSurfaceStatus");
    auto* hint = new QLabel("Read-only. Edit the definition in the Surfaces manager.", body);
    hint->setObjectName("propSurfaceNote");
    hint->setWordWrap(true);
    rows->addWidget(hint);
  }
  if (st.selection.size() == 1 && st.selection.front().type == SelectedEntity::Type::Spline) {
    const int index = st.selection.front().index;
    if (index >= 0 && static_cast<size_t>(index) < st.drawing.cadSplines.size()) {
      const CadSpline& sp = st.drawing.cadSplines[static_cast<size_t>(index)];
      auto* rows = section("Spline", "propertiesSpline");
      readOnly(rows, "Method", sp.isFit() ? "Fit points" : "Control vertices", "propSplineMethod");
      readOnly(rows, "Degree", QString::number(sp.degree), "propSplineDegree");
      readOnly(rows, "Closed", sp.periodic ? "Yes" : "No", "propSplineClosed");
      readOnly(rows, "Point count", QString::number(spline::EditablePointCount(sp)), "propSplinePointCount");
      readOnly(rows, "Length", fmt(spline::Length(sp)), "propSplineLength");
    }
  }
  if (st.selection.size() == 1 && st.selection.front().type == SelectedEntity::Type::Alignment) {  // REQ-501.1
    const int index = st.selection.front().index;
    if (index >= 0 && static_cast<size_t>(index) < st.drawing.alignments.size()) {
      const alignment::Alignment& al = st.drawing.alignments[static_cast<size_t>(index)];
      auto* rows = section("Alignment", "propertiesAlignment");
      auto* actions = new QWidget(body);
      auto* actionLayout = new QVBoxLayout(actions);
      actionLayout->setContentsMargins(0, 2, 0, 6);
      actionLayout->setSpacing(5);
      auto* geometryButton = new QPushButton("Edit alignment geometry…", actions);
      geometryButton->setObjectName("propAlignmentEditGeometry");
      geometryButton->setToolTip("Edit tangents, curves, spirals, constraints, and design criteria.");
      connect(geometryButton, &QPushButton::clicked, this, [this, name = al.name] { ShowAlignmentLayout(name); });
      actionLayout->addWidget(geometryButton);
      auto* equationButton = new QPushButton(QString("Station equations (%1)…").arg(al.equations.size()), actions);
      equationButton->setObjectName("propAlignmentStationEquations");
      actionLayout->addWidget(equationButton);
      auto* checkButton = new QPushButton("Run design check…", actions);
      checkButton->setObjectName("propAlignmentRunDesignCheck");
      checkButton->setEnabled(!AlignmentStyles::EffectiveCheckSetName(st.drawing.alignmentStyles, al).empty());
      checkButton->setToolTip(checkButton->isEnabled() ? "List design criteria findings for this alignment."
                                                       : "Assign a design check set to enable this action.");
      connect(checkButton, &QPushButton::clicked, this, [this, name = al.name] { Submit(Text(("ALIGNMENTCHECK " + name).c_str())); });
      actionLayout->addWidget(checkButton);
      auto* criteriaButton = new QPushButton("Assign design check set…", actions);
      criteriaButton->setObjectName("propAlignmentAssignDesignCriteria");
      criteriaButton->setEnabled(!st.drawing.alignmentCheckSets.empty());
      criteriaButton->setToolTip(criteriaButton->isEnabled() ? "Choose the design checks used for this alignment."
          : "Create a check set with ALIGNMENTCHECKSET NEW before assigning it.");
      connect(criteriaButton, &QPushButton::clicked, this, [this, name = al.name] {
        QStringList choices;
        for (const alignment::AlignmentCheckSet& set : m_State.drawing.alignmentCheckSets)
          choices.push_back(Text(set.name));
        choices.push_front("None");
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "Design Check Set", "Check set:", choices, 0, false, &ok);
        if (ok) Submit("ALIGNMENTCRITERIA " + Text(name) + ", " + selected);
      });
      actionLayout->addWidget(criteriaButton);
      rows->addWidget(actions);

      connect(equationButton, &QPushButton::clicked, this, [this, name = al.name] {
        QDialog dialog(this);
        dialog.setWindowTitle("Station Equations — " + Text(name));
        dialog.resize(520, 300);
        auto* layout = new QVBoxLayout(&dialog);
        auto* table = new QTableWidget(0, 3, &dialog);
        table->setObjectName("propAlignmentEquationTable");
        table->setHorizontalHeaderLabels({"Raw back", "Ahead", "Direction"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        auto refresh = [this, table, name] {
          const auto it = std::find_if(m_State.drawing.alignments.begin(), m_State.drawing.alignments.end(),
                                      [&](const alignment::Alignment& a) { return a.name == name; });
          if (it == m_State.drawing.alignments.end()) return;
          table->setRowCount(static_cast<int>(it->equations.size()));
          for (size_t i = 0; i < it->equations.size(); ++i) {
            const auto& e = it->equations[i];
            table->setItem(static_cast<int>(i), 0, new QTableWidgetItem(Text(alignment::FormatStation(e.rawBack, m_State.drawing.alignmentStationFormat))));
            table->setItem(static_cast<int>(i), 1, new QTableWidgetItem(Text(alignment::FormatStation(e.ahead, m_State.drawing.alignmentStationFormat))));
            table->setItem(static_cast<int>(i), 2, new QTableWidgetItem(e.increasing ? "Increasing" : "Decreasing"));
          }
        };
        refresh();
        layout->addWidget(table);
        auto* buttons = new QHBoxLayout;
        auto* add = new QPushButton("Add…", &dialog);
        auto* edit = new QPushButton("Edit…", &dialog);
        auto* remove = new QPushButton("Remove", &dialog);
        buttons->addWidget(add); buttons->addWidget(edit); buttons->addWidget(remove); buttons->addStretch(1);
        auto station = [&dialog](const QString& title, const QString& label, const QString& initial, bool* ok) {
          return QInputDialog::getText(&dialog, title, label, QLineEdit::Normal, initial, ok).trimmed();
        };
        connect(add, &QPushButton::clicked, &dialog, [this, &dialog, name, &refresh, &station] {
          bool ok = false;
          const QString back = station("Add Station Equation", "Raw back station:", {}, &ok); if (!ok) return;
          const QString ahead = station("Add Station Equation", "Ahead station:", {}, &ok); if (!ok) return;
          const QString direction = QInputDialog::getItem(&dialog, "Add Station Equation", "Direction:", {"Increasing", "Decreasing"}, 0, false, &ok);
          if (!ok) return;
          Submit("ALIGNMENTSTATION " + Text(name) + ", EQ, ADD, " + back + ", " + ahead + (direction == "Increasing" ? ", INC" : ", DEC")); refresh();
        });
        connect(edit, &QPushButton::clicked, &dialog, [this, &dialog, name, table, &refresh, &station] {
          const int row = table->currentRow(); if (row < 0) return;
          const auto alignmentIt = std::find_if(m_State.drawing.alignments.begin(), m_State.drawing.alignments.end(),
                                                [&](const alignment::Alignment& a) { return a.name == name; });
          if (alignmentIt == m_State.drawing.alignments.end() || static_cast<size_t>(row) >= alignmentIt->equations.size()) return;
          const alignment::StationEquation& equation = alignmentIt->equations[static_cast<size_t>(row)];
          bool ok = false;
          const QString back = station("Edit Station Equation", "Raw back station:", QString::number(equation.rawBack, 'g', 17), &ok); if (!ok) return;
          const QString ahead = station("Edit Station Equation", "Ahead station:", QString::number(equation.ahead, 'g', 17), &ok); if (!ok) return;
          const int dir = table->item(row, 2)->text() == "Increasing" ? 0 : 1;
          const QString direction = QInputDialog::getItem(&dialog, "Edit Station Equation", "Direction:", {"Increasing", "Decreasing"}, dir, false, &ok); if (!ok) return;
          Submit("ALIGNMENTSTATION " + Text(name) + ", EQ, EDIT, " + QString::number(row + 1) + ", " + back + ", " + ahead + (direction == "Increasing" ? ", INC" : ", DEC")); refresh();
        });
        connect(remove, &QPushButton::clicked, &dialog, [this, name, table, &refresh] {
          const int row = table->currentRow(); if (row < 0) return;
          Submit("ALIGNMENTSTATION " + Text(name) + ", EQ, REMOVE, " + QString::number(row + 1)); refresh();
        });
        layout->addLayout(buttons);
        auto* close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(close, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(close);
        dialog.exec();
      });
      static const char* const kTypeNames[] = {"", "Centerline", "Offset", "Curb Return", "Miscellaneous", "Rail"};
      editableAlignmentField(rows, "Name", Text(al.name), "propAlignmentName", "NAME", al.name);
      editableAlignmentField(rows, "Description", Text(al.description), "propAlignmentDescription", "DESCRIPTION", al.name);
      readOnly(rows, "Type", kTypeNames[static_cast<int>(al.type)], "propAlignmentType");
      editableAlignmentField(rows, "Style", Text(al.style), "propAlignmentStyle", "STYLE", al.name);
      editableAlignmentField(rows, "Layer", Text(al.layer), "propAlignmentLayer", "LAYER", al.name);
      // Offsets name their parent by id (REQ-488).
      QString parentName = QStringLiteral("(none)");
      if (al.parentId != 0) {
        for (const alignment::Alignment& other : st.drawing.alignments) {
          if (other.id == al.parentId) parentName = Text(other.name);
        }
      }
      readOnly(rows, "Parent alignment", parentName, "propAlignmentParent");
      const std::string criteriaName = AlignmentStyles::EffectiveCheckSetName(st.drawing.alignmentStyles, al);
      readOnly(rows, "Design criteria", criteriaName.empty() ? QStringLiteral("none") : Text(criteriaName),
               "propAlignmentDesignCriteria");
      // REQ-501.1 design criteria status: meets, or how many checks the alignment fails (REQ-502).
      if (const alignment::AlignmentCheckSet* set = alignment::FindCheckSet(st.drawing.alignmentCheckSets, criteriaName)) {
        const size_t findings = alignment::CheckDesign(al, *set, st.displayLinearPrecision).size();
        readOnly(rows, "Design criteria status", findings == 0 ? QStringLiteral("Meets criteria")
                                                               : QString("%1 violation(s)").arg(findings),
                 "propAlignmentDesignStatus");
      }
      if (!al.Empty()) {
        const double ox = CadCoord::WorldOriginX(st), oy = CadCoord::WorldOriginY(st);
        const AngleDisplaySettings angles = CadAngleDisplaySettings(st);
        constexpr double kRadToDeg = 180.0 / alignment::kPi;
        editableAlignmentField(rows, "Start station", Text(alignment::FormatStation(al.StartStation(), st.drawing.alignmentStationFormat)), "propAlignmentStartStation",
                               "START", al.name);
        readOnly(rows, "End station", Text(alignment::FormatStation(al.EndStationWithEquations(), st.drawing.alignmentStationFormat)), "propAlignmentEndStation");
        readOnly(rows, "Length", fmt(al.Length()), "propAlignmentLength");
        readOnly(rows, "Start coordinate", fmt(al.StartPoint().x + ox) + ", " + fmt(al.StartPoint().y + oy),
                 "propAlignmentStart");
        readOnly(rows, "End coordinate", fmt(al.EndPoint().x + ox) + ", " + fmt(al.EndPoint().y + oy), "propAlignmentEnd");
        readOnly(rows, "Start bearing", Text(FormatBearing(al.StartAzimuth() * kRadToDeg, angles)), "propAlignmentStartBearing");
        readOnly(rows, "End bearing", Text(FormatBearing(al.EndAzimuth() * kRadToDeg, angles)), "propAlignmentEndBearing");
      }
      readOnly(rows, "Entity count", QString::number(al.Entities().size()), "propAlignmentEntities");
      readOnly(rows, "Curve count", QString::number(al.CurveCount()), "propAlignmentCurves");
      readOnly(rows, "Spiral count", QString::number(al.SpiralCount()), "propAlignmentSpirals");
      readOnly(rows, "Continuity requirement", alignment::ContinuityRequirementLabel(al.continuityRequirement),
                 "propAlignmentContinuityReq");
      int continuityWarnings = 0;
      for (const alignment::ContinuityIssue& c : al.CheckContinuity()) {
        if (c.FailsRequirement(al.continuityRequirement)) ++continuityWarnings;
      }
      readOnly(rows, "Continuity status", continuityWarnings == 0 ? "OK" : QString("%1 warning(s)").arg(continuityWarnings),
               "propAlignmentContinuityStatus");
      readOnly(rows, "Station equations", QString::number(al.equations.size()), "propAlignmentEquations");
    }
  }
  }  // end if (!onlySurveyPoints)
  if (!st.selectedSurveyPointIndices.empty()) {
    const bool writable = !ActiveDrawingReadOnly();
    QStringList spLayers, spMarkerStyles, spLabelStyles, spElevs, spDescs, spRawCodes;
    for (int index : st.selectedSurveyPointIndices) {
      if (index < 0 || static_cast<size_t>(index) >= st.drawing.surveyPoints.size()) continue;
      const auto& point = st.drawing.surveyPoints[static_cast<size_t>(index)];
      spLayers.append(point.layer.empty() ? QString("0") : Text(point.layer));
      spMarkerStyles.append(point.styleName.empty() ? QString("Standard") : Text(point.styleName));
      const QString lblName =
          (point.labelStyle == SurveyPointLabelStyle::None &&
           (point.labelStyleName.empty() || point.labelStyleName == "<none>"))
              ? QString("<none>")
              : (point.labelStyleName.empty() ? QString("Standard") : Text(point.labelStyleName));
      spLabelStyles.append(lblName);
      spElevs.append(fmt(point.elevation));
      spDescs.append(Text(point.description));
      spRawCodes.append(Text(point.rawDescription));
    }
    const auto makeStyleCombo = [&](const char* objectName, const QStringList& choices, const QString& current) {
      auto* combo = new ElidedComboBox(body);
      combo->setObjectName(objectName);
      combo->setView(new QListView(combo));
      combo->setMaxVisibleItems(16);
      combo->view()->setMinimumWidth(240);
      const bool varied = (current == kVaries);
      if (varied) combo->addItem("(varies)");
      combo->addItems(choices);
      ShowComboText(combo, varied ? QString("(varies)") : current);
      combo->setEnabled(writable);
      return combo;
    };

    if (onlySurveyPoints) {
      auto* spGeneral = section("General", "propertiesGeneral");
      QStringList layers;
      for (const auto& layer : st.drawing.drawingLayerTable) layers.append(Text(layer.name));
      auto* layerCombo = makeStyleCombo("propLayer", layers, Merge(spLayers));
      connect(layerCombo, &QComboBox::textActivated, layerCombo, [this, finish](const QString& value) {
        const QString name = value.trimmed();
        if (name.isEmpty() || name == "(varies)" || ActiveDrawingReadOnly()) return;
        const std::string layerUtf8 = name.toUtf8().toStdString();
        PushUndoSnapshot(m_State, "Change survey point layer");
        int changedCount = 0;
        for (int index : m_State.selectedSurveyPointIndices) {
          if (index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size()) continue;
          m_State.drawing.surveyPoints[static_cast<size_t>(index)].layer = layerUtf8;
          ++changedCount;
        }
        if (changedCount > 0) {
          BumpCadGpuCache(m_State);
          m_Log.push_back("LAYER — " + std::to_string(changedCount) + " survey point(s) moved to layer \"" + layerUtf8 + "\".");
        }
        finish({});
      });
      addRow(spGeneral, "Layer", layerCombo);
    }

    auto* styleRows = section("Styles", "propertiesSurveyPointStyles");
    QStringList markerStyleChoices;
    markerStyleChoices.append("<none>");
    for (const auto& style : st.drawing.surveyPointStyles) {
      const QString name = Text(style.name);
      if (!name.isEmpty() && !markerStyleChoices.contains(name)) markerStyleChoices.append(name);
    }
    auto* markerCombo = makeStyleCombo("propSurveyPointMarkerStyle", markerStyleChoices, Merge(spMarkerStyles));
    connect(markerCombo, &QComboBox::textActivated, markerCombo, [this, finish](const QString& value) {
      const QString chosen = value.trimmed();
      if (chosen.isEmpty() || chosen == "(varies)" || ActiveDrawingReadOnly()) return;
      const std::string styleUtf8 = chosen.toUtf8().toStdString();
      PushUndoSnapshot(m_State, "Change survey point marker style");
      for (int index : m_State.selectedSurveyPointIndices) {
        if (index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size()) continue;
        SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
        pt.styleName = styleUtf8;
        pt.labelStyle = ResolveSurveyPointLabelStyle(pt, m_State.drawing.surveyPointStyles,
                                                     m_State.drawing.surveyPointLabelStyles);
        EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
        if (pt.labelStyle != SurveyPointLabelStyle::None) SyncSurveyPointLinkedMtextSelection(m_State, index);
      }
      BumpCadGpuCache(m_State);
      finish({});
    });
    addRow(styleRows, "Marker style", markerCombo);

    QStringList labelStyleChoices;
    labelStyleChoices.append("<none>");
    for (const auto& style : st.drawing.surveyPointLabelStyles) {
      const QString name = Text(style.name);
      if (!name.isEmpty() && !labelStyleChoices.contains(name)) labelStyleChoices.append(name);
    }
    auto* labelCombo = makeStyleCombo("propSurveyPointLabelStyle", labelStyleChoices, Merge(spLabelStyles));
    connect(labelCombo, &QComboBox::textActivated, labelCombo, [this, finish](const QString& value) {
      const QString chosen = value.trimmed();
      if (chosen.isEmpty() || chosen == "(varies)" || ActiveDrawingReadOnly()) return;
      const std::string styleUtf8 = chosen.toUtf8().toStdString();
      PushUndoSnapshot(m_State, "Change survey point label style");
      for (int index : m_State.selectedSurveyPointIndices) {
        if (index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size()) continue;
        SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
        pt.labelStyleName = styleUtf8;
        pt.labelSuppressed = false;
        pt.labelStyle = ResolveSurveyPointLabelStyle(pt, m_State.drawing.surveyPointStyles,
                                                     m_State.drawing.surveyPointLabelStyles);
        EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
        if (pt.labelStyle != SurveyPointLabelStyle::None) SyncSurveyPointLinkedMtextSelection(m_State, index);
      }
      BumpCadGpuCache(m_State);
      finish({});
    });
    addRow(styleRows, "Label style", labelCombo);

    auto* rows = section("Survey point", "propertiesSurveyPoint");
    if (st.selectedSurveyPointIndices.size() == 1) {
      const int index = st.selectedSurveyPointIndices.front();
      if (index >= 0 && static_cast<size_t>(index) < st.drawing.surveyPoints.size()) {
        const auto& point = st.drawing.surveyPoints[static_cast<size_t>(index)];
        readOnly(rows, "Point ID", QString::number(point.id), "propSurveyPointId");
        addRow(rows, "Easting (X)", numberField("propSurveyPointEasting",
            fmt(CadCoord::WorldXFromLocal(st, point.easting)),
            [this, index](double worldX) -> propedit::Outcome {
              if (ActiveDrawingReadOnly() || index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size())
                return {propedit::Result::Rejected, "Point cannot be edited."};
              PushUndoSnapshot(m_State, "Edit survey point easting");
              m_State.drawing.surveyPoints[static_cast<size_t>(index)].easting =
                  worldX - m_State.drawing.worldDocumentOriginX;
              EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
              RebuildFieldToFinish(m_State, nullptr);
              BumpCadGpuCache(m_State);
              return {};
            }, writable), 'X');
        addRow(rows, "Northing (Y)", numberField("propSurveyPointNorthing",
            fmt(CadCoord::WorldYFromLocal(st, point.northing)),
            [this, index](double worldY) -> propedit::Outcome {
              if (ActiveDrawingReadOnly() || index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size())
                return {propedit::Result::Rejected, "Point cannot be edited."};
              PushUndoSnapshot(m_State, "Edit survey point northing");
              m_State.drawing.surveyPoints[static_cast<size_t>(index)].northing =
                  worldY - m_State.drawing.worldDocumentOriginY;
              EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
              RebuildFieldToFinish(m_State, nullptr);
              BumpCadGpuCache(m_State);
              return {};
            }, writable), 'Y');
        addRow(rows, "Elevation (Z)", numberField("propSurveyPointElevation",
            fmt(point.elevation),
            [this, index](double elev) -> propedit::Outcome {
              if (ActiveDrawingReadOnly() || index < 0 || static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size())
                return {propedit::Result::Rejected, "Point cannot be edited."};
              PushUndoSnapshot(m_State, "Edit survey point elevation");
              m_State.drawing.surveyPoints[static_cast<size_t>(index)].elevation = elev;
              EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
              RebuildFieldToFinish(m_State, nullptr);
              BumpCadGpuCache(m_State);
              return {};
            }, writable), 'Z');
        auto* descEdit = new QLineEdit(Text(point.description), body);
        descEdit->setObjectName("propSurveyPointDescription");
        descEdit->setEnabled(writable);
        const QString origDesc = Text(point.description);
        connect(descEdit, &QLineEdit::editingFinished, descEdit, [this, descEdit, origDesc, index, finish] {
          const QString typed = descEdit->text();
          if (typed == origDesc || ActiveDrawingReadOnly() || index < 0 ||
              static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size()) return;
          PushUndoSnapshot(m_State, "Edit survey point description");
          m_State.drawing.surveyPoints[static_cast<size_t>(index)].description = typed.toUtf8().toStdString();
          EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
          BumpCadGpuCache(m_State);
          finish({});
        });
        addRow(rows, "Description", descEdit);
        auto* rawEdit = new QLineEdit(Text(point.rawDescription), body);
        rawEdit->setObjectName("propSurveyPointCode");
        rawEdit->setEnabled(writable);
        const QString origRaw = Text(point.rawDescription);
        connect(rawEdit, &QLineEdit::editingFinished, rawEdit, [this, rawEdit, origRaw, index, finish] {
          const QString typed = rawEdit->text();
          if (typed == origRaw || ActiveDrawingReadOnly() || index < 0 ||
              static_cast<size_t>(index) >= m_State.drawing.surveyPoints.size()) return;
          PushUndoSnapshot(m_State, "Edit survey point code");
          SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
          const std::string newRaw = typed.toUtf8().toStdString();
          if (pt.description.empty() || pt.description == pt.rawDescription) pt.description = newRaw;
          pt.rawDescription = newRaw;
          EnsureSurveyPointLabelMtext(m_State, static_cast<size_t>(index), nullptr);
          RebuildFieldToFinish(m_State, &m_Log);
          BumpCadGpuCache(m_State);
          finish({});
        });
        addRow(rows, "Raw code", rawEdit);

        // Dedicated Field-to-Finish card for the selected survey point so rule matching, overrides, and unknown codes are clear.
        namespace f2f = GoSurvey::Survey::f2f;
        auto* f2fRows = section("Field-to-Finish", "propertiesFieldToFinish");
        const auto ovIt = st.drawing.fieldToFinish.pointCodeOverrides.find(point.id);
        const bool hasOverride = (ovIt != st.drawing.fieldToFinish.pointCodeOverrides.end());
        const std::string& effectiveRaw = hasOverride ? ovIt->second : point.rawDescription;
        const std::vector<f2f::ParsedCodeAction> actions =
            f2f::ParseFieldRawDescription(effectiveRaw, st.drawing.fieldToFinish.library);
        const f2f::FieldCodeEntry* primaryEntry = nullptr;
        QStringList matchedCodes;
        bool hasUnmatched = false;
        bool mappedViaAlias = false;
        for (const auto& act : actions) {
          const f2f::FieldCodeEntry* e = st.drawing.fieldToFinish.library.Find(act.code);
          if (!e) {
            e = st.drawing.fieldToFinish.library.ResolveAlias(act.code);
            if (e) mappedViaAlias = true;
          }
          if (e) {
            if (!primaryEntry) primaryEntry = e;
            matchedCodes << Text(e->code + act.stringNumber);
          } else {
            hasUnmatched = true;
          }
        }
        const bool isEmptyRaw = Text(effectiveRaw).trimmed().isEmpty();
        if (!isEmptyRaw && actions.empty()) hasUnmatched = true;

        auto* statusRow = new QWidget(body);
        auto* statusLay = new QHBoxLayout(statusRow);
        statusLay->setContentsMargins(0, 0, 0, 2);
        statusLay->setSpacing(6);
        auto* pill = new QLabel(statusRow);
        if (isEmptyRaw) {
          pill->setText(hasOverride ? "Code cleared" : "No field code");
          pill->setProperty("f2fPill", "muted");
        } else if (hasUnmatched || !primaryEntry) {
          pill->setText("Unknown code");
          pill->setProperty("f2fPill", "warn");
        } else if (hasOverride || mappedViaAlias) {
          pill->setText(hasOverride ? "Corrected" : "Auto-mapped");
          pill->setProperty("f2fPill", "matched");
        } else {
          pill->setText("Matched");
          pill->setProperty("f2fPill", "matched");
        }
        statusLay->addWidget(pill);
        statusLay->addStretch(1);
        if (!matchedCodes.isEmpty()) {
          auto* tag = new QLabel(matchedCodes.join(" / "), statusRow);
          tag->setProperty("f2fCodeTag", true);
          statusLay->addWidget(tag);
        }
        f2fRows->addWidget(statusRow);

        if (hasOverride) {
          readOnly(f2fRows, "Corrected code",
                   ovIt->second.empty() ? QStringLiteral("(cleared)") : Text(ovIt->second),
                   "propPointF2fOverride");
        }
        if (primaryEntry && !hasUnmatched) {
          if (!primaryEntry->fullDescription.empty()) {
            readOnly(f2fRows, "Feature", Text(primaryEntry->fullDescription), "propPointF2fFeature");
          }
          const QString ruleStr =
              primaryEntry->kind == f2f::FeatureKind::Line
                  ? (primaryEntry->breakline ? (primaryEntry->connect3d ? "3D breakline" : "2D breakline")
                                             : (primaryEntry->connect3d ? "3D linework" : "2D linework"))
                  : "Point feature";
          readOnly(f2fRows, "Rule", ruleStr, "propPointF2fRule");
          if (!primaryEntry->layer.empty()) {
            readOnly(f2fRows, "Target layer", Text(primaryEntry->layer), "propPointF2fLayer");
          }
        } else if (!isEmptyRaw) {
          const auto suggestions = f2f::SuggestFieldCodeCandidates(
              effectiveRaw, st.drawing.fieldToFinish.library, 1, &st.drawing.surveyPoints, point.id,
              &st.drawing.fieldToFinish.pointCodeOverrides);
          if (!suggestions.empty() && suggestions.front().score > 0) {
            QString topHint = Text(suggestions.front().suggestedRaw);
            if (!suggestions.front().fullDescription.empty()) {
              topHint += QString::fromUtf8(" \u2014 ") + Text(suggestions.front().fullDescription);
            }
            readOnly(f2fRows, "Closest match", topHint, "propPointF2fClosest");
          }
          auto* caption = new QLabel(
              "Code not found in active library. Fix it in Field Review or add it in Code Library.", body);
          caption->setProperty("f2fCaption", true);
          caption->setWordWrap(true);
          f2fRows->addWidget(caption);
        }

        auto* linksRow = new QWidget(body);
        auto* linksLay = new QHBoxLayout(linksRow);
        linksLay->setContentsMargins(0, 2, 0, 0);
        linksLay->setSpacing(6);
        auto* reviewBtn = new QPushButton(hasUnmatched ? "Fix in Field Review" : "Field Review", linksRow);
        reviewBtn->setObjectName("propPointF2fReview");
        reviewBtn->setProperty("f2fAction", hasUnmatched);
        reviewBtn->setCursor(Qt::PointingHandCursor);
        reviewBtn->setMinimumWidth(0);
        connect(reviewBtn, &QPushButton::clicked, reviewBtn, [this] { Submit("FIELDREVIEW"); });
        auto* libBtn = new QPushButton("Code Library\u2026", linksRow);
        libBtn->setObjectName("propPointF2fLibrary");
        libBtn->setCursor(Qt::PointingHandCursor);
        libBtn->setMinimumWidth(0);
        connect(libBtn, &QPushButton::clicked, libBtn, [this] { Submit("F2FLIBRARY"); });
        linksLay->addWidget(reviewBtn, 1);
        linksLay->addWidget(libBtn, 1);
        f2fRows->addWidget(linksRow);

        if (!point.capturedAtIso.empty() || point.setupNumber > 0) {
          if (!point.capturedAtIso.empty()) {
            readOnly(f2fRows, "Captured", Text(point.capturedAtIso), "propPointCapturedAt");
          }
          if (point.setupNumber > 0) {
            readOnly(f2fRows, "Setup", QStringLiteral("Setup %1").arg(point.setupNumber), "propPointSetupNumber");
          }
        }
        // Field Photos card (#1868): preview thumbnails and quick lightbox/manager access for this survey point.
        auto* photoRows = section("Field Photos", "propertiesFieldPhotos");
        const auto ptPhotos = FieldPhotosForPoint(st, point.id);
        if (ptPhotos.empty()) {
          readOnly(photoRows, "Attached", "None", "propPointPhotoCount");
        } else {
          readOnly(photoRows, "Attached",
                   ptPhotos.size() == 1 ? QStringLiteral("1 photo")
                                        : QStringLiteral("%1 photos").arg(ptPhotos.size()),
                   "propPointPhotoCount");
          const auto& firstPh = ptPhotos.front();
          const QString absPath = QString::fromUtf8(ResolveFieldPhotoAbsolutePath(st, firstPh).c_str());
          const QPixmap thumb = EditorWindow::LoadFieldPhotoThumbnailPixmap(absPath, QSize(180, 110));
          if (!thumb.isNull()) {
            auto* thumbBtn = new QPushButton(body);
            thumbBtn->setObjectName("propPointPhotoThumb");
            thumbBtn->setIcon(QIcon(thumb));
            thumbBtn->setIconSize(thumb.size());
            thumbBtn->setFlat(true);
            thumbBtn->setCursor(Qt::PointingHandCursor);
            thumbBtn->setToolTip(QStringLiteral("Click to view %1").arg(Text(firstPh.fileName)));
            const int pid = point.id;
            const std::string fid = firstPh.id;
            connect(thumbBtn, &QPushButton::clicked, thumbBtn, [this, pid, fid] { ShowFieldPhotoViewer(pid, fid); });
            photoRows->addWidget(thumbBtn);
          }
        }
        auto* photoBtns = new QWidget(body);
        auto* photoBtnLay = new QHBoxLayout(photoBtns);
        photoBtnLay->setContentsMargins(0, 2, 0, 0);
        photoBtnLay->setSpacing(6);
        if (!ptPhotos.empty()) {
          auto* viewPhBtn = new QPushButton("View Photos\u2026", photoBtns);
          viewPhBtn->setObjectName("propPointPhotoView");
          viewPhBtn->setCursor(Qt::PointingHandCursor);
          const int pid = point.id;
          connect(viewPhBtn, &QPushButton::clicked, viewPhBtn, [this, pid] { ShowFieldPhotoViewer(pid); });
          photoBtnLay->addWidget(viewPhBtn, 1);
        }
        auto* managePhBtn = new QPushButton(ptPhotos.empty() ? "Attach Photos\u2026" : "Manage\u2026", photoBtns);
        managePhBtn->setObjectName("propPointPhotoManage");
        managePhBtn->setCursor(Qt::PointingHandCursor);
        connect(managePhBtn, &QPushButton::clicked, managePhBtn, [this] { Submit("FIELDPHOTOS"); });
        photoBtnLay->addWidget(managePhBtn, 1);
        photoRows->addWidget(photoBtns);
      }
    } else {
      readOnly(rows, "Selected points", QString::number(st.selectedSurveyPointIndices.size()), "propSurveyPointCount");
      readOnly(rows, "Elevation (Z)", Merge(spElevs), "propSurveyPointElevation");
      readOnly(rows, "Description", Merge(spDescs), "propSurveyPointDescription");
      readOnly(rows, "Raw code", Merge(spRawCodes), "propSurveyPointCode");
      auto* points = new QLabel("Bulk editing: VIEWPOINTS.", body);
      points->setObjectName("propertiesSurveyNote");
      points->setWordWrap(true);
      rows->addWidget(points);
    }
  }
  // Some object types have no rows for a section: no card then, rather than an empty one.
  for (auto* card : body->findChildren<QFrame*>(QString(), Qt::FindDirectChildrenOnly))
    if (card->property("propertiesSection").toBool() && card->layout()->itemAt(1)->widget()->layout()->count() == 0)
      card->hide();
  root->addStretch(1);

  if (auto* old = m_PropertiesScroll->takeWidget()) old->deleteLater();
  m_PropertiesScroll->setWidget(body);
  static_cast<AdaptivePropertiesScrollArea*>(m_PropertiesScroll)->UpdateRowWidths();
}

void EditorWindow::PropertiesInputEvent(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Hide && m_PropertiesScroll) {
    auto* widget = qobject_cast<QWidget*>(watched);
    if (widget && widget->isWindow() && BelongsToPanel(m_PropertiesScroll, widget))
      QTimer::singleShot(0, this, [this] { RefreshProperties(); });
  }
  if (event->type() == QEvent::FocusIn && m_PropertiesScroll) {
    auto* edit = qobject_cast<QLineEdit*>(watched);
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    if (edit && !edit->isReadOnly() && m_PropertiesScroll->isAncestorOf(edit) &&
        (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason || reason == Qt::MouseFocusReason)) {
      // Only select all if the user isn't mid-drag (never clobber a partial mouse drag selection).
      QTimer::singleShot(0, edit, [edit, reason] {
        if (!edit->hasFocus()) return;
        if (reason == Qt::MouseFocusReason &&
            (QApplication::mouseButtons() != Qt::NoButton || edit->hasSelectedText())) {
          return;
        }
        edit->selectAll();
      });
    }
  }
  if (event->type() == QEvent::MouseButtonDblClick && m_PropertiesScroll) {
    auto* edit = qobject_cast<QLineEdit*>(watched);
    if (edit && !edit->isReadOnly() && m_PropertiesScroll->isAncestorOf(edit) &&
        edit->alignment().testFlag(Qt::AlignRight)) {
      // Double-clicking a numeric field selects the whole number across the decimal point.
      QTimer::singleShot(0, edit, [edit] { if (edit->hasFocus()) edit->selectAll(); });
    }
  }
}
