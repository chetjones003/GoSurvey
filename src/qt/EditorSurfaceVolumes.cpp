// The Volumes window (REQ-073: cut, fill and net between two surfaces, kept current while it is open).
#include "EditorSurfaceUi.hpp"
#include "EditorWindow.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>

#include <algorithm>
#include <cstdlib>

using surfaceui::ListTable;
using surfaceui::Q;

namespace {

constexpr int kRefreshMs = 200;
const QString kNoValue = QStringLiteral("—");

/// Refills \p combo with the drawing's surfaces when they changed, keeping \p id picked.
void SyncSurfaceCombo(QComboBox* combo, const AppCommandState& st, std::uint64_t id) {
  const auto& surfaces = st.drawing.cadSurfaces;
  const auto& attrs = st.drawing.cadSurfaceAttrs;
  QStringList names{"Choose a surface"};
  QList<qulonglong> ids{0};
  for (size_t i = 0; i < surfaces.size() && i < attrs.size(); ++i) {
    if (surfaces[i].isVolumeSurface()) continue;
    names << Q(surfaces[i].name);
    ids << attrs[i].id;
  }
  bool same = combo->count() == names.size();
  for (int i = 0; same && i < names.size(); ++i)
    same = combo->itemText(i) == names[i] && combo->itemData(i).toULongLong() == ids[i];
  const QSignalBlocker quiet(combo);
  if (!same) {
    combo->clear();
    for (int i = 0; i < names.size(); ++i) combo->addItem(names[i], ids[i]);
  }
  combo->setCurrentIndex(static_cast<int>(std::max<qsizetype>(0, ids.indexOf(id))));
}

/// The closed polyline selected in the drawing, or 0.
std::uint64_t SelectedClosedLine(const AppCommandState& st) {
  for (const auto& item : st.selection) {
    if (item.type != SelectedEntity::Type::Polyline || item.index < 0) continue;
    const auto i = static_cast<size_t>(item.index);
    if (i < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[i] &&
        i < st.drawing.userPolylineAttrs.size())
      return st.drawing.userPolylineAttrs[i].id;
  }
  return 0;
}

}  // namespace

void EditorWindow::ShowVolumes() {
  if (auto* open = findChild<QDialog*>("volumesDialog")) {
    open->show();
    open->raise();
    return;
  }
  EnsureEntityIds(m_State);
  auto& dash = m_State.volumeDashboard;
  // Two surfaces need no choosing: the older one is the ground.
  if (dash.baseSurfaceId == 0 && dash.comparisonSurfaceId == 0) {
    std::vector<std::uint64_t> ids;
    for (size_t i = 0; i < m_State.drawing.cadSurfaces.size() && i < m_State.drawing.cadSurfaceAttrs.size(); ++i)
      if (!m_State.drawing.cadSurfaces[i].isVolumeSurface()) ids.push_back(m_State.drawing.cadSurfaceAttrs[i].id);
    if (ids.size() == 2) {
      dash.baseSurfaceId = ids[0];
      dash.comparisonSurfaceId = ids[1];
    }
  }
  dash.open = true;

  auto* dialog = new QDialog(this);
  dialog->setObjectName("volumesDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle("Volumes");
  dialog->resize(560, 470);
  surfaceui::StyleDialog(dialog);
  auto* root = new QVBoxLayout(dialog);
  auto* form = new QFormLayout;
  auto* base = new QComboBox(dialog);
  base->setObjectName("volumesBase");
  auto* comparison = new QComboBox(dialog);
  comparison->setObjectName("volumesComparison");
  form->addRow("Before", base);
  form->addRow("After", comparison);
  auto* limitRow = new QHBoxLayout;
  auto* limit = new QLabel(dialog);
  limit->setObjectName("volumesLimit");
  auto* useLine = new QPushButton("Use selected line", dialog);
  useLine->setObjectName("volumesUseLine");
  useLine->setToolTip("Select a closed polyline in the drawing, then click here to count only the dirt inside it.");
  auto* noLine = new QPushButton("Everywhere", dialog);
  noLine->setObjectName("volumesEverywhere");
  limitRow->addWidget(limit, 1);
  limitRow->addWidget(useLine);
  limitRow->addWidget(noLine);
  form->addRow("Where", limitRow);
  root->addLayout(form);

  auto* result = new QTableWidget(3, 2, dialog);
  result->setObjectName("volumesResult");
  result->setHorizontalHeaderLabels({"Volume", "Area"});
  result->setVerticalHeaderLabels({"Cut", "Fill", "Net"});
  result->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  result->verticalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  result->setEditTriggers(QAbstractItemView::NoEditTriggers);
  result->setSelectionMode(QAbstractItemView::NoSelection);
  result->setFixedHeight(120);
  QFont big = result->font();
  big.setPointSizeF(big.pointSizeF() + 3.0);
  big.setBold(true);
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 2; ++c) {
      auto* cell = new QTableWidgetItem(kNoValue);
      cell->setTextAlignment(Qt::AlignCenter);
      if (c == 0) cell->setFont(big);
      result->setItem(r, c, cell);
    }
  root->addWidget(result);
  auto* status = new QLabel(dialog);
  status->setObjectName("volumesStatus");
  status->setWordWrap(true);
  root->addWidget(status);

  auto* rows = ListTable(dialog, "volumesList", {"Name", "Before", "After", "Cut", "Fill", "Net"});
  rows->setToolTip("Results you kept, to compare one design with another.");
  root->addWidget(rows, 1);

  auto* actions = new QHBoxLayout;
  auto* keep = new QPushButton("Keep Result", dialog);
  keep->setObjectName("volumesKeep");
  keep->setToolTip("Add this result to the list, so the next design can be compared with it.");
  auto* remove = new QPushButton("Remove", dialog);
  remove->setObjectName("volumesRemove");
  auto* surface = new QPushButton("Make Depth Surface", dialog);
  surface->setObjectName("volumesSurface");
  surface->setToolTip("A surface whose elevations are the depth of the dirt, to color or contour like any other.");
  auto* table = new QPushButton("Place Table", dialog);
  table->setObjectName("volumesTable");
  table->setToolTip("Click where these numbers go in the drawing.");
  auto* csv = new QPushButton("Export CSV…", dialog);
  csv->setObjectName("volumesCsv");
  for (auto* button : {keep, remove, surface, table, csv}) actions->addWidget(button);
  root->addLayout(actions);

  const auto refresh = [=] {
    auto& d = m_State.volumeDashboard;
    SyncSurfaceCombo(base, m_State, d.baseSurfaceId);
    SyncSurfaceCombo(comparison, m_State, d.comparisonSurfaceId);
    limit->setText(d.clipEntityId ? "Inside the line you picked" : "Everywhere both surfaces reach");
    noLine->setEnabled(d.clipEntityId != 0);
    useLine->setEnabled(SelectedClosedLine(m_State) != 0);
    const bool chosen = d.baseSurfaceId != 0 && d.comparisonSurfaceId != 0;
    const bool same = chosen && d.baseSurfaceId == d.comparisonSurfaceId;
    std::string why;
    const bool ready = chosen && VolumeDashboardReady(m_State, d.baseSurfaceId, d.comparisonSurfaceId, &why);
    const bool current = ready && !same && d.hasResult && d.resultForRevision == m_State.cadGpuRevision &&
                         d.resultForBaseSurfaceId == d.baseSurfaceId &&
                         d.resultForComparisonSurfaceId == d.comparisonSurfaceId && d.resultForClipEntityId == d.clipEntityId;
    const int units = m_State.drawing.drawingInsUnits, p = m_State.displayLinearPrecision;
    const auto volume = [&](double v) { return Q(FormatVolume(v, units, p)); };
    const auto area = [&](double v) { return Q(FormatLinear(v, p) + " " + AreaUnitLabel(units)); };
    const auto& r = d.lastResult;
    const QStringList cells = current ? QStringList{volume(r.cutFt3), area(r.cutAreaFt2), volume(r.fillFt3), area(r.fillAreaFt2),
                                                    volume(std::abs(r.netFt3)) + (r.netFt3 > 0.0 ? " to bring in" : r.netFt3 < 0.0 ? " to haul away" : ""),
                                                    area(r.commonAreaFt2)}
                                      : QStringList(6, kNoValue);
    for (int i = 0; i < cells.size(); ++i) result->item(i / 2, i % 2)->setText(cells[i]);
    status->setText(!chosen                    ? "Choose the ground before the work, and the ground after it."
                    : same                     ? "Before and After are the same surface."
                    : !ready                   ? "Waiting: " + Q(why) + "."
                    : !current                 ? "Working it out…"
                    : !r.overlapped            ? "These two surfaces do not overlap here."
                                               : "Kept current while this window is open.");
    keep->setEnabled(current && r.overlapped);
    surface->setEnabled(ready && !same && !ActiveDrawingReadOnly());
    const bool anything = m_State.hasLastVolumeResult || !d.rows.empty();
    table->setEnabled(anything && !ActiveDrawingReadOnly());
    csv->setEnabled(anything);
    // Every time, not only when a row is added: a surface can be renamed or deleted while this is open.
    rows->setRowCount(static_cast<int>(d.rows.size()));
    const auto name = [&](std::uint64_t id) {
      const int si = FindSurfaceIndexById(m_State, id);
      return si >= 0 ? Q(m_State.drawing.cadSurfaces[static_cast<size_t>(si)].name) : QString("(deleted)");
    };
    for (size_t i = 0; i < d.rows.size(); ++i) {
      const auto& row = d.rows[i];
      const QStringList text{Q(row.label), name(row.baseSurfaceId), name(row.comparisonSurfaceId),
                             volume(row.result.cutFt3), volume(row.result.fillFt3), volume(row.result.netFt3)};
      for (int c = 0; c < text.size(); ++c) {
        auto* cell = rows->item(static_cast<int>(i), c);
        if (!cell) rows->setItem(static_cast<int>(i), c, cell = new QTableWidgetItem);
        if (cell->text() != text[c]) cell->setText(text[c]);
      }
    }
    remove->setEnabled(rows->currentRow() >= 0);
  };
  const auto pick = [this, refresh](QComboBox* combo, std::uint64_t AppCommandState::VolumeDashboardState::*field) {
    connect(combo, &QComboBox::currentIndexChanged, combo, [this, combo, field, refresh] {
      (m_State.volumeDashboard.*field) = combo->currentData().toULongLong();
      refresh();
    });
  };
  pick(base, &AppCommandState::VolumeDashboardState::baseSurfaceId);
  pick(comparison, &AppCommandState::VolumeDashboardState::comparisonSurfaceId);
  connect(useLine, &QPushButton::clicked, dialog, [this, refresh] {
    m_State.volumeDashboard.clipEntityId = SelectedClosedLine(m_State);
    refresh();
  });
  connect(noLine, &QPushButton::clicked, dialog, [this, refresh] {
    m_State.volumeDashboard.clipEntityId = 0;
    refresh();
  });
  connect(keep, &QPushButton::clicked, dialog, [this, refresh] {
    const auto& kept = m_State.volumeDashboard.rows;
    size_t n = kept.size() + 1;
    const auto taken = [&] {
      return std::any_of(kept.begin(), kept.end(), [&](const auto& row) { return row.label == "Option " + std::to_string(n); });
    };
    while (taken()) ++n;
    Submit("VOLDASH ADD Option " + QString::number(n));
    refresh();
  });
  connect(remove, &QPushButton::clicked, dialog, [this, rows, refresh] {
    if (rows->currentRow() < 0) return;
    Submit("VOLDASH REMOVE " + QString::number(rows->currentRow() + 1));
    refresh();
  });
  connect(surface, &QPushButton::clicked, dialog, [this, base, comparison, status] {
    std::string name = "Depth";
    for (int n = 2; FindSurfaceIndex(m_State, name) >= 0; ++n) name = "Depth (" + std::to_string(n) + ")";
    const auto field = [](const QComboBox* combo) { return Q(StringUtil::commaField(surfaceui::S(combo->currentText()))); };
    Submit("VOLUMESURFACE " + Q(name) + ", " + field(base) + ", " + field(comparison));
    if (FindSurfaceIndex(m_State, name) < 0 && !m_Log.empty()) status->setText(Q(m_Log.back()));
  });
  connect(table, &QPushButton::clicked, dialog, [this] { Submit("VOLTABLE PICK"); });
  connect(csv, &QPushButton::clicked, dialog, [this] { Submit("VOLCSV"); });
  connect(dialog, &QDialog::destroyed, this, [this] { m_State.volumeDashboard.open = false; });

  auto* timer = new QTimer(dialog);
  timer->setInterval(kRefreshMs);
  connect(timer, &QTimer::timeout, dialog, [this, dialog, refresh] {
    if (!m_State.volumeDashboard.open) dialog->close();  // VOLDASH CLOSE, or another drawing
    else refresh();
  });
  timer->start();
  refresh();
  dialog->show();
}
