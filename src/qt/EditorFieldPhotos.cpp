#include "EditorWindow.hpp"
#include "QtAnnotations.hpp"

#include <QBuffer>
#include <QCache>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gs_photos = GoSurvey::Survey;

namespace {

struct CachedThumb {
  QPixmap pixmap;
  QString dataUri;
};

QCache<QString, CachedThumb>& PhotoThumbCache() {
  static QCache<QString, CachedThumb> cache(128);
  return cache;
}

QString Utf8(const std::string& s) { return QString::fromUtf8(s.c_str()); }
std::string ToUtf8(const QString& s) { return s.toUtf8().toStdString(); }

QString MatchSourceLabel(gs_photos::PhotoMatchSource src, double dist) {
  switch (src) {
  case gs_photos::PhotoMatchSource::Filename: return QStringLiteral("Filename");
  case gs_photos::PhotoMatchSource::ExifGps:
    return dist > 0.0 ? QStringLiteral("EXIF GPS (%1)").arg(dist, 0, 'f', 1) : QStringLiteral("EXIF GPS");
  case gs_photos::PhotoMatchSource::Manual:
  default: return QStringLiteral("Manual");
  }
}

QString FormatPointChoice(const SurveyPoint& pt) {
  const std::string& desc = !pt.rawDescription.empty() ? pt.rawDescription : pt.description;
  if (desc.empty()) return QStringLiteral("Pt %1").arg(pt.id);
  return QStringLiteral("Pt %1 — %2").arg(pt.id).arg(Utf8(desc));
}

QImage LoadAutoOrientedImage(const QString& absPath, QSize maxSize = QSize()) {
  if (absPath.isEmpty()) return {};
  QImageReader reader(absPath);
  reader.setAutoTransform(true);
  if (maxSize.isValid() && !maxSize.isEmpty()) {
    QSize orig = reader.size();
    if (orig.isValid() && (orig.width() > maxSize.width() || orig.height() > maxSize.height())) {
      orig.scale(maxSize, Qt::KeepAspectRatio);
      reader.setScaledSize(orig);
    }
  }
  QImage img = reader.read();
  if (!img.isNull() && maxSize.isValid() && !maxSize.isEmpty() &&
      (img.width() > maxSize.width() || img.height() > maxSize.height())) {
    img = img.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  }
  return img;
}

const CachedThumb* GetCachedThumb(const QString& absPath, QSize maxSize) {
  if (absPath.isEmpty()) return nullptr;
  const QFileInfo fi(absPath);
  if (!fi.exists() || !fi.isFile()) return nullptr;
  const QString key = QStringLiteral("%1|%2|%3|%4x%5")
                          .arg(absPath)
                          .arg(fi.size())
                          .arg(fi.lastModified().toMSecsSinceEpoch())
                          .arg(maxSize.width())
                          .arg(maxSize.height());
  if (const CachedThumb* hit = PhotoThumbCache().object(key)) return hit;
  const QImage img = LoadAutoOrientedImage(absPath, maxSize);
  if (img.isNull()) return nullptr;
  auto* entry = new CachedThumb;
  entry->pixmap = QPixmap::fromImage(img);
  QByteArray pngBytes;
  QBuffer buf(&pngBytes);
  buf.open(QIODevice::WriteOnly);
  img.save(&buf, "PNG");
  entry->dataUri = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(pngBytes.toBase64());
  PhotoThumbCache().insert(key, entry);
  return PhotoThumbCache().object(key);
}

class PhotoImageCanvas : public QLabel {
 public:
  explicit PhotoImageCanvas(QWidget* parent = nullptr) : QLabel(parent) {
    setAlignment(Qt::AlignCenter);
    setMinimumSize(420, 300);
    setStyleSheet("QLabel { background: #101419; border: 1px solid #2b333d; border-radius: 6px; color: #9aa4b2; }");
  }
  void SetImage(const QImage& img, const QString& fallbackText = {}) {
    m_Image = img;
    m_Fallback = fallbackText;
    RefreshScaled();
  }

 protected:
  void resizeEvent(QResizeEvent* ev) override {
    QLabel::resizeEvent(ev);
    RefreshScaled();
  }

 private:
  void RefreshScaled() {
    if (m_Image.isNull()) {
      setPixmap(QPixmap());
      setText(m_Fallback.isEmpty() ? QStringLiteral("Photo preview unavailable") : m_Fallback);
      return;
    }
    setText(QString());
    const QSize target = contentsRect().size().boundedTo(QSize(2400, 1800));
    if (target.width() < 8 || target.height() < 8) return;
    setPixmap(QPixmap::fromImage(m_Image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
  }

  QImage m_Image;
  QString m_Fallback;
};

bool IsSafeValidatedImageFile(const QString& absPath) {
  if (absPath.isEmpty()) return false;
  const QFileInfo fi(absPath);
  if (!fi.exists() || !fi.isFile()) return false;
  if (!gs_photos::IsSupportedPhotoExtension(ToUtf8(fi.fileName()))) return false;
  QImageReader reader(absPath);
  return reader.canRead();
}

void ConfigureGpsRadiusSpinBox(QDoubleSpinBox* spin, int drawingInsUnits) {
  const double defVal = DefaultFieldPhotoGpsRadius(drawingInsUnits);
  switch (drawingInsUnits) {
  case 1:  // Inches
    spin->setRange(1.0, 60000.0);
    spin->setDecimals(1);
    spin->setSingleStep(12.0);
    spin->setSuffix(" in");
    break;
  case 2:   // Feet
  case 21:  // US Survey Feet
    spin->setRange(0.5, 5000.0);
    spin->setDecimals(1);
    spin->setSingleStep(5.0);
    spin->setSuffix(" ft");
    break;
  case 3:  // Miles
    spin->setRange(0.0005, 5.0);
    spin->setDecimals(4);
    spin->setSingleStep(0.005);
    spin->setSuffix(" mi");
    break;
  case 4:  // Millimeters
    spin->setRange(100.0, 2000000.0);
    spin->setDecimals(0);
    spin->setSingleStep(1000.0);
    spin->setSuffix(" mm");
    break;
  case 5:  // Centimeters
    spin->setRange(10.0, 200000.0);
    spin->setDecimals(1);
    spin->setSingleStep(100.0);
    spin->setSuffix(" cm");
    break;
  case 6:  // Meters
    spin->setRange(0.1, 2000.0);
    spin->setDecimals(2);
    spin->setSingleStep(1.0);
    spin->setSuffix(" m");
    break;
  case 7:  // Kilometers
    spin->setRange(0.0005, 5.0);
    spin->setDecimals(4);
    spin->setSingleStep(0.005);
    spin->setSuffix(" km");
    break;
  case 10:  // Yards
    spin->setRange(0.2, 2000.0);
    spin->setDecimals(1);
    spin->setSingleStep(2.0);
    spin->setSuffix(" yd");
    break;
  case 14:  // Decimeters
    spin->setRange(1.0, 20000.0);
    spin->setDecimals(1);
    spin->setSingleStep(10.0);
    spin->setSuffix(" dm");
    break;
  default:
    spin->setRange(0.5, 5000.0);
    spin->setDecimals(2);
    spin->setSingleStep(5.0);
    spin->setSuffix(" units");
    break;
  }
  spin->setValue(defVal);
}

int PickSurveyPointSearchDialog(QWidget* parent, const std::vector<SurveyPoint>& sortedPoints, int currentPointId) {
  QDialog pickDlg(parent);
  pickDlg.setWindowTitle("Assign Photo to Survey Point");
  pickDlg.resize(420, 440);
  auto* lay = new QVBoxLayout(&pickDlg);
  auto* search = new QLineEdit(&pickDlg);
  search->setPlaceholderText("Filter by point # or description…");
  auto* list = new QListWidget(&pickDlg);
  lay->addWidget(search);
  lay->addWidget(list, 1);

  auto populate = [&](const QString& needle) {
    list->clear();
    int shown = 0;
    for (const SurveyPoint& pt : sortedPoints) {
      const QString label = FormatPointChoice(pt);
      if (!needle.isEmpty() && !label.contains(needle, Qt::CaseInsensitive)) continue;
      auto* item = new QListWidgetItem(label, list);
      item->setData(Qt::UserRole, pt.id);
      if (pt.id == currentPointId) list->setCurrentItem(item);
      if (++shown >= 500) break;  // Keep UI instant even on 50k-point drawings; typing narrows immediately.
    }
  };
  populate({});
  QObject::connect(search, &QLineEdit::textChanged, &pickDlg, populate);
  QObject::connect(list, &QListWidget::itemDoubleClicked, &pickDlg, [&pickDlg](QListWidgetItem*) { pickDlg.accept(); });

  auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &pickDlg);
  QObject::connect(btns, &QDialogButtonBox::accepted, &pickDlg, &QDialog::accept);
  QObject::connect(btns, &QDialogButtonBox::rejected, &pickDlg, &QDialog::reject);
  lay->addWidget(btns);

  if (pickDlg.exec() != QDialog::Accepted || !list->currentItem()) return -1;
  return list->currentItem()->data(Qt::UserRole).toInt();
}

void ShowQuickFilePreviewDialog(QWidget* parent, const QString& absPath, const QString& title, const QString& subtitle) {
  QDialog dlg(parent);
  dlg.setWindowTitle(title);
  dlg.resize(780, 560);
  auto* lay = new QVBoxLayout(&dlg);
  if (!subtitle.isEmpty()) {
    auto* sub = new QLabel(subtitle, &dlg);
    sub->setWordWrap(true);
    lay->addWidget(sub);
  }
  auto* canvas = new PhotoImageCanvas(&dlg);
  const bool validImgFile = IsSafeValidatedImageFile(absPath);
  const QImage img = validImgFile ? LoadAutoOrientedImage(absPath, QSize(1600, 1200)) : QImage{};
  canvas->SetImage(img, QStringLiteral("Could not load image:\n%1").arg(absPath));
  lay->addWidget(canvas, 1);
  auto* btns = new QHBoxLayout;
  auto* openExt = new QPushButton("Open in System Viewer", &dlg);
  openExt->setEnabled(validImgFile && !img.isNull());
  QObject::connect(openExt, &QPushButton::clicked, &dlg, [absPath] {
    if (IsSafeValidatedImageFile(absPath)) QDesktopServices::openUrl(QUrl::fromLocalFile(absPath));
  });
  auto* closeBtn = new QPushButton("Close", &dlg);
  QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
  btns->addWidget(openExt);
  btns->addStretch();
  btns->addWidget(closeBtn);
  lay->addLayout(btns);
  dlg.exec();
}

}  // namespace

QPixmap EditorWindow::LoadFieldPhotoThumbnailPixmap(const QString& absPath, QSize maxSize) {
  if (const CachedThumb* t = GetCachedThumb(absPath, maxSize)) return t->pixmap;
  return {};
}

QString LoadFieldPhotoThumbnailDataUri(const QString& absPath, QSize maxSize) {
  if (const CachedThumb* t = GetCachedThumb(absPath, maxSize)) return t->dataUri;
  return {};
}

void EditorWindow::ShowFieldPhotoViewer(int pointId, const std::string& initialPhotoId) {
  if (m_ModalOpen || pointId <= 0) return;
  m_ModalOpen = true;

  QDialog dlg(this);
  dlg.setObjectName("fieldPhotoViewerDialog");
  dlg.setWindowTitle(QStringLiteral("Field Photos — Point %1").arg(pointId));
  dlg.resize(880, 660);

  const bool readOnly = ActiveProjectPointsReadOnly(m_State);
  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(12, 10, 12, 12);
  root->setSpacing(8);

  auto* headerRow = new QHBoxLayout;
  auto* titleLbl = new QLabel(&dlg);
  titleLbl->setStyleSheet("font-size: 14px; font-weight: 700;");
  auto* counterLbl = new QLabel(&dlg);
  headerRow->addWidget(titleLbl, 1);
  headerRow->addWidget(counterLbl);
  root->addLayout(headerRow);

  auto* canvas = new PhotoImageCanvas(&dlg);
  root->addWidget(canvas, 1);

  auto* metaLbl = new QLabel(&dlg);
  metaLbl->setWordWrap(true);
  metaLbl->setStyleSheet("color: #9aa4b2; font-size: 12px;");
  root->addWidget(metaLbl);

  auto* captionRow = new QHBoxLayout;
  captionRow->addWidget(new QLabel("Caption:", &dlg));
  auto* captionEdit = new QLineEdit(&dlg);
  captionEdit->setPlaceholderText("Add a note (e.g. north invert lid, damaged rim)...");
  captionEdit->setEnabled(!readOnly);
  auto* saveCapBtn = new QPushButton("Save Caption", &dlg);
  saveCapBtn->setEnabled(!readOnly);
  captionRow->addWidget(captionEdit, 1);
  captionRow->addWidget(saveCapBtn);
  root->addLayout(captionRow);

  auto* btnRow = new QHBoxLayout;
  auto* prevBtn = new QPushButton("◀ Previous", &dlg);
  auto* nextBtn = new QPushButton("Next ▶", &dlg);
  auto* openExtBtn = new QPushButton("Open in System Viewer", &dlg);
  auto* reassignBtn = new QPushButton("Reassign Point…", &dlg);
  auto* removeBtn = new QPushButton("Remove Link", &dlg);
  auto* manageBtn = new QPushButton("Manage All Photos…", &dlg);
  auto* closeBtn = new QPushButton("Close", &dlg);
  reassignBtn->setEnabled(!readOnly);
  removeBtn->setEnabled(!readOnly);
  btnRow->addWidget(prevBtn);
  btnRow->addWidget(nextBtn);
  btnRow->addSpacing(12);
  btnRow->addWidget(openExtBtn);
  btnRow->addWidget(reassignBtn);
  btnRow->addWidget(removeBtn);
  btnRow->addStretch();
  btnRow->addWidget(manageBtn);
  btnRow->addWidget(closeBtn);
  root->addLayout(btnRow);

  std::vector<gs_photos::FieldPhotoLink> photos;
  int currentIdx = 0;
  bool openManagerAfter = false;

  auto reloadPhotos = [&](const std::string& focusId) {
    photos = FieldPhotosForPoint(m_State, pointId);
    if (photos.empty()) {
      dlg.accept();
      return;
    }
    if (!focusId.empty()) {
      for (std::size_t i = 0; i < photos.size(); ++i) {
        if (photos[i].id == focusId) {
          currentIdx = static_cast<int>(i);
          break;
        }
      }
    }
    currentIdx = std::clamp(currentIdx, 0, static_cast<int>(photos.size()) - 1);

    const int ptIdx = SurveyPointIndexForId(m_State, pointId);
    QString ptLabel = QStringLiteral("Survey Point %1").arg(pointId);
    if (ptIdx >= 0) {
      const SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
      const std::string& d = !pt.rawDescription.empty() ? pt.rawDescription : pt.description;
      if (!d.empty()) ptLabel += QStringLiteral(" — %1").arg(Utf8(d));
    }
    titleLbl->setText(ptLabel);
    counterLbl->setText(QStringLiteral("Photo %1 of %2").arg(currentIdx + 1).arg(photos.size()));

    const gs_photos::FieldPhotoLink& cur = photos[static_cast<std::size_t>(currentIdx)];
    const QString absPath = Utf8(ResolveFieldPhotoAbsolutePath(m_State, cur));
    if (absPath.isEmpty()) {
      canvas->SetImage({}, QStringLiteral("Linked photo file not found on disk:\n%1").arg(Utf8(cur.relativePath)));
      openExtBtn->setEnabled(false);
    } else {
      const bool safeImage = IsSafeValidatedImageFile(absPath);
      const QImage img = safeImage ? LoadAutoOrientedImage(absPath, QSize(1800, 1400)) : QImage{};
      canvas->SetImage(img, QStringLiteral("Could not decode image:\n%1").arg(absPath));
      openExtBtn->setEnabled(safeImage && !img.isNull());
    }

    QStringList meta;
    meta << QStringLiteral("File: %1").arg(Utf8(cur.fileName));
    meta << QStringLiteral("Stored: %1").arg(Utf8(cur.relativePath));
    meta << QStringLiteral("Match: %1").arg(MatchSourceLabel(cur.matchSource, cur.matchDistance));
    if (!cur.capturedAtIso.empty()) meta << QStringLiteral("Captured: %1").arg(Utf8(cur.capturedAtIso));
    if (cur.hasGps) {
      meta << QStringLiteral("GPS: %1, %2").arg(cur.latitudeDeg, 0, 'f', 6).arg(cur.longitudeDeg, 0, 'f', 6);
    }
    metaLbl->setText(meta.join("   •   "));
    captionEdit->setText(Utf8(cur.caption));

    prevBtn->setEnabled(photos.size() > 1);
    nextBtn->setEnabled(photos.size() > 1);
  };

  connect(prevBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty()) return;
    currentIdx = (currentIdx - 1 + static_cast<int>(photos.size())) % static_cast<int>(photos.size());
    reloadPhotos({});
  });
  connect(nextBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty()) return;
    currentIdx = (currentIdx + 1) % static_cast<int>(photos.size());
    reloadPhotos({});
  });
  connect(saveCapBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty() || readOnly) return;
    const std::string id = photos[static_cast<std::size_t>(currentIdx)].id;
    UpdateFieldPhotoCaption(m_State, id, ToUtf8(captionEdit->text().trimmed()), m_Log);
    reloadPhotos(id);
  });
  connect(openExtBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty()) return;
    const QString absPath = Utf8(ResolveFieldPhotoAbsolutePath(m_State, photos[static_cast<std::size_t>(currentIdx)]));
    if (IsSafeValidatedImageFile(absPath)) QDesktopServices::openUrl(QUrl::fromLocalFile(absPath));
  });
  connect(reassignBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty() || readOnly) return;
    QStringList choices;
    std::vector<int> ids;
    int curChoice = 0;
    std::vector<SurveyPoint> sortedPts = m_State.drawing.surveyPoints;
    std::sort(sortedPts.begin(), sortedPts.end(), [](const SurveyPoint& a, const SurveyPoint& b) { return a.id < b.id; });
    for (const SurveyPoint& pt : sortedPts) {
      if (pt.id == pointId) curChoice = static_cast<int>(ids.size());
      ids.push_back(pt.id);
      choices.push_back(FormatPointChoice(pt));
    }
    if (choices.empty()) return;
    bool ok = false;
    const QString picked = QInputDialog::getItem(&dlg, "Reassign Photo", "Assign this photo to survey point:",
                                                 choices, curChoice, false, &ok);
    if (!ok) return;
    const int idx = static_cast<int>(choices.indexOf(picked));
    if (idx < 0 || idx >= static_cast<int>(ids.size())) return;
    const std::string id = photos[static_cast<std::size_t>(currentIdx)].id;
    if (ReassignFieldPhoto(m_State, id, ids[static_cast<std::size_t>(idx)], m_Log)) {
      reloadPhotos({});
    }
  });
  connect(removeBtn, &QPushButton::clicked, &dlg, [&] {
    if (photos.empty() || readOnly) return;
    const std::string id = photos[static_cast<std::size_t>(currentIdx)].id;
    if (RemoveFieldPhoto(m_State, id, m_Log)) reloadPhotos({});
  });
  connect(manageBtn, &QPushButton::clicked, &dlg, [&] {
    openManagerAfter = true;
    dlg.accept();
  });
  connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

  reloadPhotos(initialPhotoId);
  if (!photos.empty()) dlg.exec();
  m_ModalOpen = false;
  Refresh();
  if (openManagerAfter) ShowFieldPhotosDialog();
}

void EditorWindow::ShowFieldPhotosDialog() {
  if (m_ModalOpen) return;
  m_ModalOpen = true;

  const bool readOnly = ActiveProjectPointsReadOnly(m_State);
  QDialog dlg(this);
  dlg.setObjectName("fieldPhotosDialog");
  dlg.setWindowTitle("Field Photos — Link Photos to Survey Points");
  dlg.resize(1020, 660);

  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(12, 10, 12, 12);
  root->setSpacing(8);

  auto* tabs = new QTabWidget(&dlg);
  tabs->setObjectName("fieldPhotosTabs");

  // --- Tab 1: Import & Match Folder ---
  auto* importTab = new QWidget(tabs);
  auto* impLay = new QVBoxLayout(importTab);
  impLay->setContentsMargins(8, 8, 8, 8);
  impLay->setSpacing(8);

  auto* pickBar = new QHBoxLayout;
  auto* pickFolderBtn = new QPushButton("Choose Photo Folder…", importTab);
  pickFolderBtn->setObjectName("fieldPhotosPickFolder");
  pickFolderBtn->setEnabled(!readOnly);
  auto* pickFilesBtn = new QPushButton("Add Photo Files…", importTab);
  pickFilesBtn->setObjectName("fieldPhotosPickFiles");
  pickFilesBtn->setEnabled(!readOnly);
  auto* recursiveChk = new QCheckBox("Include subfolders", importTab);
  recursiveChk->setEnabled(!readOnly);
  pickBar->addWidget(pickFolderBtn);
  pickBar->addWidget(pickFilesBtn);
  pickBar->addWidget(recursiveChk);
  pickBar->addSpacing(12);
  pickBar->addWidget(new QLabel("GPS match radius:", importTab));
  auto* radiusSpin = new QDoubleSpinBox(importTab);
  radiusSpin->setObjectName("fieldPhotosGpsRadius");
  ConfigureGpsRadiusSpinBox(radiusSpin, m_State.drawing.drawingInsUnits);
  radiusSpin->setEnabled(!readOnly);
  pickBar->addWidget(radiusSpin);
  pickBar->addStretch();
  impLay->addLayout(pickBar);

  auto* crsBanner = new QLabel(importTab);
  crsBanner->setObjectName("fieldPhotosCrsBanner");
  crsBanner->setWordWrap(true);
  crsBanner->setStyleSheet(
      "QLabel { background: #3b2f13; color: #f6d57a; border: 1px solid #8a6d1d; "
      "border-radius: 5px; padding: 6px 10px; font-size: 12px; }");
  crsBanner->hide();
  impLay->addWidget(crsBanner);

  auto* filterBar = new QHBoxLayout;
  auto* summaryLbl = new QLabel("Choose a photo folder or image files to match against survey points.", importTab);
  summaryLbl->setObjectName("fieldPhotosSummary");
  auto* filterCombo = new QComboBox(importTab);
  filterCombo->setObjectName("fieldPhotosFilter");
  filterCombo->addItem("Show: All", -1);
  filterCombo->addItem("Matched", static_cast<int>(gs_photos::PhotoMatchStatus::Matched));
  filterCombo->addItem("Ambiguous", static_cast<int>(gs_photos::PhotoMatchStatus::Ambiguous));
  filterCombo->addItem("Unmatched", static_cast<int>(gs_photos::PhotoMatchStatus::Unmatched));
  filterBar->addWidget(summaryLbl, 1);
  filterBar->addWidget(filterCombo);
  impLay->addLayout(filterBar);

  auto* matchTable = new QTableWidget(importTab);
  matchTable->setObjectName("fieldPhotosMatchTable");
  matchTable->setColumnCount(5);
  matchTable->setHorizontalHeaderLabels({"Preview", "Photo", "Match Status & Details", "Assign to Point", ""});
  matchTable->verticalHeader()->hide();
  matchTable->verticalHeader()->setDefaultSectionSize(44);
  matchTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  matchTable->setSelectionMode(QAbstractItemView::SingleSelection);
  matchTable->setAlternatingRowColors(true);
  matchTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
  matchTable->setColumnWidth(0, 60);
  matchTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  matchTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  matchTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
  matchTable->setColumnWidth(3, 220);
  matchTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
  matchTable->setColumnWidth(4, 92);
  impLay->addWidget(matchTable, 1);

  auto* impFoot = new QHBoxLayout;
  auto* copyNote = new QLabel("Assigned photos are copied into the project/drawing Photos/ folder (deduplicated).", importTab);
  copyNote->setStyleSheet("color: #9aa4b2; font-size: 11px;");
  auto* attachBtn = new QPushButton("Attach Assigned Photos", importTab);
  attachBtn->setObjectName("fieldPhotosAttachBtn");
  attachBtn->setProperty("primaryAction", true);
  attachBtn->setEnabled(false);
  impFoot->addWidget(copyNote, 1);
  impFoot->addWidget(attachBtn);
  impLay->addLayout(impFoot);

  // --- Tab 2: Linked Photos in Drawing ---
  auto* linkedTab = new QWidget(tabs);
  auto* lnkLay = new QVBoxLayout(linkedTab);
  lnkLay->setContentsMargins(8, 8, 8, 8);
  lnkLay->setSpacing(8);

  auto* linkedTable = new QTableWidget(linkedTab);
  linkedTable->setObjectName("fieldPhotosLinkedTable");
  linkedTable->setColumnCount(7);
  linkedTable->setHorizontalHeaderLabels({"Preview", "Pt #", "Photo", "Stored Path", "Match", "Captured", "Actions"});
  linkedTable->verticalHeader()->hide();
  linkedTable->verticalHeader()->setDefaultSectionSize(44);
  linkedTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  linkedTable->setAlternatingRowColors(true);
  linkedTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
  linkedTable->setColumnWidth(0, 60);
  linkedTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  linkedTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  linkedTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
  linkedTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
  linkedTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
  linkedTable->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Fixed);
  linkedTable->setColumnWidth(6, 162);
  lnkLay->addWidget(linkedTable, 1);

  tabs->addTab(importTab, "Import && Match");
  tabs->addTab(linkedTab, QStringLiteral("Linked Photos (%1)").arg(m_State.drawing.fieldPhotos.size()));
  if (!m_State.drawing.fieldPhotos.empty()) tabs->setCurrentIndex(1);
  root->addWidget(tabs, 1);

  auto* closeBox = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
  connect(closeBox, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
  root->addWidget(closeBox);

  // Sorted snapshot of survey points for manual assignment combos.
  std::vector<SurveyPoint> sortedPoints = m_State.drawing.surveyPoints;
  std::sort(sortedPoints.begin(), sortedPoints.end(), [](const SurveyPoint& a, const SurveyPoint& b) { return a.id < b.id; });
  std::unordered_map<int, const SurveyPoint*> pointById;
  for (const SurveyPoint& p : sortedPoints) pointById[p.id] = &p;

  std::vector<std::string> pendingFiles;
  gs_photos::PhotoMatchReport currentReport;
  std::vector<int> assignedPointIds;  // parallel to currentReport.entries

  std::function<void()> refreshLinkedTable;
  refreshLinkedTable = [&] {
    tabs->setTabText(1, QStringLiteral("Linked Photos (%1)").arg(m_State.drawing.fieldPhotos.size()));
    linkedTable->setRowCount(0);
    for (const gs_photos::FieldPhotoLink& ph : m_State.drawing.fieldPhotos) {
      const int r = linkedTable->rowCount();
      linkedTable->insertRow(r);
      const QString absPath = Utf8(ResolveFieldPhotoAbsolutePath(m_State, ph));

      auto* thumbLbl = new QLabel(linkedTable);
      thumbLbl->setAlignment(Qt::AlignCenter);
      const QPixmap pm = LoadFieldPhotoThumbnailPixmap(absPath, QSize(52, 38));
      if (!pm.isNull()) thumbLbl->setPixmap(pm);
      else thumbLbl->setText("?");
      linkedTable->setCellWidget(r, 0, thumbLbl);

      auto makeRo = [&](int col, const QString& txt) {
        auto* it = new QTableWidgetItem(txt);
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        linkedTable->setItem(r, col, it);
      };
      makeRo(1, QString::number(ph.pointId));
      makeRo(2, Utf8(ph.fileName));
      makeRo(3, absPath.isEmpty() ? Utf8(ph.relativePath) + "  (missing)" : Utf8(ph.relativePath));
      makeRo(4, MatchSourceLabel(ph.matchSource, ph.matchDistance));
      makeRo(5, Utf8(ph.capturedAtIso));

      auto* actBox = new QWidget(linkedTable);
      auto* actLay = new QHBoxLayout(actBox);
      actLay->setContentsMargins(4, 2, 4, 2);
      actLay->setSpacing(4);
      auto* viewBtn = new QPushButton("View", actBox);
      auto* rmBtn = new QPushButton("Remove", actBox);
      rmBtn->setEnabled(!readOnly);
      const int pid = ph.pointId;
      const std::string linkId = ph.id;
      connect(viewBtn, &QPushButton::clicked, &dlg, [this, pid, linkId, &dlg, &refreshLinkedTable] {
        m_ModalOpen = false;
        ShowFieldPhotoViewer(pid, linkId);
        m_ModalOpen = true;
        refreshLinkedTable();
      });
      connect(rmBtn, &QPushButton::clicked, &dlg, [this, linkId, &refreshLinkedTable] {
        if (RemoveFieldPhoto(m_State, linkId, m_Log)) refreshLinkedTable();
      });
      actLay->addWidget(viewBtn);
      actLay->addWidget(rmBtn);
      linkedTable->setCellWidget(r, 6, actBox);
    }
  };

  auto applyMatchFilter = [&] {
    const int wanted = filterCombo->currentData().toInt();
    for (int r = 0; r < matchTable->rowCount(); ++r) {
      const int rowStatus = matchTable->item(r, 1) ? matchTable->item(r, 1)->data(Qt::UserRole).toInt() : -1;
      matchTable->setRowHidden(r, wanted >= 0 && rowStatus != wanted);
    }
  };

  auto updateAttachBtn = [&] {
    int readyCount = 0;
    for (int pid : assignedPointIds)
      if (pid > 0) ++readyCount;
    attachBtn->setEnabled(!readOnly && readyCount > 0);
    attachBtn->setText(readyCount > 0
                           ? QStringLiteral("Attach %1 Assigned %2").arg(readyCount).arg(readyCount == 1 ? "Photo" : "Photos")
                           : QStringLiteral("Attach Assigned Photos"));
  };

  auto runMatching = [&] {
    currentReport = MatchFieldPhotoFiles(m_State, pendingFiles, radiusSpin->value());
    assignedPointIds.assign(currentReport.entries.size(), 0);

    if (currentReport.skippedGpsForMissingCrs) {
      crsBanner->setText(
          "EXIF GPS matching was skipped because this drawing has no coordinate system set. "
          "Set a coordinate system (UNITS / Drawing Settings) to match by GPS, or assign points manually below.");
      crsBanner->show();
    } else {
      crsBanner->hide();
    }

    summaryLbl->setText(QStringLiteral("Found %1 photo(s):  %2 matched  •  %3 ambiguous  •  %4 unmatched")
                            .arg(currentReport.entries.size())
                            .arg(currentReport.matchedCount)
                            .arg(currentReport.ambiguousCount)
                            .arg(currentReport.unmatchedCount));

    matchTable->setRowCount(0);
    for (std::size_t idx = 0; idx < currentReport.entries.size(); ++idx) {
      const gs_photos::PhotoMatchEntry& e = currentReport.entries[idx];
      const int r = matchTable->rowCount();
      matchTable->insertRow(r);

      auto* thumbLbl = new QLabel(matchTable);
      thumbLbl->setAlignment(Qt::AlignCenter);
      const QPixmap pm = LoadFieldPhotoThumbnailPixmap(Utf8(e.input.sourcePath), QSize(52, 38));
      if (!pm.isNull()) thumbLbl->setPixmap(pm);
      else thumbLbl->setText("IMG");
      matchTable->setCellWidget(r, 0, thumbLbl);

      QString photoText = Utf8(e.input.fileName);
      if (!e.input.exif.dateTimeOriginal.empty()) photoText += "\n" + Utf8(e.input.exif.dateTimeOriginal);
      auto* nameItem = new QTableWidgetItem(photoText);
      nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
      nameItem->setData(Qt::UserRole, static_cast<int>(e.status));
      matchTable->setItem(r, 1, nameItem);

      QString statusPrefix = e.status == gs_photos::PhotoMatchStatus::Matched     ? "[Matched] "
                             : e.status == gs_photos::PhotoMatchStatus::Ambiguous ? "[Ambiguous] "
                                                                               : "[Unmatched] ";
      auto* statusItem = new QTableWidgetItem(statusPrefix + Utf8(e.reason));
      statusItem->setFlags(statusItem->flags() & ~Qt::ItemIsEditable);
      if (e.status == gs_photos::PhotoMatchStatus::Matched) statusItem->setForeground(QColor("#4ade80"));
      else if (e.status == gs_photos::PhotoMatchStatus::Ambiguous) statusItem->setForeground(QColor("#fbbf24"));
      else statusItem->setForeground(QColor("#f87171"));
      matchTable->setItem(r, 2, statusItem);

      auto* assignCell = new QWidget(matchTable);
      auto* assignLay = new QHBoxLayout(assignCell);
      assignLay->setContentsMargins(2, 2, 2, 2);
      assignLay->setSpacing(4);
      auto* ptCombo = new QComboBox(assignCell);
      ptCombo->setEnabled(!readOnly);
      ptCombo->addItem("(Unassigned)", 0);
      std::unordered_set<int> added;
      // Keep each row's combo O(1): only top GPS candidates + matched point, with on-demand searchable Pick… for all points.
      for (const gs_photos::PhotoMatchCandidate& c : e.candidates) {
        if (!added.insert(c.pointId).second) continue;
        const auto it = pointById.find(c.pointId);
        const QString base = it != pointById.end() ? FormatPointChoice(*it->second) : QStringLiteral("Pt %1").arg(c.pointId);
        ptCombo->addItem(QStringLiteral("%1  (%2 away)").arg(base).arg(c.distance, 0, 'f', 1), c.pointId);
      }
      if (e.matchedPointId > 0 && added.insert(e.matchedPointId).second) {
        const auto it = pointById.find(e.matchedPointId);
        const QString base = it != pointById.end() ? FormatPointChoice(*it->second) : QStringLiteral("Pt %1").arg(e.matchedPointId);
        ptCombo->addItem(base, e.matchedPointId);
      }

      if (e.status == gs_photos::PhotoMatchStatus::Matched && e.matchedPointId > 0) {
        const int pos = ptCombo->findData(e.matchedPointId);
        if (pos >= 0) {
          ptCombo->setCurrentIndex(pos);
          assignedPointIds[idx] = e.matchedPointId;
        }
      }
      connect(ptCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, [idx, ptCombo, &assignedPointIds, &updateAttachBtn](int) {
        assignedPointIds[idx] = ptCombo->currentData().toInt();
        updateAttachBtn();
      });
      auto* pickBtn = new QPushButton("Pick…", assignCell);
      pickBtn->setEnabled(!readOnly && !sortedPoints.empty());
      pickBtn->setFixedWidth(52);
      connect(pickBtn, &QPushButton::clicked, &dlg,
              [&dlg, idx, ptCombo, &sortedPoints, &pointById, &assignedPointIds, &updateAttachBtn] {
                const int picked = PickSurveyPointSearchDialog(&dlg, sortedPoints, assignedPointIds[idx]);
                if (picked <= 0) return;
                int pos = ptCombo->findData(picked);
                if (pos < 0) {
                  const auto it = pointById.find(picked);
                  const QString label = it != pointById.end() ? FormatPointChoice(*it->second) : QStringLiteral("Pt %1").arg(picked);
                  ptCombo->addItem(label, picked);
                  pos = ptCombo->count() - 1;
                }
                ptCombo->setCurrentIndex(pos);
                assignedPointIds[idx] = picked;
                updateAttachBtn();
              });
      assignLay->addWidget(ptCombo, 1);
      assignLay->addWidget(pickBtn);
      matchTable->setCellWidget(r, 3, assignCell);

      auto* prevBtn = new QPushButton("Preview", matchTable);
      const QString srcPath = Utf8(e.input.sourcePath);
      const QString fname = Utf8(e.input.fileName);
      const QString detail = statusPrefix + Utf8(e.reason);
      connect(prevBtn, &QPushButton::clicked, &dlg, [&dlg, srcPath, fname, detail] {
        ShowQuickFilePreviewDialog(&dlg, srcPath, fname, detail);
      });
      matchTable->setCellWidget(r, 4, prevBtn);
    }

    applyMatchFilter();
    updateAttachBtn();
  };

  connect(filterCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, [&](int) { applyMatchFilter(); });
  connect(radiusSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dlg, [&](double) {
    if (!pendingFiles.empty()) runMatching();
  });

  connect(pickFolderBtn, &QPushButton::clicked, &dlg, [&] {
    const QString dir = QtFilePicker::getExistingDirectory(&dlg, "Select Field Photo Folder");
    if (dir.isEmpty()) return;
    pendingFiles = ScanFieldPhotoFolder(ToUtf8(dir), recursiveChk->isChecked());
    tabs->setCurrentIndex(0);
    runMatching();
  });
  connect(pickFilesBtn, &QPushButton::clicked, &dlg, [&] {
    const QStringList files = QtFilePicker::getOpenFileNames(
        &dlg, "Select Field Photos", QString(),
        "Image Files (*.jpg *.jpeg *.png *.webp *.bmp *.tif *.tiff);;All Files (*)");
    if (files.isEmpty()) return;
    pendingFiles.clear();
    for (const QString& f : files) pendingFiles.push_back(ToUtf8(f));
    tabs->setCurrentIndex(0);
    runMatching();
  });

  connect(attachBtn, &QPushButton::clicked, &dlg, [&] {
    if (readOnly) return;
    std::vector<FieldPhotoAssignRequest> reqs;
    for (std::size_t i = 0; i < currentReport.entries.size() && i < assignedPointIds.size(); ++i) {
      const int pid = assignedPointIds[i];
      if (pid <= 0) continue;
      const gs_photos::PhotoMatchEntry& e = currentReport.entries[i];
      FieldPhotoAssignRequest r;
      r.sourcePath = e.input.sourcePath;
      r.pointId = pid;
      r.exif = e.input.exif;
      if (e.status == gs_photos::PhotoMatchStatus::Matched && pid == e.matchedPointId) {
        r.matchSource = e.source;
        r.matchDistance = e.matchedDistance;
      } else {
        r.matchSource = gs_photos::PhotoMatchSource::Manual;
        r.matchDistance = 0.0;
      }
      reqs.push_back(std::move(r));
    }
    const int attached = AttachFieldPhotos(m_State, reqs, m_Log);
    if (attached > 0) {
      refreshLinkedTable();
      tabs->setCurrentIndex(1);
    }
  });

  refreshLinkedTable();
  dlg.exec();
  m_ModalOpen = false;
  Refresh();
}
