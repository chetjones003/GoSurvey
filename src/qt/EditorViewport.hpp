#pragma once

#include <QOpenGLWidget>
#include <QCursor>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QPoint>
#include <QPointF>
#include <QTimer>
#include <array>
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
class QOpenGLFramebufferObject;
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
  /// When true alongside pointPick, shows the select-objects pickbox cursor, highlights hovered objects,
  /// and pauses active command rubber-banding without cancelling the underlying command.
  bool pointPickSelectObject = false;
  struct SetupMarker {
    int row;
    std::size_t cloudIndex;
    std::weak_ptr<const CadPointCloud> cloud;
    ray3d::Vec3 cachePosition;
    bool panorama = false;
  };
  void SetSetupMarkers(std::vector<SetupMarker> markers);
  std::function<void(int)> setupMarkerClicked;
  void SetModelCamera(const Camera& camera);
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
  void SetTransparentLiveText(const QString& text);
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
  void resizeEvent(QResizeEvent* event) override;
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
  void DrawSetupMarkers(QPainter& painter) const;
  [[nodiscard]] std::optional<QPointF> SetupMarkerScreenPosition(const SetupMarker& marker, const Camera& camera) const;
  [[nodiscard]] int SetupMarkerAt(QPointF position) const;
  /// The crosshair is drawn on a snap or tracking point instead of under the pointer.
  [[nodiscard]] bool CursorHeldOnPoint() const;
  /// The crosshair as an operating-system cursor, which moves with the mouse and not with the next frame.
  /// Empty when it has to be painted: held on a point, or too large for a system cursor.
  [[nodiscard]] std::optional<QCursor> NativeCrosshair();
  void DrawObjectTracking(QPainter& painter);
  void PaintTransparentOverlay(QPainter& painter);
  void AppendGuideLines(const Camera& camera, std::vector<double>* out) const;
  /// The model's annotations and survey points, painted over the scene now in the widget's framebuffer. They are
  /// kept as a picture a little larger than the view, so moving the cursor or panning does not paint them again.
  void DrawAnnotationLayer(const SurveyPointMovePreview* preview, int framebufferWidth, int framebufferHeight);
  bool PaintAnnotationLayer(QSize margin);
  [[nodiscard]] std::optional<ray3d::Vec3> DraftAnchor() const;
  void ApplyObjectTracking(bool snapping, double tolWorld);
  /// Forgets what the last cursor position showed. The acquired tracking points and the running rest
  /// outlive it: they are what object snap tracking measures from.
  void ForgetCursorSnap();
  /// The snap is a solid's nearest face or edge, and the user did not ask for that kind by name.
  [[nodiscard]] bool OnSolidNearest() const;
  /// The cursor on the level plane at \p z, when the view is tilted and the cursor's ray meets it.
  [[nodiscard]] std::optional<ray3d::Vec3> CursorAtElevation(double z) const;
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
  /// Takes the camera as it stands as already shown, so SyncCameraTransition does not ease to it.
  void NoteCameraShown();
  void StartPanZoomAnimation(double targetPanX, double targetPanY, double targetPanZ, double targetZoom, double durationSec);
  void CancelPanZoomAnimation(bool snapToTarget = false);
  void Cleanup();
  bool WorldPoint(QPointF point, ray3d::Vec3& world) const;
  bool DrawPaperViewportClipMask(const QPainterPath& path, int framebufferWidth, int framebufferHeight);
  void DrawRenderedFrame(const QRect& target, int framebufferWidth, int framebufferHeight);
  bool ViewPoint(QPointF point, ray3d::Vec3& world) const;
  /// Adds \p point to the path the held left button has drawn, and to the lasso once the press has become one.
  void ExtendDragPath(QPointF point);
  /// Turns the open selection box into a lasso along that path, once the press has been held \p heldMs.
  void TryStartLasso(double heldMs);
  /// Whether the left button is down on a press that turns into a lasso if it is held long enough.
  [[nodiscard]] bool LassoPending() const;
  void PaintSelectionBox(QPainter& painter);
  /// Whether the open box or lasso, with the pointer at \p x, takes only what lies wholly inside it.
  [[nodiscard]] bool SelectionBoxIsWindow(double x) const;
  void RefreshSelectionBoxPreview();
  /// Closes the open selection box or lasso at \p corner, under the pointer at \p at, and selects what it takes.
  void SubmitSelectionBox(const ray3d::Vec3& corner, QPointF at, Qt::KeyboardModifiers modifiers);
  /// Whether a press that moved \p movedPx and lasted \p heldMs is a drag rather than a click.
  [[nodiscard]] static bool IsDrag(double movedPx, double heldMs);
  /// How long the left button had been down at \p event, in ms.
  [[nodiscard]] double LeftHeldMs(const QMouseEvent& event) const;
  /// Whether the left press at m_SelectionPress has become a drag by \p event.
  [[nodiscard]] bool PressWasDrag(const QMouseEvent& event) const;
  /// A press on an object that turned into a drag: opens a selection box from where the press was.
  void TurnPendingClickIntoBox();
  void CommitPendingIdleSelectionClick(Qt::KeyboardModifiers modifiers);
  void ClearTransientInput();
  void RightPress(const QPoint& globalPosition);
  void PerformRightClick(RightClickAction action, const QPoint& globalPosition);
  void RightClickAsEnter();
  AppCommandState& m_State;
  std::vector<std::string>& m_Log;
  std::unique_ptr<ViewportRenderer> m_Renderer;
  QtAnnotationTextCache m_AnnotationText;
  /// Everything the annotation layer's picture depends on besides the drawing's position on the screen.
  struct AnnotationLayerKey {
    std::array<double, 8> view{};  ///< world units per pixel, orientation, projection, pixel ratio
    std::array<std::int64_t, 9> revisions{};
    std::vector<int> lit;  ///< selected, hovered and boxed objects and points
    std::vector<std::uint64_t> hidden;
    bool operator==(const AnnotationLayerKey& o) const {
      return view == o.view && revisions == o.revisions && lit == o.lit && hidden == o.hidden;
    }
  };
  [[nodiscard]] AnnotationLayerKey CurrentAnnotationLayerKey(const Camera& camera) const;
  AnnotationLayerKey m_AnnotationLayerKey;
  std::unique_ptr<QOpenGLFramebufferObject> m_AnnotationLayer;  ///< the picture; null when there is none
  std::unique_ptr<QOpenGLFramebufferObject> m_AnnotationLayerSamples;  ///< what it is painted into, multisampled
  ray3d::Vec3 m_AnnotationLayerTarget{};  ///< the camera target it is centred on
  /// This frame was asked for by the pointer or a resize, which change nothing in the drawing. Any other frame
  /// paints the annotations anew, so a setting that moves no revision still shows.
  bool m_PointerFrame = false;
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
  void PressThroughGripMenu(const QMouseEvent& press);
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
  int m_PressedSetupMarker = -1;
  std::vector<SetupMarker> m_SetupMarkers;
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
  bool m_InResizeEvent = false;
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
  std::vector<ray3d::Vec3> m_DragPath;  ///< places in the drawing the pointer passed since the left press
  QPointF m_DragPathEnd;                ///< where on screen the last of them was taken
  double m_DragReach = 0.0;             ///< the farthest it has been from that press, in pixels
  bool m_DragShown = false;             ///< the press has moved and lasted enough to draw that path
  QTimer m_LassoTimer;                  ///< starts the lasso when the hold is long enough and the pointer rests
  quint64 m_LeftPressTime = 0;  ///< QInputEvent::timestamp() of the last left press, in ms
  std::optional<QCursor> m_CrosshairCursor;
  std::array<double, 7> m_CrosshairCursorKey{};  ///< arms, arm length, pickbox, colour and pixel ratio it was drawn for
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
  QString m_TransparentLiveText;
  void RecordViewHistoryForWheel();
  void RecordViewHistoryForDrag();
};
