#pragma once

#include <QOpenGLWidget>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QPoint>
#include <QPointF>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include "CadCommands.hpp"

/// Load acadiso.pat into \p state once, for the hatch pattern renderer and the ribbon pattern gallery.
void EnsureQtHatchPatternLibrary(AppCommandState& state);
#include "CadOnlineMap.hpp"
#include "CadSnap.hpp"
#include "ViewCube.hpp"
#include "EditorPipePalette.hpp"
#include "QtAnnotations.hpp"

class ViewportRenderer;
class QPainter;
class QPainterPath;
class QLabel;
class QOpenGLBuffer;
class QOpenGLShaderProgram;
class QOpenGLTextureBlitter;
class QOpenGLVertexArrayObject;

class EditorViewport final : public QOpenGLWidget {
public:
  EditorViewport(AppCommandState& state, std::vector<std::string>& log, QWidget* parent);
  ~EditorViewport() override;
  std::function<void()> changed;
  std::function<void()> refreshRequested;  // Refresh without clearing dynamic input.
  std::function<void()> thumbnailReady;
  /// The Pipe Fittings palette's part pictures changed (REQ-350 (e)); called from inside a paint.
  std::function<void()> partThumbnailsChanged;
  /// Part pictures rendered for the Pipe Fittings palette, by block name.
  const PartThumbnailImages& PartThumbnails() const { return m_PartThumbs; }
  std::function<void(double, double, double)> cursorChanged;
  std::function<void(const QString&)> textEntered;
  /// The right-click verdict (REQ-084) is "open the shortcut menu"; the window builds the menu.
  std::function<void(const QPoint& globalPosition)> contextMenuRequested;
  std::function<void(const QPoint& globalPosition)> snapMenuRequested;
  std::function<bool()> submitLockedInput;
  /// Issue #1783: a one-shot point pick for a modeless window. The next left click in the view, snapped as a
  /// command's click would be, is handed over in drawing-local coordinates; Esc hands over nothing.
  std::function<void(std::optional<ray3d::Vec3>)> pointPick;
  /// The opposite corner a typed Length / Width gives RECT (storage space); drawn to in place of the cursor.
  std::optional<ray3d::Vec3> draftCorner;
  void SetOrientation(float azimuth, float elevation);
  /// Brings the top-left view controls up to date with the state. Called on every refresh and view change.
  void SyncViewControls();
  /// Refreshes the native cursor after command state changes outside a mouse event.
  void RefreshCommandCursor();
  /// Eases the view to an orientation over a fraction of a second (REQ-059); SetOrientation snaps.
  void AnimateToOrientation(float azimuth, float elevation);
  /// A press at 'point' on the ViewCube (face, arrow or home) sets the view it stands for.
  void ClickViewCube(QPointF point);
  void SetGrid(bool enabled) { m_Grid = enabled; update(); }
  QColor ModelBackgroundColor() const;
  int SurveyPointAt(QPointF position) const;
  void InvalidateGeometry();
  void CancelSelectionBox();
  void SyncSelectionBoxAnchor();
  bool CancelGripEdit();
  bool IsRendererReady() const { return m_Ready; }
  bool VerifyFullViewportCrosshair();
  void BeginWindowResizePreview();
  void EndWindowResizePreview();
  void UpdateWindowResizePreviewGeometry();
  QPoint CursorPosition() const { return m_Last.toPoint(); }
protected:
  void initializeGL() override;
  void paintGL() override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void keyReleaseEvent(QKeyEvent* event) override;
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
private:
  void PaintViewportFrame(int width, int height, bool thumbnail, const QElapsedTimer& frameTimer);
  void CaptureRecentDrawingThumbnail(QPainter& painter, int width, int height, const QColor& background);
  void DrawCursor(QPainter& painter);
  void DrawObjectTracking(QPainter& painter);
  void DrawConstraintGuide(QPainter& painter);
  [[nodiscard]] std::optional<ray3d::Vec3> DraftAnchor() const;
  void ApplyObjectTracking(bool snapping, double tolWorld);
  [[nodiscard]] bool CursorLeftTrackPoints() const;
  void ArmTrackingDwell();
  void ToggleTrackPoint();
  viewcube::Scene CubeScene() const;
  bool OverViewCube(QPointF point) const;
  /// Model space, or a layout viewport being edited in place.
  bool InModel() const { return m_State.activeSpaceIndex == kModelSpaceIndex || InFloatingModelSpace(m_State); }
  QRectF ViewportScreenRect(const Viewport& viewport) const;
  int ViewportAt(QPointF point) const;
  bool SheetTextAt(QPointF point) const;
  Viewport* NavigatedViewport();
  bool CameraPoint(const Camera& camera, QPointF point, ray3d::Vec3& world) const;
  bool SelectViewportFrameAt(QPointF point, bool toggle);
  void StartViewAnimationClock();
  void StepViewAnimation();
  void SyncCameraTransition();
  void StartPanZoomAnimation(double targetPanX, double targetPanY, double targetPanZ, double targetZoom, double durationSec);
  void CancelPanZoomAnimation(bool snapToTarget = false);
  void Cleanup();
  bool WorldPoint(QPointF point, ray3d::Vec3& world) const;
  bool DrawPaperViewportClipMask(const QPainterPath& path, int framebufferWidth, int framebufferHeight);
  void DrawRenderedFrame(const QRect& target, int framebufferWidth, int framebufferHeight);
  bool ViewPoint(QPointF point, ray3d::Vec3& world) const;
  void CommitPendingIdleSelectionClick(Qt::KeyboardModifiers modifiers);
  void ClearTransientInput();
  void RightPress(const QPoint& globalPosition);
  void PerformRightClick(RightClickAction action, const QPoint& globalPosition);
  void RightClickAsEnter();
  AppCommandState& m_State;
  std::vector<std::string>& m_Log;
  std::unique_ptr<ViewportRenderer> m_Renderer;
  QtAnnotationTextCache m_AnnotationText;
  std::unique_ptr<QOpenGLBuffer> m_ClipMaskBuffer;
  std::unique_ptr<QOpenGLShaderProgram> m_ClipMaskProgram;
  std::unique_ptr<QOpenGLTextureBlitter> m_TextureBlitter;
  std::unique_ptr<QOpenGLVertexArrayObject> m_ClipMaskVao;
  std::unique_ptr<OnlineMapController> m_OnlineMap;
  struct RasterDrapeCache {
    std::uint64_t imageId = 0;
    unsigned int texture = 0;
    std::vector<double> xyuv;
  };
  std::unordered_map<std::string, unsigned int> m_RasterTextures;
  std::vector<RasterDrapeCache> m_RasterDrapeCache;
  std::vector<MapTileDraw> m_RenderTiles;
  std::uint32_t m_RasterDrapeRevision = 0;
  std::uint32_t m_RasterDrapeRenderRevision = 0;
  PartThumbnailImages m_PartThumbs;
  QTimer m_MapTimer;
  QTimer m_ViewAnimTimer;
  QTimer m_GripMenuTimer;
  QTimer m_ObjectHoverTimer;
  QLabel* m_ObjectHoverCard = nullptr;
  void ClearObjectHoverCard();
  void ShowObjectHoverCard();
  void ShowGripMenu();
  SelectedEntity::Type m_GripMenuType = SelectedEntity::Type::LineSeg;
  ray3d::Vec3 m_GripMenuPoint{};
  QElapsedTimer m_ViewAnimClock;
  bool m_PanZoomAnimActive = false;
  double m_PanZoomElapsed = 0.0;
  double m_PanZoomDuration = 0.16;
  double m_PanZoomStartX = 0.0, m_PanZoomStartY = 0.0, m_PanZoomStartZ = 0.0;
  double m_PanZoomTargetX = 0.0, m_PanZoomTargetY = 0.0, m_PanZoomTargetZ = 0.0;
  double m_PanZoomStartZoom = 1.0, m_PanZoomTargetZoom = 1.0;
  bool m_LastCameraValid = false;
  int m_LastCameraDocIdx = -1;
  int m_LastCameraSpaceIdx = -2;
  double m_LastCameraPanX = 0.0, m_LastCameraPanY = 0.0, m_LastCameraPanZ = 0.0;
  double m_LastCameraZoom = 1.0;
  void BuildViewControls();
  QWidget* m_ViewControls = nullptr;
  bool m_CubePressed = false;  ///< The press in progress was consumed by the ViewCube.
  std::size_t m_LastMapLogSize = 0;
  int m_LastCaptureGathered = -1;
  int m_LastCaptureTotal = -1;
  QPointF m_Last;
  ray3d::Vec3 m_Cursor;
  void DragAnnotationGrip(bool leftHeld);
  void PaintSurveyPointGrips(QPainter& painter) const;
  /// Issue #1814: the padlock a selected object on a locked layer shows in place of its grips.
  static void PaintLockedObjectBadge(QPainter& painter, double x, double y);
  bool StartSurveyPointGrip(QPointF screen);
  void UpdateSurveyPointGrip(QPointF screen);
  void FinishSurveyPointGrip();
  CadSnap::Hit FindGripMoveSnap(QPointF screen, const ray3d::Vec3& raw, CadSnap::SnapExclude exclude);
  void UpdateTextMoveGrip(QPointF screen);
  struct SurveyPointGrip {
    int labelIndex;
    QPointF marker;
    QPointF label;
    bool canMovePoint;
  };
  std::optional<SurveyPointGrip> SurveyPointGripAt(int pointIndex) const;
  struct SurveyPointGripDrag {
    int drawingIndex;
    int pointId;
    bool labelOnly;
    QPointF press;
    ray3d::Vec3 start;
    ray3d::Vec3 anchor;
    ray3d::Vec3 delta;
  };
  std::optional<SurveyPointGripDrag> m_SurveyPointGripDrag;
  bool AnnotationGripCursor(const CadAnnotation& ann, double* x, double* y) const;
  CadSnap::Hit m_Snap;
  /// Object snap tracking (OTRACK): the centre whose outline is under the cursor, the points acquired
  /// since the last pick (oldest first, at most kMaxTrackPoints), and the path the cursor is locked to.
  /// A point is acquired, or dropped again, by resting the cursor on it for kTrackDwellMs.
  CadSnap::Hit m_TrackHint;
  std::vector<ray3d::Vec3> m_TrackPoints;
  CadSnap::TrackingHit m_Tracking;
  AppCommandState::Kind m_TrackCommand = AppCommandState::Kind::None;
  QTimer m_TrackDwellTimer;
  ray3d::Vec3 m_TrackDwellPoint{};
  bool m_TrackDwellArmed = false;    ///< the cursor is resting on m_TrackDwellPoint
  bool m_TrackDwellDone = false;     ///< ...and it has already been toggled this rest
  bool m_TrackDwellFromHint = false; ///< ...seen only as an outline's centre, which can acquire but never drop
  static constexpr std::size_t kMaxTrackPoints = 7;  // AutoCAD keeps seven
  QPointF m_TrackDwellRestAt;       ///< where the pointer was when the current rest began
  static constexpr int kTrackDwellMs = 250;
  static constexpr double kTrackRestPx = 3.0;  ///< pointer travel that restarts the rest
  static constexpr double kTrackReleasePx = 120.0;  ///< margin around the points before moving away clears them
  bool m_Ready = false;
  bool m_CleanupComplete = false;
  bool m_ResizePreview = false;
  QLabel* m_ResizePreviewOverlay = nullptr;
  QSize m_ResizePreviewMinimumSize;
  QSize m_ResizePreviewMaximumSize;
  bool m_PointerInside = false;
  bool m_Grid = true;
  bool m_LeftDragSelection = false;
  bool m_PendingIdleSelectionClick = false;
  bool m_HasSelectionBoxSnapshot = false;
  std::vector<SelectedEntity> m_SelectionBeforeBox;
  std::vector<int> m_SurveySelectionBeforeBox;
  std::vector<SelectedEntity> m_SelectionBeforePendingClick;
  std::vector<int> m_SurveySelectionBeforePendingClick;
  std::vector<SelectedSubObject> m_SubObjectSelectionBeforePendingClick;
  ViewportPickResult m_PendingIdlePick{};
  bool m_GripMovedWithButton = false;
  QPointF m_SelectionPress;
  std::uint32_t m_RenderRevision = 0;
  QString m_Error;
  /// Time-sensitive right-click (REQ-084 (b)): a press is decided by how long the button is held.
  bool m_RightPending = false;
  QElapsedTimer m_RightHeld;
  QTimer m_RightTimer;
  QPoint m_RightGlobal;
  /// `ZOOM Previous` view-history coalescing for wheel bursts and pan/orbit drags (issue #1799).
  QElapsedTimer m_WheelHistoryTimer;
  int m_WheelBurstDrawingIdx = -1;
  int m_WheelBurstSpaceIndex = -2;
  int m_WheelBurstFloatingLayout = -1;
  int m_WheelBurstFloatingIndex = -1;
  bool m_WheelBurstZoomLocked = false;
  bool m_WheelBurstViewportLocked = false;
  std::uint64_t m_WheelBurstSerial = 0;
  bool m_NavDragRecordedHistory = false;
  void RecordViewHistoryForWheel();
  void RecordViewHistoryForDrag();
};
