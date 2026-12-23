#pragma once
#include <string>
#include <QByteArray>
#include <QCache>
#include <QImage>
#include <QRectF>
#include <QTextDocument>

class QPainter;
struct CadAnnotation;

// Keeps annotation text available across viewport redraws.
class QtAnnotationTextCache {
 public:
  QTextDocument& layout(float pixels, const std::string& text, const std::string& family, const QColor& color);
  bool drawModelText(QPainter& painter, const CadAnnotation& annotation, const std::string& text,
                     const QColor& color, float fontPixels, double worldPerPixel);

 private:
  struct ModelTextImage {
    QImage image;
    QRectF bounds;
  };
  QCache<QByteArray, QTextDocument> m_Layouts{4096};
  QCache<QByteArray, ModelTextImage> m_ModelText{32 * 1024 * 1024};
};

struct AppCommandState;
struct CadTable;
struct EntityAttributes;
/// Draw a table in paper inches using the same cells, styling and text layout as model space.
void DrawQtPaperTable(QPainter& painter, const AppCommandState& state, const CadTable& table,
                      const EntityAttributes* attrs, const QPointF& paperOrigin, double pixelsPerInch, bool selected);
struct Viewport;
struct Camera;
struct SurveyPointMovePreview {
  int pointId;
  bool labelOnly;
  double dx, dy;
};
/// Laid-out height (pixels) of MTEXT \p wire at \p pixels text height wrapped at \p wrapWidthPx, using the
/// renderer's own layout (SHX strokes or a Qt text document). Installed as AppCommandState::measureMtextHeight.
float MeasureQtMtextHeight(float pixels, const std::string& wire, const std::string& family, float wrapWidthPx);
// TEXT as the model view draws it (issue #1624): the stroke layout for an SHX font, else MeasureQtText.
void MeasureQtDrawnText(float pixels, const std::string& wire, const std::string& family, float* width, float* height);
/// Draw paper text at the painter's origin in the annotation's own axes.
void DrawQtPaperAnnotationText(QPainter& painter, const CadAnnotation& annotation, double pixelsPerInch);
void DrawQtModelAnnotations(QPainter& painter, const AppCommandState& state, double width, double height,
                            QtAnnotationTextCache& surveyLabels, const SurveyPointMovePreview* preview = nullptr);
/// The model's text, dimensions, multileaders and tables as \p viewport shows them on its sheet, into a
/// \p width x \p height area, through \p camera. Near-white ink is drawn dark, as the sheet's linework is.
void DrawQtViewportAnnotations(QPainter& painter, const AppCommandState& state, const Viewport& viewport,
                               const Camera& camera, double width, double height,
                               QtAnnotationTextCache& surveyLabels, const SurveyPointMovePreview* preview = nullptr);
/// Ghost annotation previews for MOVE/COPY/SCALE/ROTATE/MIRROR transform steps.
void DrawQtTransformAnnotationPreviews(QPainter& painter, const AppCommandState& state, double cursorLocalX,
                                       double cursorLocalY, double width, double height);
/// Paint the model's survey markers and optional IDs in the current camera and plot scale.
void DrawQtSurveyPoints(QPainter& painter, const AppCommandState& state, double width, double height,
                        const SurveyPointMovePreview* preview = nullptr);
