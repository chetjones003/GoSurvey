// The model's annotations and survey points as a picture laid over the scene. Painting a drawing's worth of text
// takes far longer than drawing its linework, and every mouse move repaints the view; the picture is painted again
// only when something in it changed, and slides with the drawing while it is panned. Split from
// EditorViewport.cpp, which owns the paint that calls in here.
#include <GL/glew.h>
#include "EditorViewport.hpp"
#include <QApplication>
#include <QOpenGLFramebufferObject>
#include <QOpenGLPaintDevice>
#include <QOpenGLTextureBlitter>
#include <QPainter>
#include <algorithm>
#include <cmath>

EditorViewport::AnnotationLayerKey EditorViewport::CurrentAnnotationLayerKey(const Camera& camera) const {
  AnnotationLayerKey key;
  const bool perspective = camera.projection == Camera::Projection::Perspective;
  key.view = {static_cast<double>(camera.orthoHalfH) / std::max(1, height()), camera.azimuthDeg, camera.elevationDeg,
              camera.rollDeg, perspective ? 1.0 : 0.0, camera.fovDeg, devicePixelRatioF(),
              perspective ? static_cast<double>(height()) : 0.0};
  key.revisions = {m_State.activeDrawingIdx,
                   m_State.activeDrawingIdx >= 0 && static_cast<std::size_t>(m_State.activeDrawingIdx) < m_State.drawingTabs.size()
                       ? static_cast<std::int64_t>(m_State.drawingTabs[static_cast<std::size_t>(m_State.activeDrawingIdx)].uid) : -1,
                   m_State.cadGpuRevision, m_State.cadGpuCacheRevision, m_RenderRevision,
                   m_State.currentAnnotationScaleIndex, qApp->property("cadLightTheme").toBool(),
                   m_State.fieldReplay.active ? 1 : 0,
                   static_cast<std::int64_t>(m_State.fieldReplay.revision)};
  const auto light = [&key](const SelectedEntity& e) {
    key.lit.push_back(static_cast<int>(e.type));
    key.lit.push_back(e.index);
  };
  for (const SelectedEntity& e : m_State.selection) light(e);
  key.lit.push_back(-1);  // keeps the lists apart
  if (m_State.viewportHoverEntityValid) light(m_State.viewportHoverEntity);
  key.lit.push_back(-1);
  if (m_State.selBoxWaitingSecond)
    for (const SelectedEntity& e : m_State.selBoxPreview) light(e);
  key.lit.push_back(-1);
  key.lit.push_back(m_State.viewportHoverSurveyPointIndex);
  key.lit.insert(key.lit.end(), m_State.selectedSurveyPointIndices.begin(), m_State.selectedSurveyPointIndices.end());
  key.hidden = m_State.hiddenEntityIds;
  return key;
}

// Paints the picture, \p margin logical pixels wider than the view on each side. False when the graphics driver
// cannot give a framebuffer for it.
bool EditorViewport::PaintAnnotationLayer(QSize margin) {
  const qreal dpr = devicePixelRatioF();
  const QSize view(qRound(width() * dpr), qRound(height() * dpr));
  const QSize spare(qRound(margin.width() * dpr), qRound(margin.height() * dpr));
  const QSize size = view + 2 * spare;
  if (!m_AnnotationLayer || m_AnnotationLayer->size() != size) {
    QOpenGLFramebufferObjectFormat samples;
    samples.setSamples(4);
    samples.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);  // QPainter fills shapes with the stencil
    samples.setInternalTextureFormat(GL_RGBA8);
    m_AnnotationLayerSamples = std::make_unique<QOpenGLFramebufferObject>(size, samples);
    QOpenGLFramebufferObjectFormat picture;
    picture.setInternalTextureFormat(GL_RGBA8);
    m_AnnotationLayer = std::make_unique<QOpenGLFramebufferObject>(size, picture);
  }
  if (!m_AnnotationLayer->isValid() || !m_AnnotationLayerSamples->isValid()) {
    m_AnnotationLayer.reset();
    m_AnnotationLayerSamples.reset();
    return false;
  }
  m_AnnotationLayerSamples->bind();
  glViewport(0, 0, size.width(), size.height());
  glClearColor(0.f, 0.f, 0.f, 0.f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  {
    QOpenGLPaintDevice device(size);
    device.setDevicePixelRatio(dpr);
    QPainter painter(&device);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // A view transform, which the painter's own glyph transforms leave alone.
    painter.setWindow(0, 0, width(), height());
    painter.setViewport(margin.width(), margin.height(), width(), height());
    DrawQtModelAnnotations(painter, m_State, width(), height(), m_AnnotationText, nullptr);
    DrawQtSurveyPoints(painter, m_State, width(), height(), nullptr);
  }
  m_AnnotationLayerSamples->release();
  QOpenGLFramebufferObject::blitFramebuffer(m_AnnotationLayer.get(), m_AnnotationLayerSamples.get());
  return true;
}

void EditorViewport::DrawAnnotationLayer(const SurveyPointMovePreview* preview, int framebufferWidth,
                                         int framebufferHeight) {
  // Changing with every mouse move, or drawn in part by something else: nothing to keep.
  const bool changing = preview != nullptr || m_State.entityGripMoveActive || m_State.dimGripMoveActive ||
      m_State.mtextGripMoveActive || m_State.gizmoDragActive || m_State.mtextRichEditorOpen;
  const Camera camera = CadViewCamera(m_State);
  const ray3d::Vec3 target{camera.targetX, camera.targetY, camera.targetZ};
  const QSize view(framebufferWidth, framebufferHeight);
  const auto paintDirectly = [&] {
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    glViewport(0, 0, framebufferWidth, framebufferHeight);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    DrawQtModelAnnotations(painter, m_State, width(), height(), m_AnnotationText, preview);
    DrawQtSurveyPoints(painter, m_State, width(), height(), preview);
  };
  if (changing) {
    m_AnnotationLayerKey = {};
    paintDirectly();
    return;
  }
  // Where the picture's centre is on the screen now, in whole device pixels from the view's centre, y up.
  const auto slide = [&] {
    const ray3d::Vec3 moved = ray3d::Sub(m_AnnotationLayerTarget, target);
    const double perPixel = 2.0 * static_cast<double>(camera.orthoHalfH) / framebufferHeight;
    return QPointF(ray3d::Dot(moved, camera.RightWorld()) / perPixel, ray3d::Dot(moved, camera.UpWorld()) / perPixel);
  };
  const auto covers = [&] {
    if (!m_AnnotationLayer) return false;
    const QPointF at = slide();
    if (camera.projection == Camera::Projection::Perspective && !at.isNull()) return false;
    const QSizeF spare = (m_AnnotationLayer->size() - view) / 2.0;
    return std::abs(at.x()) <= spare.width() && std::abs(at.y()) <= spare.height();
  };
  AnnotationLayerKey key = CurrentAnnotationLayerKey(camera);
  if (!m_PointerFrame || !(key == m_AnnotationLayerKey) || !covers()) {
    // Room to pan before it has to be painted again. In fours, a whole number of device pixels at any usual scaling.
    const QSize margin(std::min(256, width() / 16 * 4), std::min(256, height() / 16 * 4));
    if (!PaintAnnotationLayer(margin)) {
      m_AnnotationLayerKey = {};
      paintDirectly();
      return;
    }
    m_AnnotationLayerKey = std::move(key);
    m_AnnotationLayerTarget = target;
  }
  const QPointF at = slide();
  const QSize size = m_AnnotationLayer->size();
  const QRect placed(QPoint(qRound((framebufferWidth - size.width()) / 2.0 + at.x()),
                            qRound((framebufferHeight - size.height()) / 2.0 - at.y())), size);
  glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
  glViewport(0, 0, framebufferWidth, framebufferHeight);
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // the picture's colours are already multiplied by its alpha
  m_TextureBlitter->bind();
  m_TextureBlitter->blit(m_AnnotationLayer->texture(),
      QOpenGLTextureBlitter::targetTransform(placed, QRect(QPoint(0, 0), view)), QOpenGLTextureBlitter::OriginBottomLeft);
  m_TextureBlitter->release();
  glDisable(GL_BLEND);
}
