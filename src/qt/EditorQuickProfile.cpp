// The Quick Profile window: the ground along the line QUICKPROFILE sampled (REQ-145). The samples are session state;
// nothing here is saved with the drawing.
#include "EditorGradingOptimizerViews.hpp"
#include "EditorSurfaceUi.hpp"
#include "EditorWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {

class QuickProfileView final : public QWidget {
public:
  QuickProfileView(const AppCommandState& state, QWidget* parent) : QWidget(parent), m_State(state) {
    setObjectName("quickProfileView");
    setMinimumSize(520, 220);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
  }

protected:
  void mouseMoveEvent(QMouseEvent* event) override {
    m_CursorX = event->position().x();
    update();
  }
  void leaveEvent(QEvent*) override {
    m_CursorX.reset();
    update();
  }

  void paintEvent(QPaintEvent*) override {
    const gradingopt::Palette p = gradingopt::ThemePalette();
    QPainter g(this);
    g.fillRect(rect(), p.canvas);
    g.setRenderHint(QPainter::Antialiasing);
    const auto& profile = m_State.quickProfile;
    if (!profile.hasResult || !(profile.length > 0.0)) return;

    const double pad = std::max(0.5, 0.15 * (profile.maxZ - profile.minZ));
    const double zMin = profile.minZ - pad, zMax = profile.maxZ + pad;
    const QRectF plot = QRectF(rect()).adjusted(62, 28, -18, -28);
    const auto X = [&](double station) { return plot.left() + station / profile.length * plot.width(); };
    const auto Y = [&](double z) { return plot.bottom() - (z - zMin) / (zMax - zMin) * plot.height(); };

    const double zStep = gradingopt::NiceStep(zMax - zMin, 5);
    for (double z = std::ceil(zMin / zStep) * zStep; z <= zMax; z += zStep) {
      g.setPen(QPen(p.grid, 1));
      g.drawLine(QPointF(plot.left(), Y(z)), QPointF(plot.right(), Y(z)));
      g.setPen(p.muted);
      g.drawText(QRectF(2, Y(z) - 8, 54, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(z, 'f', gradingopt::StepDecimals(zStep)));
    }
    const double xStep = gradingopt::NiceStep(profile.length, 8);
    for (double x = 0.0; x <= profile.length; x += xStep) {
      g.setPen(QPen(p.grid, 1));
      g.drawLine(QPointF(X(x), plot.top()), QPointF(X(x), plot.bottom()));
      g.setPen(p.muted);
      g.drawText(QRectF(X(x) - 40, plot.bottom() + 5, 80, 16), Qt::AlignCenter, QString::number(x, 'f', gradingopt::StepDecimals(xStep)));
    }

    // One run of ground at a time: a gap in the surface is a gap in the line.
    const auto& samples = profile.samples;
    for (size_t i = 0; i < samples.size();) {
      if (!samples[i].onSurface) {
        ++i;
        continue;
      }
      QPainterPath line(QPointF(X(samples[i].station), Y(samples[i].z)));
      QPainterPath earth(QPointF(X(samples[i].station), plot.bottom()));
      size_t last = i;
      for (; i < samples.size() && samples[i].onSurface; ++i) {
        const QPointF at(X(samples[i].station), Y(samples[i].z));
        line.lineTo(at);
        earth.lineTo(at);
        last = i;
      }
      earth.lineTo(X(samples[last].station), plot.bottom());
      earth.closeSubpath();
      g.fillPath(earth, gradingopt::Mix(p.canvas, p.ground, 0.35));
      g.setPen(QPen(p.accent, 2));
      g.drawPath(line);
    }

    const double exaggeration = (plot.height() / (zMax - zMin)) / (plot.width() / profile.length);
    g.setPen(p.muted);
    g.drawText(QRectF(plot.left(), 6, plot.width(), 18), Qt::AlignRight | Qt::AlignVCenter,
               QString("Heights drawn %1 times larger").arg(exaggeration, 0, 'f', exaggeration < 10 ? 1 : 0));
    DrawReadout(g, p, plot, X, Y);
  }

private:
  /// Station, elevation and grade under the cursor, read between the two samples either side of it.
  template <class FX, class FY>
  void DrawReadout(QPainter& g, const gradingopt::Palette& p, const QRectF& plot, FX X, FY Y) const {
    if (!m_CursorX || *m_CursorX < plot.left() || *m_CursorX > plot.right()) return;
    const auto& samples = m_State.quickProfile.samples;
    const double station = (*m_CursorX - plot.left()) / plot.width() * m_State.quickProfile.length;
    for (size_t i = 0; i + 1 < samples.size(); ++i) {
      const SurfaceProfileSample &a = samples[i], &b = samples[i + 1];
      const double run = b.station - a.station;
      if (station < a.station || station > b.station || !(run > 0.0) || !a.onSurface || !b.onSurface) continue;
      const double z = a.z + (b.z - a.z) * (station - a.station) / run;
      g.setPen(QPen(p.muted, 1, Qt::DashLine));
      g.drawLine(QPointF(X(station), plot.top()), QPointF(X(station), plot.bottom()));
      g.setPen(Qt::NoPen);
      g.setBrush(p.accent);
      g.drawEllipse(QPointF(X(station), Y(z)), 4, 4);
      g.setPen(p.text);
      g.drawText(QRectF(plot.left(), 6, plot.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                 QString("Distance %1   Elevation %2   Grade %3%")
                     .arg(QString::fromStdString(FormatLinear(station, 2)), QString::fromStdString(FormatLinear(z, 2)),
                          gradingopt::Signed((b.z - a.z) / run * 100.0, 2)));
      return;
    }
  }

  const AppCommandState& m_State;
  std::optional<double> m_CursorX;
};

}  // namespace

void EditorWindow::ShowQuickProfile() {
  const auto& profile = m_State.quickProfile;
  auto* dialog = findChild<QDialog*>("quickProfileWindow");
  if (!dialog) {
    dialog = new QDialog(this);
    dialog->setObjectName("quickProfileWindow");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(860, 340);
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QuickProfileView(m_State, dialog), 1);
    auto* summary = new QLabel(dialog);
    summary->setObjectName("quickProfileSummary");
    layout->addWidget(summary);
  }
  dialog->setWindowTitle("Quick Profile - " + surfaceui::Q(profile.surfaceName));
  const auto number = [&](double v) { return QString::fromStdString(FormatLinear(v, 2)); };
  dialog->findChild<QLabel*>("quickProfileSummary")
      ->setText(QString("Length %1    Low %2    High %3").arg(number(profile.length), number(profile.minZ), number(profile.maxZ)));
  dialog->findChild<QWidget*>("quickProfileView")->update();
  dialog->show();
  dialog->raise();
}
