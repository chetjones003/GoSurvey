#include "PdfWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include "EditorWindow.hpp"
#include "PdfCanvas.hpp"
#include "PdfRibbon.hpp"
#include "QtTheme.hpp"
#include "QtAppearance.hpp"
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QImage>
#include <QPixmap>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>
#include <chrono>

QString PdfWorkflowDialogStyle(bool dark);

namespace {
void ResizeCoordinateReviewRows(QTableWidget* table, int availableTextWidth = -1) {
  if (!table) return;
  for (int row = 0; row < table->rowCount(); ++row) {
    auto* detailPanel = table->cellWidget(row, 0);
    const QString detailsName = QString("pdfCoordinateCandidateDetails_%1").arg(row);
    const QString createAsName = QString("pdfCoordinateCreateAs_%1").arg(row);
    auto* details = detailPanel ? detailPanel->findChild<QLabel*>(detailsName) : nullptr;
    auto* createAs = detailPanel ? detailPanel->findChild<QComboBox*>(createAsName) : nullptr;
    auto* detailLayout = detailPanel ? qobject_cast<QVBoxLayout*>(detailPanel->layout()) : nullptr;
    if (!details || !createAs || !detailLayout) continue;
    QTextDocument document;
    document.setDefaultFont(details->font());
    document.setDocumentMargin(0);
    document.setHtml(details->text());
    const int columnTextWidth = availableTextWidth >= 0 ? availableTextWidth : table->columnWidth(0);
    auto* edit = detailPanel->findChild<QPushButton*>("pdfCorrectScan");
    const int sourceWidth = edit ? 160 : 0;
    const int textWidth = std::max(90, columnTextWidth - sourceWidth - details->margin() * 2 - 8);
    document.setTextWidth(textWidth);
    const int detailHeight = static_cast<int>(std::ceil(document.size().height())) + details->margin() * 2;
    const int decisionHeight = createAs->sizeHint().height() + detailLayout->spacing() + 8;
    const int editHeight = edit ? edit->sizeHint().height() + detailLayout->spacing() : 0;
    table->setRowHeight(row, std::max(100, std::max(edit ? 104 : 0, detailHeight) + decisionHeight + editHeight));
  }
}
}  // namespace

QRectF PdfWindow::ExtractHighlightRect() const {
  const double width = PageWidthPxOf(m_ExtractPage), height = PageHeightPxOf(m_ExtractPage);
  return {m_ExtractPageFraction.x() * width, m_ExtractPageFraction.y() * height,
          m_ExtractPageFraction.width() * width, m_ExtractPageFraction.height() * height};
}

void PdfWindow::DrawExtractOverlay(QPainter& painter) {
  if (!m_ExtractDragging && !m_ExtractBox) return;
  if (m_ExtractPage != ActivePage()) return;
  painter.setPen(QPen(QColor("#e7a800"), 2, Qt::DashLine));
  painter.setBrush(QColor(255, 208, 64, 55));
  painter.drawRect(m_ExtractDragging ? QRectF(m_ExtractStart, m_ExtractEnd).normalized() : ExtractHighlightRect());
}

void PdfWindow::BeginExtract(QPointF point, Qt::MouseButton button) {
  if (!m_ExtractMode) return;
  if (button != Qt::LeftButton) {
    m_ExtractMode = false; UpdateToolStatus(); m_Page->unsetCursor(); statusBar()->showMessage("Coordinate extraction cancelled."); return;
  }
  m_ExtractDragging = true; m_ExtractPage = ActivePage(); m_ExtractStart = m_ExtractEnd = point; m_Page->update();
}

void PdfWindow::MoveExtract(QPointF point) {
  if (!m_ExtractDragging) return;
  m_ExtractEnd = point; m_Page->update();
}

void PdfWindow::EndExtract(QPointF point, Qt::MouseButton button) {
  if (!m_ExtractDragging || button != Qt::LeftButton) return;
  m_ExtractEnd = point; m_ExtractDragging = false; m_ExtractMode = false; UpdateToolStatus();
  m_Page->unsetCursor(); m_Page->update();
  if (QRectF(m_ExtractStart, m_ExtractEnd).normalized().width() < 5 ||
      QRectF(m_ExtractStart, m_ExtractEnd).normalized().height() < 5) {
    statusBar()->showMessage("Selection was too small; coordinate extraction cancelled."); return;
  }
  ExtractRegion();
}

void PdfWindow::ExtractRegion() {
  if (!m_Document || !PageReady()) return;
  if (m_ExtractWork.valid()) return;
  const auto size = m_Document->Sizes()[static_cast<std::size_t>(ActivePage())];
  const QRectF box = QRectF(m_ExtractStart, m_ExtractEnd).normalized();
  const float x0 = static_cast<float>(box.left() * size.wPt / PageWidthPx());
  const float x1 = static_cast<float>(box.right() * size.wPt / PageWidthPx());
  const float y0 = static_cast<float>((PageHeightPx() - box.bottom()) * size.hPt / PageHeightPx());
  const float y1 = static_cast<float>((PageHeightPx() - box.top()) * size.hPt / PageHeightPx());
  m_ExtractPageFraction = QRectF(box.x() / PageWidthPx(), box.y() / PageHeightPx(),
                                 box.width() / PageWidthPx(), box.height() / PageHeightPx());
  const auto fonts = QCoreApplication::applicationDirPath() + "/resources/fonts";
  const int page = ActivePage();
  auto* document = m_Document.get();
  const auto path = std::filesystem::u8path(fonts.toUtf8().constData());
  m_ExtractCancel = false;
  m_ExtractStartViewPage = CurrentPage();
  statusBar()->showMessage("Reading selected PDF region… Esc cancels.");
  m_ExtractWork = std::async(std::launch::async, [this, document, page, x0, y0, x1, y1, path] {
    return document->ExtractPageCoordinates(page, {x0, y0, x1, y1}, path, [this] { return m_ExtractCancel.load(); },
                                            pdfview::RasterizeOcrFonts);
  });
  if (m_ExtractPoll) m_ExtractPoll->start();
}

void PdfWindow::PollExtract() {
  if (!m_ExtractWork.valid() || m_ExtractWork.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  if (m_ExtractPoll) m_ExtractPoll->stop();
  try { m_ExtractResult = m_ExtractWork.get(); }
  catch (const std::exception& error) {
    qWarning() << "PDF coordinate extraction failed:" << error.what();
    statusBar()->showMessage("Coordinate extraction failed.");
    return;
  }
  if (m_ExtractCancel || m_ExtractStartViewPage != CurrentPage()) {
    m_ExtractResult.reset();
    statusBar()->showMessage("Coordinate extraction cancelled.");
    return;
  }
  if (m_ExtractResult->status != pdfview::ExtractStatus::Ok) {
    QMessageBox::information(this, "Extract Coordinates", QString::fromUtf8(m_ExtractResult->message.c_str()));
    m_ExtractResult.reset(); return;
  }
  ShowExtractReview();
}

void PdfWindow::ShowExtractReview() {
  if (!m_ExtractResult) return;
  if (m_ExtractResult->candidates.empty() && m_ExtractResult->skippedTableRows.empty() &&
      m_ExtractAccepted == 0 && m_ExtractDenied == 0) {
    const QString message = m_ExtractResult->message.empty()
        ? QString("No coordinates were found here. Select a region with a monument block, coordinate table, or northing/easting pair, then try again.")
        : QString::fromUtf8(m_ExtractResult->message.c_str());
    QMessageBox::information(this, "Extract Coordinates", message);
    m_ExtractResult.reset();
    return;
  }
  const bool wasVisible = m_ExtractReview && m_ExtractReview->isVisible();
  const QRect previousGeometry = wasVisible ? m_ExtractReview->geometry() : QRect{};
  const QPoint previousPosition = wasVisible ? m_ExtractReview->pos() : QPoint{};
  if (!m_ExtractReview) {
    m_ExtractReview = new QDialog(this, Qt::Window);
    m_ExtractReview->setObjectName("pdfCoordinateReview");
    m_ExtractReview->setStyleSheet(PdfWorkflowDialogStyle(!qApp->property("cadLightTheme").toBool()));
    m_ExtractReview->setWindowTitle("Review extracted coordinates");
    auto* layout = new QVBoxLayout(m_ExtractReview);
    auto* heading = new QLabel("Review extracted coordinates", m_ExtractReview);
    heading->setObjectName("pdfCoordinateReviewHeading");
    QFont headingFont = heading->font(); headingFont.setBold(true); headingFont.setPointSize(headingFont.pointSize() + 1);
    heading->setFont(headingFont);
    layout->addWidget(heading);
    auto* intro = new QLabel("Compare each candidate with the highlighted text on the PDF. Accept creates drawing geometry; Deny leaves the drawing unchanged.", m_ExtractReview);
    intro->setObjectName("pdfCoordinateReviewIntro");
    QFont introFont = intro->font(); introFont.setPointSize(introFont.pointSize() + 1); intro->setFont(introFont);
    intro->setWordWrap(true); layout->addWidget(intro);
    auto* completionPanel = new QWidget(m_ExtractReview);
    completionPanel->setObjectName("pdfCoordinateReviewCompletion");
    auto* completionLayout = new QVBoxLayout(completionPanel);
    completionLayout->setContentsMargins(0, 0, 0, 0);
    completionLayout->setSpacing(6);
    completionLayout->addStretch(1);
    auto* outcome = new QLabel(completionPanel);
    outcome->setObjectName("pdfCoordinateReviewOutcome");
    outcome->setAlignment(Qt::AlignCenter);
    QFont outcomeFont = outcome->font(); outcomeFont.setBold(true); outcomeFont.setPointSize(outcomeFont.pointSize() + 2); outcome->setFont(outcomeFont);
    completionLayout->addWidget(outcome);
    auto* emptyState = new QLabel("Close this window to return to the PDF.", completionPanel);
    emptyState->setObjectName("pdfCoordinateReviewEmptyState");
    emptyState->setAlignment(Qt::AlignCenter);
    emptyState->setWordWrap(true);
    QFont emptyStateFont = emptyState->font(); emptyStateFont.setPointSize(emptyStateFont.pointSize() + 1);
    emptyState->setFont(emptyStateFont);
    completionLayout->addWidget(emptyState);
    completionLayout->addStretch(1);
    layout->addWidget(completionPanel);
    layout->setStretch(layout->indexOf(completionPanel), 1);
    auto* table = new QTableWidget(0, 2, m_ExtractReview); table->setObjectName("pdfCoordinateCandidates");
    m_ExtractCandidatesTable = table;
    table->setHorizontalHeaderLabels({"Candidate details", "Decision"});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    table->setColumnWidth(1, 126); // Room for full-height decisions while keeping source details readable.
    table->verticalHeader()->hide();
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers); layout->addWidget(table);
    connect(table->horizontalHeader(), &QHeaderView::sectionResized, table,
        [table](int logicalIndex, int, int) {
          if (logicalIndex != 0) return;
          QTimer::singleShot(0, table, [table] { ResizeCoordinateReviewRows(table); });
        });
    m_ExtractSkippedIntro = new QLabel("Skipped table rows (not imported as candidates):", m_ExtractReview);
    m_ExtractSkippedIntro->setObjectName("pdfCoordinateSkippedIntro");
    m_ExtractSkippedIntro->setWordWrap(true);
    layout->addWidget(m_ExtractSkippedIntro);
    m_ExtractSkippedTable = new QTableWidget(0, 2, m_ExtractReview);
    m_ExtractSkippedTable->setObjectName("pdfCoordinateSkippedRows");
    m_ExtractSkippedTable->setHorizontalHeaderLabels({"Source text", "Reason"});
    m_ExtractSkippedTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_ExtractSkippedTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_ExtractSkippedTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_ExtractSkippedTable->setWordWrap(true);
    layout->addWidget(m_ExtractSkippedTable);
    auto* close = new QPushButton("Close", m_ExtractReview); close->setObjectName("pdfCoordinateReviewClose");
    connect(close, &QPushButton::clicked, m_ExtractReview, &QDialog::reject);
    connect(m_ExtractReview, &QDialog::rejected, this, [this] {
      m_ExtractBox = false;
      if (m_Page != nullptr) m_Page->update(); // review closed: the box goes
    });
    auto* acceptAll = new QPushButton("Accept all", m_ExtractReview); acceptAll->setObjectName("pdfCoordinateAcceptAll");
    acceptAll->setProperty("pdfPrimaryAction", true);
    auto* denyAll = new QPushButton("Deny all", m_ExtractReview); denyAll->setObjectName("pdfCoordinateDenyAll");
    // Accept all walks the list top to bottom through the same per-candidate path (so an id conflict still asks);
    // it stops at the first candidate that could not be created, leaving that one and the rest for review.
    connect(acceptAll, &QPushButton::clicked, this, [this] {
      if (!m_ExtractResult || m_ExtractResult->candidates.empty()) return;
      if (!m_Editor) { QMessageBox::information(this, "Extract Coordinates", "Open the PDF from an active drawing to accept coordinates."); return; }
      auto& list = m_ExtractResult->candidates;
      const std::size_t created = m_Editor->CommitPdfCoordinates(list);
      m_ExtractAccepted += static_cast<int>(created);
      list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(created));
      ShowExtractReview();
      statusBar()->showMessage(list.empty() ? "Extracted coordinates accepted." : QString("%1 accepted; the rest need review.").arg(created));
    });
    connect(denyAll, &QPushButton::clicked, this, [this] {
      if (!m_ExtractResult) return;
      m_ExtractDenied += static_cast<int>(m_ExtractResult->candidates.size());
      m_ExtractResult->candidates.clear();
      ShowExtractReview();
      statusBar()->showMessage("Candidates denied; drawing unchanged.");
    });
    auto* buttons = new QHBoxLayout();
    buttons->addWidget(acceptAll); buttons->addWidget(denyAll); buttons->addStretch(1); buttons->addWidget(close);
    layout->addLayout(buttons);
  }
  auto* table = m_ExtractReview->findChild<QTableWidget*>("pdfCoordinateCandidates");
  auto* completionPanel = m_ExtractReview->findChild<QWidget*>("pdfCoordinateReviewCompletion");
  auto* outcome = m_ExtractReview->findChild<QLabel*>("pdfCoordinateReviewOutcome");
  auto* intro = m_ExtractReview->findChild<QLabel*>("pdfCoordinateReviewIntro");
  const bool hasCandidates = !m_ExtractResult->candidates.empty();
  const bool scanned = hasCandidates && m_ExtractResult->candidates.front().sourceImage;
  const bool hasSkippedRows = !m_ExtractResult->skippedTableRows.empty();
  outcome->setText(QString("%1 accepted, %2 denied.").arg(m_ExtractAccepted).arg(m_ExtractDenied));
  const int availableWidth = std::max(360, width() - 32);
  const int dockWidth = m_ThumbDock ? m_ThumbDock->width() : width() / 3;
  int dialogWidth = wasVisible ? m_ExtractReview->width() : std::min({640, availableWidth, std::max(640, dockWidth)});
  if (!wasVisible && hasCandidates && m_Page && m_Page->width() > 0) {
    // Fit the sheet before sizing the candidate details. The dialog's eventual width
    // controls where source lines wrap, so determine it before measuring the table rows.
    FitWidth();
  }
  if (!wasVisible && scanned)
    dialogWidth = std::min(780, availableWidth);
  if (!wasVisible && hasCandidates && !scanned && m_Scroll && m_Page) {
    const QRect highlight = ExtractHighlightRect().toAlignedRect();
    const QRect sourceInViewport(m_Page->mapTo(m_Scroll->viewport(), highlight.topLeft()), highlight.size());
    constexpr int reviewGap = 28;
    const int leftSpace = sourceInViewport.left() - reviewGap;
    const int rightSpace = m_Scroll->viewport()->width() - sourceInViewport.right() - reviewGap;
    dialogWidth = std::clamp(std::max(leftSpace, rightSpace), 360, dialogWidth);
  }
  if (!wasVisible) {
    m_ExtractReview->resize(dialogWidth, hasCandidates ? 280 : hasSkippedRows ? 260 : 156);
    if (m_ExtractReview->layout()) m_ExtractReview->layout()->activate();
  }
  table->setVisible(hasCandidates);
  completionPanel->setVisible(!hasCandidates);
  intro->setVisible(hasCandidates);
  intro->setText(scanned
      ? "Compare the scan and recognized values before accepting each candidate."
      : "Compare each candidate with the highlighted text on the PDF. Accept creates drawing geometry; Deny leaves the drawing unchanged.");
  table->setRowCount(static_cast<int>(m_ExtractResult->candidates.size()));
  for (int row = 0; row < table->rowCount(); ++row) {
    const auto& c = m_ExtractResult->candidates[static_cast<std::size_t>(row)];
    QString sourceDisplay = QString::fromUtf8(c.sourceText.c_str());
    sourceDisplay.replace('\n', "  | ");
    const auto displayValue = [scanned](double value) {
      return scanned ? QString::number(value, 'g', 16) : QString::fromStdString(FormatLinear(value, 3));
    };
    const QString elevation = c.elevation ? displayValue(*c.elevation) : "—";
    const QString description = c.description.empty() ? "—" : QString::fromUtf8(c.description.c_str());
    const QString pointNumber = c.pointNumber ? QString::number(*c.pointNumber) : "Auto";
    const QString creates = c.IsSurveyPoint() ? "Survey point" : "Circle";
    auto* details = new QLabel(table);
    details->setObjectName(QString("pdfCoordinateCandidateDetails_%1").arg(row));
    details->setWordWrap(true);
    details->setMargin(7);
    QFont detailsFont = details->font();
    detailsFont.setPointSize(detailsFont.pointSize() + 2);
    details->setFont(detailsFont);
    details->setText(QString("<b>Candidate %1 of %2 · %3</b><br><b>Source text:</b> %4<br>"
                             "<b>N:</b> %5　 <b>E:</b> %6　 <b>Elevation:</b> %7<br>"
                             "<b>Description:</b> %8 · <b>Point #:</b> %9")
        .arg(row + 1).arg(table->rowCount()).arg(creates).arg(sourceDisplay.toHtmlEscaped())
        .arg(displayValue(c.northing)).arg(displayValue(c.easting)).arg(elevation)
        .arg(description.toHtmlEscaped()).arg(pointNumber));
    details->setToolTip(QString::fromUtf8(c.sourceText.c_str()));
    auto* detailPanel = new QWidget(table);
    auto* detailLayout = new QVBoxLayout(detailPanel);
    detailLayout->setContentsMargins(0, 0, 0, 0);
    detailLayout->setSpacing(4);
    if (c.sourceImage) {
      auto* comparison = new QHBoxLayout;
      const auto& source = *c.sourceImage;
      const QImage image(source.bgra.data(), source.width, source.height, source.width * 4, QImage::Format_RGB32);
      auto* scan = new QPushButton(detailPanel);
      scan->setAccessibleName("Enlarge scanned source");
      scan->setIcon(QPixmap::fromImage(image).scaled(148, 92, Qt::KeepAspectRatio, Qt::SmoothTransformation));
      scan->setIconSize(QSize(148, 92));
      connect(scan, &QPushButton::clicked, this, [this, source = c.sourceImage] {
        QDialog dialog(m_ExtractReview);
        dialog.setWindowTitle("Scanned coordinate source");
        auto* layout = new QVBoxLayout(&dialog);
        auto* scroll = new QScrollArea(&dialog);
        auto* full = new QLabel(scroll);
        full->setPixmap(QPixmap::fromImage(QImage(source->bgra.data(), source->width, source->height,
                                                  source->width * 4, QImage::Format_RGB32)));
        scroll->setWidget(full);
        layout->addWidget(scroll);
        dialog.resize(std::clamp(source->width + 36, 300, 900), std::clamp(source->height + 36, 140, 600));
        dialog.exec();
      });
      comparison->addWidget(scan);
      comparison->addWidget(details, 1);
      detailLayout->addLayout(comparison);
      auto* edit = new QPushButton("Correct coordinates…", detailPanel);
      edit->setObjectName("pdfCorrectScan");
      connect(edit, &QPushButton::clicked, this, [this, row] {
        auto& candidate = m_ExtractResult->candidates[static_cast<size_t>(row)];
        QDialog dialog(m_ExtractReview);
        dialog.setWindowTitle("Correct scanned coordinates");
        auto* form = new QFormLayout(&dialog);
        const auto formatted = [](double v) { return QString::number(v, 'g', 17); };
        auto* north = new QLineEdit(formatted(candidate.northing), &dialog);
        auto* east = new QLineEdit(formatted(candidate.easting), &dialog);
        auto* elevation = new QLineEdit(candidate.elevation ? formatted(*candidate.elevation) : QString(), &dialog);
        form->addRow("Northing", north);
        form->addRow("Easting", east);
        form->addRow("Elevation", elevation);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
          bool validN, validE, validZ;
          const double n = north->text().toDouble(&validN);
          const double e = east->text().toDouble(&validE);
          const auto elevationText = elevation->text().trimmed();
          const double z = elevationText.toDouble(&validZ);
          if (!validN || !validE || !std::isfinite(n) || !std::isfinite(e) ||
              (!elevationText.isEmpty() && (!validZ || !std::isfinite(z)))) {
            QMessageBox::information(&dialog, "Correct scanned coordinates", "Enter valid numeric coordinates.");
            return;
          }
          candidate.northing = n;
          candidate.easting = e;
          candidate.elevation = elevationText.isEmpty() ? std::nullopt : std::optional<double>(z);
          dialog.accept();
        });
        if (dialog.exec() == QDialog::Accepted)
          ShowExtractReview();
      });
      detailLayout->addWidget(edit, 0, Qt::AlignLeft);
    } else {
      detailLayout->addWidget(details);
    }
    auto* createAs = new QComboBox(detailPanel);
    createAs->setObjectName(QString("pdfCoordinateCreateAs_%1").arg(row));
    createAs->setAccessibleName(QString("Create candidate %1 as").arg(row + 1));
    createAs->addItem("Circle", static_cast<int>(pdfview::CoordCandidate::CreateAs::Circle));
    createAs->addItem("Survey point", static_cast<int>(pdfview::CoordCandidate::CreateAs::SurveyPoint));
    const int createIndex = (c.createAs == pdfview::CoordCandidate::CreateAs::SurveyPoint ||
        (c.createAs == pdfview::CoordCandidate::CreateAs::Auto && c.HasDescription() && c.HasElevation())) ? 1 : 0;
    createAs->setCurrentIndex(createIndex);
    connect(createAs, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, row](int index) {
      if (!m_ExtractResult || row < 0 || row >= static_cast<int>(m_ExtractResult->candidates.size())) return;
      m_ExtractResult->candidates[static_cast<std::size_t>(row)].createAs =
          index == 1 ? pdfview::CoordCandidate::CreateAs::SurveyPoint : pdfview::CoordCandidate::CreateAs::Circle;
    });
    detailLayout->addWidget(createAs, 0, Qt::AlignLeft);
    table->setCellWidget(row, 0, detailPanel);
    auto* decisions = new QWidget(table); auto* buttons = new QVBoxLayout(decisions); buttons->setContentsMargins(2, 2, 2, 2);
    buttons->setSpacing(4);
    auto* accept = new QPushButton("Accept", decisions); auto* deny = new QPushButton("Deny", decisions);
    accept->setMinimumSize(96, 24); deny->setMinimumSize(96, 24);
    accept->setObjectName(QString("pdfCoordinateAccept_%1").arg(row)); deny->setObjectName(QString("pdfCoordinateDeny_%1").arg(row));
    accept->setProperty("pdfPrimaryAction", true);
    buttons->addWidget(accept); buttons->addWidget(deny); table->setCellWidget(row, 1, decisions);
    connect(accept, &QPushButton::clicked, this, [this, row] { DecideExtractCandidate(row, true); });
    connect(deny, &QPushButton::clicked, this, [this, row] { DecideExtractCandidate(row, false); });
  }
  // Before first show, Qt has not assigned the Stretch section its final geometry. Estimate from
  // the dialog width, then the sectionResized handler corrects this after the table is laid out.
  ResizeCoordinateReviewRows(table, dialogWidth - 126 - 54);
  if (m_ExtractSkippedIntro != nullptr && m_ExtractSkippedTable != nullptr) {
    const auto& skipped = m_ExtractResult->skippedTableRows;
    m_ExtractSkippedTable->setRowCount(static_cast<int>(skipped.size()));
    for (int row = 0; row < m_ExtractSkippedTable->rowCount(); ++row) {
      const auto& item = skipped[static_cast<std::size_t>(row)];
      m_ExtractSkippedTable->setItem(row, 0, new QTableWidgetItem(QString::fromUtf8(item.sourceText.c_str())));
      m_ExtractSkippedTable->setItem(row, 1, new QTableWidgetItem(QString::fromUtf8(item.reason.c_str())));
    }
    m_ExtractSkippedTable->resizeRowsToContents();
    const bool showSkipped = !skipped.empty();
    m_ExtractSkippedIntro->setVisible(showSkipped);
    m_ExtractSkippedTable->setVisible(showSkipped);
  }
  if (auto* acceptAll = m_ExtractReview->findChild<QPushButton*>("pdfCoordinateAcceptAll")) {
    acceptAll->setVisible(hasCandidates && !scanned);
    acceptAll->setEnabled(hasCandidates && !scanned);
  }
  if (auto* denyAll = m_ExtractReview->findChild<QPushButton*>("pdfCoordinateDenyAll")) {
    denyAll->setVisible(hasCandidates); denyAll->setEnabled(hasCandidates);
  }
  if (auto* close = m_ExtractReview->findChild<QPushButton*>("pdfCoordinateReviewClose"))
  {
    close->setProperty("pdfPrimaryAction", !hasCandidates);
    close->style()->unpolish(close); close->style()->polish(close); close->update();
  }
  table->clearSelection(); table->setCurrentCell(-1, -1);
  m_ExtractBox = hasCandidates;
  m_Page->update();
  if (wasVisible) {
    // A decision refreshes the candidate rows but must not undo a user's move or resize.
    m_ExtractReview->setGeometry(previousGeometry);
    if (!hasCandidates) {
      // Keep skipped-row diagnostics visible while compacting the completed review.
      // Preserve the user's chosen position and width.
      m_ExtractReview->resize(previousGeometry.width(), hasSkippedRows ? 260 : 156);
      m_ExtractReview->move(previousPosition);
    }
  } else {
    int rowsHeight = 0;
    for (int row = 0; row < table->rowCount(); ++row) rowsHeight += table->rowHeight(row);
    const int desiredHeight = hasCandidates ? std::clamp(174 + rowsHeight, 280, 620)
                                            : hasSkippedRows ? 260 : 156;
    m_ExtractReview->resize(dialogWidth, desiredHeight);
    if (hasCandidates && m_Scroll && m_Page) {
      const QRect highlight = ExtractHighlightRect().toAlignedRect();
      const QRect sourceInViewport(m_Page->mapTo(m_Scroll->viewport(), highlight.topLeft()), highlight.size());
      const int leftSpace = sourceInViewport.left() - 16;
      const int rightSpace = m_Scroll->viewport()->width() - sourceInViewport.right() - 16;
      const bool useLeft = leftSpace >= rightSpace;
      constexpr int reviewGap = 28;
      const int viewportX = useLeft ? std::max(8, sourceInViewport.left() - dialogWidth - reviewGap)
                                    : sourceInViewport.right() + reviewGap;
      const int maxX = std::max(8, m_Scroll->viewport()->width() - dialogWidth - 8);
      const int viewportY = std::clamp(sourceInViewport.top() - desiredHeight - 12, 8,
                                        std::max(8, m_Scroll->viewport()->height() - desiredHeight - 8));
      m_ExtractReview->move(m_Scroll->viewport()->mapToGlobal(QPoint(std::min(viewportX, maxX), viewportY)));
    } else {
      const int y = std::min(170, std::max(12, height() / 4));
      m_ExtractReview->move(mapToGlobal(QPoint(8, y)));
    }
  }
  m_ExtractReview->show(); m_ExtractReview->raise();
  if (wasVisible) m_ExtractReview->move(previousPosition);
  // Keep the selected source box in the unobscured part of the page. The review
  // card occupies the left panel; when horizontal panning is available, center the
  // selected region in the page area that remains visible beside the card.
  if (m_ExtractBox && m_Scroll && m_Page) {
    const QRect highlight = ExtractHighlightRect().toAlignedRect();
    const QPoint boxLeft = m_Page->mapTo(m_Scroll->viewport(), highlight.topLeft());
    const QPoint boxRight = m_Page->mapTo(m_Scroll->viewport(), highlight.bottomRight());
    const int cardRight = m_Scroll->viewport()->mapFromGlobal(
        m_ExtractReview->mapToGlobal(QPoint(m_ExtractReview->width(), 0))).x();
    constexpr int reviewGap = 28;
    const int visibleLeft = cardRight + reviewGap;
    const int visibleRight = m_Scroll->viewport()->width() - reviewGap;
    const double visibleCenter = (visibleLeft + visibleRight) / 2.0;
    const double boxCenter = (boxLeft.x() + boxRight.x()) / 2.0;
    const int scrollDelta = qRound(boxCenter - visibleCenter);
    if (scrollDelta != 0) {
      auto* horizontal = m_Scroll->horizontalScrollBar();
      horizontal->setValue(horizontal->value() + scrollDelta);
    }
  }
}

void PdfWindow::DecideExtractCandidate(int row, bool accept) {
  if (!m_ExtractResult || row < 0 || row >= static_cast<int>(m_ExtractResult->candidates.size())) return;
  if (accept) {
    if (!m_Editor) { QMessageBox::information(this, "Extract Coordinates", "Open the PDF from an active drawing to accept coordinates."); return; }
    if (!m_Editor->CommitPdfCoordinate(m_ExtractResult->candidates[static_cast<std::size_t>(row)])) return;
    ++m_ExtractAccepted;
  } else {
    ++m_ExtractDenied;
  }
  m_ExtractResult->candidates.erase(m_ExtractResult->candidates.begin() + row);
  if (m_ExtractResult->candidates.empty()) {
    ShowExtractReview();
    statusBar()->showMessage(accept ? "Extracted coordinates accepted." : "Candidate denied; drawing unchanged.");
  } else ShowExtractReview();
}
