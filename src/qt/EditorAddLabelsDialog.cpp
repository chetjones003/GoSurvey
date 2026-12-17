// Issue #1816: Annotate > Add Labels, Civil 3D's Add Labels window. Line and Curve > Single Segment
// labels lines with ADDLINELABELS; the other features are listed, as in Civil 3D, but not available yet.
#include "EditorWindow.hpp"
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <algorithm>

namespace {

/// Lists \p names in \p combo; only the entry \p enabled can be chosen.
void FillCombo(QComboBox* combo, const QStringList& names, int enabled) {
  combo->addItems(names);
  if (auto* model = qobject_cast<QStandardItemModel*>(combo->model()))
    for (int i = 0; i < names.size(); ++i)
      if (i != enabled)
        if (QStandardItem* item = model->item(i)) {
          item->setEnabled(false);
          item->setToolTip("Not available yet.");
        }
  combo->setCurrentIndex(enabled);
}

} // namespace

void EditorWindow::ShowAddLabels() {
  if (auto* open = findChild<QDialog*>("addLabelsDialog")) {
    open->show();
    open->raise();
    open->activateWindow();
    return;
  }
  auto* dialog = new QDialog(this);
  dialog->setObjectName("addLabelsDialog");
  dialog->setWindowTitle("Add Labels");
  dialog->setModal(false);
  dialog->setAttribute(Qt::WA_DeleteOnClose);

  auto* feature = new QComboBox(dialog);
  feature->setObjectName("addLabelsFeature");
  FillCombo(feature, {"Note", "Line and Curve", "Alignment", "Parcel", "Profile View", "Section View", "Surface",
                      "Pipe Network", "Pressure Pipe Network", "Intersection", "Survey Figure", "Catchment"}, 1);
  auto* labelType = new QComboBox(dialog);
  labelType->setObjectName("addLabelsType");
  labelType->addItem("Single Segment");
  auto* style = new QComboBox(dialog);
  style->setObjectName("addLabelsLineStyle");
  for (int i = 1; i <= kLineLabelStyleCount; ++i) style->addItem(QString::fromUtf8(LineLabelStyleName(i)), i);
  style->setCurrentIndex(std::max(0, style->findData(m_State.lineLabelStyle)));
  auto* marker = new QComboBox(dialog);
  marker->setObjectName("addLabelsMarker");
  marker->addItem("<none>");
  marker->setEnabled(false);
  auto* prompt = new QComboBox(dialog);
  prompt->setObjectName("addLabelsPromptMethod");
  prompt->addItem("Command Line");
  prompt->setEnabled(false);

  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  form->addRow("Feature:", feature);
  form->addRow("Label type:", labelType);
  form->addRow("Line label style:", style);
  form->addRow("Marker style:", marker);
  form->addRow("Reference text object prompt method:", prompt);

  auto* add = new QPushButton("Add", dialog);
  add->setObjectName("addLabelsAdd");
  add->setDefault(true);
  auto* close = new QPushButton("Close", dialog);
  auto* help = new QPushButton("Help", dialog);
  auto* buttons = new QHBoxLayout;
  buttons->addStretch(1);
  buttons->addWidget(add);
  buttons->addWidget(close);
  buttons->addWidget(help);

  auto* root = new QVBoxLayout(dialog);
  root->setContentsMargins(8, 8, 8, 8);
  root->setSpacing(6);
  root->addLayout(form);
  root->addLayout(buttons);

  connect(add, &QPushButton::clicked, this, [this, dialog, style] {
    // ADDLINELABELS cancels a running command itself, this one included, so Add simply restarts with the
    // style now chosen. Remember the specific session id we started so closing the window only ends it.
    Submit(QString("ADDLINELABELS %1").arg(style->currentData().toInt()));
    const qulonglong started =
        m_State.active == CadCommandKind::AddLineLabels ? static_cast<qulonglong>(m_State.lineLabelSessionId) : 0ull;
    dialog->setProperty("startedLineLabelsSession", started);
  });
  // The running command reads the style at every pick, so a change here applies to the next one.
  connect(style, &QComboBox::currentIndexChanged, this, [this, style] {
    m_State.lineLabelStyle = style->currentData().toInt();
  });
  connect(close, &QPushButton::clicked, dialog, &QDialog::close);
  // Closing ends only the picking session this window started, not an ADDLINELABELS typed on the command line.
  connect(dialog, &QDialog::finished, this, [this, dialog] {
    const std::uint64_t started = static_cast<std::uint64_t>(dialog->property("startedLineLabelsSession").toULongLong());
    if (started != 0 && m_State.active == CadCommandKind::AddLineLabels && m_State.lineLabelSessionId == started) {
      CancelActiveCommand(m_State, m_Log);
      Refresh();
    }
  });
  connect(help, &QPushButton::clicked, this, [this] { ShowContextualHelp("ADDLINELABELS"); });

  dialog->adjustSize();
  dialog->show();
}
