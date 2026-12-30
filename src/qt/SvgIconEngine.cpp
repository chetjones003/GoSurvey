#include "SvgIconEngine.hpp"
#include "QtTheme.hpp"
#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <algorithm>
#include <cmath>
#include <iterator>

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

bool DarkIcons() { return !qApp || qApp->palette().color(QPalette::Window).lightness() <= 128; }

struct IconFamily {
  const char* names;  // pattern for the file names
  const char* dark;
  const char* light;
};

/// The colour a ribbon icon carries, by what its tool works on. The first match wins.
const IconFamily& FamilyOf(const QString& svgPath) {
  static const IconFamily kFamilies[] = {
      {"erase|^cut$|remove|map-off", "#f0736e", "#c23a34"},
      {"^(surface|grading|lod|water|catch|breakline|measure-vol|corridor|profile|sample|section-v|publish-surf)",
       "#6cc98a", "#23814a"},
      {"^(survey|traverse|location|feature|label-add|extract-cent|center|toolspace)", "#f5a04b", "#b35f08"},
      {"^(move|rotate|scale|trim|copy|modify|match|clip|adjust|param|constr|isolate|refresh|paste)", "#b39af5", "#6a4bc4"},
      {"^(text|mtext|field|find|dim|leader|multil|table|attrib|hyper|data|extract|measure)", "#efc75a", "#8f6a00"},
      {"", "#62aef5", "#1f6fc0"}};  // drawing, solids, files, views
  const QString name = QFileInfo(svgPath).completeBaseName();
  for (const IconFamily& family : kFamilies)
    if (QRegularExpression(family.names).match(name).hasMatch()) return family;
  return kFamilies[std::size(kFamilies) - 1];
}

QByteArray TintedSvgBytes(const QByteArray& source, QIcon::Mode mode, QIcon::State state,
                         const IconFamily* family, SvgIconTint tint) {
  if (!source.contains("currentColor")) return source;
  const bool dark = DarkIcons();
  const char* ink = nullptr;
  const char* accent = nullptr;
  if (mode == QIcon::Disabled) {
    ink = QtNeutral(dark, 11);
  } else if (tint == SvgIconTint::Accent || state == QIcon::On || mode == QIcon::Selected) {
    ink = QtAccentFor(dark).strong;
  } else {
    ink = QtNeutral(dark, mode == QIcon::Active ? 20 : 18);
    if (family) accent = dark ? family->dark : family->light;
  }
  QByteArray tinted = source;
  tinted.replace("var(--accent, currentColor)", accent ? accent : ink);
  tinted.replace("currentColor", ink);
  return tinted;
}

/// The rounded plate behind a large ribbon icon.
void DrawPlate(QPainter* painter, const QRectF& rect, const QColor& fillTint, const QColor& edgeTint, bool hovered) {
  const bool dark = DarkIcons();
  const auto shade = [](QColor color, double opacity) {
    color.setAlphaF(static_cast<float>(opacity));
    return color;
  };
  const QRectF plate = rect.adjusted(.5, .5, -.5, -.5);
  const double radius = rect.width() * .24;
  QLinearGradient fill(plate.topLeft(), plate.bottomLeft());
  fill.setColorAt(0, shade(fillTint, (dark ? .42 : .55) + (hovered ? .16 : 0)));
  fill.setColorAt(1, shade(fillTint, (dark ? .15 : .22) + (hovered ? .10 : 0)));
  painter->setPen(QPen(shade(edgeTint, hovered ? .95 : .6), 1));
  painter->setBrush(fill);
  painter->drawRoundedRect(plate, radius, radius);
}

class SvgIconEngine final : public QIconEngine {
 public:
  SvgIconEngine(QString path, const IconFamily* family, SvgIconTint tint = SvgIconTint::Foreground)
      : m_Path(std::move(path)), m_Family(family), m_Tint(tint) {}

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
    if (!painter || !rect.isValid()) return;
    const QByteArray& raw = CachedSvgBytes(m_Path);
    if (raw.isEmpty()) return;
    QSvgRenderer renderer(TintedSvgBytes(raw, mode, state, m_Family, m_Tint));
    if (!renderer.isValid()) return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    QRectF glyph(rect);
    if (m_Family && std::min(rect.width(), rect.height()) >= kSvgIconPlateSize) {
      const bool dark = DarkIcons();
      const bool disabled = mode == QIcon::Disabled;
      const QColor grey(QtNeutral(dark, 10));
      if (disabled) painter->setOpacity(.6);
      // The bright colour fills the plate in both appearances; the dark one is too brown over a light card.
      DrawPlate(painter, glyph, disabled ? grey : QColor(m_Family->dark),
                disabled ? grey : QColor(dark ? m_Family->dark : m_Family->light), mode == QIcon::Active);
      const double inset = rect.width() * .15;
      glyph.adjust(inset, inset, -inset, -inset);
    }
    renderer.render(painter, glyph);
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
    return new SvgIconEngine(m_Path, m_Family, m_Tint);
  }

  QString key() const override {
    return QStringLiteral("GoSurveySvgIconEngine");
  }

 private:
  QString m_Path;
  const IconFamily* m_Family;  // null: one tone
  SvgIconTint m_Tint;
};

}  // namespace

QIcon MakeSvgIcon(const QString& svgPath, SvgIconTint tint) {
  if (svgPath.isEmpty()) return {};
  if (CachedSvgBytes(svgPath).isEmpty()) return {};
  return QIcon(new SvgIconEngine(svgPath, nullptr, tint));
}

QIcon MakeRibbonSvgIcon(const QString& svgPath) {
  if (svgPath.isEmpty() || CachedSvgBytes(svgPath).isEmpty()) return {};
  return QIcon(new SvgIconEngine(svgPath, &FamilyOf(svgPath)));
}
