#include "EditorWindow.hpp"
#include "PdfPlot.hpp"
#include "GoSurvey/Qt/FullPrecisionSpinBox.hpp"
#include "EditorViewFrameDialog.hpp"
#include "EditorSheetsDialog.hpp"
#include "EditorSampleLinesDialog.hpp"
#include "EditorSectionSheetsDialog.hpp"
#include "EditorViewport.hpp"
#include "AdjustmentWindow.hpp"
#include "DrawingDocumentTabBar.hpp"
#include "EditorChrome.hpp"
#include "QtTheme.hpp"
#include "QtAppearance.hpp"
#include "QtText.hpp"
#include "TopographicArtwork.hpp"
#include "UserPrefs.hpp"
#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizeGrip>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryFile>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

void EditorWindow::Submit(const QString& command, bool fromCommandLine) {
  ResetDraftingInput();
  if (!command.trimmed().isEmpty()) {
    if (m_CommandHistory.isEmpty() || m_CommandHistory.last() != command) m_CommandHistory.push_back(command);
    if (m_CommandHistory.size() > 500) m_CommandHistory.removeFirst();
    m_HistoryIndex = static_cast<int>(m_CommandHistory.size());
    if (m_CommandBar) m_CommandBar->Append("Command: " + command.trimmed());
  }
  const QString verb = command.trimmed().toUpper();
  if (!fromCommandLine && (m_DrawingSavePrompt || m_SetFileDialogPending)) {
    m_DrawingSavePrompt.reset();
    m_SetFileDialogPending = false;
    m_Log.push_back("Command canceled.");
  }
  if (m_DrawingSavePrompt) {
    SubmitDrawingSavePrompt(command.trimmed());
    Refresh();
    return;
  }
  if (m_SetFileDialogPending || verb == "FILEDIA" || verb.startsWith("FILEDIA ")) {
    QSettings settings;
    const bool current = settings.value("editor/fileDialog", true).toBool();
    if (!m_SetFileDialogPending && verb == "FILEDIA") {
      CancelActiveCommand(m_State, m_Log);
      m_SetFileDialogPending = true;
      m_Log.push_back(current ? "Enter new value for FILEDIA <1>:" :
                               "Enter new value for FILEDIA <0>:");
      m_Command->setFocus();
      Refresh();
      return;
    }
    const QString value = m_SetFileDialogPending ? verb : verb.mid(7).trimmed();
    if (value == "0" || value == "1") {
      settings.setValue("editor/fileDialog", value == "1");
    } else if (!value.isEmpty()) {
      m_Log.push_back("FILEDIA expects 0 or 1.");
      Refresh();
      return;
    }
    m_SetFileDialogPending = false;
    m_Log.push_back(settings.value("editor/fileDialog", true).toBool() ? "FILEDIA = 1" : "FILEDIA = 0");
    Refresh();
    return;
  }
  if (verb == "LAYOUT") { ShowLayoutManager(); return; }
  if (verb.startsWith("LAYOUT ")) {
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("LAYOUT - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Layouts cannot be changed in a read-only drawing."); return; }
    HandleLayoutCommand(command.mid(7).toUtf8().toStdString(), m_State, m_Log); Refresh(); return;
  }
  if (verb == "PAGESETUP") { StartPageSetupCommand(m_State, m_Log); if (m_State.showPageSetupManager) ShowPageSetupManager(); else Refresh(); return; }
  if (verb == "BATCHPLOT" || verb == "PUBLISH") { m_State.batchPlotSelected.clear(); ShowBatchPlot(); return; }
  if (verb == "PLOT") {
    if (m_State.activeDrawingIdx == 0) {
      ShowStatusNotice("Open a drawing before plotting.", 3000);
      return;
    }
    RunRibbonAction("PLOT");
    return;
  }
  if ((verb == "PIPERUN" || verb == "PIPE") && m_State.active == AppCommandState::Kind::None && m_State.activeDrawingIdx > 0) {
    const QString commandText = RunPipeRunDialog();  // no arguments opens the dialog; it submits the command
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATEVIEWFRAMES") {  // REQ-517.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATEVIEWFRAMES - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "View frames cannot be created in a read-only drawing."); return; }
    if (m_State.drawing.alignments.empty()) { m_Log.push_back("CREATEVIEWFRAMES - this drawing has no alignment to frame."); Refresh(); return; }
    const QString commandText = RunCreateViewFramesDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATESHEETS") {  // REQ-518.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESHEETS - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sheets cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSheetsDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATESAMPLELINES") {  // REQ-519.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESAMPLELINES - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sample lines cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSampleLinesDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "GRADINGOPTIMIZE") {  // issues #813, #1783: no arguments opens the window, which stays beside the drawing
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("GRADINGOPTIMIZE - open a drawing first."); Refresh(); return; }
    // A read-only drawing still opens the window to watch the search; the window keeps Apply off.
    ShowGradingOptimizationWindow();
    return;
  }
  if (verb.startsWith("GRADINGOPTIMIZE ") && ActiveDrawingReadOnly()) {  // a Preview changes nothing, so it may run
    bool previewOnly = false;
    for (const QString& field : verb.mid(16).split(',').mid(2)) previewOnly = previewOnly || field.trimmed() == "PREVIEW";
    if (!previewOnly) { QMessageBox::information(this, "Read-only drawing", "Grading groups cannot be changed in a read-only drawing."); return; }
  }
  if (verb.startsWith("GRADINGGROUP ") && ActiveDrawingReadOnly()) {
    const QString option = verb.section(',', 1, 1).simplified();
    if (option != "LIST" && option != "FLOW" && !option.startsWith("FLOW ")) {
      QMessageBox::information(this, "Read-only drawing", "Grading groups cannot be changed in a read-only drawing.");
      return;
    }
  }
  if (verb == "CREATESECTIONSHEETS") {  // REQ-519.3: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESECTIONSHEETS - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sheets cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSectionSheetsDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "VPSCALE" || verb.startsWith("VPSCALE ")) {
    const QString value = command.trimmed().mid(7).trimmed();
    if (value.isEmpty()) ShowViewportScale();
    else if (ActiveDrawingReadOnly()) QMessageBox::information(this, "Read-only drawing", "Viewport scale cannot be changed in a read-only drawing.");
    else { HandleVpscaleCommand(value.toUtf8().toStdString(), m_State, m_Log); Refresh(); }
    return;
  }
  if (m_State.activeDrawingIdx == 0) {
    // With no drawing there is nothing to undo or paste into, and the fallback below would create one.
    static const QStringList needDrawing{"UNDO", "U", "REDO", "PASTE", "PASTECLIP", "COPYCLIP", "CUT"};
    if (needDrawing.contains(verb)) return;
  }
  if (verb == "NEW") NewDrawing();
  else if (verb == "COPYCLIP") CopySelectionToClipboard(m_State, m_Log);
  else if (verb == "CUT") CutSelection();
  else if (verb == "PASTECLIP") StartPasteCommand(m_State, m_Log);
  else if (verb == "NEWPROJECT") NewProject();
  else if (verb == "OPENPROJECT") {
    const auto path = QtFilePicker::getOpenFileName(this, "Open project", {}, "GoSurvey projects (*.gsproj *.gspack)");
    if (!path.isEmpty()) OpenFile(path);
  }
  else if (verb == "PROJECTSETTINGS") {
    if (const auto uid = ActiveOrHomeProjectUid(m_State)) ShowProjectSettings(uid);
    else QMessageBox::information(this, "Project Settings", "Open a project first.");
  }
  else if (verb == "ADDPDFTOPROJECT") AddPdfToProjectFromDisk();
  else if (verb == "ADDDRAWING" && m_State.activeDrawingIdx == 0) {
    if (const auto uid = ActiveOrHomeProjectUid(m_State)) ShowAddDrawing(uid);
    else QMessageBox::information(this, "Add Drawing to Project", "Open a project first.");
  }
  else if (verb == "POINTCLOUDATTACH" || verb == "IMPORTPOINTCLOUD") ShowPointCloudAttach();
  else if ((verb.startsWith("POINTCLOUDATTACH ") || verb.startsWith("IMPORTPOINTCLOUD ")) && ActiveDrawingReadOnly())
    QMessageBox::information(this, "Attach Point Cloud", "This drawing is read-only. No point cloud was attached.");
  else if (verb == "POINTCLOUDCLASSES" || verb == "PCCLASSES") ShowPointCloudClasses();
  else if (verb == "POINTCLOUDSETUPS" || verb == "PCSETUPS") ShowPointCloudSetups();
  else if (verb == "POINTCLOUDGROUND" || verb == "PCGROUND") ShowPointCloudGround();
  else if (verb == "POINTCLOUDSURFACE" || verb == "PCSURFACE") ShowPointCloudSurface();
  else if (verb == "POINTCLOUDPOINT" || verb == "PCPOINT") ShowPointCloudPoint();
  else if (verb == "POINTCLOUDSLICE" || verb == "PCSLICE") ShowPointCloudSlice();
  else if (verb == "POINTCLOUDCOMPARE" || verb == "PCCOMPARE") ShowPointCloudCompare();
  else if (verb == "POINTCLOUDCLASH" || verb == "PCCLASH") ShowPointCloudClash();
  else if (verb == "POINTCLOUDGRID" || verb == "PCGRID") ShowPointCloudGrid();
  else if (verb == "EXPORTPTS") ShowPointCloudExport(0);
  else if (verb == "EXPORTPTX") ShowPointCloudExport(1);
  else if (verb == "EXPORTLAS") ShowPointCloudExport(2);
  else if (verb == "EXPORTLAZ") ShowPointCloudExport(3);
  else if (verb == "EXPORTLANDXML") {
    if (m_State.activeDrawingIdx == 0) QMessageBox::information(this, "Export to LandXML", "Open a drawing to export first.");
    else {
      QString path = QtFilePicker::getSaveFileName(this, "Export to LandXML", {}, "LandXML (*.xml)");
      if (!path.isEmpty()) {
        if (QFileInfo(path).suffix().isEmpty()) path += ".xml";
        Submit("EXPORTLANDXML \"" + QDir::toNativeSeparators(path) + "\"");
      }
    }
  }
  else if (verb == "IMPORTLANDXML") {
    if (m_State.activeDrawingIdx == 0) QMessageBox::information(this, "Import LandXML", "Open a drawing to import into first.");
    else if (ActiveDrawingReadOnly()) QMessageBox::information(this, "Read-only drawing", "LandXML cannot be imported into a read-only drawing.");
    else {
      QString path = QtFilePicker::getOpenFileName(this, "Import LandXML", {}, "LandXML (*.xml *.landxml)");
      if (!path.isEmpty()) Submit("IMPORTLANDXML \"" + QDir::toNativeSeparators(path) + "\"");
    }
  }
  else if (verb == "PROJECTHEALTH" || verb == "PACKPROJECT" || verb == "TURNOVER" || verb == "REFRESH") {
    const std::uint32_t uid = ActiveOrHomeProjectUid(m_State);
    if (!uid) QMessageBox::information(this, "Project", "Open a project first.");
    else if (verb == "PROJECTHEALTH") ShowProjectHealth(uid);
    else if (verb == "PACKPROJECT") ShowProjectShare(uid);
    else if (verb == "TURNOVER") ShowProjectTurnover(uid);
    else RefreshProjectFiles();
  }
  else if (verb == "OPENPACK") OpenPackedProject();
  else if (verb == "OPEN") {
    const QString path = QtFilePicker::getOpenFileName(this, "Open drawing", {}, "Drawing (*.dwg *.dxf)");
    if (!path.isEmpty()) OpenDrawing(path);
  } else if (verb == "QSAVE") SaveDrawing(DrawingSaveMode::QuickSave, true);
  else if (verb == "SAVE") SaveDrawing(DrawingSaveMode::SaveCopy, true);
  else if (verb == "SAVEAS") SaveDrawing(DrawingSaveMode::SaveAs, true);
  else if (verb == "SAVETEMPLATE") SaveDrawingTemplate();
  else if (verb == "DRAWINGRECOVERY" || verb == "RECOVER") ShowAutosaveRecoveryDialog(true);
  else if (verb == "PDFVIEW") ShowPdf();
  else if (verb == "PDFSPLIT") ShowPdfSplit();
  else if (verb == "LSAEDITOR" || verb == "LSA EDITOR" || verb == "LSA" ||
           verb == "TRAVERSE" || verb == "TRAV" || verb == "TRAVERSEEDITOR")
    ShowAdjustment();
  else if (verb == "POINTDATABASE") ShowPoints(true);
  else {
    if (m_State.activeDrawingIdx == 0) NewDrawing();
    const QByteArray input = verb == "CLOSE" && m_State.blockTest ? QByteArray("BCLOSE") : command.toUtf8();
    std::vector<char> buffer(input.begin(), input.end());
    buffer.push_back('\0');
    const bool previousCrosshair3d = m_State.viewportCrosshair3d;
    ProcessCommandLineSubmit(buffer.data(), static_cast<int>(buffer.size()), m_State, m_Log);
    if (m_State.viewportCrosshair3d != previousCrosshair3d && !SaveUserStartupPrefs(m_State))
      m_Log.push_back("CROSSHAIR3D - could not save the preference. The setting remains active for this session.");
    if (m_State.blockEditPickerOpen) ShowBlockEditorPicker();
    if (!m_State.pendingLandXmlConflictPoints.empty()) AskLandXmlPointConflicts();
  }
  Refresh();
}

void EditorWindow::AskLandXmlPointConflicts() {
  auto& pending = m_State.pendingLandXmlConflictPoints;
  QStringList numbers;
  for (const SurveyPoint& point : pending) numbers << QString::number(point.id);
  QMessageBox box(QMessageBox::Question, "LandXML point numbers already exist",
                  QString("%1 imported point number(s) already exist in this drawing: %2.\n"
                          "Overwrite replaces the existing points. Offset keeps both.")
                      .arg(pending.size()).arg(numbers.join(", ")),
                  QMessageBox::NoButton, this);
  auto* overwrite = box.addButton("Overwrite", QMessageBox::DestructiveRole);
  auto* offset = box.addButton("Offset", QMessageBox::AcceptRole);
  box.addButton(QMessageBox::Cancel);
  box.exec();
  int offsetBy = 0;
  bool answered = box.clickedButton() == overwrite || box.clickedButton() == offset;
  if (box.clickedButton() == offset) {
    int maxId = 0;
    for (const SurveyPoint& point : m_State.drawing.surveyPoints) maxId = std::max(maxId, point.id);
    bool ok = false;
    offsetBy = QInputDialog::getInt(this, "Offset point numbers", "ID offset", std::max(maxId, 1), 0, 1000000, 1, &ok);
    answered = ok;
  }
  if (!answered) {
    m_Log.push_back("IMPORTLANDXML — " + std::to_string(pending.size()) + " conflicting point(s) not written.");
  } else {
    PushUndoSnapshot(m_State, "Import LandXML points");
    ResolveConflictingWorldSurveyPoints(m_State, pending, box.clickedButton() == overwrite, offsetBy, &m_Log);
  }
  pending.clear();
  Refresh();
}

bool EditorWindow::ActiveDrawingReadOnly() const {
  if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) return false;
  const auto uid = m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid;
  for (const auto& session : m_State.openProjects) if (session.uid == uid) return session.readOnly;
  return false;
}

bool EditorWindow::RefuseReadOnlyEdit() {
  if (!ActiveDrawingReadOnly()) return false;
  m_Log.push_back("The drawing is read-only; nothing was changed.");
  Refresh();  // puts the control that was clicked back to the drawing's value
  return true;
}

void EditorWindow::CutSelection() {
  // Cut erases what it copies, so a read-only drawing refuses it (REQ-382). DELETE does not check this yet.
  if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Objects cannot be cut from a read-only drawing."); return; }
  CutSelectionToClipboard(m_State, m_Log);
  Refresh();
}

void EditorWindow::ShowLayoutManager() {
  if (m_State.activeDrawingIdx == 0) { QMessageBox::information(this, "Layout Manager", "Open a drawing to manage its layouts."); return; }
  QDialog dialog(this); dialog.setObjectName("layoutManager"); dialog.setWindowTitle("Layout Manager"); dialog.resize(420, 260);
  auto* outer = new QVBoxLayout(&dialog);
  auto* description = new QLabel("Switch between model space and paper layouts, or manage the drawing’s sheets.", &dialog);
  description->setWordWrap(true); outer->addWidget(description);
  auto* list = new QListWidget(&dialog); list->setObjectName("layoutManagerList"); outer->addWidget(list, 1);
  auto* row = new QHBoxLayout(); outer->addLayout(row);
  auto* setCurrent = new QPushButton("Set Current", &dialog); setCurrent->setObjectName("layoutSetCurrent");
  auto* add = new QPushButton("New", &dialog); add->setObjectName("layoutNew");
  auto* rename = new QPushButton("Rename…", &dialog); rename->setObjectName("layoutRename");
  auto* remove = new QPushButton("Delete", &dialog); remove->setObjectName("layoutDelete");
  auto* setup = new QPushButton("Page Setup…", &dialog); setup->setObjectName("layoutPageSetup");
  row->addWidget(setCurrent); row->addWidget(add); row->addWidget(rename); row->addWidget(remove); row->addWidget(setup); row->addStretch();
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog); outer->addWidget(buttons);
  const bool writable = !ActiveDrawingReadOnly();
  for (auto* b : {add, rename, remove}) b->setEnabled(writable);
  auto refill = [&] {
    list->clear();
    list->addItem("Model");
    for (const auto& layout : m_State.drawing.paperLayouts) list->addItem(QString::fromUtf8(layout.name.c_str()));
    list->setCurrentRow(m_State.activeSpaceIndex < 0 ? 0 : m_State.activeSpaceIndex + 1);
    setup->setEnabled(list->currentRow() > 0);
  };
  refill();
  connect(setCurrent, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow();
    if (rowIndex >= 0) { SetActiveSpace(m_State, rowIndex == 0 ? kModelSpaceIndex : rowIndex - 1); Refresh(); refill(); }
  });
  connect(list, &QListWidget::currentRowChanged, &dialog, [&, list, setup](int rowIndex) { setup->setEnabled(rowIndex > 0); });
  connect(list, &QListWidget::itemDoubleClicked, &dialog, [&, list](QListWidgetItem*) {
    const int rowIndex = list->currentRow();
    SetActiveSpace(m_State, rowIndex == 0 ? kModelSpaceIndex : rowIndex - 1); Refresh();
  });
  connect(add, &QPushButton::clicked, &dialog, [&] {
    PushUndoSnapshot(m_State, "Create layout");
    const int index = AddPaperLayout(m_State);
    SetActiveSpace(m_State, index); Refresh(); refill(); list->setCurrentRow(index + 1);
  });
  connect(rename, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow(); if (rowIndex <= 0) return;
    const int index = rowIndex - 1;
    bool ok = false;
    const QString name = QInputDialog::getText(&dialog, "Rename Layout", "Layout name:", QLineEdit::Normal,
        QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(index)].name.c_str()), &ok).trimmed();
    if (!ok) return;
    const auto previous = m_Log.size();
    HandleLayoutCommand("RENAME " + m_State.drawing.paperLayouts[static_cast<size_t>(index)].name + " " + name.toUtf8().toStdString(), m_State, m_Log);
    if (m_Log.size() > previous && m_Log.back().find("renamed") == std::string::npos)
      QMessageBox::warning(&dialog, "Rename Layout", QString::fromUtf8(m_Log.back().c_str()));
    Refresh(); refill(); list->setCurrentRow(index + 1);
  });
  connect(remove, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow(); if (rowIndex <= 0) return;
    const int index = rowIndex - 1;
    const QString name = list->currentItem()->text();
    if (QMessageBox::question(&dialog, "Delete Layout", "Delete layout “" + name + "”? This can be undone.") != QMessageBox::Yes) return;
    DeletePaperLayout(m_State, index); Refresh(); refill();
  });
  connect(setup, &QPushButton::clicked, &dialog, [&] { const int rowIndex = list->currentRow(); if (rowIndex > 0) ShowPageSetupManager(rowIndex - 1); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
  dialog.exec();
}

bool EditorWindow::BatchPlotLayoutsToFile(const std::vector<int>& layoutIndices, const QString& outputPath,
                                          QString* outError) {
  auto fail = [&](const QString& msg) {
    const std::string logLine = msg.toUtf8().toStdString();
    if (m_Log.empty() || m_Log.back() != logLine) m_Log.push_back(logLine);
    if (outError) *outError = msg;
    return false;
  };
  if (layoutIndices.empty()) return fail("BATCHPLOT — select at least one layout.");
  if (outputPath.trimmed().isEmpty()) return fail("BATCHPLOT — choose an output PDF path.");
  const QString stagingTemplate = QFileInfo(outputPath).dir().filePath(".gosurvey-batchplot-XXXXXX.pdf");
  QTemporaryFile staged(stagingTemplate);
  if (!staged.open()) return fail("BATCHPLOT — could not create a temporary output file.");
  const QString stagedPath = staged.fileName();
  staged.close();
  if (!PlotLayoutsToPdf(m_State, layoutIndices, stagedPath.toUtf8().constData(), m_Log)) {
    return fail(m_Log.empty() ? QString("BATCHPLOT — plotting failed.") : QString::fromUtf8(m_Log.back().c_str()));
  }
  QFile source(stagedPath);
  QSaveFile destination(outputPath);
  if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) {
    return fail("BATCHPLOT — could not open the final PDF file for writing.");
  }
  QByteArray buffer(64 * 1024, Qt::Uninitialized);
  while (!source.atEnd()) {
    const qint64 bytesRead = source.read(buffer.data(), buffer.size());
    if (bytesRead <= 0 || destination.write(buffer.constData(), bytesRead) != bytesRead) {
      destination.cancelWriting();
      return fail("BATCHPLOT — could not write the completed PDF.");
    }
  }
  source.close();
  if (!destination.commit()) return fail("BATCHPLOT — could not finalize the output PDF.");
  const std::string summary =
      "BATCHPLOT — wrote " + std::to_string(layoutIndices.size()) + " page(s) to " + outputPath.toUtf8().toStdString();
  if (!m_Log.empty() && m_Log.back().find("PLOT — wrote ") == 0) m_Log.back() = summary;
  else m_Log.push_back(summary);
  return true;
}

void EditorWindow::ShowBatchPlot() {
  m_State.showBatchPlotDialog = false;
  if (m_State.activeDrawingIdx == 0) {
    QMessageBox::information(this, "Batch Plot", "Open a drawing to batch plot its layouts.");
    return;
  }
  if (m_State.drawing.paperLayouts.empty()) {
    QMessageBox::information(this, "Batch Plot", "This drawing has no paper layouts to plot. Create a layout first.");
    return;
  }

  QDialog dialog(this);
  dialog.setObjectName("batchPlotDialog");
  dialog.setWindowTitle("Batch Plot");
  dialog.resize(480, 390);
  auto* outer = new QVBoxLayout(&dialog);
  outer->setSpacing(10);

  auto* description = new QLabel(
      "Choose the layouts to combine into one multi-page PDF. Sheets plot in the order shown.", &dialog);
  description->setWordWrap(true);
  outer->addWidget(description);

  auto* list = new QListWidget(&dialog);
  list->setObjectName("batchPlotList");
  list->setAlternatingRowColors(true);
  const auto& layouts = m_State.drawing.paperLayouts;
  const bool usePreset = !m_State.batchPlotSelected.empty();
  for (int i = 0; i < static_cast<int>(layouts.size()); ++i) {
    const PaperLayout& L = layouts[static_cast<size_t>(i)];
    const int vpCount = static_cast<int>(L.viewports.size());
    const QString label = QString("%1  —  %2\" × %3\" %4 (%5 %6)")
        .arg(QString::fromUtf8(L.name.c_str()))
        .arg(L.sheetWidthIn(), 0, 'g', 4)
        .arg(L.sheetHeightIn(), 0, 'g', 4)
        .arg(L.landscape ? "Landscape" : "Portrait")
        .arg(vpCount)
        .arg(vpCount == 1 ? "viewport" : "viewports");
    auto* item = new QListWidgetItem(label, list);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setData(Qt::UserRole, i);
    const bool checked = !usePreset ||
        std::find(m_State.batchPlotSelected.begin(), m_State.batchPlotSelected.end(), i) != m_State.batchPlotSelected.end();
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  }
  outer->addWidget(list, 1);

  auto* selectRow = new QHBoxLayout();
  auto* selectAll = new QPushButton("Select All", &dialog);
  selectAll->setObjectName("batchPlotSelectAll");
  auto* selectNone = new QPushButton("Select None", &dialog);
  selectNone->setObjectName("batchPlotSelectNone");
  auto* countLabel = new QLabel(&dialog);
  countLabel->setObjectName("batchPlotCountLabel");
  selectRow->addWidget(selectAll);
  selectRow->addWidget(selectNone);
  selectRow->addStretch();
  selectRow->addWidget(countLabel);
  outer->addLayout(selectRow);

  auto* openAfter = new QCheckBox("Open PDF after plotting", &dialog);
  openAfter->setObjectName("batchPlotOpenAfter");
  openAfter->setChecked(true);
  outer->addWidget(openAfter);

  auto* actionRow = new QHBoxLayout();
  actionRow->addStretch();
  auto* cancel = new QPushButton("Cancel", &dialog);
  cancel->setObjectName("batchPlotCancel");
  auto* plotBtn = new QPushButton("Plot to PDF…", &dialog);
  plotBtn->setObjectName("batchPlotOk");
  plotBtn->setProperty("primary", true);
  plotBtn->setDefault(true);
  actionRow->addWidget(cancel);
  actionRow->addWidget(plotBtn);
  outer->addLayout(actionRow);

  auto checkedIndices = [list]() {
    std::vector<int> out;
    for (int r = 0; r < list->count(); ++r) {
      if (auto* it = list->item(r); it && it->checkState() == Qt::Checked)
        out.push_back(it->data(Qt::UserRole).toInt());
    }
    return out;
  };
  auto syncState = [&] {
    const int n = static_cast<int>(checkedIndices().size());
    const int total = list->count();
    countLabel->setText(QString("%1 of %2 %3 selected").arg(n).arg(total).arg(total == 1 ? "sheet" : "sheets"));
    plotBtn->setEnabled(n > 0);
  };
  syncState();

  connect(list, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem*) { syncState(); });
  connect(selectAll, &QPushButton::clicked, &dialog, [&] {
    const QSignalBlocker block(list);
    for (int r = 0; r < list->count(); ++r) list->item(r)->setCheckState(Qt::Checked);
    syncState();
  });
  connect(selectNone, &QPushButton::clicked, &dialog, [&] {
    const QSignalBlocker block(list);
    for (int r = 0; r < list->count(); ++r) list->item(r)->setCheckState(Qt::Unchecked);
    syncState();
  });
  connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);

  QString plottedPath;
  bool shouldOpen = false;
  connect(plotBtn, &QPushButton::clicked, &dialog, [&] {
    const std::vector<int> selected = checkedIndices();
    if (selected.empty()) return;
    m_State.batchPlotSelected = selected;
    QString initialName = "Sheet Set.pdf";
    if (m_State.activeDrawingIdx > 0 &&
        static_cast<size_t>(m_State.activeDrawingIdx) < m_State.drawingTabs.size()) {
      const QString tabName = QString::fromUtf8(m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].name.c_str()).trimmed();
      if (!tabName.isEmpty()) initialName = QFileInfo(tabName).completeBaseName() + ".pdf";
    }
    QtFilePicker saveDialog(&dialog, "Batch Plot to PDF", initialName, "PDF (*.pdf)",
                            QFileDialog::AnyFile, QFileDialog::AcceptSave);
    saveDialog.setObjectName("batchPlotSaveDialog");
    saveDialog.setDefaultSuffix("pdf");
    if (saveDialog.exec() != QDialog::Accepted || saveDialog.selectedFiles().empty()) return;
    QString outputPath = saveDialog.selectedFiles().front();
    if (QFileInfo(outputPath).suffix().isEmpty()) outputPath += ".pdf";
    QString error;
    if (!BatchPlotLayoutsToFile(selected, outputPath, &error)) {
      QMessageBox::warning(&dialog, "Batch Plot", error);
      return;
    }
    plottedPath = outputPath;
    shouldOpen = openAfter->isChecked();
    dialog.accept();
  });

  if (dialog.exec() == QDialog::Accepted && shouldOpen && !plottedPath.isEmpty()) {
    ShowPdfFile(plottedPath);
  }
  Refresh();
}

void EditorWindow::ShowPageSetupEditor(int targetIndex) {
  const int layoutIndex = m_State.pageSetupLayoutIdx;
  const bool saved = targetIndex >= 0 && targetIndex < static_cast<int>(m_State.drawing.savedPageSetups.size());
  if (!saved && (layoutIndex < 0 || layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size()))) return;
  PageSetup draft = saved ? m_State.drawing.savedPageSetups[static_cast<size_t>(targetIndex)]
      : PageSetupFromLayout(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)], "*" + m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name + "*");
  const PageSetup was = draft;
  QDialog dialog(this); dialog.setObjectName("pageSetupEditor"); dialog.setWindowTitle("Page Setup — " + QString::fromUtf8(draft.name.c_str()));
  auto* form = new QFormLayout(&dialog);
  auto* paper = new QComboBox(&dialog); paper->setObjectName("pageSetupPaper");
  for (int i = 0; i < kPaperSizePresetCount; ++i) paper->addItem(QString::fromUtf8(kPaperSizePresets[i].name), i);
  paper->addItem("Custom", -1); paper->setCurrentIndex(std::max(0, draft.presetIdx < 0 ? paper->count() - 1 : draft.presetIdx)); form->addRow("Paper size", paper);
  auto* orientation = new QComboBox(&dialog); orientation->addItems({"Portrait", "Landscape"}); orientation->setCurrentIndex(draft.landscape ? 1 : 0); form->addRow("Orientation", orientation);
  auto* customWidth = new FullPrecisionSpinBox(&dialog); customWidth->setRange(0.1, 1e5); customWidth->setSuffix(" in"); FillBox(*customWidth, draft.portraitWidthIn); form->addRow("Custom width", customWidth);
  auto* customHeight = new FullPrecisionSpinBox(&dialog); customHeight->setRange(0.1, 1e5); customHeight->setSuffix(" in"); FillBox(*customHeight, draft.portraitHeightIn); form->addRow("Custom height", customHeight);
  auto* fit = new QCheckBox("Fit to paper", &dialog); fit->setChecked(draft.fitToPaper); form->addRow("Plot scale", fit);
  auto* scale = new FullPrecisionSpinBox(&dialog); scale->setRange(0.0001, 1e9); FillBox(*scale, draft.scaleModelPerPaperIn); form->addRow("Plot ratio (1 : N)", scale);
  auto* offsetX = new FullPrecisionSpinBox(&dialog); offsetX->setRange(-1e6, 1e6); FillBox(*offsetX, draft.offsetXIn); form->addRow("Offset X (in)", offsetX);
  auto* offsetY = new FullPrecisionSpinBox(&dialog); offsetY->setRange(-1e6, 1e6); FillBox(*offsetY, draft.offsetYIn); form->addRow("Offset Y (in)", offsetY);
  auto* center = new QCheckBox("Center the plot", &dialog); center->setChecked(draft.centerPlot); form->addRow("Placement", center);
  auto* plotStylePath = new QLineEdit(QString::fromUtf8(draft.plotStyleTablePath.c_str()), &dialog);
  plotStylePath->setObjectName("pageSetupPlotStyleTablePath");
  auto* browsePlotStyle = new QPushButton("Browse…", &dialog);
  auto* plotStyleRow = new QWidget(&dialog); auto* plotStyleRowLayout = new QHBoxLayout(plotStyleRow);
  plotStyleRowLayout->setContentsMargins(0, 0, 0, 0); plotStyleRowLayout->addWidget(plotStylePath); plotStyleRowLayout->addWidget(browsePlotStyle);
  form->addRow("Plot style table", plotStyleRow);
  connect(browsePlotStyle, &QPushButton::clicked, &dialog, [this, plotStylePath] {
    const QString path = QtFilePicker::getOpenFileName(this, "Select plot style table", plotStylePath->text(),
                                                       "Plot style tables (*.ctb *.stb)");
    if (!path.isEmpty()) plotStylePath->setText(path);
  });
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); form->addRow(buttons);
  const bool writable = !ActiveDrawingReadOnly();
  for (QWidget* widget : {static_cast<QWidget*>(paper), static_cast<QWidget*>(orientation), static_cast<QWidget*>(customWidth), static_cast<QWidget*>(customHeight), static_cast<QWidget*>(fit), static_cast<QWidget*>(scale), static_cast<QWidget*>(offsetX), static_cast<QWidget*>(offsetY), static_cast<QWidget*>(center), static_cast<QWidget*>(plotStylePath), static_cast<QWidget*>(browsePlotStyle)}) widget->setEnabled(writable);
  auto updateCustom = [paper, customWidth, customHeight, writable] {
    const bool custom = paper->currentData().toInt() < 0;
    customWidth->setEnabled(custom && writable);
    customHeight->setEnabled(custom && writable);
  };
  connect(paper, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [updateCustom](int) { updateCustom(); });
  updateCustom();
  connect(fit, &QCheckBox::toggled, scale, &QWidget::setDisabled);
  scale->setDisabled(!writable || draft.fitToPaper);
  connect(paper, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int index) {
    const int preset = paper->itemData(index).toInt(); if (preset >= 0 && preset < kPaperSizePresetCount) {
      draft.presetIdx = preset; draft.portraitWidthIn = kPaperSizePresets[preset].widthIn; draft.portraitHeightIn = kPaperSizePresets[preset].heightIn;
    } else draft.presetIdx = -1;
  });
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted || !writable) { ShowPageSetupManager(layoutIndex); return; }
  const int preset = paper->currentData().toInt(); draft.presetIdx = preset;
  if (preset >= 0 && preset < kPaperSizePresetCount) { draft.portraitWidthIn = kPaperSizePresets[preset].widthIn; draft.portraitHeightIn = kPaperSizePresets[preset].heightIn; }
  else { draft.portraitWidthIn = UneditedOr(was.portraitWidthIn, *customWidth); draft.portraitHeightIn = UneditedOr(was.portraitHeightIn, *customHeight); }
  draft.landscape = orientation->currentIndex() == 1; draft.fitToPaper = fit->isChecked(); draft.scaleModelPerPaperIn = UneditedOr(was.scaleModelPerPaperIn, *scale);
  draft.offsetXIn = UneditedOr(was.offsetXIn, *offsetX); draft.offsetYIn = UneditedOr(was.offsetYIn, *offsetY); draft.centerPlot = center->isChecked();
  draft.plotStyleTablePath = plotStylePath->text().trimmed().toUtf8().toStdString();
  if (saved) m_State.drawing.savedPageSetups[static_cast<size_t>(targetIndex)] = draft;
  else {
    PushUndoSnapshot(m_State, "Modify page setup");
    ApplyPageSetupToLayout(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)], draft);
  }
  BumpCadGpuCache(m_State); Refresh(); ShowPageSetupManager(layoutIndex);
}

bool EditorWindow::RefuseDrawingChangeDuringBlockEdit(const QString& title) {
  if (!m_State.blockEditActive) return false;
  QMessageBox::warning(this, title, "Run BCLOSE to close the block editor first.");
  return true;
}

bool EditorWindow::SwitchDrawing(int index) {
  if (index < 0 || index >= static_cast<int>(m_State.drawingTabs.size())) return false;
  if (index == m_State.activeDrawingIdx) {
    if (index == 0 && m_State.projectHomeUid != 0) {  // from a project's Home page to Start
      m_State.projectHomeUid = 0;
      Refresh();
    }
    return true;
  }
  if (m_State.blockEditActive) {
    {
      const QSignalBlocker blocker(m_Tabs);
      m_Tabs->setCurrentIndex(DocumentTabOf(m_State.activeDrawingIdx));
    }
    RefuseDrawingChangeDuringBlockEdit("Switch drawing");
    return false;
  }
  ++m_DocumentGeneration;
  CancelActiveCommand(m_State, m_Log);
  RefreshProjects();
  SaveDocumentToSnapshot(m_State, m_State.activeDrawingIdx);
  RestoreDocumentFromSnapshot(m_State, index);
  m_State.activeDrawingIdx = index;
  m_State.prevDrawingIdx = index;
  if (index == 0) m_State.projectHomeUid = 0;
  RefreshProjects();
  m_Viewport->InvalidateGeometry();
  Refresh();
  return true;
}

bool EditorWindow::WarnIfDrawingSaveRefused(const QString& title) {
  const char* refusal = DrawingSaveRefusal(m_State);
  if (!refusal) return false;
  m_Log.push_back(refusal);
  QMessageBox::warning(this, title, QString::fromUtf8(refusal));
  return true;
}

void EditorWindow::SubmitDrawingSavePrompt(const QString& input) {
  auto& prompt = *m_DrawingSavePrompt;
  if (m_State.activeDrawingIdx <= 0 ||
      m_State.drawingTabs[m_State.activeDrawingIdx].uid != prompt.drawingUid) {
    m_DrawingSavePrompt.reset();
    m_Log.push_back("Save canceled because the active drawing changed.");
    return;
  }
  if (input == "~" && prompt.step != DrawingSavePrompt::Step::Replace) {
    const auto destination = std::move(prompt);
    m_DrawingSavePrompt.reset();
    SaveDrawing(destination.mode, false, &destination);
    return;
  }
  if (prompt.step == DrawingSavePrompt::Step::Format) {
    if (input.compare("DXF", Qt::CaseInsensitive) == 0) {
      prompt.dxf = true;
    } else if (!input.isEmpty()) {
      size_t count = 0;
      const auto* formats = DwgExportFormatRows(&count);
      const auto* format = std::find_if(formats, formats + count, [&](const auto& row) {
        const QString name = QString::fromUtf8(row.displayName);
        return row.selectable && (input.compare(name, Qt::CaseInsensitive) == 0 ||
            input.compare(name.section(' ', -1), Qt::CaseInsensitive) == 0 ||
            input.compare(QString::fromUtf8(row.acTag), Qt::CaseInsensitive) == 0);
      });
      if (format == formats + count) {
        m_Log.push_back("Enter a supported format [2018/2013/2010/2004/2000/DXF], or ~ for the dialog.");
        return;
      }
      prompt.version = format->version;
      prompt.dxf = false;
    }
    prompt.step = DrawingSavePrompt::Step::Filename;
    m_Log.push_back("Enter drawing filename, or ~ for the dialog:");
    return;
  }
  if (prompt.step == DrawingSavePrompt::Step::Filename) {
    QString path = input;
    if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
      path = path.mid(1, path.size() - 2);
    if (path.isEmpty()) {
      m_Log.push_back("Enter drawing filename, or ~ for the dialog:");
      return;
    }
    const QString extension = prompt.dxf ? ".dxf" : ".dwg";
    if (QFileInfo(path).suffix().isEmpty()) path += extension;
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
      m_Log.push_back(prompt.dxf ? "Choose a destination with the .dxf extension." :
                                  "Choose a destination with the .dwg extension.");
      return;
    }
    prompt.path = QFileInfo(path).absoluteFilePath();
    if (QFileInfo::exists(prompt.path)) {
      prompt.step = DrawingSavePrompt::Step::Replace;
      m_Log.push_back("Drawing already exists. Replace it? [Yes/No] <No>:");
      return;
    }
  } else if (input.compare("Yes", Qt::CaseInsensitive) != 0 &&
             input.compare("Y", Qt::CaseInsensitive) != 0) {
    if (!input.isEmpty() && input.compare("No", Qt::CaseInsensitive) != 0 &&
        input.compare("N", Qt::CaseInsensitive) != 0) {
      m_Log.push_back("Replace the existing drawing? [Yes/No] <No>:");
      return;
    }
    m_DrawingSavePrompt.reset();
    m_Log.push_back("Save canceled.");
    return;
  }
  const auto destination = std::move(prompt);
  m_DrawingSavePrompt.reset();
  SaveDrawing(destination.mode, false, &destination);
}

bool EditorWindow::ConfirmSave() {
  if (m_State.activeDrawingIdx == 0 || m_State.cadGpuRevision == m_State.activeDocSavedRevision) return true;
  const auto answer = QMessageBox::question(this, "Unsaved drawing",
      "Save changes to " + QString::fromUtf8(m_State.drawingTabs[m_State.activeDrawingIdx].name.c_str()) + "?",
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  if (answer == QMessageBox::Cancel) return false;
  return answer != QMessageBox::Save || SaveDrawing();
}

// REQ-487: display the active layout's effective settings without entering the mutable setup manager.
void EditorWindow::ShowActiveLayoutDetails() {
  const int layoutIndex = m_State.activeSpaceIndex;
  if (InFloatingModelSpace(m_State) || layoutIndex < 0 ||
      static_cast<size_t>(layoutIndex) >= m_State.drawing.paperLayouts.size())
    return;

  const PaperLayout& layout = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)];
  const PageSetup setup = PageSetupFromLayout(layout, layout.pageSetupName);
  const QString paperName = setup.presetIdx >= 0 && setup.presetIdx < kPaperSizePresetCount
      ? QString::fromUtf8(kPaperSizePresets[setup.presetIdx].name) : QStringLiteral("Custom");
  const QString pageSetupName = setup.name.empty()
      ? QStringLiteral("No named Page Setup (layout settings)") : QString::fromUtf8(setup.name.c_str());
  const QString paperSize = QStringLiteral("%1 — %2 × %3 in")
      .arg(paperName).arg(layout.sheetWidthIn(), 0, 'f', 2).arg(layout.sheetHeightIn(), 0, 'f', 2);
  const QString plotArea = setup.plotArea == 0 ? QStringLiteral("Layout")
      : QStringLiteral("Unknown (%1)").arg(setup.plotArea);
  const QString plotScale = setup.fitToPaper ? QStringLiteral("Fit to paper")
      : QStringLiteral("1 : %1").arg(setup.scaleModelPerPaperIn, 0, 'g', 6);
  const QString placement = QStringLiteral("Center: %1; offsets: X %2 in, Y %3 in")
      .arg(setup.centerPlot ? QStringLiteral("Yes") : QStringLiteral("No"))
      .arg(setup.offsetXIn, 0, 'f', 3).arg(setup.offsetYIn, 0, 'f', 3);
  const QString plotStyle = setup.plotStyleTablePath.empty()
      ? QStringLiteral("No plot style table") : QString::fromUtf8(setup.plotStyleTablePath.c_str());

  QDialog dialog(this);
  dialog.setObjectName("activeLayoutDetailsDialog");
  dialog.setWindowTitle("View Details — " + QString::fromUtf8(layout.name.c_str()));
  auto* form = new QFormLayout(&dialog);
  auto addValue = [&](const char* objectName, const QString& title, const QString& value) {
    auto* label = new QLabel(value, &dialog);
    label->setObjectName(QString::fromLatin1(objectName));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(title, label);
  };
  addValue("layoutDetailsPageSetup", QStringLiteral("Page Setup"), pageSetupName);
  addValue("layoutDetailsDevice", QStringLiteral("Output device"), QStringLiteral("GoSurvey PDF (vector)"));
  addValue("layoutDetailsPaper", QStringLiteral("Paper size"), paperSize);
  addValue("layoutDetailsOrientation", QStringLiteral("Orientation"),
           setup.landscape ? QStringLiteral("Landscape") : QStringLiteral("Portrait"));
  addValue("layoutDetailsPlotArea", QStringLiteral("Plot area"), plotArea);
  addValue("layoutDetailsScale", QStringLiteral("Scale"), plotScale);
  addValue("layoutDetailsPlacement", QStringLiteral("Placement"), placement);
  addValue("layoutDetailsPlotStyle", QStringLiteral("Plot style table"), plotStyle);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  form->addRow(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
  dialog.exec();
}

bool EditorWindow::CommitPdfCoordinate(const pdfview::CoordCandidate& c) {
  if (!CreatePdfCoordinate(c)) return false;
  FinishPdfCoordinates();
  return true;
}

// Accept all: every candidate is created first and the view is framed and redrawn once at the end, so a long list
// does not flash the drawing once per point. Stops at the first candidate that could not be created.
std::size_t EditorWindow::CommitPdfCoordinates(const std::vector<pdfview::CoordCandidate>& candidates) {
  std::size_t created = 0;
  for (const auto& candidate : candidates) {
    if (!CreatePdfCoordinate(candidate)) break;
    ++created;
  }
  if (created) FinishPdfCoordinates();
  return created;
}

void EditorWindow::FinishPdfCoordinates() {
  StartZoomExtentsCommand(m_State, m_Log);
  m_State.requestMainWindowFocus = true;
  Refresh();
  raise(); activateWindow();
}

bool EditorWindow::CreatePdfCoordinate(const pdfview::CoordCandidate& c) {
  if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) {
    QMessageBox::information(this, "Extract Coordinates", "Open a drawing before accepting extracted coordinates.");
    return false;
  }
  if (ActiveDrawingReadOnly()) {
    QMessageBox::information(this, "Read-only drawing", "Extracted coordinates cannot change a read-only drawing.");
    return false;
  }
  if (c.IsSurveyPoint()) {
    int id = c.pointNumber.value_or(1);
    if (!c.pointNumber.has_value()) while (std::any_of(m_State.drawing.surveyPoints.begin(), m_State.drawing.surveyPoints.end(),
        [id](const SurveyPoint& p) { return p.id == id; })) ++id;
    SurveyPoint point{};
    point.id = id; point.easting = c.easting; point.northing = c.northing;
    point.elevation = c.elevation.value_or(0.0); point.description = c.description; point.rawDescription = c.description;
    if (std::any_of(m_State.drawing.surveyPoints.begin(), m_State.drawing.surveyPoints.end(), [id](const SurveyPoint& p) { return p.id == id; })) {
      QMessageBox box(QMessageBox::Warning, "Point number already exists",
                      QString("Point %1 already exists. Choose how to resolve the conflict.").arg(id), QMessageBox::NoButton, this);
      auto* overwrite = box.addButton("Overwrite", QMessageBox::AcceptRole);
      auto* offset = box.addButton("Offset", QMessageBox::ActionRole);
      box.addButton(QMessageBox::Cancel);
      box.exec();
      if (box.clickedButton() != overwrite && box.clickedButton() != offset) return false;
      int offsetBy = 0;
      if (box.clickedButton() == offset) {
        int maxId = 0; for (const auto& p : m_State.drawing.surveyPoints) maxId = std::max(maxId, p.id);
        bool ok = false;
        offsetBy = QInputDialog::getInt(this, "Offset point number", "ID offset", std::max(maxId, 1), 0, 1000000, 1, &ok);
        if (!ok) return false;
      }
      PushUndoSnapshot(m_State, "Extract coordinates");
      ResolveConflictingWorldSurveyPoints(m_State, {point}, box.clickedButton() == overwrite, offsetBy, &m_Log);
    } else {
      PushUndoSnapshot(m_State, "Extract coordinates");
      point.easting -= m_State.drawing.worldDocumentOriginX; point.northing -= m_State.drawing.worldDocumentOriginY;
      point.layer = CreatePointsLayer(m_State);
      m_State.drawing.surveyPoints.push_back(point);
      EnsureSurveyPointLabelMtext(m_State, m_State.drawing.surveyPoints.size() - 1, &m_Log);
    }
    m_Log.push_back("Extract Coordinates — survey point " + std::to_string(id) + " created.");
  } else {
    const double radius = SurveyPointCrossHalfWorldFromPaper(m_State.drawing.display.surveyPointCrossSpanPlottedInches,
                                                              m_State.drawing.modelUnitsPerPlottedInch);
    CommitCircleExternal(m_State, c.easting - m_State.drawing.worldDocumentOriginX,
                         c.northing - m_State.drawing.worldDocumentOriginY,
                         c.elevation.value_or(0.0), radius, 0.0, 0.0, 1.0, m_Log);
  }
  return true;
}
void EditorWindow::ShowAdjustment() {
  if (auto* existing = findChild<QMainWindow*>("adjustmentWindow")) { existing->show(); existing->raise(); return; }
  auto* window = new AdjustmentWindow(m_State, m_Log, this);
  window->drawingChanged = [this] { Refresh(); };
  window->setObjectName("adjustmentWindow");
  window->show();
}
