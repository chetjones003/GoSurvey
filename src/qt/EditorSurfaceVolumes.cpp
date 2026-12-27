// The Volumes window (REQ-073: cut, fill and net between two surfaces, kept current while it is open) and the
// Crossing Breaklines window (SURFCROSSBL as a list with buttons).
#include "CadSurfaceEdit.hpp"
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <GoSurvey/Core/NumFormat.hpp>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>

#include <cstdlib>
#include <functional>

using surfaceui::Q;
using surfaceui::S;

namespace f2f = GoSurvey::Survey::f2f;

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

QTableWidget* ListTable(QWidget* parent, const char* name, const QStringList& headers) {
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
    const bool current = ready && !same && d.hasResult && d.resultForBaseSurfaceId == d.baseSurfaceId &&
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
    if (rows->rowCount() != static_cast<int>(d.rows.size())) {
      rows->setRowCount(static_cast<int>(d.rows.size()));
      const auto name = [&](std::uint64_t id) {
        const int si = FindSurfaceIndexById(m_State, id);
        return si >= 0 ? Q(m_State.drawing.cadSurfaces[static_cast<size_t>(si)].name) : QString("(deleted)");
      };
      for (size_t i = 0; i < d.rows.size(); ++i) {
        const auto& row = d.rows[i];
        const QStringList text{Q(row.label), name(row.baseSurfaceId), name(row.comparisonSurfaceId),
                               volume(row.result.cutFt3), volume(row.result.fillFt3), volume(row.result.netFt3)};
        for (int c = 0; c < text.size(); ++c) rows->setItem(static_cast<int>(i), c, new QTableWidgetItem(text[c]));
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
    Submit("VOLDASH ADD Option " + QString::number(m_State.volumeDashboard.rows.size() + 1));
    refresh();
  });
  connect(remove, &QPushButton::clicked, dialog, [this, rows, refresh] {
    const int at = rows->currentRow();
    auto& kept = m_State.volumeDashboard.rows;
    if (at < 0 || static_cast<size_t>(at) >= kept.size()) return;
    kept.erase(kept.begin() + at);
    refresh();
  });
  connect(surface, &QPushButton::clicked, dialog, [this, base, comparison, status] {
    std::string name = "Depth";
    for (int n = 2; FindSurfaceIndex(m_State, name) >= 0; ++n) name = "Depth (" + std::to_string(n) + ")";
    const size_t before = m_Log.size();
    if (surfedit::CreateVolumeFromParents(m_State, name, S(base->currentText()), S(comparison->currentText()), m_Log) < 0 &&
        m_Log.size() > before)
      status->setText(Q(m_Log.back()));
    Refresh();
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

void EditorWindow::ShowSurfaceCrossings(int surfaceIndex) {
  if (surfaceIndex < 0 || static_cast<size_t>(surfaceIndex) >= m_State.drawing.cadSurfaces.size()) return;
  EnsureEntityIds(m_State);
  if (auto* open = findChild<QDialog*>("surfaceCrossingsDialog")) delete open;
  const std::uint64_t id = m_State.drawing.cadSurfaceAttrs[static_cast<size_t>(surfaceIndex)].id;
  auto* dialog = new QDialog(this);
  dialog->setObjectName("surfaceCrossingsDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle("Crossing Breaklines - " + Q(m_State.drawing.cadSurfaces[static_cast<size_t>(surfaceIndex)].name));
  dialog->resize(560, 320);
  auto* root = new QVBoxLayout(dialog);
  auto* summary = new QLabel(dialog);
  summary->setObjectName("surfaceCrossingsSummary");
  summary->setWordWrap(true);
  root->addWidget(summary);
  auto* rows = ListTable(dialog, "surfaceCrossingsList", {"Easting", "Northing", "First line", "Second line", "Apart"});
  root->addWidget(rows, 1);
  auto* actions = new QHBoxLayout;
  auto* zoom = new QPushButton("Zoom To", dialog);
  zoom->setObjectName("surfaceCrossingsZoom");
  actions->addWidget(zoom);
  actions->addStretch(1);
  actions->addWidget(new QLabel("Use the", dialog));
  std::vector<QPushButton*> fixes;
  for (const char* word : {"Higher", "Lower", "Average"}) {
    auto* button = new QPushButton(word, dialog);
    button->setObjectName(QString("surfaceCrossings") + word);
    actions->addWidget(button);
    fixes.push_back(button);
  }
  root->addLayout(actions);

  const auto surfaceNow = [this, id] { return FindSurfaceIndexById(m_State, id); };
  const auto refresh = [=] {
    const int si = surfaceNow();
    const auto found = si >= 0 ? SurfaceCrossingRows(m_State, static_cast<size_t>(si)) : std::vector<SurfaceCrossingRow>{};
    const int p = m_State.displayLinearPrecision, keepRow = std::max(0, rows->currentRow());
    rows->setRowCount(static_cast<int>(found.size()));
    for (size_t i = 0; i < found.size(); ++i) {
      const auto& row = found[i];
      const double values[] = {row.x, row.y, row.zA, row.zB, std::abs(row.zA - row.zB)};
      for (int c = 0; c < 5; ++c) {
        auto* cell = new QTableWidgetItem(Q(FormatLinear(values[c], p)));
        cell->setData(Qt::UserRole, values[c]);
        rows->setItem(static_cast<int>(i), c, cell);
      }
    }
    if (!found.empty()) rows->selectRow(std::min(keepRow, static_cast<int>(found.size()) - 1));
    summary->setText(found.empty() ? QString("No breaklines cross at different elevations. Nothing to settle.")
                                   : QString("%1 place(s) where two breaklines cross and disagree about the elevation. "
                                             "Pick one, and say which elevation the surface uses. Your lines are not changed.")
                                         .arg(found.size()));
    zoom->setEnabled(!found.empty());
    for (auto* button : fixes) button->setEnabled(!found.empty() && !ActiveDrawingReadOnly());
  };
  const auto at = [rows](int column) {
    const auto* cell = rows->item(rows->currentRow(), column);
    return cell ? cell->data(Qt::UserRole).toDouble() : 0.0;
  };
  const auto zoomTo = [this, rows, at] {
    if (rows->currentRow() < 0) return;
    f2f::FieldReviewItem here;  // the same framing Field Review gives a crossing
    here.kind = f2f::ReviewIssueKind::CrossingBreaklines;
    here.x = at(0) - m_State.drawing.worldDocumentOriginX;
    here.y = at(1) - m_State.drawing.worldDocumentOriginY;
    const float aspect = m_Viewport && m_Viewport->height() > 0
                             ? static_cast<float>(m_Viewport->width()) / static_cast<float>(m_Viewport->height()) : 1.6f;
    FocusFieldReviewItem(m_State, here, aspect);
    if (m_Viewport) m_Viewport->update();
  };
  connect(zoom, &QPushButton::clicked, dialog, zoomTo);
  connect(rows, &QTableWidget::cellDoubleClicked, dialog, zoomTo);
  for (auto* button : fixes)
    connect(button, &QPushButton::clicked, dialog, [this, button, rows, at, surfaceNow, refresh] {
      const int si = surfaceNow();
      if (si < 0 || rows->currentRow() < 0) return;
      Submit(Q("SURFCROSSBL " + m_State.drawing.cadSurfaces[static_cast<size_t>(si)].name + ", RESOLVE, ") +
             QString::number(at(0), 'f', 6) + ", " + QString::number(at(1), 'f', 6) + ", " + button->text().toUpper());
      refresh();
    });
  refresh();
  dialog->show();
}
