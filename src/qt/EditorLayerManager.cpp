#include "EditorLayerManager.hpp"

#include "CadColor.hpp"
#include "CadCommands.hpp"
#include "CadLinetype.hpp"
#include "EditorColorDialog.hpp"
#include "EditorWindow.hpp"
#include "QtAccent.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDockWidget>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

enum Column : std::uint8_t {
  Status, Name, On, Frozen, Locked, Plot, Color, Linetype, Lineweight, Transparency, VpFreeze, VpColor, ColumnCount
};
constexpr const char* kHeaders[ColumnCount] = {"Status", "Name", "On", "Freeze", "Lock", "Plot", "Color", "Linetype",
                                               "Lineweight", "Transparency", "VP Freeze", "VP Color"};
constexpr int kColumnWidth[ColumnCount] = {46, 190, 34, 48, 40, 38, 104, 190, 96, 92, 66, 104};
constexpr int kRowHeight = 22;
constexpr QSize kSwatch{22, 13};
// AutoCAD's lineweight list, in millimetres; -1 is Default.
constexpr float kLineweights[] = {-1.f, 0.f, 0.05f, 0.09f, 0.13f, 0.15f, 0.18f, 0.20f, 0.25f, 0.30f, 0.35f, 0.40f, 0.50f,
                                  0.53f, 0.60f, 0.70f, 0.80f, 0.90f, 1.00f, 1.06f, 1.20f, 1.40f, 1.58f, 2.00f, 2.11f};

QString FromUtf8(const std::string& value) { return QString::fromUtf8(value.c_str()); }
std::string ToUtf8(const QString& value) { return value.toUtf8().toStdString(); }
QString LineweightText(float mm) { return mm < 0.f ? QStringLiteral("Default") : QString::number(mm, 'f', 2) + " mm"; }

bool IsColorColumn(int column) { return column == Color || column == VpColor; }

/// A colour as AutoCAD lists it: an index colour by its number, a true colour by its #RRGGBB.
QString ColorCellText(const std::string& storage) {
  int aci = 0;
  float a[3] = {}, b[3] = {};
  if (CadColorTryGetAci(storage, &aci)) {
    CadColorResolveRgb(storage, 1.f, 1.f, 1.f, a);
    CadColorResolveRgb(CadColorStorageFromAci(aci), 1.f, 1.f, 1.f, b);
    if (storage.rfind("ACI:", 0) == 0 || (a[0] == b[0] && a[1] == b[1] && a[2] == b[2])) return QString::number(aci);
  }
  return FromUtf8(storage);
}

QString LayerManagerStyle(bool dark) {
  return QtApplyAccent(dark ? QString::fromLatin1(R"(
      QWidget#layerManagerPanel { background:#171b1e; color:#e6edf3; }
      QLabel#layerManagerSubtitle { color:#8f9fab; font-size:11px; }
      QLabel#layerManagerCurrent { color:#f2f6fa; font-weight:600; }
      QTableWidget { border:1px solid #2d3640; border-radius:6px; background:#14181c; alternate-background-color:#1a2026; outline:0; }
      QTreeWidget#layerFilters { border:1px solid #2b343d; border-radius:6px; background:#15191d; outline:0; padding:3px; }
      QTreeWidget#layerFilters::item { min-height:22px; padding:2px 6px; border-radius:4px; }
      QTreeWidget#layerFilters::item:selected { background:#3c2a15; color:#fff8f0; }
      QToolButton { border:1px solid transparent; border-radius:5px; padding:3px 7px; background:transparent; color:#dbe5ed; }
      QToolButton:hover { border-color:#3e4b58; background:#252d35; color:#ffffff; }
      QToolButton:checked { border-color:@strong@; background:#3c2a15; color:#ffe5c4; }
      QToolButton:disabled { color:#5f6d79; }
      QTableWidget::item { padding:0 5px; border-bottom:1px solid #232b33; border-right:1px solid #212830; }
      QTableWidget::item:selected { background:#3c2a15; color:#fff8f0; }
      QTableWidget QLineEdit { border:1px solid #3c4752; border-radius:3px; padding:0 4px; min-height:0; }
      QTableWidget QLineEdit:focus { border:1px solid @strong@; }
      QHeaderView::section { background:#20262d; color:#c8d4de; font-size:11px; font-weight:600; padding:4px 6px; border:0; border-right:1px solid #2e3740; border-bottom:1px solid #343f49; }
    )") : QString::fromLatin1(R"(
      QWidget#layerManagerPanel { background:#ffffff; color:#1f2730; }
      QLabel#layerManagerSubtitle { color:#617180; font-size:11px; }
      QLabel#layerManagerCurrent { color:#1a2229; font-weight:600; }
      QTableWidget { border:1px solid #cfd8e2; border-radius:6px; background:#ffffff; alternate-background-color:#f7f9fc; outline:0; }
      QTreeWidget#layerFilters { border:1px solid #cfd8e2; border-radius:6px; background:#f8fafc; outline:0; padding:3px; }
      QTreeWidget#layerFilters::item { min-height:22px; padding:2px 6px; border-radius:4px; }
      QTreeWidget#layerFilters::item:selected { background:#f8e5cd; color:#1a2229; }
      QToolButton { border:1px solid transparent; border-radius:5px; padding:3px 7px; background:transparent; color:#23303d; }
      QToolButton:hover { border-color:#c2ccd7; background:#edf2f7; color:#141c24; }
      QToolButton:checked { border-color:@strong@; background:#f8e5cd; color:#1a2229; }
      QToolButton:disabled { color:#8d99a5; }
      QTableWidget::item { padding:0 5px; border-bottom:1px solid #e5ebf1; border-right:1px solid #e9eef3; }
      QTableWidget::item:selected { background:#f8e5cd; color:#1a2229; }
      QTableWidget QLineEdit { border:1px solid #bcc7d3; border-radius:3px; padding:0 4px; min-height:0; }
      QTableWidget QLineEdit:focus { border:1px solid @strong@; }
      QHeaderView::section { background:#eef2f6; color:#3d4c5b; font-size:11px; font-weight:600; padding:4px 6px; border:0; border-right:1px solid #d4dde6; border-bottom:1px solid #c8d2dc; }
    )"), dark);
}

class PaletteRefreshFilter final : public QObject {
 public:
  PaletteRefreshFilter(QObject* parent, std::function<void()> refresh) : QObject(parent), m_Refresh(std::move(refresh)) {}
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (!m_Updating && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange)) {
      m_Updating = true;
      m_Refresh();
      m_Updating = false;
    }
    return QObject::eventFilter(watched, event);
  }
 private:
  std::function<void()> m_Refresh;
  bool m_Updating = false;
};

/// A painted colour chip: the stored colour inside a thin outline so white and black stay visible on any row.
QPixmap ColorSwatch(const std::string& storage, qreal ratio, const QColor& outline) {
  float rgb[3] = {1.f, 1.f, 1.f};
  CadColorResolveRgb(storage, 1.f, 1.f, 1.f, rgb);
  QPixmap pixmap(kSwatch * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(outline, 1));
  painter.setBrush(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
  painter.drawRoundedRect(QRectF(0.5, 0.5, kSwatch.width() - 1, kSwatch.height() - 1), 3, 3);
  return pixmap;
}

/// A short line drawn in the layer's own linetype pattern, using the same tessellator as the viewport.
QPixmap LinetypeSample(const std::string& linetype, qreal ratio, const QColor& ink) {
  const int width = 84, height = 15;
  QPixmap pixmap(QSize(width, height) * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(ink, 1.3, Qt::SolidLine, Qt::FlatCap));
  const float y = height / 2.f, rgba[4] = {1.f, 1.f, 1.f, 1.f};
  std::vector<float> verts;
  // Two repeats of the pattern fit the sample, whatever units it is drawn in.
  const double cycle = CadLinetypeCycle(linetype);
  CadTessellateLinetypeSegmentVc(2.f, y, 0.f, width - 2.f, y, 0.f, linetype, cycle > 0.0 ? static_cast<float>((width - 4) / (2.0 * cycle)) : 12.f, rgba, &verts);
  for (size_t i = 0; i + 14 <= verts.size(); i += 14) painter.drawLine(QPointF(verts[i], height - verts[i + 1]), QPointF(verts[i + 7], height - verts[i + 8]));  // y up, as drawings are
  return pixmap;
}

/// Name cells: the current layer gets a quiet theme-aware tint and a clear accent bar.
class NameDelegate : public QStyledItemDelegate {
public:
  explicit NameDelegate(QObject* parent) : QStyledItemDelegate(parent) {}
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const bool isCurrent = index.data(Qt::UserRole + 1).toBool();
    const bool dark = option.palette.color(QPalette::Base).lightness() < 128;
    QStyleOptionViewItem styled = option;
    if (isCurrent && !(option.state & QStyle::State_Selected)) {
      QColor tint(QtAccentFor(dark).fill);
      tint.setAlpha(dark ? 34 : 42);
      styled.backgroundBrush = tint;
    }
    QStyledItemDelegate::paint(painter, styled, index);
    if (isCurrent)
      painter->fillRect(QRect(option.rect.left(), option.rect.top() + 5, 4, option.rect.height() - 10), QColor(QtAccentFor(dark).strong));
  }
};

/// Linetype cells edit through a drop-down of every linetype the drawing can draw, each shown by name beside a
/// sample of its pattern. Choosing one commits it, like typing the name used to.
class LinetypeDelegate : public QStyledItemDelegate {
public:
  explicit LinetypeDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

  QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex&) const override {
    auto* combo = new QComboBox(parent);
    combo->setObjectName("layerLinetypeCombo");
    const bool dark = option.palette.color(QPalette::Base).lightness() < 128;
    const QColor ink = dark ? QColor("#e2e6ea") : QColor("#414b54");
    const qreal ratio = parent->devicePixelRatioF();
    combo->setIconSize(QSize(84, 15));
    // ByLayer and ByBlock mean nothing on a layer itself, so the list starts at Continuous.
    for (const std::string& name : CadLinetypeNames())
      combo->addItem(QIcon(LinetypeSample(name, ratio, ink)), FromUtf8(name));
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, combo](int) {
      auto* self = const_cast<LinetypeDelegate*>(this);
      Q_EMIT self->commitData(combo);
      Q_EMIT self->closeEditor(combo);
    });
    return combo;
  }

  void setEditorData(QWidget* editor, const QModelIndex& index) const override {
    auto* combo = static_cast<QComboBox*>(editor);
    const QString current = index.data(Qt::EditRole).toString();
    int found = -1;
    for (int i = 0; i < combo->count(); ++i)
      if (CadLinetypeNameEqCi(combo->itemText(i).toUtf8().toStdString(), current.toUtf8().toStdString())) found = i;
    if (found < 0 && !current.isEmpty()) { // a linetype from an imported drawing: keep it choosable
      combo->addItem(current);
      found = combo->count() - 1;
    }
    combo->setCurrentIndex(std::max(0, found));
    // Open the list once the editor sits over its cell, so the popup lines up with it.
    QTimer::singleShot(0, combo, [combo] { combo->showPopup(); });
  }

  void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override {
    const QString chosen = static_cast<QComboBox*>(editor)->currentText();
    if (chosen != index.data(Qt::EditRole).toString()) model->setData(index, chosen, Qt::EditRole);
  }

  void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex&) const override {
    editor->setGeometry(option.rect);
  }
};

/// Lineweight cells edit through AutoCAD's list of weights.
class LineweightDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex&) const override {
    auto* combo = new QComboBox(parent);
    for (const float mm : kLineweights) combo->addItem(LineweightText(mm));
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, combo](int) {
      auto* self = const_cast<LineweightDelegate*>(this);
      Q_EMIT self->commitData(combo);
      Q_EMIT self->closeEditor(combo);
    });
    return combo;
  }
  void setEditorData(QWidget* editor, const QModelIndex& index) const override {
    auto* combo = static_cast<QComboBox*>(editor);
    const QString current = index.data(Qt::EditRole).toString();
    if (combo->findText(current) < 0) combo->addItem(current);
    combo->setCurrentText(current);
    QTimer::singleShot(0, combo, [combo] { combo->showPopup(); });
  }
  void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override {
    const QString chosen = static_cast<QComboBox*>(editor)->currentText();
    if (chosen != index.data(Qt::EditRole).toString()) model->setData(index, chosen, Qt::EditRole);
  }
  void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex&) const override {
    editor->setGeometry(option.rect);
  }
};

/// On / Freeze / Lock / Plot / VP Freeze: AutoCAD's pictures instead of boxes. A click or Space toggles.
class GlyphDelegate : public QStyledItemDelegate {
public:
  GlyphDelegate(LayerGlyph glyph, QObject* parent) : QStyledItemDelegate(parent), m_Glyph(glyph) {}
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyleOptionViewItem plain = option;
    initStyleOption(&plain, index);
    plain.text.clear();
    plain.features &= ~QStyleOptionViewItem::HasCheckIndicator;
    plain.icon = QIcon();
    const QWidget* widget = option.widget;
    (widget ? widget->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &plain, painter, widget);
    if (!index.data(Qt::CheckStateRole).isValid()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    PaintLayerGlyph(*painter, QRectF(option.rect.center().x() - 7.5, option.rect.center().y() - 7.5, 16, 16), m_Glyph,
                    index.data(Qt::CheckStateRole).toInt() == Qt::Checked);
    painter->restore();
  }
  bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem&, const QModelIndex& index) override {
    if (!(index.flags() & Qt::ItemIsEnabled) || !index.data(Qt::CheckStateRole).isValid()) return false;
    const bool click = event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton;
    const bool key = event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Space;
    if (!click && !key) return false;
    const bool checked = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
    return model->setData(index, checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
  }
private:
  LayerGlyph m_Glyph;
};

/// A click on a state, swatch or list of a row that is part of a multiple selection must not reduce the
/// selection to that row: the edit it starts applies to every selected layer.
class LayerTable final : public QTableWidget {
public:
  using QTableWidget::QTableWidget;
protected:
  QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex& index, const QEvent* event) const override {
    const bool mouse = event && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease);
    const bool plain = mouse && !(static_cast<const QMouseEvent*>(event)->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
    if (plain && index.isValid() && index.column() != Name && index.column() != Status &&
        selectionModel()->isRowSelected(index.row(), {}))
      return QItemSelectionModel::NoUpdate;
    return QTableWidget::selectionCommand(index, event);
  }
};

int CompareLayers(const CadLayerRow& a, const CadLayerRow& b, int column, const Viewport* viewport, const AppCommandState& state) {
  auto three = [](auto x, auto y) { return x < y ? -1 : (y < x ? 1 : 0); };
  auto text = [](const std::string& x, const std::string& y) { return FromUtf8(x).compare(FromUtf8(y), Qt::CaseInsensitive); };
  auto aci = [](const std::string& storage) { int index = 1000; return CadColorTryGetAci(storage, &index) ? index : 1000; };
  switch (column) {
    case Status: return three(a.name != state.drawing.currentLayer, b.name != state.drawing.currentLayer);
    case Name: return text(a.name, b.name);
    case On: return three(a.on, b.on);
    case Frozen: return three(a.frozen, b.frozen);
    case Locked: return three(a.locked, b.locked);
    case Plot: return three(a.plottable, b.plottable);
    case Color: return three(aci(a.color), aci(b.color));
    case Linetype: return text(a.linetype, b.linetype);
    case Lineweight: return three(a.lineweightMm, b.lineweightMm);
    case Transparency: return three(a.transparency, b.transparency);
    case VpFreeze: return viewport ? three(IsLayerFrozenInViewport(*viewport, a.name), IsLayerFrozenInViewport(*viewport, b.name)) : 0;
    case VpColor: {
      const auto* x = viewport ? ViewportLayerColorOverride(*viewport, a.name) : nullptr;
      const auto* y = viewport ? ViewportLayerColorOverride(*viewport, b.name) : nullptr;
      return text(x ? *x : std::string(), y ? *y : std::string());
    }
    default: return 0;
  }
}

/// The group a layer's name spells out: V-NODE-TREE and V-NODE-CURB are both in V.
QString GroupOf(const QString& name) {
  static const QRegularExpression separator("[-_|$]");
  const qsizetype at = name.indexOf(separator);
  return at > 0 ? name.left(at).toUpper() : QString();
}

/// Rows of the filter list: a glyph, the filter's name, and how many layers it shows; headings fold their rows.
class FilterDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    return {QStyledItemDelegate::sizeHint(option, index).width(), index.data(Qt::UserRole).toString().isEmpty() ? 26 : 23};
  }
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const QString key = index.data(Qt::UserRole).toString();
    const bool dark = option.palette.color(QPalette::Base).lightness() < 128;
    const QtAccent& accent = QtAccentFor(dark);
    const QColor quiet(accent.quiet);
    const QRect r = option.rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (key.isEmpty()) {
      QFont font = option.font;
      font.setPointSizeF(font.pointSizeF() * 0.85);
      font.setBold(true);
      font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
      painter->setFont(font);
      painter->setPen(quiet);
      painter->drawText(r.adjusted(8, 4, -24, 0), Qt::AlignVCenter | Qt::AlignLeft, index.data().toString().toUpper());
      const QPointF c(r.right() - 12, r.center().y() + 2.5);
      const bool open = (option.state & QStyle::State_Open) != 0;
      painter->setPen(QPen(quiet, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      if (open) painter->drawPolyline(QPolygonF{{c.x() - 3.5, c.y() - 1.5}, {c.x(), c.y() + 2}, {c.x() + 3.5, c.y() - 1.5}});
      else painter->drawPolyline(QPolygonF{{c.x() - 1.5, c.y() - 3.5}, {c.x() + 2, c.y()}, {c.x() - 1.5, c.y() + 3.5}});
      painter->restore();
      return;
    }
    const bool selected = (option.state & QStyle::State_Selected) != 0;
    if (selected || (option.state & QStyle::State_MouseOver) != 0) {
      QColor fill = selected ? QColor(accent.tint) : option.palette.color(QPalette::Text);
      if (!selected) fill.setAlpha(18);
      painter->setPen(Qt::NoPen);
      painter->setBrush(fill);
      painter->drawRoundedRect(QRectF(r).adjusted(3, 1, -3, -1), 4, 4);
    }
    const int count = index.data(Qt::UserRole + 1).toInt();
    const QRectF icon(r.left() + 10, r.center().y() - 7.5, 16, 16);
    if (count == 0 && !selected) painter->setOpacity(0.5);
    if (key == "off") PaintLayerGlyph(*painter, icon, LayerGlyph::On, false);
    else if (key == "frozen") PaintLayerGlyph(*painter, icon, LayerGlyph::Frozen, true);
    else if (key == "locked") PaintLayerGlyph(*painter, icon, LayerGlyph::Locked, true);
    else if (key == "noplot") PaintLayerGlyph(*painter, icon, LayerGlyph::Plot, false);
    else if (key.startsWith("group:")) {
      painter->setPen(QPen(quiet, 1.2));
      painter->setBrush(Qt::NoBrush);
      painter->drawPolygon(QPolygonF{icon.topLeft() + QPointF(1.5, 3), icon.topLeft() + QPointF(6, 3), icon.topLeft() + QPointF(8, 5), icon.topLeft() + QPointF(14.5, 5), icon.topLeft() + QPointF(14.5, 13.5), icon.topLeft() + QPointF(1.5, 13.5)});
    } else {  // all, in use, empty: stacked sheets
      painter->setPen(QPen(quiet, 1.1));
      QColor fill = key == "empty" ? QColor(Qt::transparent) : QColor(dark ? "#4f7fa8" : "#8db8dc");
      painter->setBrush(fill);
      for (int i = key == "all" ? 2 : 1; i >= 0; --i) {
        const double y = icon.top() + 5.5 + 3.0 * i;
        painter->drawPolygon(QPolygonF{{icon.left() + 1.5, y}, {icon.left() + 8, y - 3}, {icon.left() + 14.5, y}, {icon.left() + 8, y + 3}});
      }
    }
    painter->setPen(option.palette.color(QPalette::Text));
    painter->setFont(option.font);
    const QString number = QString::number(count);
    const int numberWidth = option.fontMetrics.horizontalAdvance(number);
    const QRect name = r.adjusted(32, 0, -numberWidth - 18, 0);
    painter->drawText(name, Qt::AlignVCenter | Qt::AlignLeft, option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, name.width()));
    painter->setPen(selected ? option.palette.color(QPalette::Text) : quiet);
    painter->drawText(r.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, number);
    painter->restore();
  }
};

class LayerManagerPanel final : public QWidget {
public:
  LayerManagerPanel(QWidget* parent, AppCommandState& state, std::function<bool()> readOnly, std::function<void()> refresh)
      : QWidget(parent), m_State(state), m_ReadOnly(std::move(readOnly)), m_Refresh(std::move(refresh)) {
    setObjectName("layerManager");
    Build();
    Populate();
  }

  /// Repopulate only when what the panel shows has changed, so a cell being typed in is left alone.
  void Sync() {
    if (m_Busy || Fingerprint() == m_Shown) return;
    if (m_Table->viewport()->findChild<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) return;  // a cell editor is open
    Populate();
  }

private:
  AppCommandState& m_State;
  std::function<bool()> m_ReadOnly;
  std::function<void()> m_Refresh;
  LayerTable* m_Table = nullptr;
  QTreeWidget* m_Filters = nullptr;
  QLineEdit* m_Search = nullptr;
  QCheckBox* m_Invert = nullptr;
  QLabel* m_Summary = nullptr;
  QLabel* m_Current = nullptr;
  QToolButton *m_New = nullptr, *m_NewFrozen = nullptr, *m_Delete = nullptr, *m_SetCurrent = nullptr;
  int m_SortColumn = Name;
  Qt::SortOrder m_SortOrder = Qt::AscendingOrder;
  std::uint64_t m_Shown = 0;
  bool m_Busy = false;
  QString m_FilterKey = "all";

  std::uint64_t Fingerprint() const {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&h](std::uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    const auto mixText = [&](const std::string& s) { mix(std::hash<std::string>{}(s)); };
    mix(m_State.cadGpuRevision);
    mix(static_cast<std::uint64_t>(m_State.activeDrawingIdx));
    mix(static_cast<std::uint64_t>(m_State.activeSpaceIndex + 2));
    mix(static_cast<std::uint64_t>(m_State.floatingViewportIndex + 2));
    for (int i : m_State.selectedViewports) mix(static_cast<std::uint64_t>(i) + 31);
    mixText(m_State.drawing.currentLayer);
    for (const auto& l : m_State.drawing.drawingLayerTable) {
      mixText(l.name); mixText(l.color); mixText(l.linetype);
      mix((l.on ? 1u : 0u) | (l.frozen ? 2u : 0u) | (l.locked ? 4u : 0u) | (l.plottable ? 8u : 0u));
      mix(static_cast<std::uint64_t>(std::llround(l.lineweightMm * 1000)) * 31 + static_cast<std::uint64_t>(std::llround(l.transparency * 1000)));
    }
    return h;
  }

  void Build() {
    const auto applyStyle = [this] { setStyleSheet(LayerManagerStyle(palette().color(QPalette::Window).lightness() < 128)); };
    applyStyle();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->setSpacing(4);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(2);
    const auto tool = [&](const char* objectName, const char* text, const QString& icon, const QString& tip) {
      auto* button = new QToolButton(this);
      button->setObjectName(objectName);
      button->setText(text);
      button->setToolTip(tip);
      if (!icon.isEmpty()) { button->setIcon(QIcon(QtAsset(icon))); button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); }
      bar->addWidget(button);
      return button;
    };
    m_New = tool("layerNew", "New", "icons/New_Layer.png", "New layer, with the selected layer's properties (Alt+N)");
    m_NewFrozen = tool("layerNewFrozen", "New VP frozen", {}, "New layer, frozen in every layout viewport");
    m_Delete = tool("layerDelete", "Delete", {}, "Delete the selected layers; their objects move to layer 0 (Alt+D)");
    m_SetCurrent = tool("layerSetCurrent", "Set current", {}, "Make the selected layer current (Alt+C, or double-click)");
    bar->addSpacing(10);
    m_Current = new QLabel(this);
    m_Current->setObjectName("layerManagerCurrent");
    bar->addWidget(m_Current);
    bar->addStretch(1);
    auto* showFilters = tool("layerShowFilters", "Filters", {}, "Show or hide the filter list");
    showFilters->setCheckable(true);
    m_Search = new QLineEdit(this);
    m_Search->setObjectName("layerManagerFilter");
    m_Search->setPlaceholderText("Search layers (* and ? match anything)");
    m_Search->setClearButtonEnabled(true);
    m_Search->setMinimumWidth(220);
    bar->addWidget(m_Search);
    layout->addLayout(bar);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    auto* side = new QWidget(splitter);
    auto* sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(2);
    m_Filters = new QTreeWidget(side);
    m_Filters->setObjectName("layerFilters");
    m_Filters->setHeaderHidden(true);
    m_Filters->setIndentation(0);
    m_Filters->setExpandsOnDoubleClick(false);
    m_Filters->setRootIsDecorated(false);
    m_Filters->setMouseTracking(true);
    m_Filters->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_Filters->setItemDelegate(new FilterDelegate(m_Filters));
    side->setMinimumWidth(130);
    sideLayout->addWidget(m_Filters, 1);
    m_Invert = new QCheckBox("Invert filter", side);
    sideLayout->addWidget(m_Invert);
    splitter->addWidget(side);

    m_Table = new LayerTable(splitter);
    m_Table->setObjectName("layerTable");
    m_Table->setColumnCount(ColumnCount);
    for (int c = 0; c < ColumnCount; ++c) {
      auto* header = new QTableWidgetItem(kHeaders[c]);
      header->setTextAlignment((c == Name || c >= Color ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter);
      m_Table->setHorizontalHeaderItem(c, header);
    }
    m_Table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_Table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_Table->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_Table->setAlternatingRowColors(true);
    m_Table->setShowGrid(false);
    m_Table->setIconSize(QSize(84, 15));
    m_Table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_Table->setItemDelegateForColumn(Name, new NameDelegate(m_Table));
    m_Table->setItemDelegateForColumn(Linetype, new LinetypeDelegate(m_Table));
    m_Table->setItemDelegateForColumn(Lineweight, new LineweightDelegate(m_Table));
    m_Table->setItemDelegateForColumn(On, new GlyphDelegate(LayerGlyph::On, m_Table));
    m_Table->setItemDelegateForColumn(Frozen, new GlyphDelegate(LayerGlyph::Frozen, m_Table));
    m_Table->setItemDelegateForColumn(Locked, new GlyphDelegate(LayerGlyph::Locked, m_Table));
    m_Table->setItemDelegateForColumn(Plot, new GlyphDelegate(LayerGlyph::Plot, m_Table));
    m_Table->setItemDelegateForColumn(VpFreeze, new GlyphDelegate(LayerGlyph::Frozen, m_Table));
    auto* vertical = m_Table->verticalHeader();
    vertical->hide();
    vertical->setMinimumSectionSize(kRowHeight);
    vertical->setSectionResizeMode(QHeaderView::Fixed);
    vertical->setDefaultSectionSize(kRowHeight);
    auto* header = m_Table->horizontalHeader();
    header->setSectionsMovable(true);
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(m_SortColumn, m_SortOrder);
    header->setMinimumSectionSize(28);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    ResetColumns();
    const QByteArray saved = QSettings().value("editor/layerManagerColumns").toByteArray();
    if (!saved.isEmpty() && header->restoreState(saved)) { m_SortColumn = header->sortIndicatorSection(); m_SortOrder = header->sortIndicatorOrder(); }
    splitter->addWidget(m_Table);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({172, 800});
    showFilters->setChecked(QSettings().value("editor/layerManagerFilters", true).toBool());
    side->setVisible(showFilters->isChecked());
    connect(showFilters, &QToolButton::toggled, this, [this, side](bool on) {
      QSettings().setValue("editor/layerManagerFilters", on);
      side->setVisible(on);
      if (on) return;  // a hidden filter must not go on hiding layers
      m_Invert->setChecked(false);
      m_FilterKey = "all";
      PopulateFilters();
      ApplyFilter();
    });
    layout->addWidget(splitter, 1);
    m_Summary = new QLabel(this);
    m_Summary->setObjectName("layerManagerSubtitle");
    layout->addWidget(m_Summary);

    installEventFilter(new PaletteRefreshFilter(this, [this, applyStyle] { applyStyle(); Populate(); }));
    const auto saveColumns = [header] { QSettings().setValue("editor/layerManagerColumns", header->saveState()); };
    connect(header, &QHeaderView::sortIndicatorChanged, this, [this, saveColumns](int column, Qt::SortOrder order) {
      m_SortColumn = column;
      m_SortOrder = order;
      saveColumns();
      Populate();
    });
    connect(header, &QHeaderView::sectionMoved, this, saveColumns);
    connect(header, &QHeaderView::sectionResized, this, saveColumns);
    connect(header, &QHeaderView::customContextMenuRequested, this, [this, header, saveColumns](const QPoint& at) { HeaderMenu(header, at, saveColumns); });
    connect(m_Search, &QLineEdit::textChanged, this, [this] { ApplyFilter(); });
    connect(m_Invert, &QCheckBox::toggled, this, [this] { ApplyFilter(); });
    connect(m_Filters, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem* item, int) {
      const QString setting = item->data(0, Qt::UserRole + 2).toString();
      if (setting.isEmpty()) return;
      item->setExpanded(!item->isExpanded());
      QSettings().setValue(setting, item->isExpanded());
    });
    connect(m_Filters, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
      if (m_Busy || !item) return;
      const QString key = item->data(0, Qt::UserRole).toString();
      if (key.isEmpty()) return;
      m_FilterKey = key;
      ApplyFilter();
    });
    connect(m_Table, &QTableWidget::itemSelectionChanged, this, [this] { UpdateActions(); });
    connect(m_Table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) { Edited(item); });
    connect(m_Table, &QTableWidget::cellClicked, this, [this](int row, int column) { Clicked(row, column); });
    connect(m_Table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
      if (column == Status || column == Name) SetCurrent(RowName(row));
    });
    connect(m_Table, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) { RowMenu(at); });
    connect(m_New, &QToolButton::clicked, this, [this] { AddLayer(false); });
    connect(m_NewFrozen, &QToolButton::clicked, this, [this] { AddLayer(true); });
    connect(m_Delete, &QToolButton::clicked, this, [this] { DeleteLayers(); });
    connect(m_SetCurrent, &QToolButton::clicked, this, [this] { SetCurrent(CurrentName()); });
    const auto key = [this](const QKeySequence& keys, std::function<void()> run) {
      auto* shortcut = new QShortcut(keys, this);
      shortcut->setContext(Qt::WidgetWithChildrenShortcut);
      connect(shortcut, &QShortcut::activated, this, std::move(run));
    };
    key(Qt::ALT | Qt::Key_N, [this] { AddLayer(false); });
    key(Qt::ALT | Qt::Key_D, [this] { DeleteLayers(); });
    key(Qt::ALT | Qt::Key_C, [this] { SetCurrent(CurrentName()); });
    key(Qt::Key_F2, [this] { Rename(); });
  }

  void ResetColumns() {
    auto* header = m_Table->horizontalHeader();
    for (int c = 0; c < ColumnCount; ++c) {
      header->moveSection(header->visualIndex(c), c);
      header->resizeSection(c, kColumnWidth[c]);
      m_Table->setColumnHidden(c, false);
    }
  }

  std::string RowName(int row) const {
    auto* item = row >= 0 ? m_Table->item(row, Name) : nullptr;
    return item ? ToUtf8(item->data(Qt::UserRole).toString()) : std::string();
  }
  std::string CurrentName() const { return RowName(m_Table->currentRow()); }
  std::vector<std::string> SelectedNames() const {
    std::vector<std::string> names;
    for (const QModelIndex& index : m_Table->selectionModel()->selectedRows(Name))
      if (!m_Table->isRowHidden(index.row())) names.push_back(RowName(index.row()));
    return names;
  }
  CadLayerRow* Find(const std::string& name) const {
    auto& table = m_State.drawing.drawingLayerTable;
    const auto at = std::find_if(table.begin(), table.end(), [&](const CadLayerRow& l) { return l.name == name; });
    return at == table.end() ? nullptr : &*at;
  }
  bool Refused() {
    if (!m_ReadOnly()) return false;
    QMessageBox::information(this, "Read-only drawing", "Layers cannot be changed in a read-only drawing.");
    Populate();
    return true;
  }
  void Done() {
    Populate();
    m_Refresh();
  }

  void Populate() {
    m_Busy = true;
    SyncDrawingLayerTableWithGeometry(m_State);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor outline = dark ? QColor("#59636b") : QColor("#66727d");
    const QColor ink = dark ? QColor("#e2e6ea") : QColor("#414b54");
    const qreal ratio = devicePixelRatioF();
    const std::vector<std::string> selected = SelectedNames();
    const std::string focused = CurrentName();
    const QSignalBlocker tableBlock(m_Table);
    const Viewport* viewport = CurrentViewport(m_State);
    m_Table->setColumnHidden(VpFreeze, viewport == nullptr);
    m_Table->setColumnHidden(VpColor, viewport == nullptr);
    const auto& layers = m_State.drawing.drawingLayerTable;
    std::vector<size_t> order(layers.size());
    std::iota(order.begin(), order.end(), size_t{0});
    if (m_SortColumn >= 0)
      std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int c = CompareLayers(layers[a], layers[b], m_SortColumn, viewport, m_State);
        return m_SortOrder == Qt::AscendingOrder ? c < 0 : c > 0;
      });
    std::set<std::string> used;
    CadCollectUsedLayers(m_State, &used);
    const bool editable = !m_ReadOnly();
    m_Table->clearContents();
    m_Table->setRowCount(static_cast<int>(order.size()));
    for (int row = 0; row < m_Table->rowCount(); ++row) {
      const CadLayerRow& layer = layers[order[static_cast<size_t>(row)]];
      const bool isCurrent = layer.name == m_State.drawing.currentLayer;
      const bool isUsed = used.count(layer.name) != 0;
      const Qt::ItemFlags fixed = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
      const auto put = [&](int column, const QString& text) {
        auto* item = new QTableWidgetItem(text);
        if (!editable) item->setFlags(fixed);
        m_Table->setItem(row, column, item);
        return item;
      };
      auto* status = put(Status, isCurrent ? QString::fromUtf8("\xE2\x9C\x93") : QString());
      status->setFlags(fixed);
      status->setTextAlignment(Qt::AlignCenter);
      if (!isCurrent) status->setData(Qt::DecorationRole, StatusIcon(isUsed, dark, ratio));
      status->setToolTip(isCurrent ? "Current layer" : isUsed ? "In use" : "Empty: nothing is on this layer");
      auto* name = put(Name, FromUtf8(layer.name));
      name->setData(Qt::UserRole, name->text());
      name->setData(Qt::UserRole + 1, isCurrent);
      name->setData(Qt::UserRole + 2, isUsed);
      if (layer.name == "0") name->setFlags(fixed);
      if (isCurrent) { auto font = name->font(); font.setBold(true); name->setFont(font); }
      const auto toggle = [&](int column, bool value, const char* on, const char* off) {
        auto* item = put(column, {});
        item->setFlags(editable ? fixed : Qt::ItemFlags(Qt::ItemIsSelectable));
        item->setCheckState(value ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(value ? on : off);
      };
      toggle(On, layer.on, "On", "Off");
      toggle(Frozen, layer.frozen, "Frozen", "Thawed");
      toggle(Locked, layer.locked, "Locked", "Unlocked");
      toggle(Plot, layer.plottable, "Plots", "Does not plot");
      put(Color, ColorCellText(layer.color))->setData(Qt::DecorationRole, ColorSwatch(layer.color, ratio, outline));
      put(Linetype, FromUtf8(layer.linetype))->setData(Qt::DecorationRole, LinetypeSample(layer.linetype, ratio, ink));
      put(Lineweight, LineweightText(layer.lineweightMm));
      put(Transparency, QString::number(std::lround(layer.transparency * 100.f)));
      if (viewport) {
        toggle(VpFreeze, IsLayerFrozenInViewport(*viewport, layer.name), "Frozen in the current viewport", "Thawed in the current viewport");
        const std::string* over = ViewportLayerColorOverride(*viewport, layer.name);
        auto* vpColor = put(VpColor, over ? ColorCellText(*over) : QString());
        if (over) vpColor->setData(Qt::DecorationRole, ColorSwatch(*over, ratio, outline));
      }
    }
    m_Table->clearSelection();
    for (int row = 0; row < m_Table->rowCount(); ++row) {
      const std::string name = RowName(row);
      if (name == focused)
        m_Table->selectionModel()->setCurrentIndex(m_Table->model()->index(row, Name), QItemSelectionModel::NoUpdate);
      if (std::find(selected.begin(), selected.end(), name) != selected.end())
        m_Table->selectionModel()->select(m_Table->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    PopulateFilters();
    m_Current->setText("Current layer: " + FromUtf8(m_State.drawing.currentLayer));
    m_Shown = Fingerprint();
    m_Busy = false;
    ApplyFilter();
  }

  // Three stacked sheets, filled when something is on the layer.
  static QPixmap StatusIcon(bool used, bool dark, qreal ratio) {
    QPixmap pixmap(QSize(16, 13) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(dark ? "#8fa0ab" : "#5c6b76"), 1));
    painter.setBrush(used ? QBrush(QColor(dark ? "#4f7fa8" : "#8db8dc")) : QBrush(Qt::NoBrush));
    for (int i = 2; i >= 0; --i) {
      const double y = 3.0 + 2.5 * i;
      painter.drawPolygon(QPolygonF{{1.5, y}, {8.0, y - 2.5}, {14.5, y}, {8.0, y + 2.5}});
    }
    return pixmap;
  }

  // The states a layer can be in, then the groups the names spell out, each with how many layers it shows.
  void PopulateFilters() {
    const QSignalBlocker block(m_Filters);
    m_Filters->clear();
    QTreeWidgetItem* current = nullptr;
    const auto heading = [&](const QString& text, const char* setting, bool open) {
      auto* item = new QTreeWidgetItem(m_Filters, {text});
      item->setFlags(Qt::ItemIsEnabled);
      item->setData(0, Qt::UserRole + 2, QString(setting));
      item->setExpanded(QSettings().value(setting, open).toBool());
      return item;
    };
    const auto child = [&](QTreeWidgetItem* parent, const QString& text, const QString& key, int count) {
      auto* item = new QTreeWidgetItem(parent, {text});
      item->setData(0, Qt::UserRole, key);
      item->setData(0, Qt::UserRole + 1, count);
      if (key == m_FilterKey) current = item;
      return item;
    };
    std::map<std::string, bool> used;
    for (int row = 0; row < m_Table->rowCount(); ++row)
      if (auto* item = m_Table->item(row, Name)) used[RowName(row)] = item->data(Qt::UserRole + 2).toBool();
    int counts[6] = {};
    std::map<QString, int> groups;
    for (const auto& layer : m_State.drawing.drawingLayerTable) {
      ++counts[used[layer.name] ? 0 : 1];
      counts[2] += layer.on ? 0 : 1;
      counts[3] += layer.frozen ? 1 : 0;
      counts[4] += layer.locked ? 1 : 0;
      counts[5] += layer.plottable ? 0 : 1;
      const QString group = GroupOf(FromUtf8(layer.name));
      if (!group.isEmpty()) ++groups[group];
    }
    auto* states = heading("Layers", "editor/layerFilterStates", true);
    auto* all = child(states, "All layers", "all", static_cast<int>(m_State.drawing.drawingLayerTable.size()));
    child(states, "In use", "used", counts[0]);
    child(states, "Empty", "empty", counts[1]);
    child(states, "Off", "off", counts[2]);
    child(states, "Frozen", "frozen", counts[3]);
    child(states, "Locked", "locked", counts[4]);
    child(states, "Not plotted", "noplot", counts[5]);
    if (std::any_of(groups.begin(), groups.end(), [](const auto& g) { return g.second > 1; })) {
      auto* root = heading("Name groups", "editor/layerFilterGroups", false);
      for (const auto& [group, count] : groups)
        if (count > 1) child(root, group, "group:" + group, count);
    }
    if (!current) { m_FilterKey = "all"; current = all; }
    const bool folded = current->parent() && !current->parent()->isExpanded();
    m_Filters->setCurrentItem(current);  // expands what it is in
    if (folded) current->parent()->setExpanded(false);
  }

  bool PassesFilter(const CadLayerRow& layer, bool used) const {
    if (m_FilterKey == "used") return used;
    if (m_FilterKey == "empty") return !used;
    if (m_FilterKey == "off") return !layer.on;
    if (m_FilterKey == "frozen") return layer.frozen;
    if (m_FilterKey == "locked") return layer.locked;
    if (m_FilterKey == "noplot") return !layer.plottable;
    if (m_FilterKey.startsWith("group:")) return GroupOf(FromUtf8(layer.name)) == m_FilterKey.mid(6);
    return true;
  }

  void ApplyFilter() {
    const QString typed = m_Search->text().trimmed();
    const bool wild = typed.contains('*') || typed.contains('?');
    const QRegularExpression pattern(QRegularExpression::wildcardToRegularExpression(typed), QRegularExpression::CaseInsensitiveOption);
    int shown = 0;
    for (int row = 0; row < m_Table->rowCount(); ++row) {
      auto* item = m_Table->item(row, Name);
      const CadLayerRow* layer = item ? Find(RowName(row)) : nullptr;
      bool pass = layer && PassesFilter(*layer, item->data(Qt::UserRole + 2).toBool());
      if (m_Invert->isChecked()) pass = !pass;
      if (pass && !typed.isEmpty())
        pass = wild ? pattern.match(item->text()).hasMatch() : item->text().contains(typed, Qt::CaseInsensitive);
      m_Table->setRowHidden(row, !pass);
      shown += pass ? 1 : 0;
    }
    const int total = m_Table->rowCount();
    m_Summary->setText((shown == total ? QString("%1 layer%2").arg(total).arg(total == 1 ? "" : "s")
                                       : QString("%1 of %2 layers shown").arg(shown).arg(total)) +
                       (CurrentViewport(m_State) ? "  -  VP columns edit the current viewport" : ""));
    UpdateActions();
  }

  void UpdateActions() {
    const auto names = SelectedNames();
    const bool editable = !m_ReadOnly();
    m_New->setEnabled(editable);
    m_NewFrozen->setEnabled(editable);
    m_Delete->setEnabled(editable && !names.empty());
    m_SetCurrent->setEnabled(editable && names.size() == 1 && names.front() != m_State.drawing.currentLayer);
  }

  // One edit applies to every selected layer, as one undo step, when the edited row is one of them.
  std::vector<std::string> TargetsOf(int row) const {
    auto names = SelectedNames();
    const std::string name = RowName(row);
    if (std::find(names.begin(), names.end(), name) == names.end()) names = {name};
    return names;
  }

  void Edited(QTableWidgetItem* item) {
    if (m_Busy || Refused()) return;
    const int row = item->row(), column = item->column();
    const std::string name = RowName(row);
    if (name.empty()) return;
    if (column == Name) {
      const std::string typed = ToUtf8(item->text());
      std::string error;
      if (typed != name && !CadRenameDrawingLayer(m_State, name, typed, &error)) QMessageBox::warning(this, "Rename layer", FromUtf8(error));
      Done();
      return;
    }
    const auto targets = TargetsOf(row);
    const bool checked = item->checkState() == Qt::Checked;
    const QString text = item->text().trimmed();
    if (column == VpFreeze || column == VpColor) {
      Viewport* viewport = CurrentViewport(m_State);
      if (!viewport) { Populate(); return; }
      std::string storage;
      const bool clear = column == VpColor && (text.isEmpty() || CadColorIsByLayer(ToUtf8(text)));
      if (column == VpColor && !clear && (!CadColorStorageFromTyped(ToUtf8(text), &storage) || CadColorIsByBlock(storage))) {
        QMessageBox::warning(this, "Viewport layer color", "Enter a valid color, or leave it empty to remove the override.");
        Populate();
        return;
      }
      PushUndoSnapshot(m_State, column == VpFreeze ? "Viewport layer freeze" : "Viewport layer color");
      for (const auto& target : targets) {
        if (column == VpColor) { if (clear) ClearViewportLayerColor(*viewport, target); else SetViewportLayerColor(*viewport, target, storage); }
        else if (checked) FreezeLayerInViewport(*viewport, target);
        else ThawLayerInViewport(*viewport, target);
      }
      BumpCadGpuCache(m_State);
      Done();
      return;
    }
    CadLayerRow value;
    bool valid = true;
    QString problem = "Enter a valid value.";
    if (column == Color) {
      valid = CadColorStorageFromTyped(ToUtf8(text), &value.color) && value.color != "ByLayer";
      problem = "Enter a color name, an index from 1 to 255, or red,green,blue.";
    }
    if (column == Linetype) { value.linetype = ToUtf8(text); valid = !value.linetype.empty(); }
    if (column == Lineweight) {
      if (text.compare("Default", Qt::CaseInsensitive) == 0) {
        value.lineweightMm = -1.f;
      } else {
        const double mm = QString(text).remove("mm", Qt::CaseInsensitive).trimmed().toDouble(&valid);
        valid = valid && std::isfinite(mm) && mm >= 0 && mm <= 10;
        value.lineweightMm = static_cast<float>(mm);
      }
      problem = "Enter a lineweight from 0 to 10 mm, or Default.";
    }
    if (column == Transparency) {
      const double percent = QString(text).remove('%').trimmed().toDouble(&valid);
      valid = valid && std::isfinite(percent) && percent >= 0 && percent <= 90;
      value.transparency = static_cast<float>(percent / 100.0);
      problem = "Enter a transparency from 0 to 90 percent.";
    }
    if (!valid) { QMessageBox::warning(this, "Layer property", problem); Populate(); return; }
    if (column == Frozen && checked &&
        std::any_of(targets.begin(), targets.end(), [&](const std::string& t) {
          return FromUtf8(t).compare(FromUtf8(m_State.drawing.currentLayer), Qt::CaseInsensitive) == 0;
        })) {
      QMessageBox::information(this, "Freeze layer", "The current layer cannot be frozen. Make another layer current first.");
      Populate();
      return;
    }
    PushUndoSnapshot(m_State, "Layer property");
    for (const auto& target : targets) {
      CadLayerRow* layer = Find(target);
      if (!layer) continue;
      switch (column) {
        case On: layer->on = checked; break;
        case Frozen: layer->frozen = checked; break;
        case Locked: layer->locked = checked; break;
        case Plot: layer->plottable = checked; break;
        case Color: layer->color = value.color; break;
        case Linetype: layer->linetype = value.linetype; break;
        case Lineweight: layer->lineweightMm = value.lineweightMm; break;
        case Transparency: layer->transparency = value.transparency; break;
        default: break;
      }
    }
    BumpCadGpuCache(m_State);
    Done();
  }

  void Clicked(int row, int column) {
    QTableWidgetItem* item = m_Table->item(row, column);
    if (!item || m_ReadOnly()) return;
    if (column == Linetype || column == Lineweight || column == Transparency) { m_Table->editItem(item); return; }
    if (!IsColorColumn(column)) return;
    // AutoCAD opens Select Color at once; a viewport override can also be removed.
    if (column == VpColor && !item->text().isEmpty()) {
      QMenu menu(this);
      auto* select = menu.addAction("Select Color...");
      menu.addAction("Remove override");
      QAction* chosen = menu.exec(QCursor::pos());
      if (!chosen) return;
      if (chosen != select) { item->setText(QString()); return; }
    }
    std::string storage;  // the cell shows an index colour by its number
    if (!CadColorStorageFromTyped(ToUtf8(item->text()), &storage)) storage = ToUtf8(item->text());
    if (!EditorWindow::PickCadColor(this, column == VpColor ? "Viewport layer color" : "Layer color", &storage, false)) return;
    const QString value = ColorCellText(storage);
    if (value == item->text()) Edited(item);  // the same colour still goes to the other selected layers
    else item->setText(value);
  }

  void SetCurrent(const std::string& name) {
    const CadLayerRow* layer = Find(name);
    if (!layer || name == m_State.drawing.currentLayer || Refused()) return;
    if (layer->frozen) {
      QMessageBox::information(this, "Set current layer", "A frozen layer cannot be current. Thaw it first.");
      return;
    }
    m_State.drawing.currentLayer = name;
    Done();
  }

  void Rename() {
    if (auto* item = m_Table->currentRow() >= 0 ? m_Table->item(m_Table->currentRow(), Name) : nullptr;
        item && (item->flags() & Qt::ItemIsEditable))
      m_Table->editItem(item);
  }

  // As in AutoCAD: the new layer takes the selected layer's properties, and its name is ready to type.
  void AddLayer(bool frozenInViewports) {
    if (Refused()) return;
    const CadLayerRow* source = Find(CurrentName());
    CadLayerRow row = source ? *source : CadLayerRow{};
    row.frozen = false;
    int n = 1;
    while (Find("Layer" + std::to_string(n))) ++n;
    row.name = "Layer" + std::to_string(n);
    std::string error;
    if (!CadAddDrawingLayer(m_State, row.name, &error)) { QMessageBox::warning(this, "New layer", FromUtf8(error)); return; }
    if (CadLayerRow* added = Find(row.name)) *added = row;
    if (frozenInViewports)
      for (auto& layout : m_State.drawing.paperLayouts)
        for (auto& viewport : layout.viewports) FreezeLayerInViewport(viewport, row.name);
    BumpCadGpuCache(m_State);
    m_Search->clear();
    m_Invert->setChecked(false);
    m_FilterKey = "all";
    Done();
    for (int r = 0; r < m_Table->rowCount(); ++r) {
      if (RowName(r) != row.name) continue;
      m_Table->clearSelection();
      m_Table->setCurrentCell(r, Name);
      m_Table->scrollToItem(m_Table->item(r, Name));
      m_Table->setFocus();
      m_Table->editItem(m_Table->item(r, Name));
      break;
    }
  }

  void DeleteLayers() {
    const auto names = SelectedNames();
    if (names.empty() || Refused()) return;
    std::set<std::string> used;
    CadCollectUsedLayers(m_State, &used);
    const auto withObjects = std::count_if(names.begin(), names.end(), [&](const std::string& n) { return used.count(n) != 0; });
    if (withObjects > 0 &&
        QMessageBox::question(this, "Delete layer", QString("%1 of the selected layers %2 objects. Delete, and move those objects to layer 0?")
                                  .arg(withObjects).arg(withObjects == 1 ? "has" : "have")) != QMessageBox::Yes)
      return;
    std::vector<std::string> errors;
    CadDeleteDrawingLayers(m_State, names, &errors);
    Done();
    if (!errors.empty()) {
      QStringList problems;
      for (const auto& error : errors) problems << FromUtf8(error);
      QMessageBox::warning(this, "Delete layer", problems.join("\n"));
    }
  }

  void SetStateOfAll(const char* what, const std::function<void(CadLayerRow&, bool selected)>& apply) {
    if (Refused()) return;
    const auto names = SelectedNames();
    PushUndoSnapshot(m_State, what);
    for (auto& layer : m_State.drawing.drawingLayerTable)
      apply(layer, std::find(names.begin(), names.end(), layer.name) != names.end());
    BumpCadGpuCache(m_State);
    Done();
  }

  void RowMenu(const QPoint& at) {
    QMenu menu(this);
    const auto names = SelectedNames();
    const bool editable = !m_ReadOnly();
    const auto add = [&](const char* text, const char* keys, bool enabled, std::function<void()> run) {
      auto* action = menu.addAction(QString(text) + (*keys ? QString("\t") + keys : QString()));
      action->setEnabled(enabled);
      connect(action, &QAction::triggered, this, std::move(run));
    };
    add("Set current", "Alt+C", editable && names.size() == 1, [this] { SetCurrent(CurrentName()); });
    add("New layer", "Alt+N", editable, [this] { AddLayer(false); });
    add("Rename", "F2", editable && names.size() == 1 && names.front() != "0", [this] { Rename(); });
    add("Delete", "Alt+D", editable && !names.empty(), [this] { DeleteLayers(); });
    menu.addSeparator();
    add("Select all", "Ctrl+A", true, [this] { m_Table->selectAll(); });
    add("Clear selection", "", !names.empty(), [this] { m_Table->clearSelection(); });
    add("Invert selection", "", true, [this] {
      const auto chosen = SelectedNames();
      m_Table->clearSelection();
      for (int row = 0; row < m_Table->rowCount(); ++row)
        if (!m_Table->isRowHidden(row) && std::find(chosen.begin(), chosen.end(), RowName(row)) == chosen.end())
          m_Table->selectionModel()->select(m_Table->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    });
    menu.addSeparator();
    add("Isolate selected layers", "", editable && !names.empty(), [this] {
      SetStateOfAll("Isolate layers", [](CadLayerRow& layer, bool selected) { layer.on = selected; });
    });
    add("Turn all layers on", "", editable, [this] { SetStateOfAll("Turn layers on", [](CadLayerRow& layer, bool) { layer.on = true; }); });
    add("Thaw all layers", "", editable, [this] { SetStateOfAll("Thaw layers", [](CadLayerRow& layer, bool) { layer.frozen = false; }); });
    add("Unlock all layers", "", editable, [this] { SetStateOfAll("Unlock layers", [](CadLayerRow& layer, bool) { layer.locked = false; }); });
    menu.exec(m_Table->viewport()->mapToGlobal(at));
  }

  void HeaderMenu(QHeaderView* header, const QPoint& at, const std::function<void()>& save) {
    QMenu menu(this);
    const bool viewport = CurrentViewport(m_State) != nullptr;
    for (int c = 0; c < ColumnCount; ++c) {
      if (c == Name || (!viewport && (c == VpFreeze || c == VpColor))) continue;
      auto* action = menu.addAction(kHeaders[c]);
      action->setCheckable(true);
      action->setChecked(!m_Table->isColumnHidden(c));
      connect(action, &QAction::toggled, this, [this, c, save](bool shown) { m_Table->setColumnHidden(c, !shown); save(); });
    }
    menu.addSeparator();
    connect(menu.addAction("Fit columns to contents"), &QAction::triggered, this, [this, save] { m_Table->resizeColumnsToContents(); save(); });
    connect(menu.addAction("Restore default columns"), &QAction::triggered, this, [this, save] { ResetColumns(); save(); Populate(); });
    menu.exec(header->mapToGlobal(at));
  }
};

}  // namespace

void PaintLayerGlyph(QPainter& painter, const QRectF& r, LayerGlyph glyph, bool set) {
  const QColor lit(QStringLiteral("#f2c14e")), dim(QStringLiteral("#6c757c")), ice(QStringLiteral("#7cc4ff"));
  switch (glyph) {
    case LayerGlyph::On: {  // a lit bulb, or its grey outline
      const QColor c = set ? lit : dim;
      painter.setPen(QPen(c, 1.2));
      painter.setBrush(set ? QBrush(c) : QBrush(Qt::NoBrush));
      painter.drawEllipse(QRectF(r.left() + 3.5, r.top() + 1.5, 9, 9));
      painter.setPen(QPen(c, 1.4));
      painter.drawLine(QPointF(r.left() + 6, r.top() + 12.5), QPointF(r.left() + 10, r.top() + 12.5));
      painter.drawLine(QPointF(r.left() + 6.5, r.top() + 14.5), QPointF(r.left() + 9.5, r.top() + 14.5));
      return;
    }
    case LayerGlyph::Frozen: {  // a snowflake when frozen, a sun when thawed
      const QPointF c = r.center();
      painter.setPen(QPen(set ? ice : lit, 1.3));
      if (set) {
        for (int i = 0; i < 3; ++i) {
          const qreal a = i * 3.14159265358979323846 / 3.0;
          painter.drawLine(QPointF(c.x() - 6 * std::cos(a), c.y() - 6 * std::sin(a)), QPointF(c.x() + 6 * std::cos(a), c.y() + 6 * std::sin(a)));
        }
        return;
      }
      painter.setBrush(lit);
      painter.drawEllipse(c, 3.2, 3.2);
      for (int i = 0; i < 8; ++i) {
        const qreal a = i * 3.14159265358979323846 / 4.0;
        painter.drawLine(QPointF(c.x() + 5 * std::cos(a), c.y() + 5 * std::sin(a)), QPointF(c.x() + 7.2 * std::cos(a), c.y() + 7.2 * std::sin(a)));
      }
      return;
    }
    case LayerGlyph::Locked: {  // a padlock, its shackle closed or open
      const QColor c = set ? lit : QColor(QStringLiteral("#8a7a4a"));
      painter.setPen(QPen(c, 1.5));
      painter.setBrush(Qt::NoBrush);
      QPainterPath shackle;
      shackle.moveTo(r.left() + 5, r.top() + 7);
      shackle.lineTo(r.left() + 5, r.top() + 5);
      shackle.arcTo(QRectF(r.left() + 5, r.top() + 1.5, 6, 7), 180, -180);
      shackle.lineTo(r.left() + 11, r.top() + (set ? 7.0 : 3.5));
      painter.drawPath(shackle);
      painter.setPen(Qt::NoPen);
      painter.setBrush(c);
      painter.drawRoundedRect(QRectF(r.left() + 3, r.top() + 7, 10, 7.5), 1.5, 1.5);
      return;
    }
    case LayerGlyph::Plot: {  // a printer, struck out when the layer does not plot
      const QColor c = set ? QColor(QStringLiteral("#8fb7d6")) : dim;
      painter.setPen(QPen(c, 1.2));
      painter.setBrush(Qt::NoBrush);
      painter.drawRect(QRectF(r.left() + 4.5, r.top() + 2, 7, 4));
      painter.drawRect(QRectF(r.left() + 4.5, r.top() + 9, 7, 5));
      painter.setBrush(set ? QBrush(c) : QBrush(Qt::NoBrush));
      painter.drawRoundedRect(QRectF(r.left() + 2, r.top() + 6, 12, 5), 1, 1);
      if (!set) {
        painter.setPen(QPen(QColor(QStringLiteral("#d9534f")), 1.6));
        painter.drawLine(QPointF(r.left() + 2.5, r.top() + 13.5), QPointF(r.left() + 13.5, r.top() + 2.5));
      }
      return;
    }
  }
}

void ShowLayerManager(QMainWindow* window, AppCommandState& state, std::function<bool()> readOnly,
                      std::function<void()> refresh) {
  auto* dock = window->findChild<QDockWidget*>("layerManagerDock");
  if (!dock) {
    dock = new QDockWidget("Layer Properties Manager", window);
    dock->setObjectName("layerManagerDock");
    toolspace::InstallDockTitleBar(dock, "Layer Properties Manager", toolspace::DockEmblem::Layers);
    auto* panel = new LayerManagerPanel(dock, state, std::move(readOnly), std::move(refresh));
    panel->setObjectName("layerManagerPanel");
    panel->setAttribute(Qt::WA_StyledBackground, true);
    dock->setWidget(panel);
    window->addDockWidget(Qt::BottomDockWidgetArea, dock);
    dock->setFloating(true);
    const QByteArray saved = QSettings().value("editor/layerManagerGeometry").toByteArray();
    if (saved.isEmpty() || !dock->restoreGeometry(saved)) {
      dock->resize(1020, 460);
      dock->move(window->geometry().center() - QPoint(510, 230));
    }
    QObject::connect(dock, &QDockWidget::visibilityChanged, dock, [dock](bool visible) {
      if (!visible && dock->isFloating()) QSettings().setValue("editor/layerManagerGeometry", dock->saveGeometry());
    });
  }
  dock->show();
  dock->raise();
  dock->activateWindow();
  RefreshLayerManager(window);
}

bool EditorWindow::PickCadColor(QWidget* parent, const QString& title, std::string* storage, bool byLayerAndBlock) {
  static const ColorStorageCodec codec{CadColorResolveRgb, CadColorStorageFromAci, CadColorStorageFromRgbPacked,
                                       CadColorStorageFromTyped, CadColorTryGetAci, CadColorIsByLayer, CadColorIsByBlock};
  return PickColorStorage(parent, title, storage, byLayerAndBlock, codec);
}

bool EditorWindow::CadColorOf(const std::string& storage, QColor* color) {
  if (CadColorIsByLayer(storage) || CadColorIsByBlock(storage)) return false;
  float rgb[3] = {1.f, 1.f, 1.f};
  CadColorResolveRgb(storage, 1.f, 1.f, 1.f, rgb);
  *color = QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
  return true;
}

bool SyncQtLinetypes(const AppCommandState& state, const std::filesystem::path& library) {
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    std::ifstream file(library, std::ios::binary);
    if (file) CadLinetypeUseLibrary(CadLinetypeParseLin(std::string(std::istreambuf_iterator<char>(file), {})));
  }
  return CadLinetypeUseDrawing(state.drawing.linetypes);
}

void RefreshLayerManager(QMainWindow* window) {
  auto* dock = window->findChild<QDockWidget*>("layerManagerDock");
  if (dock && dock->isVisible()) static_cast<LayerManagerPanel*>(dock->widget())->Sync();
}
