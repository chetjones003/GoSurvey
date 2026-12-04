#include "EditorWindow.hpp"
#include "QtAccent.hpp"
#include "SurveyCsv.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cstdio>

namespace {
QString SurveyReportsStyleSheet(bool dark) {
  return QtApplyAccent(dark ? QString::fromLatin1(R"(
    QWidget#surveyReportsBody {
      background: #171b1e;
      color: #e6edf3;
    }
    QTabWidget#surveyReportTabs {
      background: transparent;
      border: 0;
    }
    QTabWidget#surveyReportTabs::pane {
      background: #14181c;
      border: 1px solid #2b333b;
      border-radius: 6px;
      margin-top: 4px;
      padding: 0;
    }
    QTabWidget#surveyReportTabs QTabBar {
      background: transparent;
    }
    QTabWidget#surveyReportTabs QTabBar::tab {
      background: #1d2329;
      color: #96a5b2;
      border: 1px solid #2b343d;
      border-radius: 5px;
      padding: 4px 12px;
      margin-right: 4px;
      font-size: 11px;
      font-weight: 500;
    }
    QTabWidget#surveyReportTabs QTabBar::tab:hover:!selected {
      background: #242c33;
      color: #e0e8ef;
      border-color: #3a4651;
    }
    QTabWidget#surveyReportTabs QTabBar::tab:selected {
      background: #273038;
      color: #f4f8fc;
      border: 1px solid #424f5b;
      border-bottom: 2px solid @strong@;
      font-weight: 600;
    }
    QPlainTextEdit[surveyReportView="true"] {
      background: transparent;
      color: #dfe8f0;
      border: 0;
      border-radius: 5px;
      padding: 0;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 2px 4px 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:vertical {
      background: rgba(130, 148, 162, 85);
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:vertical:hover {
      background: rgba(164, 182, 196, 150);
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-line:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-line:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-page:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar:horizontal {
      background: transparent;
      height: 7px;
      margin: 0 4px 2px 4px;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:horizontal {
      background: rgba(130, 148, 162, 85);
      min-width: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:horizontal:hover {
      background: rgba(164, 182, 196, 150);
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-line:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-line:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-page:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-page:horizontal {
      background: transparent;
      width: 0;
    }
    QFrame#surveyReportsEmptyState {
      background: #1a2025;
      border: 1px dashed #323c45;
      border-radius: 6px;
    }
    QLabel#surveyReportsEmptyTitle {
      color: #dde6ee;
      font-size: 12px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#surveyReportsEmptyBody {
      color: #8896a3;
      font-size: 11px;
      background: transparent;
    }
    QFrame#surveyReportsFooter {
      background: #1a2025;
      border: 0;
      border-top: 1px solid #2b333b;
    }
    QLabel#surveyReportsMetaTitle {
      color: #e4ecf2;
      font-size: 11.5px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#surveyReportsMetaChip {
      color: #93a3b1;
      font-size: 10.5px;
      background: #232a31;
      border: 1px solid #323c45;
      border-radius: 4px;
      padding: 1px 7px;
    }
    QPushButton#wrapSurveyReport, QPushButton#copySurveyReport {
      background: #222930;
      color: #d6e0e8;
      border: 1px solid #354049;
      border-radius: 5px;
      padding: 4px 11px;
      font-size: 11px;
      font-weight: 500;
      min-height: 18px;
    }
    QPushButton#wrapSurveyReport:hover, QPushButton#copySurveyReport:hover {
      background: #2b343d;
      border-color: #4a5966;
      color: #f3f7fa;
    }
    QPushButton#wrapSurveyReport:checked {
      background: #3a2915;
      border-color: @strong@;
      color: #ffe3bf;
    }
    QPushButton#wrapSurveyReport:disabled, QPushButton#copySurveyReport:disabled {
      background: #1b2025;
      color: #5c6a76;
      border-color: #272f37;
    }
    QPushButton#saveSurveyReport {
      background: #3c2a15;
      color: #ffe5c4;
      border: 1px solid @strong@;
      border-radius: 5px;
      padding: 4px 12px;
      font-size: 11px;
      font-weight: 600;
      min-height: 18px;
    }
    QPushButton#saveSurveyReport:hover {
      background: #4e361a;
      color: #ffffff;
    }
    QPushButton#saveSurveyReport:pressed {
      background: @fill@;
      color: #ffffff;
    }
    QPushButton#saveSurveyReport:disabled {
      background: #1f252a;
      color: #62707c;
      border-color: #2c353d;
    }
  )") : QString::fromLatin1(R"(
    QWidget#surveyReportsBody {
      background: #ffffff;
      color: #1f2730;
    }
    QTabWidget#surveyReportTabs {
      background: transparent;
      border: 0;
    }
    QTabWidget#surveyReportTabs::pane {
      background: #f9fbfd;
      border: 1px solid #d2dbe4;
      border-radius: 6px;
      margin-top: 4px;
      padding: 0;
    }
    QTabWidget#surveyReportTabs QTabBar {
      background: transparent;
    }
    QTabWidget#surveyReportTabs QTabBar::tab {
      background: #eff3f7;
      color: #52606e;
      border: 1px solid #d3dce5;
      border-radius: 5px;
      padding: 4px 12px;
      margin-right: 4px;
      font-size: 11px;
      font-weight: 500;
    }
    QTabWidget#surveyReportTabs QTabBar::tab:hover:!selected {
      background: #e5ebf2;
      color: #222c36;
      border-color: #bcc7d3;
    }
    QTabWidget#surveyReportTabs QTabBar::tab:selected {
      background: #ffffff;
      color: #182028;
      border: 1px solid #c3ceda;
      border-bottom: 2px solid @strong@;
      font-weight: 600;
    }
    QPlainTextEdit[surveyReportView="true"] {
      background: transparent;
      color: #1d2630;
      border: 0;
      border-radius: 5px;
      padding: 0;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 2px 4px 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:vertical {
      background: rgba(100, 114, 128, 85);
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:vertical:hover {
      background: rgba(80, 94, 108, 145);
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-line:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-line:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-page:vertical,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar:horizontal {
      background: transparent;
      height: 7px;
      margin: 0 4px 2px 4px;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:horizontal {
      background: rgba(100, 114, 128, 85);
      min-width: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::handle:horizontal:hover {
      background: rgba(80, 94, 108, 145);
    }
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-line:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-line:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::add-page:horizontal,
    QPlainTextEdit[surveyReportView="true"] QScrollBar::sub-page:horizontal {
      background: transparent;
      width: 0;
    }
    QFrame#surveyReportsEmptyState {
      background: #f6f8fb;
      border: 1px dashed #c8d2dc;
      border-radius: 6px;
    }
    QLabel#surveyReportsEmptyTitle {
      color: #1f2831;
      font-size: 12px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#surveyReportsEmptyBody {
      color: #63717f;
      font-size: 11px;
      background: transparent;
    }
    QFrame#surveyReportsFooter {
      background: #f5f7fa;
      border: 0;
      border-top: 1px solid #d5dde5;
    }
    QLabel#surveyReportsMetaTitle {
      color: #1e2730;
      font-size: 11.5px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#surveyReportsMetaChip {
      color: #556370;
      font-size: 10.5px;
      background: #e9eef4;
      border: 1px solid #cfd8e2;
      border-radius: 4px;
      padding: 1px 7px;
    }
    QPushButton#wrapSurveyReport, QPushButton#copySurveyReport {
      background: #ffffff;
      color: #28333e;
      border: 1px solid #c5cfd9;
      border-radius: 5px;
      padding: 4px 11px;
      font-size: 11px;
      font-weight: 500;
      min-height: 18px;
    }
    QPushButton#wrapSurveyReport:hover, QPushButton#copySurveyReport:hover {
      background: #edf2f7;
      border-color: #9aa9b8;
      color: #182028;
    }
    QPushButton#wrapSurveyReport:checked {
      background: #faead6;
      border-color: @strong@;
      color: #7c4205;
    }
    QPushButton#wrapSurveyReport:disabled, QPushButton#copySurveyReport:disabled {
      background: #f3f5f8;
      color: #93a0ac;
      border-color: #dce2e9;
    }
    QPushButton#saveSurveyReport {
      background: #faead6;
      color: #7c4205;
      border: 1px solid @strong@;
      border-radius: 5px;
      padding: 4px 12px;
      font-size: 11px;
      font-weight: 600;
      min-height: 18px;
    }
    QPushButton#saveSurveyReport:hover {
      background: #f4dcbe;
      color: #5d3002;
    }
    QPushButton#saveSurveyReport:pressed {
      background: @fill@;
      color: #ffffff;
    }
    QPushButton#saveSurveyReport:disabled {
      background: #f1f4f7;
      color: #96a2ae;
      border-color: #d8dfe7;
    }
  )"), dark);
}

QFont SurveyReportMonoFont() {
  QFont font(QStringLiteral("Cascadia Mono"));
  font.setStyleHint(QFont::Monospace);
  font.setPointSizeF(9.0);
  if (!font.exactMatch()) {
    font.setFamily(QStringLiteral("Consolas"));
  }
  return font;
}

void UpdateSurveyReportsFooter(QDockWidget* dock) {
  if (!dock) return;
  auto* tabs = dock->findChild<QTabWidget*>("surveyReportTabs");
  auto* empty = dock->findChild<QFrame*>("surveyReportsEmptyState");
  auto* metaTitle = dock->findChild<QLabel*>("surveyReportsMetaTitle");
  auto* metaChip = dock->findChild<QLabel*>("surveyReportsMetaChip");
  auto* wrapBtn = dock->findChild<QPushButton*>("wrapSurveyReport");
  auto* copyBtn = dock->findChild<QPushButton*>("copySurveyReport");
  auto* saveBtn = dock->findChild<QPushButton*>("saveSurveyReport");
  if (!tabs) return;
  const int count = tabs->count();
  const bool hasReports = count > 0;
  tabs->setVisible(hasReports);
  if (empty) empty->setVisible(!hasReports);
  if (wrapBtn) wrapBtn->setEnabled(hasReports);
  if (copyBtn) copyBtn->setEnabled(hasReports);
  if (saveBtn) saveBtn->setEnabled(hasReports);
  if (!hasReports) {
    if (metaTitle) metaTitle->setText(QStringLiteral("No active report"));
    if (metaChip) metaChip->setText(QStringLiteral("0 reports"));
    return;
  }
  const int idx = std::clamp(tabs->currentIndex(), 0, count - 1);
  if (metaTitle) metaTitle->setText(tabs->tabText(idx));
  int lines = 0;
  if (auto* page = qobject_cast<QPlainTextEdit*>(tabs->widget(idx))) {
    lines = page->blockCount();
  }
  if (metaChip) {
    metaChip->setText(QStringLiteral("%1 %2 · %3 %4")
                          .arg(lines)
                          .arg(lines == 1 ? QStringLiteral("line") : QStringLiteral("lines"))
                          .arg(count)
                          .arg(count == 1 ? QStringLiteral("report") : QStringLiteral("reports")));
  }
}
}  // namespace

void EditorWindow::ApplySurveyReportsAppearance(bool dark) {
  auto* dock = findChild<QDockWidget*>("surveyReports");
  if (!dock) return;
  toolspace::ApplyDockTitleBarAppearance(dock, dark);
  if (auto* body = dock->findChild<QWidget*>("surveyReportsBody")) {
    body->setStyleSheet(SurveyReportsStyleSheet(dark));
  }
}

void EditorWindow::ShowSurveyReports() {
  m_State.surveyReportSelectLatestPending = false;
  auto* dock = findChild<QDockWidget*>("surveyReports");
  if (!dock) {
    dock = new QDockWidget("Survey reports", this);
    dock->setObjectName("surveyReports");
    dock->setMinimumHeight(180);
    toolspace::InstallDockTitleBar(dock, "Survey reports", toolspace::DockEmblem::Reports);

    auto* body = new QWidget(dock);
    body->setObjectName("surveyReportsBody");
    auto* root = new QVBoxLayout(body);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* content = new QWidget(body);
    content->setObjectName("surveyReportsContent");
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(10, 8, 10, 8);
    contentLayout->setSpacing(0);

    auto* tabs = new QTabWidget(content);
    tabs->setObjectName("surveyReportTabs");
    tabs->setDocumentMode(true);
    tabs->setUsesScrollButtons(true);
    tabs->tabBar()->setDrawBase(false);
    tabs->tabBar()->setCursor(Qt::PointingHandCursor);
    contentLayout->addWidget(tabs, 1);

    auto* empty = new QFrame(content);
    empty->setObjectName("surveyReportsEmptyState");
    auto* emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setContentsMargins(18, 20, 18, 20);
    emptyLayout->setSpacing(4);
    emptyLayout->addStretch(1);
    auto* emptyTitle = new QLabel(QStringLiteral("No survey reports yet"), empty);
    emptyTitle->setObjectName("surveyReportsEmptyTitle");
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto* emptyBody = new QLabel(
        QStringLiteral("Import or export survey points, or run an alignment report, to inspect and save output here."),
        empty);
    emptyBody->setObjectName("surveyReportsEmptyBody");
    emptyBody->setAlignment(Qt::AlignCenter);
    emptyBody->setWordWrap(true);
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyBody);
    emptyLayout->addStretch(1);
    empty->hide();
    contentLayout->addWidget(empty, 1);

    root->addWidget(content, 1);

    auto* footer = new QFrame(body);
    footer->setObjectName("surveyReportsFooter");
    auto* footerRow = new QHBoxLayout(footer);
    footerRow->setContentsMargins(10, 7, 10, 7);
    footerRow->setSpacing(8);

    auto* metaTitle = new QLabel(QStringLiteral("No active report"), footer);
    metaTitle->setObjectName("surveyReportsMetaTitle");
    auto* metaChip = new QLabel(QStringLiteral("0 reports"), footer);
    metaChip->setObjectName("surveyReportsMetaChip");

    auto* wrap = new QPushButton(QStringLiteral("Wrap"), footer);
    wrap->setObjectName("wrapSurveyReport");
    wrap->setCheckable(true);
    wrap->setToolTip(QStringLiteral("Toggle soft line wrapping for wide reports"));
    wrap->setCursor(Qt::PointingHandCursor);

    auto* copy = new QPushButton(QStringLiteral("Copy report"), footer);
    copy->setObjectName("copySurveyReport");
    copy->setToolTip(QStringLiteral("Copy the active report text to the clipboard"));
    copy->setCursor(Qt::PointingHandCursor);

    auto* save = new QPushButton(QStringLiteral("Save report..."), footer);
    save->setObjectName("saveSurveyReport");
    save->setToolTip(QStringLiteral("Export the active report as TXT or CSV"));
    save->setCursor(Qt::PointingHandCursor);

    footerRow->addWidget(metaTitle);
    footerRow->addWidget(metaChip);
    footerRow->addStretch(1);
    footerRow->addWidget(wrap);
    footerRow->addWidget(copy);
    footerRow->addWidget(save);
    root->addWidget(footer);

    dock->setWidget(body);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    ApplySurveyReportsAppearance(!qApp->property("cadLightTheme").toBool());

    connect(tabs, &QTabWidget::currentChanged, this, [this, dock](int index) {
      m_State.surveyReportSelectedTab = index;
      UpdateSurveyReportsFooter(dock);
    });
    connect(wrap, &QPushButton::toggled, this, [tabs](bool enabled) {
      const auto mode = enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap;
      for (int i = 0; i < tabs->count(); ++i) {
        if (auto* page = qobject_cast<QPlainTextEdit*>(tabs->widget(i))) {
          page->setLineWrapMode(mode);
        }
      }
    });
    connect(copy, &QPushButton::clicked, this, [tabs, copy] {
      if (auto* page = qobject_cast<QPlainTextEdit*>(tabs->currentWidget())) {
        QApplication::clipboard()->setText(page->toPlainText());
        copy->setText(QStringLiteral("Copied"));
        QTimer::singleShot(1400, copy, [copy] { copy->setText(QStringLiteral("Copy report")); });
      }
    });
    connect(save, &QPushButton::clicked, this, [this, tabs] {
      auto* page = qobject_cast<QPlainTextEdit*>(tabs->currentWidget()); if (!page) return;
      const auto path = QFileDialog::getSaveFileName(this, "Save survey report", tabs->tabText(tabs->currentIndex()), "Text and CSV (*.txt *.csv);;All files (*)");
      if (path.isEmpty()) return;
      QSaveFile file(path); const auto bytes = page->toPlainText().toUtf8();
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        QMessageBox::warning(this, "Save survey report", file.errorString());
    });
  }
  auto* tabs = dock->findChild<QTabWidget*>("surveyReportTabs");
  auto* wrap = dock->findChild<QPushButton*>("wrapSurveyReport");
  const bool wrapOn = wrap && wrap->isChecked();
  const QFont mono = SurveyReportMonoFont();
  const QSignalBlocker block(tabs);
  while (tabs->count()) { auto* page = tabs->widget(0); tabs->removeTab(0); delete page; }
  for (const auto& report : m_State.surveyReportTabs) {
    auto* page = new QPlainTextEdit(tabs);
    page->setProperty("surveyReportView", true);
    page->setFrameShape(QFrame::NoFrame);
    page->setReadOnly(true);
    page->setFont(mono);
    page->document()->setDocumentMargin(10);
    page->setLineWrapMode(wrapOn ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    page->setPlainText(QString::fromUtf8(report.second.c_str()));
    tabs->addTab(page, QString::fromUtf8(report.first.c_str()));
  }
  if (tabs->count() > 0) {
    tabs->setCurrentIndex(std::clamp(m_State.surveyReportSelectedTab, 0, tabs->count() - 1));
  }
  UpdateSurveyReportsFooter(dock);
  ApplySurveyReportsAppearance(!qApp->property("cadLightTheme").toBool());
  dock->show();
  dock->raise();
}

void EditorWindow::ShowPointTransfer(bool importing) {
  m_ModalOpen = true;
  QDialog dialog(this); dialog.setObjectName(importing ? "importSurveyPoints" : "exportSurveyPoints");
  dialog.setWindowTitle(importing ? "Import Survey Points" : "Export Survey Points"); dialog.resize(680, 460);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(14, 12, 14, 12);
  layout->setSpacing(10);
  auto* fields = new QFormLayout;
  fields->setHorizontalSpacing(10);
  fields->setVerticalSpacing(7);
  auto* fileRow = new QHBoxLayout;
  fileRow->setSpacing(6);
  auto* path = new QLineEdit(QString::fromUtf8(importing ? m_State.surveyImportCsvPath : m_State.surveyExportCsvPath), &dialog);
  path->setObjectName("pointFilePath");
  path->setPlaceholderText(importing ? "Choose a CSV or TXT survey point file..." : "Choose destination CSV or TXT file...");
  fileRow->addWidget(path, 1);
  auto* browse = new QPushButton("Browse…", &dialog); fileRow->addWidget(browse); fields->addRow("CSV / TXT file", fileRow);
  auto* order = new QComboBox(&dialog); order->setObjectName("pointColumnOrder");
  order->addItems({"P, N, E, Z, D", "P, E, N, Z, D", "N, E, Z (assign point numbers)", "E, N, Z (assign point numbers)"});
  order->setCurrentIndex(importing ? m_State.surveyImportCsvLayoutIdx : m_State.surveyExportCsvLayoutIdx);
  auto* header = new QCheckBox(importing ? "Skip first row (header)" : "Write header row", &dialog); header->setObjectName("pointFileHeader");
  header->setChecked(importing ? m_State.surveyImportCsvSkipFirstRow : m_State.surveyExportCsvWriteHeader);
  fields->addRow("Column order", order); fields->addRow(header); layout->addLayout(fields);
  const QFont mono = SurveyReportMonoFont();
  auto* summary = new QPlainTextEdit(&dialog); summary->setObjectName("pointFileValidation"); summary->setReadOnly(true); summary->setMaximumHeight(130);
  summary->setFont(mono); summary->document()->setDocumentMargin(8);
  layout->addWidget(summary);
  auto* preview = new QPlainTextEdit(&dialog); preview->setObjectName("pointFilePreview"); preview->setReadOnly(true); preview->setLineWrapMode(QPlainTextEdit::NoWrap);
  preview->setFont(mono); preview->document()->setDocumentMargin(8);
  layout->addWidget(preview, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  auto* apply = buttons->addButton(importing ? "Import" : "Export", QDialogButtonBox::ActionRole); apply->setObjectName("applyPointFile");
  apply->setProperty("primaryAction", true);
  auto* reload = buttons->addButton("Refresh preview", QDialogButtonBox::ActionRole); reload->setVisible(importing);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  auto readOnly = [&] {
    if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) return true;
    const auto uid = m_State.drawingTabs[m_State.activeDrawingIdx].projectUid;
    return std::any_of(m_State.openProjects.begin(), m_State.openProjects.end(), [uid](const auto& p) { return p.uid == uid && p.readOnly; });
  };
  auto sync = [&] {
    const auto bytes = path->text().toUtf8();
    const auto capacity = importing ? sizeof(m_State.surveyImportCsvPath) : sizeof(m_State.surveyExportCsvPath);
    if (bytes.size() >= static_cast<qsizetype>(capacity)) {
      summary->setPlainText("The file path is too long for the point-file service."); apply->setEnabled(false); return false;
    }
    std::snprintf(importing ? m_State.surveyImportCsvPath : m_State.surveyExportCsvPath, capacity, "%s", bytes.constData());
    if (importing) { m_State.surveyImportCsvLayoutIdx = order->currentIndex(); m_State.surveyImportCsvSkipFirstRow = header->isChecked(); }
    else { m_State.surveyExportCsvLayoutIdx = order->currentIndex(); m_State.surveyExportCsvWriteHeader = header->isChecked(); }
    return true;
  };
  auto refresh = [&] {
    if (!sync()) return;
    if (importing) {
      SurveyCsvRefreshImportPreview(m_State);
      summary->setPlainText(QString::fromUtf8(m_State.surveyImportPreviewValidation.c_str()));
      preview->setPlainText(QString::fromUtf8(m_State.surveyImportPreviewText.c_str()));
      apply->setEnabled(!readOnly() && !m_State.blockEditActive && !m_State.surveyImportFileBlocked);
      if (readOnly()) summary->appendPlainText("This project is read-only. Import is disabled.");
    } else {
      summary->setPlainText(QString("Export %1 drawing point(s) in world coordinates.").arg(m_State.drawing.surveyPoints.size()));
      apply->setEnabled(!path->text().trimmed().isEmpty());
    }
  };
  auto* debounce = new QTimer(&dialog); debounce->setSingleShot(true); debounce->setInterval(200);
  connect(debounce, &QTimer::timeout, &dialog, refresh);
  connect(path, &QLineEdit::textChanged, &dialog, [&] { apply->setEnabled(false); debounce->start(); });
  connect(order, &QComboBox::currentIndexChanged, &dialog, refresh);
  connect(header, &QCheckBox::toggled, &dialog, refresh);
  connect(reload, &QPushButton::clicked, &dialog, refresh);
  connect(browse, &QPushButton::clicked, &dialog, [&] {
    const auto file = importing ? QFileDialog::getOpenFileName(&dialog, "Import survey points", path->text(), "Point files (*.csv *.txt);;All files (*)") :
        QFileDialog::getSaveFileName(&dialog, "Export survey points", path->text(), "Point files (*.csv *.txt);;All files (*)");
    if (!file.isEmpty()) { path->setText(file); debounce->stop(); refresh(); }
  });
  connect(apply, &QPushButton::clicked, &dialog, [&] {
    debounce->stop();
    if (importing) {
      refresh();
      if (!apply->isEnabled()) return;
      if (m_State.surveyImportBadRowCount && QMessageBox::question(&dialog, "Import valid rows", QString("Import %1 valid row(s) and skip %2 invalid or duplicate row(s)?")
          .arg(m_State.surveyImportValidRowCount).arg(m_State.surveyImportBadRowCount), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
      const bool imported = SurveyCsvImportFile(m_State, m_Log);
      summary->setPlainText(QString::fromUtf8(m_State.surveyImportPreviewValidation.c_str())); apply->setEnabled(false);
      if (!imported) summary->appendPlainText("Import did not complete. Check the command history for details.");
    } else {
      if (!sync()) return;
      if (QFileInfo::exists(path->text()) && QMessageBox::question(&dialog, "Replace point file", "Replace the existing point file?", QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
      if (SurveyCsvExportFile(m_State, m_Log)) {
        summary->setPlainText("Export completed.");
        preview->setPlainText(QString::fromUtf8(m_State.surveyReportTabs.back().second.c_str()));
      } else QMessageBox::warning(&dialog, "Export survey points", "The export failed. Check the command history for details.");
    }
    Refresh();
  });
  refresh(); dialog.exec(); m_ModalOpen = false; Refresh();
}
