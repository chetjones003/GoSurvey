#include "SvgIconEngine.hpp"
#include "QtTheme.hpp"
#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>
#include <cmath>

namespace {

const QByteArray& CachedSvgBytes(const QString& path) {
  static QHash<QString, QByteArray> cache;
  auto it = cache.constFind(path);
  if (it != cache.constEnd()) return it.value();
  QFile file(path);
  QByteArray bytes;
  if (file.open(QIODevice::ReadOnly)) bytes = file.readAll();
  return cache.insert(path, std::move(bytes)).value();
}

QByteArray TintedSvgBytes(const QByteArray& source, QIcon::Mode mode, QIcon::State state) {
  if (!source.contains("currentColor")) return source;
  const bool dark = !qApp || qApp->palette().color(QPalette::Window).lightness() <= 128;
  const char* ink = nullptr;
  if (mode == QIcon::Disabled) {
    ink = QtNeutral(dark, 11);
  } else if (state == QIcon::On || mode == QIcon::Selected) {
    ink = QtAccentFor(dark).strong;
  } else if (mode == QIcon::Active) {
    ink = QtNeutral(dark, 20);
  } else {
    ink = QtNeutral(dark, 18);
  }
  QByteArray tinted = source;
  tinted.replace("currentColor", ink);
  return tinted;
}

class SvgIconEngine final : public QIconEngine {
 public:
  explicit SvgIconEngine(QString path) : m_Path(std::move(path)) {}

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
    if (!painter || !rect.isValid()) return;
    const QByteArray& raw = CachedSvgBytes(m_Path);
    if (raw.isEmpty()) return;
    QSvgRenderer renderer(TintedSvgBytes(raw, mode, state));
    if (!renderer.isValid()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(painter, QRectF(rect));
    painter->restore();
  }

  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    return scaledPixmap(size, mode, state, dpr);
  }

  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
    if (!size.isValid()) return {};
    const qreal dpr = scale > 0.0 ? scale : 1.0;
    const int pw = std::max(1, static_cast<int>(std::lround(size.width() * dpr)));
    const int ph = std::max(1, static_cast<int>(std::lround(size.height() * dpr)));
    QPixmap pm(pw, ph);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    paint(&painter, QRect(QPoint(0, 0), size), mode, state);
    return pm;
  }

  QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
    return size;
  }

  QIconEngine* clone() const override {
    return new SvgIconEngine(m_Path);
  }

  QString key() const override {
    return QStringLiteral("GoSurveySvgIconEngine");
  }

 private:
  QString m_Path;
};

}  // namespace

QIcon MakeSvgIcon(const QString& svgPath) {
  if (svgPath.isEmpty()) return {};
  if (CachedSvgBytes(svgPath).isEmpty()) return {};
  return QIcon(new SvgIconEngine(svgPath));
}
