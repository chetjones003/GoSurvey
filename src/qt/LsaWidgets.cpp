#include "LsaWidgets.hpp"
#include <GoSurvey/Qt/QtTheme.hpp>
#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kDashboardHeight = 86;
constexpr int kToastHeight = 24;

QFont Sized(QFont font, double points, QFont::Weight weight = QFont::Normal) {
  font.setPointSizeF(points);
  font.setWeight(weight);
  return font;
}

QString Elided(const QFont& font, const QString& text, double width) {
  return QFontMetricsF(font).elidedText(text, Qt::ElideRight, width);
}

void PaintCard(QPainter& painter, const QRectF& rect, const LsaInk& ink, bool hot) {
  QLinearGradient fill(rect.topLeft(), rect.bottomLeft());
  fill.setColorAt(0, ink.cardTop);
  fill.setColorAt(1, ink.cardBottom);
  painter.setPen(QPen(hot ? ink.accent : ink.edge, 1));
  painter.setBrush(fill);
  painter.drawRoundedRect(rect, 7, 7);
}

/// A small rounded label; returns its width.
double PaintPill(QPainter& painter, const QPointF& topLeft, const QString& text, const QColor& color) {
  constexpr double height = 16;
  const double width = QFontMetricsF(painter.font()).horizontalAdvance(text) + 12;
  const QRectF pill(topLeft, QSizeF(width, height));
  painter.setPen(Qt::NoPen);
  painter.setBrush(LsaFaded(color, 38));
  painter.drawRoundedRect(pill, height / 2, height / 2);
  painter.setPen(color);
  painter.drawText(pill, Qt::AlignCenter, text);
  return width;
}
}  // namespace

LsaInk::LsaInk(bool isDark)
    : dark(isDark), base(QtNeutral(isDark, 1)), cardTop(QtNeutral(isDark, 4, 1)), cardBottom(QtNeutral(isDark, 3, 1)),
      edge(QtNeutral(isDark, 5, 4)), text(QtNeutral(isDark, 19)), soft(QtNeutral(isDark, 14, 13)),
      faint(QtNeutral(isDark, 11, 11)), track(QtNeutral(isDark, 6, 3)), accent(QtAccentFor(isDark).strong),
      fine(isDark ? "#59aee8" : "#2b6cb0"), watch(isDark ? "#f2d04c" : "#8f6a00"), over(isDark ? "#ff7b72" : "#c9302c"),
      good(isDark ? "#5dc48a" : "#2f855a") {}

LsaInk LsaInk::Current() { return LsaInk(!qApp->property("cadLightTheme").toBool()); }

QColor LsaInk::Level(LsaLevel level) const {
  switch (level) {
    case LsaLevel::Watch: return watch;
    case LsaLevel::Over: return over;
    case LsaLevel::Off: return faint;
    case LsaLevel::Fine: break;
  }
  return fine;
}

// ---------------------------------------------------------------- dashboard

LsaDashboard::LsaDashboard(QWidget* parent) : QWidget(parent), m_NeedleMove(new QVariantAnimation(this)) {
  setFixedHeight(kDashboardHeight);
  setMouseTracking(true);
  m_NeedleMove->setDuration(700);
  m_NeedleMove->setEasingCurve(QEasingCurve::OutBack);
  connect(m_NeedleMove, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
    m_Needle = value.toDouble();
    update();
  });
}

void LsaDashboard::SetData(const LsaDashboardData& data) {
  const bool moved = data.sigma0 != m_Data.sigma0;
  m_Data = data;
  QStringList summary{data.mode, data.modeDetail, data.modeNote};
  for (const LsaSpreadCard& spread : data.spreads) {
    const auto worst = std::max_element(spread.bars.begin(), spread.bars.end(),
                                       [](const LsaBar& a, const LsaBar& b) { return a.value < b.value; });
    if (worst != spread.bars.end())
      summary << QString("%1: %2%3 at %4").arg(spread.title, QString::number(worst->value, 'f', spread.decimals),
                                               spread.unit, worst->label);
  }
  setAccessibleDescription(summary.join(". "));
  if (moved && data.sigma0 > 0.0) {
    m_NeedleMove->stop();
    m_NeedleMove->setStartValue(m_Needle);
    m_NeedleMove->setEndValue(data.sigma0);
    m_NeedleMove->start();
  }
  update();
}

void LsaDashboard::SetSelectedLeg(int leg) {
  if (leg == m_SelectedLeg) return;
  m_SelectedLeg = leg;
  update();
}

QRectF LsaDashboard::CardRect(int index) const {
  constexpr double weights[] = {1.3, 1.0, 1.0, 1.0, 1.75};
  constexpr double gap = 8, margin = 10;
  double total = 0, before = 0;
  for (int i = 0; i < 5; ++i) { total += weights[i]; if (i < index) before += weights[i]; }
  const double unit = (width() - 2 * margin - 4 * gap) / total;
  return {margin + before * unit + index * gap, 8.5, weights[index] * unit, height() - 17.0};
}

QRectF LsaDashboard::BarSlot(const QRectF& card, int bar, int count) const {
  const double start = std::min(110.0, card.width() * 0.64);
  const QRectF area(card.left() + start, card.top() + 12, std::max(10.0, card.width() - start - 10), card.height() - 24);
  const double pitch = std::min(22.0, area.width() / std::max(1, count));
  return {area.right() - pitch * (count - bar), area.top(), pitch, area.height()};
}

void LsaDashboard::paintEvent(QPaintEvent*) {
  const LsaInk ink = LsaInk::Current();
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF job = CardRect(0);
  PaintCard(painter, job, ink, false);
  painter.setPen(Qt::NoPen);
  painter.setBrush(ink.accent);
  painter.drawRoundedRect(QRectF(job.left() + 1, job.top() + 12, 3, job.height() - 24), 1.5, 1.5);
  const QRectF text = job.adjusted(14, 7, -8, -8);
  const auto line = [&](double y, const QFont& font, const QColor& color, const QString& value) {
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QRectF(text.left(), text.top() + y, text.width(), 20), Qt::AlignLeft | Qt::AlignVCenter,
                     Elided(font, value, text.width()));
  };
  line(0, Sized(font(), 11.5, QFont::DemiBold), ink.text, m_Data.mode);
  line(21, Sized(font(), 8.5), ink.soft, m_Data.modeDetail);
  line(37, Sized(font(), 8.5), ink.faint, m_Data.modeNote);
  for (int i = 0; i < 3; ++i) PaintSpread(painter, i);
  PaintFit(painter, CardRect(4));
}

void LsaDashboard::PaintSpread(QPainter& painter, int index) {
  const LsaInk ink = LsaInk::Current();
  const LsaSpreadCard& card = m_Data.spreads[index];
  const QRectF rect = CardRect(index + 1);
  PaintCard(painter, rect, ink, false);
  const LsaBar* shown = nullptr;
  for (const LsaBar& bar : card.bars) if (!shown || bar.value > shown->value) shown = &bar;
  const bool hovering = m_HoverCard == index && m_HoverBar >= 0 && m_HoverBar < card.bars.size();
  if (hovering) shown = &card.bars[m_HoverBar];

  const double left = rect.left() + 11;
  const auto label = [&](double y, double height, const QFont& font, const QColor& color, const QString& value) {
    painter.setFont(font);
    painter.setPen(color);
    const double space = card.bars.isEmpty() ? rect.width() - 18
                                             : BarSlot(rect, 0, static_cast<int>(card.bars.size())).left() - left - 3;
    painter.drawText(QRectF(left, rect.top() + y, space, height), Qt::AlignLeft | Qt::AlignVCenter,
                     Elided(font, value, space));
  };
  label(7, 16, Sized(font(), 8, QFont::DemiBold), hovering ? ink.accent : ink.faint, hovering ? shown->label : card.title);
  const QFont big = Sized(font(), 15, QFont::DemiBold);
  if (!shown) {
    label(23, 26, big, ink.faint, QString(QChar(0x2013)));
    return;
  }
  label(23, 26, big, shown->level == LsaLevel::Fine ? ink.text : ink.Level(shown->level),
        QString::number(shown->value, 'f', card.decimals) + card.unit);
  label(48, 14, Sized(font(), 8), ink.faint,
        QString("limit %1%2").arg(QString::number(card.limit, 'f', card.decimals == 1 ? 0 : 3), card.unit));

  const int count = static_cast<int>(card.bars.size());
  double top = card.limit * 1.35;
  for (const LsaBar& bar : card.bars) top = std::max(top, std::min(bar.value, card.limit * 3.0));
  for (int i = 0; i < count; ++i) {
    const LsaBar& bar = card.bars[i];
    const QRectF slot = BarSlot(rect, i, count);
    const double inset = std::min(4.0, slot.width() * 0.2);
    const double height = std::max(3.0, slot.height() * std::min(1.0, bar.value / top));
    const QRectF body(slot.left() + inset, slot.bottom() - height, slot.width() - 2 * inset, height);
    const bool hot = (hovering && i == m_HoverBar) || bar.leg == m_SelectedLeg;
    const QColor color = ink.Level(bar.level);
    QLinearGradient fill(body.topLeft(), body.bottomLeft());
    fill.setColorAt(0, LsaFaded(color, hot ? 255 : 205));
    fill.setColorAt(1, LsaFaded(color, hot ? 170 : 70));
    painter.setPen(Qt::NoPen);
    painter.setBrush(LsaFaded(ink.track, 90));
    painter.drawRoundedRect(QRectF(body.left(), slot.top(), body.width(), slot.height()), 2, 2);
    painter.setBrush(fill);
    painter.drawRoundedRect(body, 2, 2);
    if (bar.leg == m_SelectedLeg) {
      painter.setBrush(ink.accent);
      painter.drawEllipse(QPointF(body.center().x(), slot.bottom() + 5), 1.8, 1.8);
    }
  }
  if (count > 0 && card.limit > 0.0) {
    const QRectF first = BarSlot(rect, 0, count), last = BarSlot(rect, count - 1, count);
    const double y = first.bottom() - first.height() * card.limit / top;
    painter.setPen(QPen(LsaFaded(ink.text, 120), 1, Qt::DashLine));
    painter.drawLine(QPointF(first.left(), y), QPointF(last.right(), y));
  }
}

void LsaDashboard::PaintFit(QPainter& painter, const QRectF& card) {
  using Fit = LsaDashboardData::Fit;
  const LsaInk ink = LsaInk::Current();
  const bool clickable = m_Data.fit != Fit::CannotAdjust && m_Data.fit != Fit::Running;
  PaintCard(painter, card, ink, clickable && m_HoverCard == 4);
  const double left = card.left() + 13, room = card.width() - 26;
  const auto write = [&](const QRectF& where, const QFont& font, const QColor& color, const QString& value) {
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(where, Qt::AlignLeft | Qt::AlignVCenter, Elided(font, value, where.width()));
  };
  write({left, card.top() + 7, 80, 16}, Sized(font(), 8, QFont::DemiBold), ink.faint, "Fit");
  const bool solved = m_Data.fit == Fit::Passed || m_Data.fit == Fit::Tight || m_Data.fit == Fit::Loose;
  if (!solved) {
    const QString heading = m_Data.fit == Fit::Ready     ? QString("Ready to adjust")
                            : m_Data.fit == Fit::Running ? QString("Adjusting…")
                            : m_Data.fit == Fit::Failed  ? QString("Did not solve")
                            : m_Data.fit == Fit::Unrated ? QString("Solved")
                                                         : QString("Nothing to check against yet");
    write({left, card.top() + 23, room, 20}, Sized(font(), 11.5, QFont::DemiBold),
          m_Data.fit == Fit::Ready ? ink.accent : m_Data.fit == Fit::Failed ? ink.over : ink.soft, heading);
    write({left, card.top() + 43, room, 18}, Sized(font(), 8.5), ink.faint, m_Data.fitNote);
    return;
  }
  const QColor color = m_Data.fit == Fit::Loose ? ink.over : m_Data.fit == Fit::Tight ? ink.watch : ink.good;
  const QString fitValue = m_Data.sigma0 < 1000.0 ? QString::number(m_Data.sigma0, 'f', 2)
                                                 : QString::number(m_Data.sigma0, 'g', 3);
  write({left, card.top() + 23, 84, 26}, Sized(font(), 15, QFont::DemiBold), color, fitValue);
  write({left, card.top() + 48, 88, 14}, Sized(font(), 8), m_Data.flagged > 0 ? ink.over : ink.faint,
        m_Data.flagged > 0 ? QString("%1 flagged").arg(m_Data.flagged) : QString("none flagged"));

  // Keep the expected range readable. Values beyond the gauge stop at its end.
  const QRectF gauge(left + 92, card.top() + 34, room - 92, 7);
  const double top = std::max(2.0, m_Data.upper * 1.4);
  const auto at = [&](double value) { return gauge.left() + gauge.width() * std::clamp(value / top, 0.0, 1.0); };
  painter.setPen(Qt::NoPen);
  painter.setBrush(ink.track);
  painter.drawRoundedRect(gauge, 3.5, 3.5);
  painter.setBrush(LsaFaded(ink.good, 150));
  painter.drawRoundedRect(QRectF(at(m_Data.lower), gauge.top(), at(m_Data.upper) - at(m_Data.lower), gauge.height()), 3.5, 3.5);
  const QPointF needle(at(m_Needle), gauge.center().y());
  painter.setBrush(LsaFaded(color, 70));
  painter.drawEllipse(needle, 9, 9);
  painter.setPen(QPen(ink.cardBottom, 2));
  painter.setBrush(color);
  painter.drawEllipse(needle, 6, 6);
  write({gauge.left(), card.top() + 48, gauge.width(), 14}, Sized(font(), 8), ink.faint, m_Data.fitNote);
  painter.setFont(Sized(font(), 8, QFont::DemiBold));
  const QString verdict = m_Data.fit == Fit::Loose ? "Above expected range" : m_Data.fit == Fit::Tight ? "Below expected range" : "Within range";
  const double pill = PaintPill(painter, QPointF(gauge.left(), card.top() + 8), verdict, color);

  // How each run so far changed the fit.
  const int runs = static_cast<int>(std::min<qsizetype>(m_Data.history.size(), 14));
  const QRectF trail(gauge.left() + pill + 12, card.top() + 8, gauge.width() - pill - 14, 16);
  if (runs < 2 || trail.width() < 40) return;
  const QVector<double> shown = m_Data.history.last(runs);
  const auto [low, high] = std::minmax_element(shown.begin(), shown.end());
  const double step = std::min(14.0, trail.width() / (runs - 1));
  QPolygonF path;
  for (int i = 0; i < runs; ++i) {
    const double t = *high - *low > 1e-9 ? (shown[i] - *low) / (*high - *low) : 0.5;
    path << QPointF(trail.right() - step * (runs - 1 - i), trail.bottom() - 2 - t * (trail.height() - 4));
  }
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(ink.faint, 1.3));
  painter.drawPolyline(path);
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawEllipse(path.last(), 2.6, 2.6);
}

void LsaDashboard::mouseMoveEvent(QMouseEvent* event) {
  int card = -1, bar = -1;
  for (int i = 0; i < 3 && card < 0; ++i) {
    const QRectF rect = CardRect(i + 1);
    if (!rect.contains(event->position())) continue;
    card = i;
    const int count = static_cast<int>(m_Data.spreads[i].bars.size());
    for (int b = 0; b < count; ++b) {
      const QRectF slot = BarSlot(rect, b, count);
      if (event->position().x() >= slot.left() && event->position().x() < slot.right()) bar = b;
    }
  }
  if (CardRect(4).contains(event->position())) card = 4;
  if (card == m_HoverCard && bar == m_HoverBar) return;
  m_HoverCard = card;
  m_HoverBar = bar;
  if (card >= 0 && card < 3) {
    const LsaSpreadCard& spread = m_Data.spreads[card];
    QString tip = "Each bar shows the larger spread of the leg or backsight at one setup. "
                  "Spread is the difference between the highest and lowest readings in use, with both faces on the same basis. "
                  "The dashed line is the review limit. Click a bar to open the setup.";
    if (bar >= 0) {
      const LsaBar& reading = spread.bars[bar];
      tip.prepend(QString("%1 · %2: %3%4\n").arg(reading.label, spread.title,
                  QString::number(reading.value, 'f', spread.decimals), spread.unit));
    }
    setToolTip(tip);
  } else if (card == 4) {
    setToolTip("Adjustment fit compares the residuals with the instrument errors in Settings. "
               "The expected range is available when the adjustment has enough independent observations.");
  } else {
    setToolTip({});
  }
  const bool usable = card == 4 && m_Data.fit != LsaDashboardData::Fit::CannotAdjust && m_Data.fit != LsaDashboardData::Fit::Running;
  setCursor(bar >= 0 || usable ? Qt::PointingHandCursor : Qt::ArrowCursor);
  update();
}

void LsaDashboard::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  using Fit = LsaDashboardData::Fit;
  if (m_HoverCard >= 0 && m_HoverCard < 3 && m_HoverBar >= 0 && m_HoverBar < m_Data.spreads[m_HoverCard].bars.size()) {
    if (legClicked) legClicked(m_Data.spreads[m_HoverCard].bars[m_HoverBar].leg);
  } else if (m_HoverCard == 4 && (m_Data.fit == Fit::Ready || m_Data.fit == Fit::Failed)) {
    if (runClicked) runClicked();
  } else if (m_HoverCard == 4 && m_Data.fit != Fit::CannotAdjust && m_Data.fit != Fit::Running) {
    if (fitClicked) fitClicked();
  }
}

void LsaDashboard::leaveEvent(QEvent*) {
  m_HoverCard = m_HoverBar = -1;
  update();
}

// ---------------------------------------------------------------- chips

LsaChipBar::LsaChipBar(const QStringList& labels, QWidget* parent)
    : QWidget(parent), m_Labels(labels), m_Group(new QButtonGroup(this)) {
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(4);
  for (int i = 0; i < labels.size(); ++i) {
    auto* chip = new QPushButton(labels[i], this);
    chip->setCheckable(true);
    chip->setProperty("chip", true);
    chip->setCursor(Qt::PointingHandCursor);
    m_Group->addButton(chip, i);
    row->addWidget(chip);
  }
  if (auto* first = m_Group->button(0)) first->setChecked(true);
  connect(m_Group, &QButtonGroup::idClicked, this, [this](int id) { if (changed) changed(id); });
}

int LsaChipBar::currentIndex() const { return std::max(0, m_Group->checkedId()); }

void LsaChipBar::setCurrentIndex(int index) {
  if (auto* chip = m_Group->button(index)) { chip->setChecked(true); chip->show(); }
}

void LsaChipBar::SetCounts(const QVector<int>& counts) {
  for (int i = 0; i < counts.size() && i < m_Labels.size(); ++i) {
    auto* chip = Chip(i);
    chip->setText(QString("%1  %2").arg(m_Labels[i]).arg(counts[i]));
    chip->setVisible(i == 0 || counts[i] > 0 || chip->isChecked());
  }
}

QPushButton* LsaChipBar::Chip(int index) const { return static_cast<QPushButton*>(m_Group->button(index)); }

// ---------------------------------------------------------------- toast

LsaToast::LsaToast(QWidget* parent)
    : QWidget(parent), m_Text(new QLabel(this)), m_Undo(new QPushButton("Undo", this)), m_Leave(new QTimer(this)),
      m_Slide(new QVariantAnimation(this)) {
  setObjectName("adjustmentToast");
  setAttribute(Qt::WA_StyledBackground, true);
  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(12, 0, 4, 0);
  row->setSpacing(10);
  row->addWidget(m_Text);
  row->addWidget(m_Undo);
  m_Undo->setObjectName("adjustmentToastUndo");
  m_Undo->setCursor(Qt::PointingHandCursor);
  setFixedHeight(kToastHeight);
  Restyle();
  hide();
  parent->installEventFilter(this);
  m_Leave->setSingleShot(true);
  m_Slide->setDuration(220);
  m_Slide->setEasingCurve(QEasingCurve::OutCubic);
  connect(m_Slide, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) { m_Rise = value.toDouble(); Place(); });
  connect(m_Slide, &QVariantAnimation::finished, this, [this] { if (m_Rise <= 0.0) hide(); });
  connect(m_Leave, &QTimer::timeout, this, [this] {
    if (underMouse()) { m_Leave->start(1500); return; }
    m_Slide->stop();
    m_Slide->setStartValue(m_Rise);
    m_Slide->setEndValue(0.0);
    m_Slide->start();
  });
  connect(m_Undo, &QPushButton::clicked, this, [this] { hide(); if (undo) undo(); });
}

void LsaToast::Restyle() {
  setStyleSheet(QtApplyTheme(R"(
    QWidget#adjustmentToast { background:@n5/1@; border:1px solid @n7/5@; border-radius:6px; }
    QWidget#adjustmentToast QLabel { color:@n19@; background:transparent; font-size:12px; }
    QPushButton#adjustmentToastUndo { color:@link@; background:transparent; border:0; border-radius:4px; font-size:12px; font-weight:700; padding:1px 10px; }
    QPushButton#adjustmentToastUndo:hover { background:@selection@; }
  )", LsaInk::Current().dark));
}

void LsaToast::Show(const QString& text, bool canUndo) {
  m_Text->setText(text);
  m_Undo->setVisible(canUndo);
  const double from = isVisible() ? m_Rise : 0.0;
  m_Slide->stop();
  show();
  adjustSize();
  Place();
  raise();
  m_Slide->setStartValue(from);
  m_Slide->setEndValue(1.0);
  m_Slide->start();
  m_Leave->start(6000);
}

void LsaToast::SetText(const QString& text) {
  if (!isVisible()) return;
  m_Text->setText(text);
  adjustSize();
  Place();
  m_Leave->start(6000);
}

bool LsaToast::eventFilter(QObject* watched, QEvent* event) {
  if ((event->type() == QEvent::Resize || event->type() == QEvent::Show) && !isHidden()) Place();
  return QWidget::eventFilter(watched, event);
}

void LsaToast::Place() {
  // Over the empty right end of the status bar, so it never covers the tables or the plan.
  const QWidget* host = parentWidget();
  move(std::max(0, host->width() - width() - 24), host->height() - static_cast<int>(m_Rise * (height() + 1)));
}

// ---------------------------------------------------------------- shot table

namespace {
void PaintHeading(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) {
  const LsaInk ink = LsaInk::Current();
  const QRect row = option.rect;
  const int width = option.widget ? std::min(row.right(), static_cast<const QAbstractItemView*>(option.widget)->viewport()->width()) : row.right();
  painter->fillRect(row, LsaFaded(ink.track, 110));
  painter->setRenderHint(QPainter::Antialiasing);
  const LsaLevel level = static_cast<LsaLevel>(index.data(LsaLevelRole).toInt());
  painter->fillRect(QRect(0, row.top(), 3, row.height()), ink.Level(level));
  const double middle = row.center().y() + 0.5;
  painter->setPen(QPen(ink.soft, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter->setBrush(Qt::NoBrush);
  if (index.data(LsaCollapsedRole).toBool())
    painter->drawPolyline(QPolygonF{QPointF(14, middle - 4), QPointF(18, middle), QPointF(14, middle + 4)});
  else
    painter->drawPolyline(QPolygonF{QPointF(12, middle - 2), QPointF(16, middle + 2), QPointF(20, middle - 2)});
  double x = 30;
  const auto write = [&](const QString& text, const QFont& font, const QColor& color, double gap) {
    painter->setFont(font);
    painter->setPen(color);
    const double advance = QFontMetricsF(font).horizontalAdvance(text);
    painter->drawText(QRectF(x, row.top(), advance + 2, row.height()), Qt::AlignLeft | Qt::AlignVCenter, text);
    x += advance + gap;
  };
  write(index.data(LsaGroupRole).toString(), Sized(option.font, 10, QFont::DemiBold), ink.text, 12);
  const QRect button = LsaShotDelegate::SelectButton(row, width);
  if (button.left() < x) return;
  const QFont small = Sized(option.font, 8.5);
  write(Elided(small, index.data(LsaNoteRole).toString(), button.left() - x - 10), small, ink.soft, 0);
  painter->setFont(Sized(option.font, 8));
  painter->setPen(QPen(ink.edge, 1));
  painter->setBrush(ink.cardBottom);
  painter->drawRoundedRect(QRectF(button).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
  painter->setPen(ink.soft);
  painter->drawText(button, Qt::AlignCenter, index.data(LsaShotCountRole).toInt() == 1 ? QString("Select shot")
                                                                : QString("Select %1 shots").arg(index.data(LsaShotCountRole).toInt()));
}
}  // namespace

QRect LsaShotDelegate::SelectButton(const QRect& row, int viewportWidth) {
  return {viewportWidth - 108, row.top() + 5, 98, row.height() - 10};
}

void LsaShotDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
  if (!index.data(LsaGroupRole).isValid() && index.column() < 2) {  // the checkboxes
    QStyledItemDelegate::paint(painter, option, index);
    return;
  }
  painter->save();
  if (index.data(LsaGroupRole).isValid()) {
    PaintHeading(painter, option, index);
    painter->restore();
    return;
  }
  const LsaInk ink = LsaInk::Current();
  QStyleOptionViewItem opt = option;
  initStyleOption(&opt, index);
  (opt.widget ? opt.widget->style() : QApplication::style())->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, opt.widget);
  painter->setRenderHint(QPainter::Antialiasing);
  const LsaLevel level = static_cast<LsaLevel>(index.data(LsaLevelRole).toInt());
  const QVariant offset = index.data(LsaOffsetRole);
  const QVariant residual = index.data(LsaResidualRole);
  const QVariant own = index.data(Qt::ForegroundRole);
  QColor color = own.isValid() ? own.value<QBrush>().color() : ink.text;
  if (index.data(LsaDittoRole).toBool()) color = ink.faint;
  if (index.data(LsaChangedRole).toBool()) { color = ink.watch; opt.font.setBold(true); }
  QRectF cell = QRectF(opt.rect).adjusted(7, 0, -7, 0);
  if (residual.isValid()) {
    // Zero in the middle, 3 sigma at either end.
    const QRectF bar(cell.left() + 4, cell.center().y() - 3, std::min(130.0, cell.width() - 96), 6);
    if (bar.width() > 24) {
      const double middle = bar.center().x(), reach = std::clamp(residual.toDouble() / 3.0, -1.0, 1.0) * bar.width() / 2;
      painter->setPen(Qt::NoPen);
      painter->setBrush(ink.track);
      painter->drawRoundedRect(bar, 3, 3);
      painter->setBrush(ink.Level(level));
      painter->drawRoundedRect(QRectF(std::min(middle, middle + reach), bar.top(), std::abs(reach), bar.height()), 2, 2);
      painter->setPen(QPen(ink.soft, 1));
      painter->drawLine(QPointF(middle, bar.top() - 2), QPointF(middle, bar.bottom() + 2));
      cell.setLeft(bar.right() + 8);
    }
    color = level == LsaLevel::Fine ? ink.soft : ink.Level(level);
    opt.displayAlignment = Qt::AlignLeft | Qt::AlignVCenter;
  }
  if (offset.isValid()) cell.adjust(0, 0, 0, -5);
  painter->setFont(opt.font);
  painter->setPen(color);
  painter->drawText(cell, static_cast<int>(opt.displayAlignment), Elided(opt.font, opt.text, cell.width() + 1));
  if (offset.isValid()) {
    const double half = std::min(34.0, cell.width() / 2);
    const QPointF middle(cell.right() - half, opt.rect.bottom() - 4.5);
    const double x = middle.x() + std::clamp(offset.toDouble(), -1.0, 1.0) * (half - 3);
    painter->setPen(QPen(ink.track, 1.4, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(middle - QPointF(half - 1, 0), middle + QPointF(half - 1, 0));
    const QColor dot = ink.Level(level);
    painter->setPen(QPen(LsaFaded(dot, level == LsaLevel::Fine ? 150 : 255), 2.0, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(middle, QPointF(x, middle.y()));
    painter->setPen(Qt::NoPen);
    painter->setBrush(dot);
    const double radius = level == LsaLevel::Over ? 3.2 : 2.3;
    painter->drawEllipse(QPointF(x, middle.y()), radius, radius);
  }
  painter->restore();
}

// ---------------------------------------------------------------- setups and review

QSize LsaSetupDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
  return {QStyledItemDelegate::sizeHint(option, index).width(), index.data(LsaRailRole).toInt() > 0 ? 38 : 28};
}

void LsaSetupDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
  const LsaInk ink = LsaInk::Current();
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  const QRectF row = QRectF(option.rect).adjusted(1, 1, -1, -1);
  const bool chosen = option.state & QStyle::State_Selected;
  if (chosen || (option.state & QStyle::State_MouseOver)) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(chosen ? QColor(QtAccentFor(ink.dark).selection) : LsaFaded(ink.track, 110));
    painter->drawRoundedRect(row, 5, 5);
  }
  const int rail = index.data(LsaRailRole).toInt();
  const LsaLevel level = static_cast<LsaLevel>(index.data(LsaLevelRole).toInt());
  if (rail > 0) {
    const QPointF stop(row.left() + 14, row.center().y());
    painter->setPen(QPen(LsaFaded(ink.fine, 130), 2));
    if (rail == 2 || rail == 3) painter->drawLine(QPointF(stop.x(), option.rect.top()), stop);
    if (rail == 1 || rail == 2) painter->drawLine(stop, QPointF(stop.x(), option.rect.bottom() + 1));
    painter->setPen(QPen(ink.Level(level), 2));
    painter->setBrush(chosen ? ink.Level(level) : ink.base);
    painter->drawEllipse(stop, 5, 5);
  }
  const double left = row.left() + (rail > 0 ? 28 : 10);
  const QString note = index.data(LsaNoteRole).toString();
  const QColor onRow = chosen ? QColor(QtAccentFor(ink.dark).onTint) : ink.faint;
  painter->setFont(Sized(option.font, 9, QFont::DemiBold));
  painter->setPen(chosen ? onRow : ink.text);
  if (rail > 0) {
    constexpr double meter = 46;
    const double room = row.right() - left - meter - 8;
    painter->drawText(QRectF(left, row.top() + 2, room, 17), Qt::AlignLeft | Qt::AlignVCenter, index.data().toString());
    painter->setFont(Sized(option.font, 8));
    painter->setPen(onRow);
    painter->drawText(QRectF(left, row.top() + 17, room, 15), Qt::AlignLeft | Qt::AlignVCenter, note);
    // The worst reading of the round against its limit.
    const QRectF bar(row.right() - meter - 4, row.center().y() - 2, meter, 4);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink.track);
    painter->drawRoundedRect(bar, 2, 2);
    painter->setBrush(ink.Level(level));
    const double ratio = std::clamp(index.data(LsaRatioRole).toDouble(), 0.0, 1.0);
    if (ratio > 0.0) painter->drawRoundedRect(QRectF(bar.left(), bar.top(), std::max(4.0, bar.width() * ratio), bar.height()), 2, 2);
  } else {
    painter->drawText(QRectF(left, row.top(), row.width() - 20, row.height()), Qt::AlignLeft | Qt::AlignVCenter, index.data().toString());
    painter->setFont(Sized(option.font, 8.5));
    painter->setPen(onRow);
    painter->drawText(row.adjusted(0, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter, note);
  }
  painter->restore();
}

QSize LsaFindingDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const {
  return {120, index.data(LsaNoteRole).toString().contains("  ·  ") ? 58 : 42};
}

void LsaFindingDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
  const LsaInk ink = LsaInk::Current();
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  const QRectF row = QRectF(option.rect).adjusted(1, 1, -1, -2);
  const LsaLevel level = static_cast<LsaLevel>(index.data(LsaLevelRole).toInt());
  const QColor color = level == LsaLevel::Fine ? ink.good : ink.Level(level);
  const bool hot = option.state & (QStyle::State_MouseOver | QStyle::State_Selected);
  painter->setPen(Qt::NoPen);
  painter->setBrush(LsaFaded(color, hot ? 48 : 24));
  painter->drawRoundedRect(row, 5, 5);
  painter->setBrush(color);
  painter->drawRoundedRect(QRectF(row.left(), row.top() + 6, 3, row.height() - 12), 1.5, 1.5);
  const double left = row.left() + 11, room = row.width() - 17;
  const QFont title = Sized(option.font, 9, QFont::DemiBold), note = Sized(option.font, 8.5);
  painter->setFont(title);
  painter->setPen(ink.text);
  painter->drawText(QRectF(left, row.top() + 3, room, 17), Qt::AlignLeft | Qt::AlignVCenter, Elided(title, index.data().toString(), room));
  painter->setFont(note);
  painter->setPen(ink.soft);
  const QString detail = index.data(LsaNoteRole).toString();
  const qsizetype separator = detail.indexOf("  ·  ");
  const QString route = separator < 0 ? detail : detail.left(separator);
  painter->drawText(QRectF(left, row.top() + 19, room, 16), Qt::AlignLeft | Qt::AlignVCenter, Elided(note, route, room));
  if (separator >= 0)
    painter->drawText(QRectF(left, row.top() + 35, room, 16), Qt::AlignLeft | Qt::AlignVCenter,
                      Elided(note, detail.mid(separator + 5), room));
  painter->restore();
}
