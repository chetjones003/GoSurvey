// The Crossing Breaklines window: SURFCROSSBL as a list with buttons.
#include "EditorSurfaceUi.hpp"
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <QHBoxLayout>
#include <QPushButton>

#include <algorithm>
#include <cmath>

using surfaceui::ListTable;
using surfaceui::Q;

namespace f2f = GoSurvey::Survey::f2f;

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
      Submit(Q("SURFCROSSBL " + StringUtil::commaField(m_State.drawing.cadSurfaces[static_cast<size_t>(si)].name) + ", RESOLVE, ") +
             QString::number(at(0), 'f', 6) + ", " + QString::number(at(1), 'f', 6) + ", " + button->text().toUpper());
      refresh();
    });
  refresh();
  dialog->show();
}
