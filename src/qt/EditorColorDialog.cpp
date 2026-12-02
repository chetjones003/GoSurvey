#include "EditorColorDialog.hpp"

#include "QtAccent.hpp"

#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace {

const ColorStorageCodec* g_Codec = nullptr;  // the open dialog's, for the swatches' painting

QColor StorageColor(const std::string& storage) {
  float rgb[3] = {1.f, 1.f, 1.f};
  g_Codec->resolveRgb(storage, 1.f, 1.f, 1.f, rgb);
  return QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
}

QColor AciColor(int aci) { return StorageColor(g_Codec->fromAci(aci)); }

/// A row or grid of index colours. Clicking one picks it; the pointer over one reports it.
class AciSwatches final : public QWidget {
public:
  /// \p at gives the index colour in each cell (0 = empty).
  AciSwatches(QWidget* parent, int columns, int rows, int cell, std::function<int(int, int)> at)
      : QWidget(parent), m_Columns(columns), m_Rows(rows), m_Cell(cell), m_At(std::move(at)) {
    setFixedSize(columns * cell + 1, rows * cell + 1);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
  }
  std::function<void(int)> picked, hovered;
  int selected = 0;

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const QColor grid = palette().color(QPalette::Window);
    for (int r = 0; r < m_Rows; ++r)
      for (int c = 0; c < m_Columns; ++c) {
        const int aci = m_At(c, r);
        if (aci <= 0) continue;
        const QRect cellRect(c * m_Cell, r * m_Cell, m_Cell, m_Cell);
        painter.fillRect(cellRect, AciColor(aci));
        painter.setPen(grid);
        painter.drawRect(cellRect);
      }
    for (int r = 0; r < m_Rows; ++r)
      for (int c = 0; c < m_Columns; ++c)
        if (m_At(c, r) == selected && selected > 0) {
          const QRect cellRect(c * m_Cell, r * m_Cell, m_Cell, m_Cell);
          painter.setPen(QPen(palette().color(QPalette::Window).lightness() < 128 ? Qt::white : Qt::black, 2));
          painter.drawRect(cellRect.adjusted(1, 1, -1, -1));
        }
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (hovered) hovered(AciAt(event->position().toPoint()));
  }
  void leaveEvent(QEvent*) override {
    if (hovered) hovered(0);
  }
  void mousePressEvent(QMouseEvent* event) override {
    const int aci = AciAt(event->position().toPoint());
    if (aci > 0 && picked) picked(aci);
  }

private:
  int AciAt(const QPoint& p) const {
    const int c = p.x() / m_Cell, r = p.y() / m_Cell;
    return c >= 0 && c < m_Columns && r >= 0 && r < m_Rows ? m_At(c, r) : 0;
  }
  int m_Columns, m_Rows, m_Cell;
  std::function<int(int, int)> m_At;
};

// The index palette as AutoCAD lays it out: 24 hues across, the even (full) shades over the odd (pale) ones.
int MainGridAci(int column, int row) {
  const int shade = row < 5 ? row * 2 : (row - 5) * 2 + 1;
  return 10 + column * 10 + shade;
}

}  // namespace

bool PickColorStorage(QWidget* parent, const QString& title, std::string* storage, bool byLayerAndBlock,
                      const ColorStorageCodec& codec) {
  const ColorStorageCodec* outer = g_Codec;
  g_Codec = &codec;
  struct Restore { const ColorStorageCodec* was; ~Restore() { g_Codec = was; } } restore{outer};
  QDialog dialog(parent);
  dialog.setWindowTitle(title);
  std::string chosen = *storage;
  auto* rows = new QVBoxLayout(&dialog);
  auto* columns = new QHBoxLayout;
  rows->addLayout(columns);

  auto* index = new QWidget(&dialog);
  auto* left = new QVBoxLayout(index);
  left->setContentsMargins(0, 0, 0, 0);
  left->setSpacing(6);
  auto* heading = new QLabel("AutoCAD Color Index (ACI)", index);
  heading->setStyleSheet("font-weight:600;");
  left->addWidget(heading);
  auto* grid = new AciSwatches(index, 24, 10, 15, MainGridAci);
  left->addWidget(grid);
  auto* standard = new AciSwatches(index, 9, 1, 19, [](int c, int) { return c + 1; });
  auto* greys = new AciSwatches(index, 6, 1, 19, [](int c, int) { return 250 + c; });
  auto* strip = new QHBoxLayout;
  strip->addWidget(standard);
  strip->addStretch(1);
  strip->addWidget(greys);
  left->addLayout(strip);
  auto* hover = new QLabel(" ", index);
  hover->setStyleSheet(QtApplyAccent("color:@quiet@;", dialog.palette().color(QPalette::Window).lightness() < 128));
  left->addWidget(hover);
  auto* by = new QHBoxLayout;
  QPushButton* byLayer = nullptr;
  QPushButton* byBlock = nullptr;
  if (byLayerAndBlock) {
    byLayer = new QPushButton("ByLayer", index);
    byBlock = new QPushButton("ByBlock", index);
    by->addWidget(byLayer);
    by->addWidget(byBlock);
  }
  by->addStretch(1);
  left->addLayout(by);
  auto* entryRow = new QHBoxLayout;
  entryRow->addWidget(new QLabel("Color:", index));
  auto* entry = new QLineEdit(index);
  entry->setPlaceholderText("index 1-255, a name, #RRGGBB, ByLayer");
  entryRow->addWidget(entry, 1);
  auto* sample = new QLabel(index);
  sample->setFixedSize(46, 22);
  entryRow->addWidget(sample);
  left->addLayout(entryRow);
  left->addStretch(1);
  columns->addWidget(index);

  // The true-colour picker, without its own basic-colour grid: the index palette replaces it.
  auto* trueColor = new QColorDialog(&dialog);
  trueColor->setWindowFlags(Qt::Widget);
  trueColor->setOptions(QColorDialog::NoButtons | QColorDialog::DontUseNativeDialog);
  bool firstWell = true;
  for (QWidget* inner : trueColor->findChildren<QWidget*>()) {
    if (QString(inner->metaObject()->className()) == "QtPrivate::QWellArray" && firstWell) {
      inner->hide();  // basic colours
      firstWell = false;
    }
    if (auto* label = qobject_cast<QLabel*>(inner); label && label->text().contains("Basic colors")) label->hide();
  }
  columns->addWidget(trueColor, 1);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  rows->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  auto* ok = buttons->button(QDialogButtonBox::Ok);

  // The index colour \p value is exactly, or 0: a true colour that matches the palette is that index colour,
  // and AutoCAD names it by its number.
  const auto exactAci = [&](const std::string& value) {
    int aci = 0;
    if (codec.isByLayer(value) || codec.isByBlock(value) || !codec.tryGetAci(value, &aci)) return 0;
    return value.rfind("ACI:", 0) == 0 || AciColor(aci).rgb() == StorageColor(value).rgb() ? aci : 0;
  };
  bool syncing = false;
  const auto show = [&](std::string value, bool fromEntry) {
    const int aci = exactAci(value);
    const bool isIndex = aci > 0;
    if (isIndex) value = codec.fromAci(aci);
    chosen = value;
    ok->setEnabled(true);
    syncing = true;
    grid->selected = standard->selected = greys->selected = isIndex ? aci : 0;
    grid->update();
    standard->update();
    greys->update();
    if (!fromEntry) {
      const QSignalBlocker block(entry);
      entry->setText(codec.isByLayer(value) ? "ByLayer" : codec.isByBlock(value) ? "ByBlock"
                     : isIndex ? QString::number(aci) : StorageColor(value).name().toUpper());
    }
    const QColor color = StorageColor(value);
    sample->setStyleSheet(QString("background:%1; border:1px solid palette(mid);").arg(color.name()));
    if (!codec.isByLayer(value) && !codec.isByBlock(value)) trueColor->setCurrentColor(color);
    syncing = false;
  };
  const auto pickIndex = [&](int aci) { show(codec.fromAci(aci), false); };
  const auto describe = [&](int aci) {
    if (aci <= 0) { hover->setText(" "); return; }
    const QColor c = AciColor(aci);
    hover->setText(QString("Index color: %1    Red, Green, Blue: %2, %3, %4").arg(aci).arg(c.red()).arg(c.green()).arg(c.blue()));
  };
  for (AciSwatches* swatches : {grid, standard, greys}) {
    swatches->picked = pickIndex;
    swatches->hovered = describe;
  }
  if (byLayer) QObject::connect(byLayer, &QPushButton::clicked, &dialog, [&] { show("ByLayer", false); });
  if (byBlock) QObject::connect(byBlock, &QPushButton::clicked, &dialog, [&] { show("ByBlock", false); });
  QObject::connect(entry, &QLineEdit::textEdited, &dialog, [&](const QString& text) {
    std::string typed;
    const bool valid = codec.fromTyped(text.trimmed().toStdString(), &typed) &&
                       (byLayerAndBlock || (!codec.isByLayer(typed) && !codec.isByBlock(typed)));
    ok->setEnabled(valid);
    if (!valid) return;
    show(typed, true);
  });
  QObject::connect(trueColor, &QColorDialog::currentColorChanged, &dialog, [&](const QColor& color) {
    if (syncing || !color.isValid()) return;
    const std::string packed = codec.fromRgbPacked(color.rgb() & 0xFFFFFFu);
    const int aci = exactAci(packed);
    chosen = aci > 0 ? codec.fromAci(aci) : packed;
    ok->setEnabled(true);
    grid->selected = standard->selected = greys->selected = aci;
    grid->update();
    standard->update();
    greys->update();
    const QSignalBlocker block(entry);
    entry->setText(aci > 0 ? QString::number(aci) : color.name().toUpper());
    sample->setStyleSheet(QString("background:%1; border:1px solid palette(mid);").arg(color.name()));
  });

  show(chosen.empty() ? std::string("ACI:7") : chosen, false);
  if (dialog.exec() != QDialog::Accepted) return false;
  *storage = chosen;
  return true;
}
