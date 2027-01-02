#include "EditorWindow.hpp"
#include "EditorLayerManager.hpp"
#include "EditorViewport.hpp"
#include "QtTheme.hpp"
#include "update/UpdateService.hpp"
#include "telemetry/TelemetryService.hpp"  // ~EditorWindow owns the in-flight ping
#include "ProjectSettings.hpp"
#include "ProjectPoints.hpp"
#include "ProjectWarnings.hpp"
#include "ProjectAddFlow.hpp"
#include "ProjectFiles.hpp"
#include "NewProjectDialog.hpp"
#include "OpenPackDialog.hpp"
#include "ShareProjectDialog.hpp"
#include "CompanyLogo.hpp"
#include "ProjectHomePage.hpp"
#include "ProjectPack.hpp"
#include "TurnoverDialog.hpp"
#include "ProjectWarnings.hpp"
#include "io/src/ProjectFiles.hpp"
#include "io/src/ProjectPack.hpp"
#include "io/src/ProjectTurnover.hpp"
#include "RecentDrawings.hpp"
#include "AppPaths.hpp"
#include "GoSurvey/Survey/CoordinateSystems.hpp"
#include <QApplication>
#include <QDateTime>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFrame>
#include <QPalette>
#include <QComboBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <QFile>
#include <QFileInfo>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPlainTextEdit>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <set>

namespace {
double Now() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::filesystem::path RecentProjectStorePath() {
  const auto dir = UserDataDirectory();
  return (dir.empty() ? std::filesystem::path(".") : dir) / "gosurvey-recent-projects.json";
}
void NoteRecentProject(const std::filesystem::path& path) {
  std::error_code ec;
  const auto absolute = std::filesystem::absolute(path, ec);
  const auto& stored = ec ? path : absolute;
  const auto utf8 = QString::fromStdWString(stored.wstring()).toUtf8().toStdString();
  recent::Note(RecentProjectStorePath(), utf8, "", QDateTime::currentSecsSinceEpoch());
}
enum class LockChoice : std::uint8_t { Cancel, ReadOnly, TakeOver };

QString LockWhen(std::int64_t unix) {
  if (unix <= 0) return "an unknown time";
  return QDateTime::fromSecsSinceEpoch(unix).toString("yyyy-MM-dd HH:mm");
}

/// REQ-382 clauses 2-3: the project is held by another editor. Says who, whether the lock looks left
/// over from a crash, and offers Open read-only, Take over, or Cancel (Esc). Take over is the stale
/// takeover; for a live holder it carries the explicit warning that their unsaved work can be lost.
LockChoice AskLockedProject(QWidget* parent, const QString& projectName, const gsproj::LockInfo& holder, bool stale) {
  const QString who = holder.user.empty() ? QString("someone") : QString::fromUtf8(holder.user.c_str());
  const QString where = holder.machine.empty() ? QString() : QString(" on %1").arg(QString::fromUtf8(holder.machine.c_str()));
  const bool dark = parent->palette().color(QPalette::Window).lightness() < 128;
  const QString amber = QtAccentFor(dark).warn;
  const QString border = QtNeutral(dark, 7, 5);
  const QString cardFill = QtNeutral(dark, 5, 1);

  QDialog dialog(parent);
  dialog.setObjectName("projectLockDialog");
  dialog.setWindowTitle("Project in use");
  dialog.setWindowModality(Qt::ApplicationModal);
  dialog.setMinimumWidth(620);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(10, 8, 10, 8);
  layout->setSpacing(6);

  auto label = [&](const QString& text, const char* name) {
    auto* value = new QLabel(text, &dialog);
    value->setObjectName(name);
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return value;
  };
  auto button = [&](const char* name, const QString& text, bool primary) {
    auto* value = new QPushButton(text, &dialog);
    value->setObjectName(name);
    value->setMinimumHeight(24);
    if (primary) {
      value->setDefault(true);
      value->setProperty("primaryAction", true);
    }
    return value;
  };
  auto* headline = label(QString("“%1” is being edited by %2%3").arg(projectName, who, where), "projectLockHeadline");
  QFont headlineFont = headline->font();
  headlineFont.setPointSize(14);
  headlineFont.setBold(true);
  headline->setFont(headlineFont);
  auto* since = label(QString("Since %1.").arg(LockWhen(holder.sinceUnix)), "projectLockSince");
  auto* staleNote = label("That program is no longer running, so the lock looks left over from a crash.", "projectLockStale");
  staleNote->setStyleSheet(QString("font-weight:600;color:%1;").arg(amber));
  staleNote->setVisible(stale);
  auto* readOnlyText = label("<b>Open read-only</b> lets you view and print but not change the project.", "projectLockReadOnlyText");
  readOnlyText->setTextFormat(Qt::RichText);
  auto* takeOverText = label(
      stale ? "<b>Take over</b> removes the leftover lock and makes you the editor."
            : "<b>Take over anyway</b> makes you the editor. Only do this if you are sure the other person is "
              "not editing: their unsaved work in this project could be overwritten.",
      "projectLockTakeOverText");
  takeOverText->setTextFormat(Qt::RichText);
  auto* readOnly = button("projectLockReadOnly", "Open read-only", true);
  auto* takeOver = button("projectLockTakeOver", stale ? "Take over (stale lock)" : "Take over anyway", false);
  auto* cancel = button("projectLockCancel", "Cancel", false);

  auto card = [&](const char* name, const QString& title, const QString& tag, bool recommended) {
    auto* frame = new QFrame(&dialog);
    frame->setObjectName(name);
    frame->setStyleSheet(QString("QFrame#%1 { background:%2; border:%3; border-radius:6px; }")
                             .arg(name, cardFill, recommended ? QString("2px solid %1").arg(QtAccentFor(dark).strong) : "1px solid " + border));
    auto* box = new QVBoxLayout(frame);
    box->setContentsMargins(8, 6, 8, 6);
    box->setSpacing(6);
    auto* titleLabel = new QLabel(title, frame);
    titleLabel->setStyleSheet("font-size:14px;font-weight:600;");
    box->addWidget(titleLabel);
    auto* tagLabel = new QLabel(tag, frame);
    tagLabel->setStyleSheet(QString("font-size:11px;font-weight:600;color:%1;").arg(recommended ? QString(QtAccentFor(dark).strong) : amber));
    box->addWidget(tagLabel);
    return box;
  };
  auto* readOnlyBox = card("projectLockReadOnlyCard", "Open read-only", "SAFE — nothing can be overwritten", true);
  readOnlyBox->addWidget(readOnlyText);
  readOnlyBox->addStretch();
  readOnlyBox->addWidget(readOnly);
  auto* takeOverBox = card("projectLockTakeOverCard", "Take over", stale ? "LEFT OVER FROM A CRASH" : "ONLY IF THEY ARE NOT EDITING", false);
  takeOverBox->addWidget(takeOverText);
  takeOverBox->addStretch();
  takeOverBox->addWidget(takeOver);
  auto* cards = new QHBoxLayout;
  cards->setSpacing(8);
  cards->addWidget(readOnlyBox->parentWidget());
  cards->addWidget(takeOverBox->parentWidget());
  auto* footer = new QHBoxLayout;
  footer->addStretch();
  footer->addWidget(cancel);
  layout->addWidget(headline);
  layout->addWidget(since);
  layout->addWidget(staleNote);
  layout->addLayout(cards);
  layout->addLayout(footer);

  LockChoice choice = LockChoice::Cancel;  // Esc and the window close button are Cancel
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(readOnly, &QPushButton::clicked, &dialog, [&] { choice = LockChoice::ReadOnly; dialog.accept(); });
  QObject::connect(takeOver, &QPushButton::clicked, &dialog, [&] { choice = LockChoice::TakeOver; dialog.accept(); });
  dialog.exec();
  return choice;
}
}

EditorWindow::~EditorWindow() {
  if (auto* setupsDock = findChild<QDockWidget*>("scannerSetupsDock")) {
    m_Viewport->setupMarkerClicked = {};
    setupsDock->disconnect();
    delete setupsDock;
  }
  if (auto* replayDock = findChild<QDockWidget*>("fieldReplayDock")) {
    replayDock->disconnect();
    delete replayDock;
  }
  if (auto* covDock = findChild<QDockWidget*>("surfaceCoverageDock")) {
    covDock->disconnect();
    delete covDock;
  }
  if (qApp) qApp->removeEventFilter(this);
  for (auto& session : m_State.openProjects) {
    FlushProjectPointDb(session, m_Log);
    if (!session.readOnly) gsproj::Release(session.project.file, session.me);
  }
}

std::uint32_t EditorWindow::OpenProject(const QString& path, bool showHome) {
  if (showHome && RefuseDrawingChangeDuringBlockEdit("Open project")) return 0;
  const std::filesystem::path file(path.toStdWString());
  for (const auto& session : m_State.openProjects) {
    std::error_code ec;
    if (!std::filesystem::equivalent(session.project.file, file, ec)) continue;
    NoteRecentProject(session.project.file);
    RefreshRecentProjects();
    const auto open = session.uid;
    if (showHome) ShowProjectHome(open);
    return open;
  }
  AppCommandState::ProjectSession session;
  std::string error;
  if (!gsproj::Load(file, &session.project, &error)) {
    QMessageBox::warning(this, "Open project", QString::fromUtf8(error.c_str()));
    return 0;
  }
  session.settings = std::make_shared<ProjectSettings>();
  if (!ParseProjectSettings(session.project.settingsJson, session.settings.get(), &error)) {
    QMessageBox::warning(this, "Project settings", QString::fromUtf8(error.c_str()));
    return 0;
  }
  session.me.user = qEnvironmentVariable("USERNAME").toUtf8().toStdString();
  session.me.machine = qEnvironmentVariable("COMPUTERNAME").toUtf8().toStdString();
  session.me.pid = static_cast<std::uint32_t>(QApplication::applicationPid());
  session.me.sinceUnix = QDateTime::currentSecsSinceEpoch();
  gsproj::LockInfo holder;
  if (gsproj::TryAcquire(session.project.file, session.me, &holder) != gsproj::LockResult::Acquired) {
    const bool stale = gsproj::IsStale(holder, session.me, gsproj::ProcessIsRunning);
    const auto choice = AskLockedProject(this, QString::fromUtf8(session.project.name.c_str()), holder, stale);
    if (choice == LockChoice::Cancel) return 0;
    if (choice == LockChoice::ReadOnly) {
      session.readOnly = true;
    } else if (!gsproj::TakeOver(session.project.file, session.me)) {
      QMessageBox::warning(this, "Project in use",
          QString("Could not take over the project lock for %1.").arg(QString::fromUtf8(session.project.name.c_str())));
      return 0;
    }
  }
  session.uid = m_State.nextProjectUid++;
  const auto uid = session.uid;
  OpenProjectPointDb(session, m_Log);
  NoteRecentProject(session.project.file);
  m_State.openProjects.push_back(std::move(session));
  RefreshProjects();
  RefreshRecentProjects();
  if (showHome) ShowProjectHome(uid);
  else Refresh();
  return uid;
}

void EditorWindow::ShowAddDrawing(std::uint32_t projectUid, const QString& selectedPath) {
  const auto session = std::find_if(m_State.openProjects.begin(), m_State.openProjects.end(),
      [projectUid](const auto& value) { return value.uid == projectUid; });
  if (session == m_State.openProjects.end()) {
    QMessageBox::warning(this, "Add Drawing to Project", "The project is no longer open.");
    return;
  }
  if (session->readOnly) {
    QMessageBox::warning(this, "Add Drawing to Project", "This project is read-only. No drawing can be added.");
    return;
  }
  QString sourcePath = selectedPath;
  if (sourcePath.isEmpty())
    sourcePath = QtFilePicker::getOpenFileName(this, "Choose drawing to add", {}, "Drawings (*.dwg)");
  if (sourcePath.isEmpty()) return;

  AddDrawingPlan plan;
  PrepareAddDrawing(m_State, projectUid, sourcePath.toUtf8().toStdString(), &plan, m_Log);
  if (!plan.error.empty()) {
    QMessageBox::warning(this, "Add Drawing to Project", QString::fromUtf8(plan.error.c_str()));
    return;
  }

  QDialog dialog(this);
  dialog.setObjectName("addDrawingDialog");
  dialog.setWindowTitle("Add Drawing to Project");
  dialog.setMinimumWidth(780);
  auto* root = new QVBoxLayout(&dialog);
  auto* steps = new QLabel("1  Drawing     ›     2  Align     ›     3  Points     ›     4  Confirm", &dialog);
  steps->setObjectName("addDrawingSteps");
  steps->setTextFormat(Qt::RichText);
  steps->setStyleSheet("font-size: 13px; padding: 3px;");
  root->addWidget(steps);
  auto* stack = new QStackedWidget(&dialog);
  stack->setObjectName("addDrawingPages");
  root->addWidget(stack, 1);

  auto* alignPage = new QWidget(stack);
  auto* align = new QVBoxLayout(alignPage);
  auto* source = new QLabel(QString("<b>%1</b><br>%2").arg(QFileInfo(sourcePath).fileName(), sourcePath.toHtmlEscaped()), alignPage);
  source->setObjectName("addDrawingSource"); source->setTextFormat(Qt::RichText); source->setWordWrap(true);
  align->addWidget(source);
  auto* alignTitle = new QLabel("Coordinate alignment", alignPage); alignTitle->setStyleSheet("font-size: 16px; font-weight: 600;");
  align->addWidget(alignTitle);
  auto* alignment = new QLabel(alignPage); alignment->setObjectName("addDrawingAlignment"); alignment->setWordWrap(true);
  auto refreshAlignment = [&] {
    const QString losses = QString::fromStdString(plan.ConversionLosses());
    if (!plan.conversion.Needed()) {
      alignment->setText("This drawing already matches the project's coordinate system and units.");
      QtSetTone(alignment, "good");
    } else if (plan.converted) {
      alignment->setText(QString("Converted copy to the project's coordinate system and units. Estimated leftover error at the drawing extents: %1 m.")
          .arg(plan.conversion.residualMeters, 0, 'f', 4) + (losses.isEmpty() ? QString() : "\n\nThe copy leaves out " + losses + "."));
      QtSetTone(alignment, losses.isEmpty() ? "good" : "warning");
    } else {
      QString text = "The drawing differs from the project:";
      if (plan.conversion.unitsDiffer) text += "\n• Linear units differ";
      if (plan.conversion.zoneDiffers) text += "\n• Coordinate systems differ";
      if (!plan.blockers.empty()) {
        text += "\n\nThis drawing cannot be converted because it contains:";
        for (const auto& blocker : plan.blockers) text += "\n• " + QString::fromUtf8(blocker.c_str());
      } else if (!plan.conversion.ok) {
        text += "\n\nConversion is unavailable: " + QString::fromUtf8(plan.conversion.error.c_str());
      } else if (plan.conversion.zoneDiffers) {
        text += QString("\n\nEstimated leftover error at the drawing extents: %1 m (maximum allowed 0.02 m).")
            .arg(plan.conversion.residualMeters, 0, 'f', 4);
      }
      if (plan.CanConvert() && !losses.isEmpty())
        text += "\n\nGoSurvey cannot keep everything in the converted copy. It leaves out " + losses +
                ". Your original file is not changed.";
      alignment->setText(text); QtSetTone(alignment, "warning");
    }
  };
  align->addWidget(alignment);
  auto* convert = new QPushButton("Convert project copy", alignPage); convert->setObjectName("addDrawingConvert");
  auto* convertRow = new QHBoxLayout(); convertRow->addWidget(convert); convertRow->addStretch(1);
  align->addLayout(convertRow);
  align->addStretch(1); stack->addWidget(alignPage);

  auto* pointsPage = new QWidget(stack);
  auto* pointLayout = new QVBoxLayout(pointsPage);
  auto* summary = new QLabel(pointsPage); summary->setObjectName("addDrawingSummary"); summary->setWordWrap(true);
  pointLayout->addWidget(summary);
  auto* table = new QTableWidget(pointsPage); table->setObjectName("addDrawingConflicts");
  table->setColumnCount(4); table->setHorizontalHeaderLabels({"Point", "Project value", "Drawing value", "Action"});
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  table->verticalHeader()->hide();
  table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionMode(QAbstractItemView::NoSelection);
  table->setAlternatingRowColors(true); pointLayout->addWidget(table, 1);
  auto fillPoints = [&] {
    const auto& sm = plan.summary;
    summary->setText(QString("%1 point(s) found: %2 new, %3 identical and shared, %4 with different values. Duplicate numbers in the drawing: %5.")
        .arg(sm.total).arg(sm.fresh).arg(sm.identical).arg(sm.differing).arg(sm.duplicates));
    table->setRowCount(static_cast<int>(sm.conflicts.size()));
    for (int row = 0; row < static_cast<int>(sm.conflicts.size()); ++row) {
      const auto& conflict = sm.conflicts[static_cast<size_t>(row)];
      table->setItem(row, 0, new QTableWidgetItem(QString::number(conflict.id)));
      table->setItem(row, 1, new QTableWidgetItem(QString("%1, %2, %3 · %4").arg(conflict.existing.easting,0,'f',3).arg(conflict.existing.northing,0,'f',3).arg(conflict.existing.elevation,0,'f',3).arg(QString::fromUtf8(conflict.existing.description.c_str()))));
      table->setItem(row, 2, new QTableWidgetItem(QString("%1, %2, %3 · %4").arg(conflict.incoming.easting,0,'f',3).arg(conflict.incoming.northing,0,'f',3).arg(conflict.incoming.elevation,0,'f',3).arg(QString::fromUtf8(conflict.incoming.description.c_str()))));
      auto* choice = new QComboBox(table); choice->setObjectName(QString("addDrawingChoice_%1").arg(conflict.id));
      choice->addItems({"Skip", "Overwrite", "Renumber"});
      connect(choice, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, id = conflict.id](int index) {
        plan.choices[id] = static_cast<projadd::Choice>(index);
      });
      table->setCellWidget(row, 3, choice);
    }
    table->setVisible(!sm.conflicts.empty());
    if (sm.conflicts.empty()) table->setMaximumHeight(0); else table->setMaximumHeight(360);
  };
  stack->addWidget(pointsPage);

  auto* confirmPage = new QWidget(stack);
  auto* confirm = new QVBoxLayout(confirmPage);
  auto* impact = new QLabel(confirmPage); impact->setObjectName("addDrawingImpact"); impact->setWordWrap(true);
  confirm->addWidget(impact); confirm->addStretch(1); stack->addWidget(confirmPage);
  auto updateConfirm = [&] {
    size_t skipped = 0, overwritten = 0, renumbered = 0;
    for (const auto& conflict : plan.summary.conflicts) {
      const auto it = plan.choices.find(conflict.id);
      const auto choice = it == plan.choices.end() ? projadd::Choice::Skip : it->second;
      if (choice == projadd::Choice::Skip) ++skipped;
      else if (choice == projadd::Choice::Overwrite) ++overwritten;
      else ++renumbered;
    }
    QString text = QString("<b>Project:</b> %1<br><b>Copy:</b> Drawings/%2<br><br>%3 new point(s), %4 identical point(s) shared, %5 conflict(s) resolved.")
      .arg(QString::fromUtf8(plan.projectName.c_str()), QFileInfo(sourcePath).fileName())
      .arg(plan.summary.fresh).arg(plan.summary.identical).arg(plan.summary.differing);
    text += QString("<br><br><b>Conflict choices:</b> %1 skipped, %2 overwritten, %3 renumbered.")
        .arg(skipped).arg(overwritten).arg(renumbered);
    if (!plan.overrides.empty()) {
      text += "<br><br><b>Settings saved as drawing overrides:</b> ";
      for (size_t i=0;i<plan.overrides.size();++i) text += (i ? ", " : "") + QString::fromUtf8(plan.overrides[i].c_str());
    }
    impact->setText(text);
  };

  auto* validation = new QLabel(&dialog); validation->setObjectName("addDrawingValidation");
  QtSetTone(validation, "error"); validation->setWordWrap(true); root->addWidget(validation);
  auto* buttons = new QDialogButtonBox(&dialog); buttons->setObjectName("addDrawingButtons");
  auto* back = buttons->addButton("Back", QDialogButtonBox::ButtonRole::ResetRole);
  auto* cancel = buttons->addButton(QDialogButtonBox::Cancel);
  auto* next = buttons->addButton("Continue", QDialogButtonBox::AcceptRole);
  back->setObjectName("addDrawingBack"); cancel->setObjectName("addDrawingCancel"); next->setObjectName("addDrawingNext");
  root->addWidget(buttons);
  auto updateStep = [&] {
    const int page = stack->currentIndex();
    steps->setText(page == 0 ? "1  Drawing     ›     <b><span style='color:#f5b06a'>2  Align</span></b>     ›     3  Points     ›     4  Confirm" :
                   page == 1 ? "✓  Drawing     ›     ✓  Align     ›     <b><span style='color:#f5b06a'>3  Points</span></b>     ›     4  Confirm" :
                               "✓  Drawing     ›     ✓  Align     ›     ✓  Points     ›     <b><span style='color:#f5b06a'>4  Confirm</span></b>");
    back->setVisible(page > 0); next->setText(page == 2 ? "Add Drawing" : "Continue");
    next->setEnabled(page != 0 || !plan.Blocked()); validation->clear();
    if (page == 2) updateConfirm();
  };
  connect(convert, &QPushButton::clicked, &dialog, [&] {
    ChooseAddConvert(m_State, &plan, m_Log); refreshAlignment();
    convert->setEnabled(plan.CanConvert());
    updateStep();
  });
  connect(back, &QPushButton::clicked, &dialog, [&] { stack->setCurrentIndex(stack->currentIndex()-1); updateStep(); });
  connect(next, &QPushButton::clicked, &dialog, [&] {
    const int page = stack->currentIndex();
    if (page == 0) {
      if (plan.Blocked()) { validation->setText("Convert the copy before continuing, or cancel the workflow."); return; }
      fillPoints(); stack->setCurrentIndex(1);
    } else if (page == 1) stack->setCurrentIndex(2);
    else {
      auto committedProject = std::find_if(m_State.openProjects.begin(), m_State.openProjects.end(),
          [projectUid](const auto& value) { return value.uid == projectUid; });
      std::optional<projpts::Db> pointsBefore;
      if (committedProject != m_State.openProjects.end() && committedProject->points)
        pointsBefore = *committedProject->points;
      AddDrawingResult result;
      if (!CommitAddDrawing(m_State, plan, Now(), &result, m_Log)) {
        validation->setText(plan.error.empty() ? "The drawing could not be added. The project was left unchanged." : QString::fromUtf8(plan.error.c_str()));
        if (!plan.error.empty()) next->setEnabled(false);
        return;
      }
      if (committedProject != m_State.openProjects.end() && !FlushProjectPointDb(*committedProject, m_Log)) {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::u8path(result.destPath), ec);
        if (committedProject->points && pointsBefore) {
          // CommitAddDrawing only changed the in-memory database. Its atomic save failed, so restore
          // the previous contents and leave the project copy out as well.
          *committedProject->points = std::move(*pointsBefore);
        }
        validation->setText("The project point database could not be saved. No drawing was added; see the command log.");
        next->setEnabled(false);
        return;
      }
      dialog.accept();
      OpenDrawing(QString::fromUtf8(result.destPath.c_str()));
      return;
    }
    updateStep();
  });
  connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  refreshAlignment();
  convert->setVisible(plan.conversion.Needed() && !plan.converted);
  convert->setEnabled(plan.CanConvert());
  if (!plan.conversion.Needed()) stack->setCurrentIndex(1);
  updateStep();
  m_ModalOpen = true; dialog.exec(); m_ModalOpen = false;
  Refresh();
}

void EditorWindow::RefreshProjects() {
  EnforceProjectSettings(m_State, m_Log);
  SyncProjectPoints(m_State, m_Log, Now());
}

namespace {
AppCommandState::ProjectSession* ProjectSession(AppCommandState& state, std::uint32_t uid) {
  const auto found = std::find_if(state.openProjects.begin(), state.openProjects.end(),
      [uid](const auto& session) { return session.uid == uid; });
  return found == state.openProjects.end() ? nullptr : &*found;
}

QString HealthText(const projfiles::Health& health) {
  QStringList lines;
  const auto append = [&lines](const QString& heading, const std::vector<std::string>& entries) {
    if (entries.empty()) return;
    lines << heading;
    for (const auto& entry : entries) lines << "  • " + QString::fromUtf8(entry.c_str());
  };
  append("Linked files (will not travel with the project):", health.linked);
  append("Missing files:", health.missing);
  append("Files unavailable to this version:", health.unavailable);
  append("Drawings with unsaved changes:", health.unsaved);
  append("Point clouds omitted from a pack:", health.omitted);
  return lines.join('\n');
}

void ApplyProjectWorkflowDarkStyle(QDialog& dialog) {
  Q_UNUSED(dialog);
  // Inherits unified global Dark / Light theme chrome from QtAppearance.cpp.
}
}

void EditorWindow::ShowProjectHealth(std::uint32_t uid) {
  auto* session = ProjectSession(m_State, uid);
  if (!session) return;
  QDialog dialog(this);
  dialog.setObjectName("projectHealthDialog");
  dialog.setWindowTitle("Project Health — " + QString::fromUtf8(session->project.name.c_str()));
  ApplyProjectWorkflowDarkStyle(dialog);
  dialog.setMinimumWidth(560);
  auto* layout = new QVBoxLayout(&dialog);
  auto* heading = new QLabel("Project Health", &dialog); heading->setObjectName("projectHealthHeading");
  QFont font = heading->font(); font.setPointSize(font.pointSize() + 3); font.setBold(true); heading->setFont(font);
  layout->addWidget(heading);
  auto* status = new QLabel(&dialog); status->setObjectName("projectHealthStatus"); status->setWordWrap(true);
  auto* details = new QPlainTextEdit(&dialog); details->setObjectName("projectHealthDetails"); details->setReadOnly(true); details->setMinimumHeight(230);
  details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  details->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  details->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  auto refresh = [&] {
    const auto health = ProjectHealthFor(m_State, uid);
    const int problems = static_cast<int>(health.linked.size() + health.missing.size() + health.unavailable.size() + health.unsaved.size());
    status->setText(health.Clean() ? "No problems found. Every tracked file is in the project and every drawing is saved."
                                   : QString("%1 project health issue(s) need attention or acknowledgment.").arg(problems));
    details->setPlainText(health.Clean() && health.omitted.empty() ? "No file or drawing issues found."
                                                                  : HealthText(health));
  };
  refresh(); layout->addWidget(status); layout->addWidget(details, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  auto* copy = buttons->addButton("Copy links into the project", QDialogButtonBox::ActionRole);
  copy->setObjectName("projectHealthCopyLinks");
  copy->setEnabled(!session->readOnly && !ProjectHealthFor(m_State, uid).linked.empty());
  connect(copy, &QPushButton::clicked, &dialog, [&] {
    size_t converted = 0; CopyProjectLinksIn(m_State, uid, m_Log, &converted); refresh();
  });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::clicked, &dialog, [&dialog](QAbstractButton* button) {
    if (button->text() == "Close") dialog.accept();
  });
  layout->addWidget(buttons); m_ModalOpen = true; dialog.exec(); m_ModalOpen = false;
}

void EditorWindow::RefreshProjectFiles() {
  if (!::RefreshProjectFiles(m_State, m_Log)) {
    if (!m_Log.empty()) QMessageBox::information(this, "Refresh Project Files", QString::fromUtf8(m_Log.back().c_str()));
    return;
  }
  auto& prompt = m_State.projectRefreshPrompt;
  QDialog dialog(this); dialog.setObjectName("projectRefreshDialog"); dialog.setWindowTitle("New files found in project");
  ApplyProjectWorkflowDarkStyle(dialog);
  auto* layout = new QVBoxLayout(&dialog); layout->addWidget(new QLabel("Select the files to add to the project file list.", &dialog));
  auto* list = new QListWidget(&dialog); list->setObjectName("projectRefreshFiles"); layout->addWidget(list);
  for (const auto& path : prompt.files) { auto* item = new QListWidgetItem(QString::fromUtf8(path.c_str()), list); item->setFlags(item->flags() | Qt::ItemIsUserCheckable); item->setCheckState(Qt::Checked); }
  auto* buttons = new QDialogButtonBox(&dialog); auto* add = buttons->addButton("Add selected", QDialogButtonBox::AcceptRole); auto* cancel = buttons->addButton(QDialogButtonBox::Cancel);
  add->setObjectName("projectRefreshAddSelected");
  connect(add, &QPushButton::clicked, &dialog, [&] { std::vector<std::string> selected; for(int i=0;i<list->count();++i) if(list->item(i)->checkState()==Qt::Checked) selected.push_back(prompt.files[static_cast<size_t>(i)]); TrackProjectFiles(m_State, prompt.projectUid, selected, m_Log); prompt = {}; dialog.accept(); });
  connect(cancel, &QPushButton::clicked, &dialog, [&] { prompt = {}; dialog.reject(); });
  layout->addWidget(buttons); m_ModalOpen = true; dialog.exec(); m_ModalOpen = false;
}

void EditorWindow::ShowPasteWarning() {
  m_ModalOpen = true;
  const auto pending = m_State.pastePrompt;
  bool completed = false;
  while (!completed) {
    QMessageBox question(QMessageBox::Warning, "Paste into drawing", QString::fromUtf8(pending.text.c_str()), QMessageBox::Cancel, this);
    question.setObjectName("pasteWarning");
    auto* convert = pending.canConvert ? question.addButton("Convert and paste", QMessageBox::ActionRole) : nullptr;
    auto* proceed = !pending.block ? question.addButton("Paste anyway", QMessageBox::ActionRole) : nullptr;
    question.setDefaultButton(QMessageBox::Cancel);
    question.exec();
    const bool converting = convert && question.clickedButton() == convert;
    if (!converting && (!proceed || question.clickedButton() != proceed)) {
      m_State.pastePrompt = {};
      break;
    }
    if (converting && !ConvertClipboardForPaste(m_State, m_Log)) {
      QMessageBox::warning(this, "Cannot convert clipboard", "Conversion failed. See command history for details.");
      continue;
    }
    m_State.pastePrompt = {};
    m_State.pasteWarningAnswered = true;
    if (pending.original) StartPasteOrigCommand(m_State, m_Log);
    else StartPasteCommand(m_State, m_Log);
    completed = true;
  }
  m_ModalOpen = false;
  Refresh();
}

void EditorWindow::ShowProjectPointWarning() {
  using Answer = AppCommandState::PointEditPrompt::Answer;
  const auto pending = m_State.pointEditPrompt;
  const bool conflict = !pending.conflicts.empty() && pending.conflictAnswer == Answer::None;
  if (!conflict && (!pending.deletePending || pending.deleteAnswer != Answer::None)) return;
  m_ModalOpen = true;
  QMessageBox question(QMessageBox::Warning,
                       pending.clipboardPaste ? "Paste survey points" : "Shared project points",
                       {}, QMessageBox::NoButton, this);
  question.setObjectName(pending.clipboardPaste ? "pastePointNumberConflict" : "projectPointWarning");
  QStringList ids;
  const auto& numbers = conflict ? pending.conflicts : pending.removed;
  for (int id : numbers) { if (ids.size() == 8) { ids.append("…"); break; } ids.append(QString::number(id)); }
  const auto project = QString::fromUtf8(pending.projectName.c_str());
  const bool sharedProjectPoints = pending.tabIdx > 0 &&
      pending.tabIdx < static_cast<int>(m_State.drawingTabs.size()) &&
      m_State.drawingTabs[static_cast<size_t>(pending.tabIdx)].projectUid != 0 &&
      m_State.drawingTabs[static_cast<size_t>(pending.tabIdx)].pointsMode !=
          AppCommandState::DrawingTab::PointsMode::Detached;
  if (conflict && pending.clipboardPaste) {
    QString text = QString("Point number(s) %1 already exist in the destination. Overwrite replaces the destination points. Renumber gives the copied points free numbers.").arg(ids.join(", "));
    if (sharedProjectPoints)
      text += " Overwrite also replaces matching points throughout the project and its other drawings.";
    question.setText(text);
  }
  else if (conflict) question.setText(QString("Project %1 already contains point number(s) %2, hidden in this drawing. Overwrite replaces them throughout the project. Renumber preserves them and gives the new points free numbers.").arg(project, ids.join(", ")));
  else {
    question.setText(QString("Deleting point(s) %1 removes them from project %2 and its other drawings. Hide here preserves the shared points.").arg(ids.join(", "), project));
    QStringList names;
    for (const auto& name : pending.otherNames) names.append(QString::fromUtf8(name.c_str()));
    question.setInformativeText(QString("Other open drawings affected: %1 (%2).\nClosed project drawings that may use these points: %3.").arg(pending.othersOpenShowing).arg(names.join(", ")).arg(pending.othersClosedMaybe));
  }
  auto* proceed = question.addButton(conflict ? "Overwrite" : "Delete from project", QMessageBox::DestructiveRole);
  auto* alternative = question.addButton(conflict ? "Renumber" : "Hide in this drawing only", QMessageBox::ActionRole);
  auto* cancel = question.addButton(QMessageBox::Cancel);
  question.setDefaultButton(cancel); question.setEscapeButton(cancel);
  question.exec();
  const auto& current = m_State.pointEditPrompt;
  if (current.active && current.projectUid == pending.projectUid && current.tabIdx == pending.tabIdx) {
    const Answer answer = question.clickedButton() == proceed ? Answer::Proceed :
        question.clickedButton() == alternative ? (conflict ? Answer::Renumber : Answer::HideHere) : Answer::Cancel;
    AnswerPointEdit(m_State, !conflict, answer);
    if (pending.clipboardPaste)
      ResolveClipboardPastePointConflict(m_State, answer, m_Log);
    RefreshProjects();
  }
  m_ModalOpen = false;
  Refresh();
}

// --- The project Home page (#1931) --------------------------------------------------------------

/// Past turnovers compared with the files on disk now. One runs at a time, for the project on screen; its result is
/// kept until a compared file or the list of turnovers changes.
struct TurnoverCheck {
  std::string signature;  ///< projturn::ComparisonKey of what was compared
  std::atomic<bool> cancel{false};
  std::map<std::string, projturn::Changes> results;  ///< by record path, once done
  bool done = false;
  std::future<std::map<std::string, projturn::Changes>> work;  // last: its destructor waits for the worker, which reads the flag
  ~TurnoverCheck() { cancel = true; }
};

namespace {
/// "1,284 points".
QString Counted(std::size_t n, const char* one, const char* many) {
  return QLocale().toString(static_cast<qulonglong>(n)) + ' ' + (n == 1 ? one : many);
}

/// "1.8 MB".
QString FileSizeText(std::uintmax_t bytes) {
  return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

/// \p text as part of a file name.
QString SafeFileName(QString text) {
  static const QRegularExpression notInAName(R"([<>:"/\\|?*\x00-\x1f])");
  return text.replace(notInAName, "-").left(100).trimmed();
}

/// Shows \p path selected in its folder.
void ShowInFolder(const QString& path) {
#ifdef _WIN32
  QProcess explorer;
  explorer.setProgram("explorer.exe");
  explorer.setNativeArguments("/select,\"" + QDir::toNativeSeparators(path) + '"');
  if (explorer.startDetached()) return;
#endif
  QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

/// Asks where the project file listed as \p listed is now. Empty when the user gave up.
QString PickMissingFile(QWidget* parent, const QString& listed) {
  const QFileInfo old(listed);
  const QString suffix = old.suffix();
  QtFilePicker dialog(parent, "Find missing file", {},
                      suffix.isEmpty() ? QString("All files (*)") : QString("%1 files (*.%2)").arg(suffix.toUpper(), suffix));
  dialog.setWindowTitle("Find " + old.fileName());
  return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}

/// What the project functions reported after the first \p from lines of \p log, for the user.
QString LoggedSince(const std::vector<std::string>& log, std::size_t from) {
  QStringList why;
  for (std::size_t i = from; i < log.size(); ++i) why << QString::fromUtf8(log[i].c_str()).remove("Project Health - ");
  return why.join('\n');
}

/// Runs \p work on another thread while the window keeps painting, so a big scan does not look like a crash.
/// \p work is given a function to name the file it is at, which \p progress is told here.
bool RunShowingProgress(const std::function<bool(const std::function<void(const std::string&)>&)>& work,
                        const std::function<void(const QString&)>& progress) {
  std::mutex guard;
  std::string at;
  auto running = std::async(std::launch::async, [&] {
    return work([&](const std::string& file) {
      const std::lock_guard<std::mutex> hold(guard);
      at = file;
    });
  });
  std::string shown;
  while (running.wait_for(std::chrono::milliseconds(30)) != std::future_status::ready) {
    {
      const std::lock_guard<std::mutex> hold(guard);
      shown = at;
    }
    if (!shown.empty()) progress(QFileInfo(QString::fromUtf8(shown.c_str())).fileName());
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  }
  return running.get();
}

QString Utf8Text(const std::string& text) { return QString::fromUtf8(text.c_str()); }

QString WhenText(const QDateTime& when) {
  const qint64 days = when.date().daysTo(QDate::currentDate());
  if (days == 0) return QLocale().toString(when.time(), QLocale::ShortFormat);
  if (days == 1) return "yesterday";
  return when.toString("d MMM yyyy");
}

bool SameFile(const QString& a, const QString& b) {
  if (a.isEmpty() || b.isEmpty()) return false;
  std::error_code ec;
  return std::filesystem::equivalent(std::filesystem::path(a.toStdWString()), std::filesystem::path(b.toStdWString()), ec) && !ec;
}

/// The file of drawing tab \p i when it has unsaved changes ("" when it was never saved).
std::optional<std::string> UnsavedDrawing(const AppCommandState& state, int i) {
  const bool active = i == state.activeDrawingIdx;
  const auto& document = state.documents[static_cast<std::size_t>(i)];
  const bool dirty = active ? state.cadGpuRevision != state.activeDocSavedRevision : document.cadGpuRevision != document.savedRevision;
  if (!dirty) return std::nullopt;
  return active ? state.activeDocFilePath : document.filePath;
}

/// The open tab that shows the drawing \p path with unsaved changes, or 0.
int UnsavedTab(const AppCommandState& state, const QString& path) {
  for (int i = 1; i < static_cast<int>(state.drawingTabs.size()); ++i)
    if (const auto file = UnsavedDrawing(state, i); file && SameFile(Utf8Text(*file), path)) return i;
  return 0;
}

/// Why a project cannot be put in \p folder, or empty.
QString ProjectFolderProblem(const QString& folder) {
  if (folder.isEmpty()) return "Choose a folder to save the project in.";
  if (!QDir::isAbsolutePath(folder)) return "Enter the whole path, such as C:\\Jobs, or use Browse.";
  if (gsproj::FindProjectFor(std::filesystem::path(folder.toStdWString()) / "drawing.dwg").state != gsproj::FindState::None)
    return "This folder is inside another project. Choose a folder outside it.";
  return {};
}
}

namespace {
using Foot = DrawingSettings::FootDefinition;

/// A choice in the New Project form's Units list.
struct ProjectUnit {
  const char* label;
  int code;  ///< INSUNITS
  Foot foot;
  double meters;
};
constexpr std::array<ProjectUnit, 6> kProjectUnits = {{{"US survey feet", 2, Foot::UsSurvey, 1200.0 / 3937.0},
                                                       {"International feet", 2, Foot::International, 0.3048},
                                                       {"Meters", 6, Foot::UsSurvey, 1.0},
                                                       {"Millimeters", 4, Foot::UsSurvey, 0.001},
                                                       {"Inches", 1, Foot::UsSurvey, 0.0254},
                                                       {"No units", 0, Foot::UsSurvey, 0.0}}};

template <typename Match>
int ProjectUnitIndex(const Match& match) {
  const auto at = std::find_if(kProjectUnits.begin(), kProjectUnits.end(), match);
  return at == kProjectUnits.end() ? -1 : static_cast<int>(at - kProjectUnits.begin());
}

int ProjectUnitIndex(int code, Foot foot) {
  return ProjectUnitIndex([&](const ProjectUnit& unit) { return unit.code == code && (code != 2 || unit.foot == foot); });
}

NewProjectSystem SystemFor(const std::string& code) {
  NewProjectSystem system;
  if (code.empty()) return system;
  system.code = Utf8Text(code);
  const auto info = geo::FindCoordinateSystem(code);
  system.label = info && !info->description.empty() ? Utf8Text(info->description) : system.code;
  if (info && !info->geographic)
    system.unit = ProjectUnitIndex([&](const ProjectUnit& unit) { return std::abs(unit.meters - info->metersPerUnit) < 1e-9; });
  return system;
}

/// Systems with every word of \p search in their name or code, those in \p used first.
std::vector<NewProjectSystem> FindSystems(const QString& search, const std::vector<NewProjectSystem>& used) {
  constexpr std::size_t kMost = 200;
  // Read once: the dictionary does not change while the app runs.
  static std::vector<NewProjectSystem> every;
  if (every.empty()) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::set<std::string> seen;
    for (const auto& category : geo::Categories())
      for (const auto& code : geo::CoordinateSystemsIn(category))
        if (seen.insert(code).second) every.push_back(SystemFor(code));
    QApplication::restoreOverrideCursor();
  }
  const QStringList words = search.simplified().split(' ', Qt::SkipEmptyParts);
  std::vector<NewProjectSystem> found;
  const auto add = [&](const NewProjectSystem& system) {
    const bool matches = std::all_of(words.begin(), words.end(), [&](const QString& word) {
      return system.label.contains(word, Qt::CaseInsensitive) || system.code.contains(word, Qt::CaseInsensitive);
    });
    const bool listed = std::any_of(found.begin(), found.end(), [&](const auto& other) { return other.code == system.code; });
    if (matches && !listed && found.size() < kMost) found.push_back(system);
  };
  for (const auto& system : used) add(system);
  for (const auto& system : every) add(system);
  return found;
}
}  // namespace

void EditorWindow::NewProject(const QStringList& files) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  LoadCoordinateSystemDictionaries();
  // The projects the user has worked in supply the settings, the names to offer and the folder.
  struct Earlier {
    ProjectSettings settings;
    std::string json = "{}";
  };
  std::vector<Earlier> earlier;
  std::vector<NewProjectSystem> usedSystems;
  NewProjectOptions options;
  const auto offer = [](QStringList* list, const std::string& value) {
    if (const QString text = Utf8Text(value); !text.isEmpty() && !list->contains(text, Qt::CaseInsensitive)) *list << text;
  };
  for (const auto& entry : recent::Load(RecentProjectStorePath())) {
    const auto file = std::filesystem::u8path(entry.path);
    gsproj::Project project;
    Earlier from;
    if (!gsproj::Load(file, &project, nullptr) || !ParseProjectSettings(project.settingsJson, &from.settings, nullptr)) continue;
    from.json = project.settingsJson;
    if (options.start.folder.isEmpty()) options.start.folder = QString::fromStdWString(project.Folder().parent_path().wstring());
    offer(&options.clients, project.details.client);
    offer(&options.locations, project.details.location);
    NewProjectOptions::Source source;
    source.label = Utf8Text(project.name);
    source.system = SystemFor(from.settings.zoneCode);
    const int unit = ProjectUnitIndex(from.settings.insUnits, from.settings.defaults.footDefinition);
    source.unit = unit >= 0 ? unit : std::max(source.system.unit, 0);
    if (!source.system.code.isEmpty() &&
        std::none_of(usedSystems.begin(), usedSystems.end(), [&](const auto& used) { return used.code == source.system.code; }))
      usedSystems.push_back(source.system);
    options.sources.push_back(std::move(source));
    earlier.push_back(std::move(from));
  }
  QApplication::restoreOverrideCursor();
  options.sources.push_back({"Standard settings", {}, 0});
  earlier.emplace_back();
  if (options.start.folder.isEmpty()) options.start.folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  if (files.size() == 1) options.start.name = QFileInfo(files.front()).completeBaseName();
  options.files = files;
  for (const auto& unit : kProjectUnits) options.units << unit.label;
  for (const auto& order : kPointOrders) options.pointOrders << order.brief;

  const auto settingsFor = [&](const NewProjectForm& form) {
    ProjectSettings settings = earlier[static_cast<std::size_t>(std::max(form.source, 0))].settings;
    const ProjectUnit& unit = kProjectUnits[static_cast<std::size_t>(std::max(form.unit, 0))];
    settings.zoneCode = form.systemCode.toUtf8().toStdString();
    settings.insUnits = unit.code;
    settings.hasDefaults = true;
    settings.defaults.overridden = 0;
    if (unit.code == 2) settings.defaults.footDefinition = unit.foot;
    return settings;
  };
  const auto unsaved = [this](const QString& path) { return UnsavedTab(m_State, path) > 0; };

  std::vector<NewProjectFile> listed;
  QString created;
  NewProjectActions actions;
  actions.checkPlace = [](const QString& folder, const QString& name) -> NewProjectActions::PlaceCheck {
    if (const QString problem = ProjectFolderProblem(folder); !problem.isEmpty()) return {{}, problem, {}};
    const std::filesystem::path parent(folder.toStdWString());
    if (const auto problem = gsproj::CreateProblem(parent, name.toUtf8().toStdString()); !problem.empty())
      return {Utf8Text(problem), {}, {}};
    const QString target = QDir::toNativeSeparators(QDir::cleanPath(folder + "/" + name));
    return {{}, {}, QFileInfo::exists(target) ? target + " is there already. The project is set up in it and its files stay as they are."
                                              : "Creates " + target};
  };
  actions.findSystems = [&](const QString& search) { return FindSystems(search, usedSystems); };
  actions.addFile = [&](const QString& path, NewProjectSystem* system, int* unit) {
    for (const auto& file : listed)
      if (SameFile(Utf8Text(file.path), path)) return false;
    listed.push_back(ReadNewProjectFile(QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toUtf8().toStdString(), m_Log));
    const auto& file = listed.back();
    if (file.drawing) {
      *system = SystemFor(file.zoneCode);
      *unit = file.insUnits > 0 ? ProjectUnitIndex(file.insUnits, file.usSurveyFoot ? Foot::UsSurvey : Foot::International) : -1;
    }
    return true;
  };
  actions.includeFile = [&](int row, bool include) { listed[static_cast<std::size_t>(row)].include = include; };
  actions.setPointOrder = [&](int row, int order) {
    auto& file = listed[static_cast<std::size_t>(row)];
    file.pointLayout = order;
    ReadNewProjectPoints(&file);
  };
  actions.checkFiles = [&](const NewProjectForm& form) {
    CheckNewProjectFiles(settingsFor(form), &listed);
    std::vector<NewProjectRow> rows;
    for (const auto& file : listed) {
      NewProjectRow row;
      row.path = Utf8Text(file.path);
      row.name = QFileInfo(row.path).fileName();
      row.include = file.include;
      row.note = Utf8Text(file.note);
      using State = NewProjectFile::State;
      row.tone = file.state == State::Blocked ? NewProjectRow::Tone::Error
                 : file.state == State::Changed ? NewProjectRow::Tone::Warning : NewProjectRow::Tone::Good;
      if (file.drawing && row.tone != NewProjectRow::Tone::Error && unsaved(row.path)) {
        row.note += (row.note.isEmpty() ? "" : ". ") + QString("It is open with unsaved changes, which are not included until you save it");
        row.tone = NewProjectRow::Tone::Warning;
      }
      if (file.kind == NewProjectFile::Kind::Points && QFileInfo::exists(row.path)) {
        row.pointOrder = file.pointLayout;
        if (!file.points.empty()) {
          const auto& p = file.points.front();
          row.firstPoint = QString("N %1  E %2").arg(QLocale().toString(p.northing, 'f', 2), QLocale().toString(p.easting, 'f', 2));
        }
      }
      rows.push_back(std::move(row));
    }
    return rows;
  };
  actions.create = [&](const NewProjectForm& form, const std::function<void(const QString&)>& progress) -> QString {
    NewProjectRequest request;
    request.parentFolder = form.folder.toUtf8().toStdString();
    request.name = form.name.toUtf8().toStdString();
    request.details = {form.jobNumber.toUtf8().toStdString(), form.client.toUtf8().toStdString(), form.location.toUtf8().toStdString()};
    request.settings = settingsFor(form);
    request.settingsJson = earlier[static_cast<std::size_t>(std::max(form.source, 0))].json;
    std::string file, error;
    if (!CreateNewProject(request, &listed, Now(),
                          [&](std::size_t i) { progress(QFileInfo(Utf8Text(listed[i].path)).fileName()); }, &file, &error, m_Log))
      return Utf8Text(error);
    created = Utf8Text(file);
    return {};
  };

  NewProjectDialog dialog(std::move(options), std::move(actions), this);
  m_ModalOpen = true;
  dialog.exec();
  m_ModalOpen = false;
  if (!created.isEmpty()) OpenProject(created, true);
  else Refresh();
}

void EditorWindow::ShowProjectTurnover(std::uint32_t uid) {
  auto* session = ProjectSession(m_State, uid);
  if (!session) return;
  if (session->readOnly) {
    QMessageBox::information(this, "Create turnover",
                             "Someone else has this project open, so a turnover cannot be added to it from here.");
    return;
  }
  QApplication::setOverrideCursor(Qt::WaitCursor);
  LoadCoordinateSystemDictionaries();
  WaitForBackgroundSave();
  RefreshProjects();  // the shared points have every edit made so far
  // Sheets plot with the bundled hatch patterns and linetypes, which are read with the first drawing shown.
  EnsureQtHatchPatternLibrary(m_State);
  SyncQtLinetypes(m_State, ResolveBundledAssetPath(std::filesystem::path("resources") / "linetypes" / "acad.lin"));

  enum Package { kStandard, kSheets, kEverything, kLast, kOwn };
  constexpr std::array<const char*, 5> kPackageIds = {"standard", "sheets", "everything", "last", "own"};
  const auto records = projturn::List(session->project, nullptr);
  const QString today = QDate::currentDate().toString(Qt::ISODate);
  const auto naming = [&](const gsproj::Project& project) {
    const auto safe = [](const std::string& text) {
      return SafeFileName(Utf8Text(text)).toUtf8().toStdString();
    };
    return TurnoverNaming{safe(project.name), safe(project.details.jobNumber), today.toUtf8().toStdString()};
  };
  const TurnoverNaming mine = naming(session->project);
  // What each recipient got before: from this project, or from another one the user worked in.
  struct Usual {
    std::string preset;
    int pointOrder = -1;
    QString fileName;
  };
  TurnoverOptions options;
  std::map<QString, Usual> usual;
  const auto offer = [&](const std::string& who) {
    const QString name = Utf8Text(who);
    if (!name.isEmpty() && !options.recipients.contains(name, Qt::CaseInsensitive)) options.recipients << name;
  };
  const auto learn = [&](const gsproj::Project& project, const std::vector<projturn::Record>& from) {
    offer(project.details.client);
    for (const auto& record : from) {  // newest first
      offer(record.recipient);
      if (record.package.empty()) continue;
      auto& known = usual[Utf8Text(record.recipient).toLower()];
      if (known.preset.empty()) known.preset = record.preset;
      for (const auto& content : record.contents)
        if (content.kind == "points" && known.pointOrder < 0) known.pointOrder = std::clamp(content.pointLayout, 0, static_cast<int>(kPointOrders.size()) - 1);
      if (known.fileName.isEmpty())
        known.fileName = Utf8Text(TurnoverNameLike(std::filesystem::u8path(record.package).stem().u8string(), naming(project), mine));
    }
  };
  learn(session->project, records);
  for (const auto& entry : recent::Load(RecentProjectStorePath())) {
    gsproj::Project other;
    if (!gsproj::Load(std::filesystem::u8path(entry.path), &other, nullptr) || other.id == session->project.id) continue;
    learn(other, projturn::List(other, nullptr));
  }
  QApplication::restoreOverrideCursor();
  options.project = Utf8Text(session->project.name);
  options.recipient = Utf8Text(session->project.details.client);
  if (options.recipient.isEmpty() && !records.empty()) options.recipient = Utf8Text(records.front().recipient);
  const std::filesystem::path logoFile = UserDataDirectory() / "company-logo.png";
  options.sender = {QSettings().value("turnover/preparedBy").toString(), LoadCompanyLogo(logoFile)};
  const QImage logoBefore = options.sender.logo;
  for (const auto& order : kPointOrders) options.pointOrders << order.brief;
  auto rows = ListTurnover(m_State, uid);
  int package = kStandard;
  bool packagePicked = false;
  int pointOrder = 0;
  bool pointOrderPicked = false;
  Usual before;  ///< what the recipient in the form got
  const projturn::Record* last = nullptr;
  const auto apply = [&](TurnoverRow& row) {
    using Kind = TurnoverRow::Kind;
    if (package == kOwn || row.kind == Kind::Extra) return;
    if (package != kLast) {
      row.include = package == kEverything || row.kind == Kind::Sheets || (package == kStandard && row.kind != Kind::File);
      std::fill(row.sheetOn.begin(), row.sheetOn.end(), char{1});
      return;
    }
    const char* kind = row.kind == Kind::Sheets ? "sheets" : row.kind == Kind::Drawing ? "drawing" : row.kind == Kind::Points ? "points" : "file";
    const auto had = std::find_if(last->contents.begin(), last->contents.end(),
                                  [&](const auto& content) { return content.kind == kind && content.from == row.path; });
    row.include = had != last->contents.end();
    if (row.include)
      for (std::size_t i = 0; i < row.sheets.size(); ++i)
        row.sheetOn[i] = std::find(had->sheets.begin(), had->sheets.end(), row.sheets[i]) != had->sheets.end();
  };
  const auto applyAll = [&] { for (auto& row : rows) apply(row); };

  const auto unsavedTab = [this](const std::string& path) { return UnsavedTab(m_State, Utf8Text(path)); };
  // Sheets that turn out not to exist are said once below the list, not shown as a line each.
  const auto shown = [&] {
    std::vector<std::size_t> at;
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (rows[i].kind != TurnoverRow::Kind::Sheets || (rows[i].read && !rows[i].sheets.empty())) at.push_back(i);
    return at;
  };
  const auto rowAt = [&](int id) -> TurnoverRow& { return rows[static_cast<std::size_t>(id)]; };
  const auto unread = [&] { return std::find_if(rows.begin(), rows.end(), [](const auto& row) { return !row.read; }); };

  TurnoverActions actions;
  actions.lines = [&] {
    using Kind = TurnoverRow::Kind;
    using Group = TurnoverLine::Group;
    using Tone = TurnoverLine::Tone;
    std::vector<TurnoverLine> lines;
    for (const std::size_t at : shown()) {
      const auto& row = rows[at];
      TurnoverLine line;
      line.id = static_cast<int>(at);
      line.group = row.kind == Kind::Sheets ? Group::Sheets : row.kind == Kind::Drawing ? Group::Drawings
                   : row.kind == Kind::Points ? Group::Points : Group::Files;
      line.name = row.kind == Kind::Points && row.points
                      ? QString("%1 point%2").arg(QLocale().toString(static_cast<qulonglong>(row.points)), row.points == 1 ? "" : "s")
                      : Utf8Text(row.name);
      line.tip = QDir::toNativeSeparators(Utf8Text(row.kind == Kind::Points ? std::string() : row.absolute));
      line.include = row.Included();
      line.available = row.problem.empty();
      line.points = row.kind == Kind::Points && line.available;
      line.pointOrder = pointOrder;
      for (const auto& sheet : row.sheets) line.sheets << Utf8Text(sheet);
      line.sheetOn = row.sheetOn;
      QStringList notes;
      const auto warn = [&](const QString& text) { notes << text; line.tone = Tone::Warning; };
      if (!line.available) {
        notes << Utf8Text(row.problem);
        line.tone = Tone::Error;
      } else {
        if (row.kind == Kind::Sheets && line.sheets.size() == 1) notes << "Sheet " + line.sheets.front() + ".";
        if (row.kind == Kind::File || row.kind == Kind::Extra) notes << FileSizeText(row.sizeBytes) + ".";
        if (row.kind == Kind::Sheets || row.kind == Kind::Drawing) line.unsaved = unsavedTab(row.absolute) > 0;
        if (line.unsaved) warn("Has unsaved changes, so the version saved before them goes in.");
        if (line.include && !row.note.empty()) warn(Utf8Text(row.note));
        QStringList left;
        if (line.include)
          for (const auto& used : row.uses)
            if (std::none_of(rows.begin(), rows.end(), [&](const auto& other) { return other.kind == Kind::File && other.path == used && other.Included(); }))
              left << QFileInfo(Utf8Text(used)).fileName();
        if (!left.isEmpty()) warn("Shows " + left.join(", ") + (left.size() == 1 ? ", which is not ticked." : ", which are not ticked."));
      }
      line.note = notes.join(' ');
      if (notes.size() == 1 && line.note.endsWith('.') && line.tone == Tone::Quiet) line.note.chop(1);
      lines.push_back(std::move(line));
    }
    return lines;
  };
  actions.remarks = [&] {
    QStringList remarks, blank, unreadable, never;
    for (const auto& row : rows)
      if (row.kind == TurnoverRow::Kind::Sheets && row.read && row.sheets.empty() && QFileInfo::exists(Utf8Text(row.absolute)))
        (row.problem == "This drawing has no sheets." ? blank : unreadable) << Utf8Text(row.name);
    if (!blank.isEmpty()) remarks << "No sheets to plot in " + blank.join(", ") + ".";
    if (!unreadable.isEmpty()) remarks << "Sheets could not be read in " + unreadable.join(", ") + ".";
    for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
      const auto& tab = m_State.drawingTabs[static_cast<std::size_t>(i)];
      const auto& path = i == m_State.activeDrawingIdx ? m_State.activeDocFilePath : m_State.documents[static_cast<std::size_t>(i)].filePath;
      if (tab.projectUid == uid && path.empty()) never << Utf8Text(tab.name);
    }
    if (!never.isEmpty()) remarks << never.join(", ") + (never.size() == 1 ? " has never been saved, so it is not listed." : " have never been saved, so they are not listed.");
    if (package == kLast) {
      QStringList added;
      for (const auto& content : last->contents)
        if (content.kind == "file" && content.from.empty() &&
            std::none_of(rows.begin(), rows.end(), [&](const auto& row) { return row.kind == TurnoverRow::Kind::Extra && row.Included() && "Files/" + row.name == content.name; }))
          added << QFileInfo(Utf8Text(content.name)).fileName();
      if (!added.isEmpty()) remarks << "Last time also had " + added.join(", ") + (added.size() == 1 ? ", added from outside the project. Add it again if it is needed." : ", added from outside the project. Add them again if they are needed.");
    }
    return remarks;
  };
  const auto own = [&] { package = kOwn; packagePicked = true; };
  actions.include = [&](int id, bool on) {
    auto& row = rowAt(id);
    row.include = on;
    if (on && std::none_of(row.sheetOn.begin(), row.sheetOn.end(), [](char s) { return s != 0; }))
      std::fill(row.sheetOn.begin(), row.sheetOn.end(), char{1});
    own();
  };
  actions.includeSheet = [&](int id, int sheet, bool on) {
    auto& row = rowAt(id);
    if (!row.include) std::fill(row.sheetOn.begin(), row.sheetOn.end(), char{0});  // picking one out of a line that was off
    row.sheetOn[static_cast<std::size_t>(sheet)] = on;
    row.include = std::any_of(row.sheetOn.begin(), row.sheetOn.end(), [](char s) { return s != 0; });
    own();
  };
  actions.save = [&](int id) {
    const std::string path = rowAt(id).absolute;
    if (const int tab = unsavedTab(path); tab > 0) SaveDrawingInPlace(tab);
    for (auto& row : rows)
      if (row.kind == TurnoverRow::Kind::Sheets && row.absolute == path) row.read = false;  // its sheets may be others now
  };
  actions.addFiles = [&](const QStringList& paths) {
    for (const QString& path : paths) {
      const QString native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
      const auto listed = std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
        return row.kind != TurnoverRow::Kind::Sheets && row.kind != TurnoverRow::Kind::Points && SameFile(Utf8Text(row.absolute), native);
      });
      if (listed != rows.end()) listed->include = true;
      else rows.push_back(ExtraTurnoverRow(native.toUtf8().toStdString()));
    }
    if (last == nullptr || package != kLast) own();
  };
  actions.setRecipient = [&](const QString& who) {
    last = nullptr;
    for (const auto& record : records)
      if (!record.contents.empty() && Utf8Text(record.recipient).compare(who, Qt::CaseInsensitive) == 0) {
        last = &record;
        break;
      }
    const auto found = usual.find(who.toLower());
    before = found != usual.end() ? found->second : Usual{};
    if (!pointOrderPicked) pointOrder = std::max(before.pointOrder, 0);
    if (packagePicked && package != kLast) return;
    package = kStandard;
    if (last != nullptr) {
      package = kLast;
    } else {
      for (const int id : {kSheets, kEverything})
        if (before.preset == kPackageIds[static_cast<std::size_t>(id)]) package = id;
    }
    applyAll();
  };
  std::vector<int> offered;
  actions.packages = [&] {
    TurnoverPackages packages;
    offered = {kStandard, kSheets, kEverything};
    packages.names << "Sheets, drawings and points" << "Sheets only" << "Everything in the project";
    if (last != nullptr) {
      offered.push_back(kLast);
      packages.names << "Same as last time (" + QDateTime::fromSecsSinceEpoch(last->createdUnix).toString("d MMM yyyy") + ")";
    }
    if (package == kOwn) {
      offered.push_back(kOwn);
      packages.names << "Only what is ticked below";
    }
    packages.current = static_cast<int>(std::find(offered.begin(), offered.end(), package) - offered.begin());
    return packages;
  };
  actions.pickPackage = [&](int index) {
    package = offered[static_cast<std::size_t>(index)];
    packagePicked = true;
    applyAll();
  };
  actions.pickPointOrder = [&](int order) {
    pointOrder = order;
    pointOrderPicked = true;
  };
  actions.suggestedName = [&] {
    const QString own = Utf8Text(mine.job.empty() ? mine.project : mine.job + " " + mine.project).left(100) + " " + today;
    const QString base = before.fileName.isEmpty() ? own : before.fileName;
    QString name = base;
    for (int n = 2; !projturn::PackageNameProblem(session->project, name.toUtf8().toStdString()).empty() && n < 100; ++n)
      name = QString("%1 (%2)").arg(base).arg(n);
    return name;
  };
  actions.nextToRead = [&] { return unread() == rows.end() ? QString() : Utf8Text(unread()->name); };
  actions.readNext = [&] {
    auto& row = *unread();
    const auto before = std::make_pair(row.sheets, row.sheetOn);
    ReadTurnoverSheets(m_State, uid, &row, m_Log);
    apply(row);
    if (package == kOwn)  // read again after a save: sheets the user unticked stay unticked
      for (std::size_t i = 0; i < row.sheets.size(); ++i)
        if (const auto at = std::find(before.first.begin(), before.first.end(), row.sheets[i]); at != before.first.end())
          row.sheetOn[i] = before.second[static_cast<std::size_t>(at - before.first.begin())];
  };
  actions.nameProblem = [&](const QString& name) {
    return Utf8Text(projturn::PackageNameProblem(session->project, name.toUtf8().toStdString()));
  };
  actions.showInFolder = ShowInFolder;
  actions.create = [&](const QString& recipient, const QString& name, const TurnoverSender& sender,
                       const std::function<void(const QString&)>& progress, TurnoverMade* made) -> QString {
    TurnoverRequest request;
    request.recipient = recipient.toUtf8().toStdString();
    request.packageName = name.toUtf8().toStdString();
    // What was sent last time is remembered by the record itself; the next project only needs the kind.
    request.preset = package == kLast ? before.preset : kPackageIds[static_cast<std::size_t>(package)];
    request.preparedBy = sender.name.toUtf8().toStdString();
    if (!sender.logo.isNull()) {
      const QImage logo = sender.logo.convertToFormat(QImage::Format_RGB888);
      request.logo.width = logo.width();
      request.logo.height = logo.height();
      for (int y = 0; y < logo.height(); ++y)
        request.logo.rgb.insert(request.logo.rgb.end(), logo.constScanLine(y), logo.constScanLine(y) + 3 * logo.width());
    }
    request.pointLayout = pointOrder;
    request.dateText = QLocale().toString(QDate::fromString(today, Qt::ISODate), "d MMMM yyyy").toUtf8().toStdString();
    request.nowUnix = QDateTime::currentSecsSinceEpoch();
    request.rows = rows;
    projturn::Record record;
    std::string error;
    if (!CreateTurnover(m_State, uid, request, [&](const std::string& what) { progress(Utf8Text(what)); }, &record, &error, m_Log))
      return Utf8Text(error);
    QSettings().setValue("turnover/preparedBy", sender.name);
    if (sender.logo != logoBefore && !KeepCompanyLogo(logoFile, sender.logo))
      m_Log.push_back("Turnover - your logo could not be kept for next time.");
    const std::filesystem::path package_ = session->project.Folder() / std::filesystem::u8path(record.package);
    std::error_code ec;
    const auto size = std::filesystem::file_size(package_, ec);
    made->path = QString::fromStdWString(package_.wstring());
    made->summary = QString::fromUtf8("For %1  ·  %2  ·  in the project's Turnovers folder")
                        .arg(Utf8Text(record.recipient), FileSizeText(ec ? 0 : size));
    for (const auto& content : record.contents) made->files << Utf8Text(content.name);
    return {};
  };

  TurnoverDialog dialog(std::move(options), std::move(actions), this);
  m_ModalOpen = true;
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

void EditorWindow::SaveDrawingInPlace(int tab) {
  const int before = m_State.activeDrawingIdx;
  const auto home = m_State.projectHomeUid;
  WaitForBackgroundSave();
  if (SwitchDrawing(tab)) {
    SaveDrawing();
    WaitForBackgroundSave();
  }
  if (before == 0 && home != 0) ShowProjectHome(home);
  else SwitchDrawing(before);
}

namespace {
constexpr const char* kPointsNotSaved = "The project's survey points could not be saved, so there is nothing to send yet. "
                                        "Check that the project folder can be written to.";

/// A file the project uses from outside its folder.
struct LinkedFile {
  QString name;
  std::uintmax_t bytes = 0;
  bool cloud = false;
};

/// The linked files that are there. One that is gone is listed as missing instead.
std::vector<LinkedFile> LinkedFiles(const gsproj::Project& project) {
  std::vector<LinkedFile> linked;
  for (const auto& item : project.items) {
    if (item.kind != gsproj::kKindLocalLink) continue;
    const auto file = std::filesystem::u8path(item.path);
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(file, ec);
    if (ec) continue;  // listed as missing instead
    LinkedFile one{QFileInfo(Utf8Text(item.path)).fileName(), bytes, projfiles::RoleForFile(file) == projfiles::Role::PointCloud};
    if (one.cloud) {  // its cache and class files are copied with it
      for (const auto& sidecar : projfiles::ScanSidecars(file))
        if (const auto size = std::filesystem::file_size(sidecar, ec); !ec) one.bytes += size;
    }
    linked.push_back(std::move(one));
  }
  return linked;
}

/// What the user has settled on in the Share form so far.
struct ShareDraft {
  struct Fix {
    int tab = 0;      ///< a drawing to save
    QString missing;  ///< or a tracked file to find
  };
  bool pointsSaved = false;
  bool copyLinks = false, turnovers = false;
  std::optional<bool> cloudsPicked;
  bool clouds = false;         ///< included, as last shown
  bool cloudsLeftOut = false;  ///< there are some, and they stay behind
  std::vector<Fix> fixes;      ///< by the number the form knows each problem by
};

/// What the coworker gets with \p draft, and what would be missing.
ShareContents DescribeShare(const AppCommandState& state, const AppCommandState::ProjectSession& session, ShareDraft* draft) {
  ShareContents contents;
  gspack::PackPlan plan;
  std::string error;
  if (!draft->pointsSaved) contents.error = kPointsNotSaved;
  else if (!gspack::PlanPack(session.project, {}, &plan, &error)) contents.error = Utf8Text(error);
  const auto linked = LinkedFiles(session.project);
  std::uintmax_t linkedClouds = 0, linkedOthers = 0;
  QStringList linkedNames, cloudNames;
  for (const auto& file : linked) {
    (file.cloud ? linkedClouds : linkedOthers) += file.bytes;
    (file.cloud ? cloudNames : linkedNames) << file.name;
  }
  if (!draft->copyLinks) linkedClouds = linkedOthers = 0;
  const std::uintmax_t cloudBytes = plan.pointCloudBytes + linkedClouds;
  const std::uintmax_t others = plan.totalBytes - plan.pointCloudBytes - plan.turnoverBytes + linkedOthers;
  // Small scans go along; ones that would make the file too big to email wait to be asked for.
  const std::uintmax_t pastBytes = draft->turnovers ? plan.turnoverBytes : 0;
  draft->clouds = draft->cloudsPicked.value_or(cloudBytes > 0 && others + cloudBytes + pastBytes < gspack::kEmailWarnBytes);

  std::size_t drawings = 0, pdfs = 0, scans = 0, other = 0, sent = 0;
  const auto count = [&](const QString& name, bool cloud) {
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (suffix == "dwg") ++drawings;
    else if (suffix == "pdf") ++pdfs;
    else if (cloud) scans += !projfiles::IsScanSidecar(std::filesystem::u8path(name.toUtf8().toStdString()));
    else if (suffix != "gsproj" && suffix != "gspdb" && suffix != "gsturnover") ++other;
  };
  for (const auto& file : plan.files) {
    if (file.turnover) ++sent;
    else if (!file.pointCloud) count(Utf8Text(file.rel), false);
    else if (projfiles::IsScanSidecar(std::filesystem::u8path(file.rel))) continue;
    else {
      cloudNames << QFileInfo(Utf8Text(file.rel)).fileName();
      if (draft->clouds) ++scans;
    }
  }
  const bool cloudLinks = std::any_of(linked.begin(), linked.end(), [](const LinkedFile& file) { return file.cloud; });
  draft->cloudsLeftOut = draft->clouds ? cloudLinks && !draft->copyLinks : !cloudNames.isEmpty();
  if (draft->copyLinks)
    for (const auto& file : linked)
      if (!file.cloud || draft->clouds) count(file.name, file.cloud);
  QStringList parts;
  const auto part = [&parts](std::size_t n, const char* one, const char* many) {
    if (n) parts << Counted(n, one, many);
  };
  part(drawings, "drawing", "drawings");
  part(session.points ? session.points->points.size() : 0, "point", "points");
  part(pdfs, "PDF", "PDFs");
  part(scans, "point cloud", "point clouds");
  part(other, "other file", "other files");
  if (parts.isEmpty()) contents.summary = "The project and its settings";
  else {
    const QString last = parts.takeLast();
    contents.summary = parts.isEmpty() ? last : parts.join(", ") + " and " + last;
  }
  const std::uintmax_t total = others + (draft->clouds ? cloudBytes : 0) + pastBytes;
  contents.large = total >= gspack::kEmailWarnBytes;
  contents.size = FileSizeText(total) + ", and usually less once it is made." +
                  (contents.large ? " That may be too big to email; a file-sharing link works better." : "");

  auto& links = contents.choices[static_cast<std::size_t>(ShareChoice::Links)];
  if (draft->clouds || (cloudLinks && !draft->copyLinks))
    for (const auto& file : linked)
      if (file.cloud) linkedNames << file.name;
  links.offered = !linkedNames.isEmpty();
  links.on = draft->copyLinks;
  links.available = !session.readOnly;
  links.label = linkedNames.size() == 1 ? QString("Copy in 1 linked file so nothing is missing")
                                        : QString("Copy in %1 linked files so nothing is missing").arg(linkedNames.size());
  links.tip = linkedNames.join('\n');
  const QString named = linkedNames.size() > 3 ? QStringList(linkedNames.mid(0, 3)).join(", ") + QString(" and %1 more").arg(linkedNames.size() - 3)
                                               : linkedNames.join(", ");
  links.note = session.readOnly ? named + QString::fromUtf8("  ·  Someone else has the project open, so files cannot be copied into it from here.")
               : draft->copyLinks ? named + QString::fromUtf8("  ·  Copied into the project folder; the originals stay where they are.")
                           : named + QString::fromUtf8("  ·  Your coworker will not have ") + (linkedNames.size() == 1 ? "it." : "them.");

  auto& scan = contents.choices[static_cast<std::size_t>(ShareChoice::Clouds)];
  scan.offered = cloudBytes > 0;
  scan.on = draft->clouds;
  scan.label = "Include point clouds (" + FileSizeText(cloudBytes) + ")";
  scan.tip = cloudNames.join('\n');
  scan.note = draft->clouds ? QString() : QString("The project opens without them and says which ones were left out.");

  auto& past = contents.choices[static_cast<std::size_t>(ShareChoice::Turnovers)];
  past.offered = sent > 0;
  past.on = draft->turnovers;
  past.label = "Include " + Counted(sent, "past turnover package", "past turnover packages") + " (" +
               FileSizeText(plan.turnoverBytes) + ")";
  past.note = draft->turnovers ? QString() : QString("The list of what was sent and when always goes along.");

  draft->fixes.clear();
  const auto problem = [&](ShareDraft::Fix fix, const QString& text, const QString& note, const QString& label) -> ShareContents::Problem& {
    contents.problems.push_back({static_cast<int>(draft->fixes.size()), text, note, {}, session.readOnly ? QString() : label});
    draft->fixes.push_back(std::move(fix));
    return contents.problems.back();
  };
  QStringList listed;
  for (int i = 1; i < static_cast<int>(state.drawingTabs.size()); ++i) {
    const auto path = UnsavedDrawing(state, i);
    if (state.drawingTabs[static_cast<std::size_t>(i)].projectUid != session.uid || !path) continue;
    const QString file = Utf8Text(*path);
    if (std::any_of(listed.begin(), listed.end(), [&](const QString& other) { return SameFile(other, file); })) continue;
    if (!file.isEmpty()) listed << file;
    problem({i, {}}, Utf8Text(state.drawingTabs[static_cast<std::size_t>(i)].name) + (file.isEmpty() ? " has never been saved" : " has unsaved changes"),
            file.isEmpty() ? "It is not sent until you save it." : "It is sent as it was last saved.", "Save it");
  }
  const auto health = ProjectHealthFor(state, session.uid);
  const auto absent = [&](const std::string& path, const QString& what, const QString& note) {
    const QString file = Utf8Text(path);
    problem({0, file}, QFileInfo(file).fileName() + what, note, QString::fromUtf8("Find it…")).tip = QDir::toNativeSeparators(file);
  };
  for (const auto& path : health.missing) absent(path, " is missing", "The project lists it, but it is not on disk, so it is not sent.");
  for (const auto& path : health.omitted) absent(path, " was left out of the file you were sent", "Your coworker will not have it either.");
  return contents;
}
}  // namespace

void EditorWindow::ShowProjectShare(std::uint32_t uid) {
  if (!ProjectSession(m_State, uid)) return;
  WaitForBackgroundSave();
  RefreshProjects();  // the shared points have every edit made so far
  // Saving or copying files in may move the open projects, so each action looks its project up again.
  const auto session = [this, uid] { return ProjectSession(m_State, uid); };
  const auto savePoints = [this, session] { return FlushProjectPointDb(*session(), m_Log); };
  ShareDraft draft;
  draft.copyLinks = !session()->readOnly;
  draft.pointsSaved = savePoints();

  ShareOptions options;
  options.project = Utf8Text(session()->project.name);
  options.folder = QSettings().value("share/folder").toString();
  if (options.folder.isEmpty() || !QFileInfo(options.folder).isDir())
    options.folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  const QString baseName = SafeFileName(options.project);

  ShareActions actions;
  actions.contents = [&] { return DescribeShare(m_State, *session(), &draft); };
  actions.choose = [&](ShareChoice choice, bool on) {
    if (choice == ShareChoice::Links) draft.copyLinks = on;
    else if (choice == ShareChoice::Clouds) draft.cloudsPicked = on;
    else draft.turnovers = on;
  };
  actions.fix = [&](int id) -> QString {
    const ShareDraft::Fix fix = draft.fixes[static_cast<std::size_t>(id)];
    if (fix.tab > 0) {
      SaveDrawingInPlace(fix.tab);
      RefreshProjects();
      draft.pointsSaved = savePoints();
      return UnsavedDrawing(m_State, fix.tab)
                 ? Utf8Text(m_State.drawingTabs[static_cast<std::size_t>(fix.tab)].name) + " was not saved." : QString();
    }
    const QString picked = PickMissingFile(this, fix.missing);
    if (picked.isEmpty()) return {};
    const std::size_t logged = m_Log.size();
    return RestoreMissingProjectFile(m_State, uid, fix.missing.toUtf8().toStdString(), picked.toUtf8().toStdString(), m_Log)
               ? QString() : LoggedSince(m_Log, logged);
  };
  actions.suggestedName = [baseName](const QString& folder) {
    QString name = baseName;
    for (int n = 2; QFileInfo::exists(folder + "/" + name + ".gspack") && n < 100; ++n) name = QString("%1 (%2)").arg(baseName).arg(n);
    return name;
  };
  actions.checkPlace = [](const QString& folder, const QString& name) {
    ShareActions::Place place;
    if (folder.isEmpty()) place.folderProblem = "Choose a folder to save the file in.";
    else if (!QDir::isAbsolutePath(folder)) place.folderProblem = "Enter the whole path, such as C:\\Jobs, or use Browse.";
    else if (!QFileInfo(folder).isDir()) place.folderProblem = "This folder does not exist.";
    place.nameProblem = Utf8Text(projturn::FileNameProblem(name.toUtf8().toStdString()));
    if (!place.nameProblem.isEmpty() || !place.folderProblem.isEmpty()) return place;
    const QFileInfo there(folder + "/" + name + ".gspack");
    if (there.isDir()) place.nameProblem = "A folder with this name is already there.";
    else if (there.exists()) {
      place.replaces = true;
      place.note = "Replaces the file with this name, made " + WhenText(there.lastModified()) + ".";
    }
    return place;
  };
  actions.showInFolder = ShowInFolder;
  actions.create = [&](const QString& folder, const QString& name, const std::function<void(const QString&)>& progress,
                       ShareActions::Made* made) -> QString {
    if (!(draft.pointsSaved = savePoints())) return kPointsNotSaved;
    if (draft.copyLinks) {
      const auto linked = LinkedFiles(session()->project);
      const auto expected = static_cast<std::size_t>(
          std::count_if(linked.begin(), linked.end(), [&](const LinkedFile& file) { return draft.clouds || !file.cloud; }));
      const std::size_t logged = m_Log.size();
      gsproj::Project copied = session()->project;
      projfiles::CopyLinksResult links;
      if (expected > 0)
        RunShowingProgress([&](const auto& at) { links = projfiles::CopyLinksIn(&copied, draft.clouds, at); return true; }, progress);
      if (!KeepCopiedLinks(m_State, uid, copied, links, m_Log) || links.converted < expected)
        return LoggedSince(m_Log, logged) + "\nUntick the linked files to go on without them.";
    }
    const QString path = QDir::cleanPath(folder + "/" + name + ".gspack");
    const std::filesystem::path out(path.toStdWString());
    const gsproj::Project project = session()->project;  // the worker's own copy
    gspack::PackPlan plan;
    std::string error;
    if (!gspack::PlanPack(project, out, &plan, &error)) return Utf8Text(error);
    gspack::PackOptions pack;
    pack.excludePointClouds = !draft.clouds;
    pack.excludeTurnovers = !draft.turnovers;
    pack.nowUnix = QDateTime::currentSecsSinceEpoch();
    if (!RunShowingProgress([&](const auto& at) { return gspack::WritePack(project, plan, pack, out, &error, at); }, progress))
      return Utf8Text(error);
    QSettings().setValue("share/folder", folder);
    const auto bytes = static_cast<std::uintmax_t>(QFileInfo(path).size());
    made->path = path;
    made->summary = "Send this file to your coworker. They double-click it and the project opens in GoSurvey.";
    made->lines << FileSizeText(bytes) + QString::fromUtf8("  ·  in ") + QDir::toNativeSeparators(folder);
    if (bytes >= gspack::kEmailWarnBytes) made->lines << "May be too big to email. A file-sharing link works better.";
    if (draft.cloudsLeftOut) made->lines << "Point clouds were left out.";
    return {};
  };

  ShareProjectDialog dialog(std::move(options), std::move(actions), this);
  m_ModalOpen = true;
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

void EditorWindow::OpenPackedProject(const QString& given) {
  if (RefuseDrawingChangeDuringBlockEdit("Open project")) return;
  const QString pack = !given.isEmpty() ? given
                                        : QtFilePicker::getOpenFileName(this, "Choose the file you were sent", {}, "GoSurvey project to share (*.gspack)");
  if (pack.isEmpty()) return;
  QString folder;  // beside the project worked in last
  for (const auto& entry : recent::Load(RecentProjectStorePath())) {
    const QDir home = QFileInfo(Utf8Text(entry.path)).absoluteDir();
    QDir parent = home;
    if (!home.exists() || !parent.cdUp()) continue;
    folder = parent.absolutePath();
    break;
  }
  if (folder.isEmpty()) folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);

  QString opened;
  OpenPackActions actions;
  actions.read = [](const QString& path) {
    OpenPackActions::Pack about;
    if (path.isEmpty()) about.problem = "Choose the .gspack file you were sent.";
    else if (!QFileInfo(path).isFile()) about.problem = "This file is not there.";
    if (!about.problem.isEmpty()) return about;
    gspack::PackInfo info;
    std::string error;
    if (!gspack::ReadPackInfo(std::filesystem::path(path.toStdWString()), &info, &error)) {
      about.problem = Utf8Text(error);
      return about;
    }
    about.project = Utf8Text(info.manifest.projectName);
    if (about.project.isEmpty()) about.project = QFileInfo(path).completeBaseName();
    QStringList parts{about.project};
    if (info.manifest.packedUnix > 0) parts << "made " + WhenText(QDateTime::fromSecsSinceEpoch(info.manifest.packedUnix));
    parts << Counted(info.fileCount, "file", "files") << FileSizeText(info.totalBytes) + " unpacked";
    about.about = parts.join(QString::fromUtf8("  ·  "));
    QStringList left;
    for (const auto& name : info.manifest.excluded)
      if (projfiles::RoleForFile(std::filesystem::u8path(name)) == projfiles::Role::PointCloud && !projfiles::IsScanSidecar(std::filesystem::u8path(name)))
        left << QFileInfo(Utf8Text(name)).fileName();
    if (!left.isEmpty()) about.leftOut = "The sender left out " + (left.size() == 1 ? left.front() : QString("%1 point clouds").arg(left.size())) + ".";
    return about;
  };
  actions.suggestedName = [](const QString& in, const QString& project) {
    const QString base = SafeFileName(project);
    QString name = base;
    const std::filesystem::path parent(in.toStdWString());
    for (int n = 2; !in.isEmpty() && n < 100 && QFileInfo::exists(in + "/" + name) &&
                    !gspack::UnpackProblem(parent, name.toUtf8().toStdString()).empty(); ++n)
      name = QString("%1 (%2)").arg(base).arg(n);
    return name;
  };
  actions.checkPlace = [](const QString& in, const QString& name) -> OpenPackActions::Place {
    if (const QString problem = ProjectFolderProblem(in); !problem.isEmpty()) return {{}, problem, {}};
    if (const auto problem = gspack::UnpackProblem(std::filesystem::path(in.toStdWString()), name.toUtf8().toStdString()); !problem.empty())
      return {Utf8Text(problem), {}, {}};
    return {{}, {}, "Creates " + QDir::toNativeSeparators(QDir::cleanPath(in + "/" + name))};
  };
  actions.open = [&](const QString& file, const QString& in, const QString& name, const std::function<void(const QString&)>& progress) -> QString {
    const std::filesystem::path from(file.toStdWString());
    const std::filesystem::path to = std::filesystem::path(in.toStdWString()) / std::filesystem::path(name.toStdWString());
    std::filesystem::path marker;
    std::string error;
    if (!RunShowingProgress([&](const auto& at) { return gspack::ExtractPack(from, to, &marker, nullptr, &error, at); }, progress))
      return Utf8Text(error);
    opened = QString::fromStdWString(marker.wstring());
    return {};
  };
  OpenPackDialog dialog(pack, folder, std::move(actions), this);
  m_ModalOpen = true;
  dialog.exec();
  m_ModalOpen = false;
  if (!opened.isEmpty()) OpenProject(opened, true);
}

void EditorWindow::OpenFile(const QString& path) {
  if (m_ModalOpen) {  // another file was double-clicked while a form is open: it waits its turn
    QTimer::singleShot(300, this, [this, path] { OpenFile(path); });
    return;
  }
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix == "gspack") OpenPackedProject(path);
  else if (suffix == "gsproj") OpenProject(path, true);
  else OpenDrawing(path);
}

void EditorWindow::CreateProjectHomePage() {
  const auto uid = [this] { return m_State.projectHomeUid; };
  ProjectHomeActions actions;
  actions.settings = [this] { Submit("PROJECTSETTINGS"); };
  actions.share = [this] { Submit("PACKPROJECT"); };
  actions.turnover = [this] { Submit("TURNOVER"); };
  actions.newDrawing = [this, uid] { NewDrawing(uid()); };
  actions.addDrawing = [this] { Submit("ADDDRAWING"); };
  actions.addPdf = [this] { Submit("ADDPDFTOPROJECT"); };
  actions.openPoints = [this] { ShowPoints(true); };
  actions.importPoints = [this, uid] {
    const auto project = uid();
    if (!ActivateProjectDrawing(project)) return;
    RefreshProjects();
    if (!ActiveProjectDb(m_State)) {  // this drawing keeps points of its own, so an import into it would not be shared
      if (QMessageBox::question(this, "Import survey points",
                                QString("“%1” keeps its own survey points, so points imported there would not be shared "
                                        "with the project.\n\nImport into a new project drawing instead?")
                                    .arg(Utf8Text(m_State.drawingTabs[static_cast<std::size_t>(m_State.activeDrawingIdx)].name)),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes) != QMessageBox::Yes) {
        ShowProjectHome(project);
        return;
      }
      const auto tabs = m_State.drawingTabs.size();
      NewDrawing(project);
      if (m_State.drawingTabs.size() == tabs) return;
      RefreshProjects();
    }
    Submit("IMPORTPOINTS");
  };
  actions.openFolder = [this, uid] {
    if (const auto* session = ProjectSession(m_State, uid()))
      QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(session->project.Folder().wstring())));
  };
  actions.showInFolder = ShowInFolder;
  actions.openFile = [](const QString& path) {
    const QFileInfo file(path);
    const bool pdf = file.suffix().compare("pdf", Qt::CaseInsensitive) == 0;
    QDesktopServices::openUrl(QUrl::fromLocalFile(pdf ? path : file.absolutePath()));
  };
  actions.openDrawing = [this](const ProjectHomeModel::Drawing& drawing) {
    if (drawing.tab > 0) SwitchDrawing(drawing.tab);
    else OpenDrawing(drawing.path);
  };
  actions.fix = [this, uid](const ProjectHomeModel::Problem& problem) {
    using Kind = ProjectHomeModel::Problem::Kind;
    const auto project = uid();
    const std::size_t logged = m_Log.size();
    bool ok = true;
    switch (problem.kind) {
      case Kind::Unsaved: SaveDrawingInPlace(problem.tab); Refresh(); return;
      case Kind::Linked: {
        const auto health = ProjectHealthFor(m_State, project);
        const auto reachable = std::count_if(health.linked.begin(), health.linked.end(), [&](const std::string& path) {
          return std::find(health.missing.begin(), health.missing.end(), path) == health.missing.end();
        });
        std::size_t copied = 0;
        ok = CopyProjectLinksIn(m_State, project, m_Log, &copied) && copied >= static_cast<std::size_t>(reachable);
        break;
      }
      case Kind::Missing: {
        const QString picked = PickMissingFile(this, problem.id);
        if (picked.isEmpty()) return;
        ok = RestoreMissingProjectFile(m_State, project, problem.id.toUtf8().toStdString(),
                                       picked.toUtf8().toStdString(), m_Log);
        break;
      }
      case Kind::Untracked: Submit("REFRESH"); return;
      case Kind::Notice: return;
    }
    if (!ok) QMessageBox::warning(this, "Project", LoggedSince(m_Log, logged));
    Refresh();
  };
  actions.forget = [this, uid](const ProjectHomeModel::Problem& problem) {
    if (QMessageBox::question(this, "Remove from project",
                              QString("Stop listing “%1” in this project?\nNothing on disk is deleted.")
                                  .arg(QFileInfo(problem.id).fileName()),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    if (!ForgetMissingProjectFile(m_State, uid(), problem.id.toUtf8().toStdString(), m_Log))
      QMessageBox::warning(this, "Project", Utf8Text(m_Log.back()));
    Refresh();
  };
  m_ProjectHome = new ProjectHomePage(std::move(actions), m_Pages);
  m_Pages->addWidget(m_ProjectHome);
}

ProjectHomeModel EditorWindow::BuildProjectHomeModel(std::uint32_t projectUid) {
  using Problem = ProjectHomeModel::Problem;
  ProjectHomeModel model;
  const auto* session = ProjectSession(m_State, projectUid);
  if (!session) return model;
  const auto& project = session->project;
  const auto addProblem = [&model](Problem::Kind kind, const QString& text, const QString& tip) -> Problem& {
    Problem problem;
    problem.kind = kind;
    problem.text = text;
    problem.tip = tip;
    model.problems.push_back(std::move(problem));
    return model.problems.back();
  };
  model.name = Utf8Text(project.name);
  model.folder = QDir::toNativeSeparators(QString::fromStdWString(project.Folder().wstring()));
  model.readOnly = session->readOnly;
  QStringList about;
  for (const std::string* fact : {&project.details.jobNumber, &project.details.client, &project.details.location})
    if (!fact->empty()) about << Utf8Text(*fact);
  if (session->settings && !session->settings->zoneCode.empty()) {
    const auto zone = geo::FindCoordinateSystem(session->settings->zoneCode);
    about << Utf8Text(zone && !zone->description.empty() ? zone->description : session->settings->zoneCode);
    model.hasCoordinateSystem = true;
  } else {
    about << "No coordinate system yet";
  }
  if (session->settings && session->settings->insUnits > 0)
    about << Utf8Text(CadDrawingInsUnitsName(session->settings->insUnits));
  model.detail = about.join("  ·  ");

  // Open drawings first, in tab order, then the project's other saved drawings by name.
  const auto recents = recent::Load(m_StartDataDirectory / "gosurvey-recent.json");
  QStringList openPaths, unsavedPaths;
  for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
    const auto& tab = m_State.drawingTabs[static_cast<std::size_t>(i)];
    if (tab.projectUid != projectUid) continue;
    const auto& document = m_State.documents[static_cast<std::size_t>(i)];  // no drawing is active on this page
    ProjectHomeModel::Drawing drawing;
    drawing.name = Utf8Text(tab.name);
    drawing.path = Utf8Text(document.filePath);
    drawing.tab = i;
    const bool dirty = document.cadGpuRevision != document.savedRevision;
    drawing.status = drawing.path.isEmpty() ? "Open  ·  not saved yet" : dirty ? "Open  ·  unsaved changes" : "Open";
    if (!drawing.path.isEmpty()) drawing.picture = DrawingThumbnail(drawing.path, recents);
    // The same file open in two tabs is one drawing with unsaved changes (issue #726).
    if (dirty && std::none_of(unsavedPaths.begin(), unsavedPaths.end(),
                              [&](const QString& listed) { return SameFile(listed, drawing.path); })) {
      addProblem(Problem::Kind::Unsaved, drawing.name + " has unsaved changes", {}).tab = i;
      unsavedPaths << drawing.path;
    }
    openPaths << drawing.path;
    model.drawings.push_back(std::move(drawing));
  }
  const auto openCount = static_cast<std::ptrdiff_t>(model.drawings.size());
  QStringList pdfs, clouds, others;
  for (const auto& item : project.items) {
    if (projturn::IsRecordPath(project, item.path)) continue;
    if (QFileInfo(Utf8Text(item.path)).suffix().compare("dwg", Qt::CaseInsensitive) != 0) {
      const auto role = projfiles::RoleForFile(std::filesystem::u8path(item.path));
      (role == projfiles::Role::Pdf ? pdfs : role == projfiles::Role::PointCloud ? clouds : others)
          << QDir::fromNativeSeparators(Utf8Text(projfiles::ResolveItem(project, item)));
      continue;
    }
    const QString path = Utf8Text(projfiles::ResolveItem(project, item));
    const QFileInfo info(path);
    if (!info.exists() || std::any_of(openPaths.begin(), openPaths.end(),
                                      [&](const QString& open) { return SameFile(open, path); })) continue;
    ProjectHomeModel::Drawing drawing;
    drawing.name = info.completeBaseName();
    drawing.path = path;
    drawing.status = "Saved " + WhenText(info.lastModified());
    drawing.picture = DrawingThumbnail(path, recents);
    model.drawings.push_back(std::move(drawing));
  }
  std::sort(model.drawings.begin() + openCount, model.drawings.end(),
            [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
  if (!pdfs.isEmpty()) model.files.push_back({"PDFs", pdfs});
  if (!clouds.isEmpty()) model.files.push_back({"Point clouds", clouds});
  if (!others.isEmpty()) model.files.push_back({"Other files", others});

  const auto list = [](const std::vector<std::string>& paths) {
    QStringList lines;
    for (const auto& path : paths) lines << Utf8Text(path);
    return lines.join('\n');
  };
  const auto fileName = [](const std::string& path) { return QFileInfo(Utf8Text(path)).fileName(); };
  if (!session->pointsError.empty())
    addProblem(Problem::Kind::Notice, "The shared survey points could not be read", Utf8Text(session->pointsError));
  const auto health = ProjectHealthFor(m_State, projectUid);
  for (const auto& path : health.missing)
    addProblem(Problem::Kind::Missing, fileName(path) + " is missing",
               Utf8Text(path) + "\nThe project lists this file, but it is not on disk.").id = Utf8Text(path);
  std::vector<std::string> linked;  // one that is also missing is listed above: it cannot be copied in
  for (const auto& path : health.linked)
    if (std::find(health.missing.begin(), health.missing.end(), path) == health.missing.end()) linked.push_back(path);
  if (!linked.empty())
    addProblem(Problem::Kind::Linked,
               linked.size() == 1 ? fileName(linked.front()) + " is outside the project"
                                  : QString("%1 files are outside the project").arg(linked.size()),
               "Not included when you share the project:\n" + list(linked));
  for (const auto& path : health.unavailable)
    addProblem(Problem::Kind::Notice, fileName(path) + " needs a newer GoSurvey", Utf8Text(path));
  if (const auto untracked = projfiles::FindUntracked(project); !untracked.empty())
    addProblem(Problem::Kind::Untracked,
               untracked.size() == 1 ? fileName(untracked.front()) + " is in the folder but not in the project"
                                     : QString("%1 files are in the folder but not in the project").arg(untracked.size()),
               list(untracked));
  model.pointsAvailable = session->points != nullptr;
  model.pointCount = session->points ? static_cast<int>(session->points->points.size()) : 0;

  std::vector<std::string> unreadable;
  const auto records = projturn::List(project, &unreadable);
  for (const auto& why : unreadable) {
    const QString text = Utf8Text(why);
    addProblem(Problem::Kind::Notice, "Turnover record " + text.section(": ", 0, 0) + " could not be read", text);
  }
  const std::string signature = projturn::ComparisonKey(project, records);
  if (!m_TurnoverCheck || m_TurnoverCheck->signature != signature) {
    m_TurnoverCheck.reset();  // stops one still running
    auto check = std::make_shared<TurnoverCheck>();
    check->signature = signature;
    if (records.empty()) check->done = true;
    else check->work = std::async(std::launch::async, [project, records, cancel = &check->cancel] {
      std::map<std::string, projturn::Changes> results;
      projturn::Checksums checksums;
      for (const auto& record : records) {
        if (cancel->load()) break;
        results[record.file] = projturn::CompareWithDisk(project, record, cancel, &checksums);
      }
      return results;
    });
    m_TurnoverCheck = std::move(check);
  }
  for (const auto& record : records) {
    ProjectHomeModel::Turnover turnover;
    turnover.recipient = Utf8Text(record.recipient);
    const auto count = record.contents.empty() ? record.items.size() : record.contents.size();
    if (!record.package.empty()) {
      const auto package = project.Folder() / std::filesystem::u8path(record.package);
      std::error_code ec;
      if (std::filesystem::is_regular_file(package, ec)) turnover.package = QString::fromStdWString(package.wstring());
    }
    turnover.detail = QString("%1  ·  %2 file%3")
                          .arg(QDateTime::fromSecsSinceEpoch(record.createdUnix).toString("d MMM yyyy"))
                          .arg(count).arg(count == 1 ? "" : "s");
    if (const auto found = m_TurnoverCheck->results.find(record.file);
        found != m_TurnoverCheck->results.end() && !found->second.cancelled) {
      const auto named = [&](const std::string& path) {
        const bool points = std::any_of(record.contents.begin(), record.contents.end(),
                                        [&](const auto& content) { return content.kind == "points" && content.from == path; });
        return points ? QString("Survey points") : Utf8Text(path);
      };
      for (const auto& path : found->second.changed) turnover.differences << named(path);
      for (const auto& path : found->second.missing) turnover.differences << named(path) + " (missing)";
      turnover.state = found->second.Current() ? ProjectHomeModel::Turnover::State::Current
                                               : ProjectHomeModel::Turnover::State::Changed;
    }
    model.turnovers.push_back(std::move(turnover));
  }
  return model;
}

void EditorWindow::ServiceTurnoverCheck() {
  if (!m_TurnoverCheck || m_TurnoverCheck->done || !m_TurnoverCheck->work.valid() ||
      m_TurnoverCheck->work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  m_TurnoverCheck->results = m_TurnoverCheck->work.get();
  m_TurnoverCheck->done = true;
  if (m_State.activeDrawingIdx == 0 && m_State.projectHomeUid != 0) RefreshProjectHome();
}

void EditorWindow::RefreshProjectHome() {
  if (m_ProjectHome && ProjectSession(m_State, m_State.projectHomeUid))
    m_ProjectHome->SetModel(BuildProjectHomeModel(m_State.projectHomeUid));
}

void EditorWindow::ShowProjectHome(std::uint32_t projectUid) {
  if (!ProjectSession(m_State, projectUid)) return;
  if (m_State.activeDrawingIdx != 0 && !SwitchDrawing(0)) return;
  m_State.projectHomeUid = projectUid;
  LoadCoordinateSystemDictionaries();  // the page names the project's coordinate system
  Refresh();
}

int EditorWindow::DocumentTabOf(int drawingIndex) const {
  const auto& projects = m_State.openProjects;
  if (drawingIndex > 0) return static_cast<int>(projects.size()) + drawingIndex;
  for (std::size_t i = 0; i < projects.size(); ++i)
    if (projects[i].uid == m_State.projectHomeUid) return 1 + static_cast<int>(i);
  return 0;
}

void EditorWindow::ActivateDocumentTab(int tab) {
  const int homes = static_cast<int>(m_State.openProjects.size());
  if (tab >= 1 && tab <= homes) ShowProjectHome(m_State.openProjects[static_cast<std::size_t>(tab - 1)].uid);
  else if (tab >= 0) SwitchDrawing(tab == 0 ? 0 : tab - homes);
}

void EditorWindow::CloseDocumentTab(int tab) {
  const int homes = static_cast<int>(m_State.openProjects.size());
  if (tab >= 1 && tab <= homes) CloseProject(m_State.openProjects[static_cast<std::size_t>(tab - 1)].uid);
  else if (tab > homes) CloseDrawing(tab - homes);
}

bool EditorWindow::CloseProject(std::uint32_t projectUid) {
  if (RefuseDrawingChangeDuringBlockEdit("Close project")) return false;
  WaitForBackgroundSave();
  // Closing the drawings brings each one to the front; go back to where the user was afterwards.
  const auto homeBefore = m_State.projectHomeUid;
  const auto tabBefore = m_State.activeDrawingIdx > 0 ? m_State.drawingTabs[static_cast<std::size_t>(m_State.activeDrawingIdx)].uid : 0;
  for (int i = static_cast<int>(m_State.drawingTabs.size()) - 1; i > 0; --i) {
    if (m_State.drawingTabs[static_cast<std::size_t>(i)].projectUid != projectUid) continue;
    const auto before = m_State.drawingTabs.size();
    CloseDrawing(i);
    if (m_State.drawingTabs.size() == before) return false;  // the user kept it open
  }
  auto* session = ProjectSession(m_State, projectUid);
  if (!session) return true;
  if (!FlushProjectPointDb(*session, m_Log)) {
    QMessageBox::warning(this, "Close project", "The project's survey points could not be saved, so the project stays "
                                                "open. Resolve the write error and close it again.");
    return false;
  }
  if (!session->readOnly) gsproj::Release(session->project.file, session->me);
  m_State.openProjects.erase(m_State.openProjects.begin() + (session - m_State.openProjects.data()));
  if (m_State.projectHomeUid == projectUid) m_State.projectHomeUid = 0;
  if (tabBefore != 0) {
    for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i)
      if (m_State.drawingTabs[static_cast<std::size_t>(i)].uid == tabBefore) { SwitchDrawing(i); break; }
  } else if (homeBefore != projectUid && ProjectSession(m_State, homeBefore)) {
    ShowProjectHome(homeBefore);
  } else if (m_State.activeDrawingIdx != 0) {
    SwitchDrawing(0);
  }
  Refresh();
  return true;
}

bool EditorWindow::ActivateProjectDrawing(std::uint32_t projectUid) {
  const auto* session = ProjectSession(m_State, projectUid);
  if (!session) return false;
  for (int i = static_cast<int>(m_State.drawingTabs.size()) - 1; i > 0; --i)
    if (m_State.drawingTabs[static_cast<std::size_t>(i)].projectUid == projectUid) return SwitchDrawing(i);
  QFileInfo latest;
  for (const auto& item : session->project.items) {
    const QFileInfo info(Utf8Text(projfiles::ResolveItem(session->project, item)));
    if (info.suffix().compare("dwg", Qt::CaseInsensitive) == 0 && info.exists() &&
        (!latest.exists() || info.lastModified() > latest.lastModified())) latest = info;
  }
  if (latest.exists()) OpenDrawing(latest.absoluteFilePath());
  else NewDrawing(projectUid);
  return m_State.activeDrawingIdx > 0;
}
