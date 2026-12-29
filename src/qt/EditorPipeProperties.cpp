// Properties palette: the size, class, wall and piping system of the selected pipe runs. Each field runs the command
// a user would type (PIPEPROP, PIPESYS), so the checks and undo are the command line's.
#include "EditorSurfaceUi.hpp"
#include "EditorWindow.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QTimer>

#include <algorithm>
#include <cmath>

using surfaceui::Q;

namespace {
const QString kVaries = QStringLiteral("*VARIES*");
const QString kNoSystem = QStringLiteral("None");
const QString kNoClass = QStringLiteral("Unspecified");

/// The one value all of \p values share, or \ref kVaries.
QString Shared(const QStringList& values) {
  return values.isEmpty() ? QString() : values.count(values.front()) == values.size() ? values.front() : kVaries;
}
}  // namespace

void EditorWindow::AddPipeRunProperties(const std::vector<int>& runs, QWidget* body,
                                        const std::function<void(const QString&, QWidget*)>& addRow) {
  const auto& drawing = m_State.drawing;
  QStringList sizes, classes, walls, systems;
  for (int i : runs) {
    if (i < 0 || static_cast<size_t>(i) >= drawing.cadPipeRuns.size()) return;
    const CadPipeRun& run = drawing.cadPipeRuns[static_cast<size_t>(i)];
    double wallFeet = 0.0;
    (void)CadPipeRunWallThicknessFeet(run, &wallFeet);  // an unknown wall shows as 0
    sizes << Q(run.nominalSize);
    classes << (run.pressureClassTag.empty() ? kNoClass : Q(run.pressureClassTag));
    walls << QString::number(wallFeet * 12.0, 'f', 3);
    QString system = kNoSystem;
    for (const CadPipingSystem& s : drawing.cadPipingSystems)
      if (std::count(s.pipeRunIndices.begin(), s.pipeRunIndices.end(), i)) system = Q(s.name);
    systems << system;
  }
  const QString size = Shared(sizes), cls = Shared(classes), wall = Shared(walls), system = Shared(systems);
  const bool editable = !ActiveDrawingReadOnly();
  // PIPEPROP sets a run's size and class together, so one can only be changed while the other is the same throughout.
  const auto combo = [&](const char* name, QStringList items, const QString& shown, bool enabled) {
    auto* box = new QComboBox(body);
    box->setObjectName(name);
    if (!items.contains(shown)) items.prepend(shown);
    box->addItems(items);
    box->setCurrentText(shown);
    box->setEnabled(editable && enabled);
    return box;
  };
  // The panel is rebuilt by the command, so the command runs after the field's own signal has finished.
  const auto run = [this](const QStringList& commands) {
    QTimer::singleShot(0, this, [this, commands] {
      if (ActiveDrawingReadOnly()) return;
      for (const QString& command : commands) Submit(command);
    });
  };
  const auto classArg = [](const QString& c) { return c == kNoClass ? QString() : " " + c; };

  QStringList allSizes;
  for (const CadPipeNpsEntry& entry : kCadPipeNpsTable) allSizes << QString::number(entry.nps) + "in";
  auto* sizeBox = combo("propPipeRunSize", allSizes, size, cls != kVaries);
  connect(sizeBox, &QComboBox::textActivated, this, [=](const QString& picked) {
    if (picked != size && picked != kVaries) run({"PIPEPROP " + picked + classArg(cls)});
  });
  addRow("Nominal size", sizeBox);

  auto* classBox = combo("propPipeRunClass", {kNoClass, "CS150", "CS300"}, cls, size != kVaries);
  connect(classBox, &QComboBox::textActivated, this, [=](const QString& picked) {
    if (picked != cls && picked != kVaries) run({"PIPEPROP " + size + classArg(picked)});
  });
  addRow("Pressure class", classBox);

  auto* wallEdit = new QLineEdit(wall, body);
  wallEdit->setObjectName("propPipeRunWall");
  wallEdit->setAlignment(Qt::AlignRight);
  wallEdit->setEnabled(editable && size != kVaries && cls != kVaries);
  connect(wallEdit, &QLineEdit::editingFinished, this, [=] {
    const QString typed = wallEdit->text().trimmed();
    bool ok = false;
    const double inches = typed.toDouble(&ok);
    if (typed == wall) return;
    if (!ok || !std::isfinite(inches)) {
      wallEdit->setText(wall);
      return;
    }
    run({"PIPEPROP " + size + classArg(cls) + " " + typed});
  });
  addRow("Wall thickness (in)", wallEdit);

  // What a scan gave (issue #1953). Choosing a size above drops it.
  QStringList measured;
  for (int i : runs)
    if (const double od = drawing.cadPipeRuns[static_cast<size_t>(i)].measuredOdIn; od > 0.0) measured << Q(FormatLinear(od, 2));
  if (measured.size() == static_cast<qsizetype>(runs.size())) {
    auto* od = new QLabel(Shared(measured), body);
    od->setObjectName("propPipeRunMeasured");
    od->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    od->setToolTip("The outside diameter measured on the scan, which it is drawn at. Choosing another nominal size draws it at that size instead.");
    addRow("Measured OD (in)", od);
  }

  // Pick a system, or type the name of a new one.
  QStringList names{kNoSystem};
  for (const CadPipingSystem& s : drawing.cadPipingSystems) names << Q(s.name);
  auto* systemBox = combo("propPipeRunSystem", names, system, true);
  systemBox->setEditable(true);
  systemBox->setInsertPolicy(QComboBox::NoInsert);
  systemBox->setCurrentText(system);
  systemBox->lineEdit()->setObjectName("propPipeRunSystemName");
  systemBox->setToolTip("The piping system these runs belong to. Pick one, or type a new name and press Enter.");
  const auto setSystem = [=](const QString& picked) {
    const QString name = picked.trimmed();
    if (name.isEmpty() || name == system || name == kVaries) return;
    if (name == kNoSystem) {
      QStringList leave;
      for (const QString& s : systems)
        if (s != kNoSystem && !leave.contains("PIPESYS REMOVE " + s)) leave << "PIPESYS REMOVE " + s;
      run(leave);
    } else if (names.contains(name)) {
      run({"PIPESYS ADD " + name});
    } else {
      run({"PIPESYS NEW " + name, "PIPESYS ADD " + name});
    }
  };
  connect(systemBox, &QComboBox::textActivated, this, setSystem);
  // Enter on a name in the list is a pick, which textActivated has already reported.
  connect(systemBox->lineEdit(), &QLineEdit::returnPressed, this, [=] {
    if (systemBox->findText(systemBox->currentText(), Qt::MatchFixedString) < 0) setSystem(systemBox->currentText());
  });
  addRow("Piping system", systemBox);
}
