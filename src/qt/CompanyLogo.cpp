#include "CompanyLogo.hpp"

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>

#include <algorithm>

namespace {

constexpr int kLongest = 1200;  // about 480 dots per inch at the largest size it is printed

/// Transparent becomes white, as on the page.
QImage OnPaper(const QImage& picture) {
  QImage page(picture.size(), QImage::Format_RGB888);
  page.fill(Qt::white);
  QPainter painter(&page);
  painter.drawImage(0, 0, picture);
  return page;
}

/// The part of \p page that is not white: many logos come with a wide empty border.
QRect Drawn(const QImage& page) {
  int left = page.width(), top = page.height(), right = -1, bottom = -1;
  for (int y = 0; y < page.height(); ++y) {
    const uchar* line = page.constScanLine(y);
    for (int x = 0; x < page.width(); ++x)
      if (std::min({line[3 * x], line[3 * x + 1], line[3 * x + 2]}) < 235) {
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        bottom = y;
      }
  }
  return right < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

}  // namespace

QImage ReadCompanyLogo(const QString& path, QString* problem) {
  const QString name = QFileInfo(path).fileName();
  QImage picture;
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix == "svg" || suffix == "svgz") {
    QSvgRenderer drawing(path);
    const QSizeF size = drawing.isValid() ? drawing.viewBoxF().size() : QSizeF();
    if (!size.isEmpty()) {
      const QSize pixels = size.scaled(kLongest, kLongest, Qt::KeepAspectRatio).toSize().expandedTo(QSize(1, 1));
      picture = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
      picture.fill(Qt::transparent);
      QPainter painter(&picture);
      drawing.render(&painter, QRectF(QPointF(), QSizeF(pixels)));
    }
  } else {
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    picture = reader.read();
    if (picture.width() > kLongest || picture.height() > kLongest)
      picture = picture.scaled(kLongest, kLongest, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  }
  if (picture.isNull()) {
    *problem = name + " could not be read as a picture. Choose an SVG, PNG or JPG file.";
    return {};
  }
  const QImage page = OnPaper(picture);
  const QRect drawn = Drawn(page);
  if (drawn.isNull()) {
    *problem = name + " is white or empty, so it would not show on the page. Choose a darker version.";
    return {};
  }
  return page.copy(drawn);
}

QString CompanyLogoFilter() { return "Pictures (*.svg *.svgz *.png *.jpg *.jpeg *.bmp *.gif);;All files (*)"; }

QImage LoadCompanyLogo(const std::filesystem::path& file) {
  const QImage kept(QString::fromStdWString(file.wstring()));
  return kept.isNull() ? QImage() : OnPaper(kept);
}

bool KeepCompanyLogo(const std::filesystem::path& file, const QImage& logo) {
  const QString path = QString::fromStdWString(file.wstring());
  if (logo.isNull()) return !QFile::exists(path) || QFile::remove(path);
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  QSaveFile out(path);
  return out.open(QIODevice::WriteOnly) && logo.save(&out, "PNG") && out.commit();
}
