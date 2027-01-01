#pragma once
// Shared widgets for the Qt surface dialogs (issue #893): colour / linetype / lineweight pickers, the
// banner, and the dialog look. Internal to src/qt — the dialogs themselves live in EditorSurfaces.cpp,
// EditorSurfaceManager.cpp and EditorSurfaceStyles.cpp.

#include "GoSurvey/Document/CadUiStyleWidgets.hpp"
#include "QtTheme.hpp"

#include <QColor>
#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QPalette>
#include <QString>
#include <QTableWidget>
#include <QVBoxLayout>

#include <string>

namespace surfaceui {

inline QString Q(const std::string& s) { return QString::fromUtf8(s.c_str()); }
inline std::string S(const QString& s) { return s.toUtf8().toStdString(); }

/// The colour a stored value resolves to for a swatch. ByLayer has no colour of its own, so it is grey.
inline QColor StorageColor(const std::string& storage) {
  for (const auto& preset : kNamedColors)
    if (storage == preset.storage && storage != "ByLayer")
      return QColor::fromRgbF(preset.r, preset.g, preset.b);
  if (storage.size() == 7 && storage[0] == '#') {
    const QColor parsed(Q(storage));
    if (parsed.isValid()) return parsed;
  }
  return QColor(150, 150, 150);
}

inline QIcon Swatch(const std::string& storage) {
  QPixmap pixmap(16, 12);
  pixmap.fill(StorageColor(storage));
  return QIcon(pixmap);
}

inline constexpr const char* kCustomColorSentinel = "__custom__";

/// Fills \p combo with the named colour presets (item data = stored value) and selects \p current. A
/// stored `#RRGGBB` that is not a preset gets its own item, so opening the dialog never loses it.
inline void FillColorCombo(QComboBox* combo, const std::string& current, bool allowCustom = false) {
  combo->clear();
  int selected = -1;
  for (const auto& preset : kNamedColors) {
    combo->addItem(Swatch(preset.storage), preset.label, Q(preset.storage));
    if (current == preset.storage) selected = combo->count() - 1;
  }
  if (selected < 0) {
    combo->addItem(Swatch(current), Q(current), Q(current));
    selected = combo->count() - 1;
  }
  if (allowCustom) {
    combo->addItem("Custom color...", QString::fromLatin1(kCustomColorSentinel));
  }
  combo->setCurrentIndex(selected);
}

inline void FillLinetypeCombo(QComboBox* combo, const std::string& current) {
  combo->clear();
  int selected = 0;
  for (int i = 0; i < kEntityLinetypeCount; ++i) {
    combo->addItem(kEntityLinetypeLabels[i], Q(kEntityLinetypeStorage[i]));
    if (current == kEntityLinetypeStorage[i]) selected = i;
  }
  combo->setCurrentIndex(selected);
}

inline void FillLineweightCombo(QComboBox* combo, float currentMm) {
  combo->clear();
  for (int i = 0; i < kUiLineweightPresetCount; ++i) {
    char label[64];
    SnprintLineweightPresetLabel(label, sizeof(label), kUiLineweightMmPresets[i], false);
    combo->addItem(label, static_cast<double>(kUiLineweightMmPresets[i]));
  }
  combo->setCurrentIndex(LineweightPresetIndexFromMm(currentMm));
}

/// The dialog title strip: a title and one line saying what the dialog edits.
inline QLabel* AddBanner(QVBoxLayout* root, QWidget* parent, const QString& title, const QString& subtitle) {
  auto* banner = new QLabel(QString("<div style='font-size:15pt;font-weight:600'>%1</div><div>%2</div>")
                                .arg(title.toHtmlEscaped(), subtitle.toHtmlEscaped()), parent);
  banner->setObjectName("surfaceBanner");
  banner->setTextFormat(Qt::RichText);
  banner->setWordWrap(true);
  root->addWidget(banner);
  return banner;
}

/// The look of every surface dialog: the title in a card like the ones below it.
inline void StyleDialog(QDialog* dialog) {
  const bool dark = dialog->palette().color(QPalette::Window).lightness() < 128;
  dialog->setStyleSheet("QLabel#surfaceBanner { " + QtCardRules(dark) + " padding:8px 12px; }");
}

/// An empty read-only list, one row picked at a time.
inline QTableWidget* ListTable(QWidget* parent, const char* name, const QStringList& headers) {
  auto* table = new QTableWidget(0, static_cast<int>(headers.size()), parent);
  table->setObjectName(name);
  table->setHorizontalHeaderLabels(headers);
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  return table;
}

}  // namespace surfaceui
