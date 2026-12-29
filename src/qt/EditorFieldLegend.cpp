// Automatic code-driven Drawing Legend dialog (issue #1871).
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

QString LegendUtf8(const std::string& s) {
  return QString::fromUtf8(s.c_str());
}

QString TargetSpaceSummary(const AppCommandState& st) {
  if (st.activeSpaceIndex >= 0 &&
      static_cast<std::size_t>(st.activeSpaceIndex) < st.drawing.paperLayouts.size()) {
    const auto& L = st.drawing.paperLayouts[static_cast<std::size_t>(st.activeSpaceIndex)];
    return QStringLiteral("Target: Paper Space — %1 (%2\" × %3\", sheet inches)")
        .arg(LegendUtf8(L.name))
        .arg(QString::number(L.sheetWidthIn(), 'f', 1))
        .arg(QString::number(L.sheetHeightIn(), 'f', 1));
  }
  const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1.0e-6);
  return QStringLiteral("Target: Model Space (scaled to 1\" = %1 drawing units)")
      .arg(QString::number(mup, 'g', 4));
}

}  // namespace

void EditorWindow::ShowFieldLegendDialog() {
  QDialog dlg(this);
  dlg.setObjectName("fieldLegendDialog");
  dlg.setWindowTitle(QStringLiteral("Automatic Drawing Legend"));
  dlg.resize(620, 560);

  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  dlg.setStyleSheet(QtApplyTheme(QStringLiteral(R"(
    QDialog#fieldLegendDialog { background:@n2/2@; color:@n18@; }
    QFrame[lgCard="true"] {
      background:@n3/1@; border:1px solid @n6/4@; border-radius:8px;
    }
    QLabel[lgTitle="true"] { color:@n19@; font-size:12px; font-weight:600; }
    QLabel[lgMuted="true"] { color:@n12@; font-size:11px; }
    QPushButton[lgPrimary="true"] {
      background:#2563eb; border:1px solid #60a5fa; border-radius:5px;
      padding:6px 14px; color:#ffffff; font-weight:600;
    }
    QPushButton[lgPrimary="true"]:hover { background:#1d4ed8; }
    QPushButton[lgSecondary="true"] {
      background:@n4/2@; border:1px solid @n6/4@; border-radius:5px;
      padding:6px 14px; color:@n19@; font-weight:600;
    }
    QPushButton[lgSecondary="true"]:hover { background:@n5/3@; }
    QPushButton[lgSecondary="true"]:disabled { color:@n10@; }
  )"), dark));

  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(14, 14, 14, 14);
  root->setSpacing(10);

  auto* headerLbl = new QLabel(TargetSpaceSummary(m_State), &dlg);
  headerLbl->setProperty("lgTitle", true);
  root->addWidget(headerLbl);

  auto* subLbl = new QLabel(
      QStringLiteral("Builds a live-updating legend block (F2F_AUTO_LEGEND) from codes actively used in this drawing. "
                     "Updates automatically whenever survey points or Field-to-Finish rebuild."),
      &dlg);
  subLbl->setProperty("lgMuted", true);
  subLbl->setWordWrap(true);
  root->addWidget(subLbl);

  // Card 1: Layout options & non-code toggles
  auto* optCard = new QFrame(&dlg);
  optCard->setProperty("lgCard", true);
  auto* optRow = new QHBoxLayout(optCard);
  optRow->setContentsMargins(12, 10, 12, 10);
  optRow->setSpacing(16);

  auto* leftForm = new QFormLayout();
  leftForm->setSpacing(7);
  const f2f::DrawingLegendOptions initial = m_State.drawing.fieldToFinish.legendOptions;

  auto* titleEdit = new QLineEdit(LegendUtf8(initial.title.empty() ? "LEGEND" : initial.title), optCard);
  titleEdit->setObjectName("fieldLegendTitleEdit");

  auto* colsSpin = new QSpinBox(optCard);
  colsSpin->setObjectName("fieldLegendColsSpin");
  colsSpin->setRange(1, 4);
  colsSpin->setValue(std::clamp(initial.columns, 1, 4));

  auto* sortCombo = new QComboBox(optCard);
  sortCombo->setObjectName("fieldLegendSortCombo");
  sortCombo->addItem(QStringLiteral("By Category"), static_cast<int>(f2f::LegendSortOrder::ByCategory));
  sortCombo->addItem(QStringLiteral("Alphabetical"), static_cast<int>(f2f::LegendSortOrder::Alphabetical));
  sortCombo->setCurrentIndex(initial.sortOrder == f2f::LegendSortOrder::Alphabetical ? 1 : 0);

  auto* headersCheck = new QCheckBox(QStringLiteral("Show category headers"), optCard);
  headersCheck->setObjectName("fieldLegendHeadersCheck");
  headersCheck->setChecked(initial.showCategoryHeaders);

  leftForm->addRow(QStringLiteral("Title:"), titleEdit);
  leftForm->addRow(QStringLiteral("Columns:"), colsSpin);
  leftForm->addRow(QStringLiteral("Order:"), sortCombo);
  leftForm->addRow(QString(), headersCheck);
  optRow->addLayout(leftForm, 1);

  auto* rightCol = new QVBoxLayout();
  rightCol->setSpacing(6);
  auto* extraTitle = new QLabel(QStringLiteral("Optional Non-Code Items"), optCard);
  extraTitle->setProperty("lgTitle", true);
  rightCol->addWidget(extraTitle);

  const f2f::DrawingLegendExtraContext extra = DetectDrawingLegendExtraContext(m_State);
  auto tagDetected = [](const QString& name, bool present) {
    return present ? (name + QStringLiteral("  (detected)")) : (name + QStringLiteral("  (none)"));
  };

  auto* contoursCheck = new QCheckBox(
      tagDetected(QStringLiteral("Surface contours"), extra.hasMajorContours || extra.hasMinorContours), optCard);
  contoursCheck->setObjectName("fieldLegendContoursCheck");
  contoursCheck->setChecked(initial.includeContours);

  auto* pipesCheck = new QCheckBox(
      tagDetected(QStringLiteral("Utility pipes"), extra.hasUtilityPipes), optCard);
  pipesCheck->setObjectName("fieldLegendPipesCheck");
  pipesCheck->setChecked(initial.includeUtilityPipes);

  auto* boundaryCheck = new QCheckBox(
      tagDetected(QStringLiteral("Property / boundary lines"), extra.hasBoundaryLines), optCard);
  boundaryCheck->setObjectName("fieldLegendBoundaryCheck");
  boundaryCheck->setChecked(initial.includeBoundaryLines);

  rightCol->addWidget(contoursCheck);
  rightCol->addWidget(pipesCheck);
  rightCol->addWidget(boundaryCheck);
  rightCol->addStretch(1);
  optRow->addLayout(rightCol, 1);
  root->addWidget(optCard);

  // Card 2: Live preview of active legend rows
  auto* prevCard = new QFrame(&dlg);
  prevCard->setProperty("lgCard", true);
  auto* prevLay = new QVBoxLayout(prevCard);
  prevLay->setContentsMargins(10, 10, 10, 10);
  prevLay->setSpacing(6);

  auto* prevHeader = new QLabel(prevCard);
  prevHeader->setObjectName("fieldLegendPreviewHeader");
  prevHeader->setProperty("lgTitle", true);
  prevLay->addWidget(prevHeader);

  auto* table = new QTableWidget(0, 5, prevCard);
  table->setObjectName("fieldLegendPreviewTable");
  table->setHorizontalHeaderLabels({QStringLiteral("Category"), QStringLiteral("Code"),
                                    QStringLiteral("Sample"), QStringLiteral("Legend Label"),
                                    QStringLiteral("Count")});
  table->verticalHeader()->setVisible(false);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionMode(QAbstractItemView::NoSelection);
  table->setAlternatingRowColors(true);
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
  prevLay->addWidget(table, 1);
  root->addWidget(prevCard, 1);

  auto currentOptions = [&]() -> f2f::DrawingLegendOptions {
    f2f::DrawingLegendOptions o;
    o.title = titleEdit->text().trimmed().toUtf8().toStdString();
    if (o.title.empty()) o.title = "LEGEND";
    o.columns = colsSpin->value();
    o.sortOrder = static_cast<f2f::LegendSortOrder>(sortCombo->currentData().toInt());
    o.showCategoryHeaders = headersCheck->isChecked();
    o.includeContours = contoursCheck->isChecked();
    o.includeUtilityPipes = pipesCheck->isChecked();
    o.includeBoundaryLines = boundaryCheck->isChecked();
    return o;
  };

  auto refreshPreview = [&]() {
    const f2f::DrawingLegendOptions opts = currentOptions();
    headersCheck->setEnabled(opts.sortOrder == f2f::LegendSortOrder::ByCategory);
    const std::vector<f2f::LegendEntry> entries = CollectDrawingLegendEntries(m_State, opts);
    prevHeader->setText(QStringLiteral("Active Legend Entries (%1 row%2)")
                            .arg(entries.size())
                            .arg(entries.size() == 1 ? "" : "s"));
    table->setRowCount(static_cast<int>(entries.size()));
    for (int r = 0; r < static_cast<int>(entries.size()); ++r) {
      const f2f::LegendEntry& e = entries[static_cast<std::size_t>(r)];
      table->setItem(r, 0, new QTableWidgetItem(QString::fromUtf8(f2f::LegendCategoryLabel(e.category))));
      table->setItem(r, 1, new QTableWidgetItem(e.code.empty() ? QStringLiteral("—") : LegendUtf8(e.code)));
      table->setItem(r, 2, new QTableWidgetItem(QString::fromUtf8(f2f::LegendSampleKindLabel(e.sampleKind))));
      table->setItem(r, 3, new QTableWidgetItem(LegendUtf8(e.label)));
      table->setItem(r, 4, new QTableWidgetItem(e.isNonCodeItem ? QStringLiteral("Auto")
                                                                : QString::number(e.usageCount)));
    }
  };

  QObject::connect(titleEdit, &QLineEdit::textChanged, &dlg, [&](const QString&) { refreshPreview(); });
  QObject::connect(colsSpin, qOverload<int>(&QSpinBox::valueChanged), &dlg, [&](int) { refreshPreview(); });
  QObject::connect(sortCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, [&](int) { refreshPreview(); });
  QObject::connect(headersCheck, &QCheckBox::toggled, &dlg, [&](bool) { refreshPreview(); });
  QObject::connect(contoursCheck, &QCheckBox::toggled, &dlg, [&](bool) { refreshPreview(); });
  QObject::connect(pipesCheck, &QCheckBox::toggled, &dlg, [&](bool) { refreshPreview(); });
  QObject::connect(boundaryCheck, &QCheckBox::toggled, &dlg, [&](bool) { refreshPreview(); });

  // Buttons
  auto* btnRow = new QHBoxLayout();
  btnRow->addStretch(1);

  auto* cancelBtn = new QPushButton(QStringLiteral("Close"), &dlg);
  cancelBtn->setProperty("lgSecondary", true);

  auto* updateBtn = new QPushButton(QStringLiteral("Update Existing Legend"), &dlg);
  updateBtn->setObjectName("fieldLegendUpdateBtn");
  updateBtn->setProperty("lgSecondary", true);
  updateBtn->setEnabled(HasPlacedDrawingLegend(m_State));

  auto* placeBtn = new QPushButton(
      HasPlacedDrawingLegend(m_State) ? QStringLiteral("Place Another Legend")
                                      : QStringLiteral("Place Legend in Drawing"),
      &dlg);
  placeBtn->setObjectName("fieldLegendPlaceBtn");
  placeBtn->setProperty("lgPrimary", true);

  btnRow->addWidget(cancelBtn);
  btnRow->addWidget(updateBtn);
  btnRow->addWidget(placeBtn);
  root->addLayout(btnRow);

  QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
  QObject::connect(updateBtn, &QPushButton::clicked, &dlg, [&] {
    if (UpdateDrawingLegendOptions(m_State, currentOptions(), m_Log)) {
      Refresh();
      dlg.accept();
    }
  });
  QObject::connect(placeBtn, &QPushButton::clicked, &dlg, [&] {
    if (PlaceDrawingLegend(m_State, currentOptions(), false, 0.0, 0.0, m_Log)) {
      Refresh();
      dlg.accept();
    }
  });

  refreshPreview();
  dlg.exec();
}
