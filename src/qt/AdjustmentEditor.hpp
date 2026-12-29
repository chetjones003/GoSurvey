#pragma once
// REQ-431: the reading aids of the Qt least-squares adjustment window - a command editor with
// colours, line numbers and an inline error, and a plan preview with error ellipses. They only
// display; the traverse, the results and the files stay owned by AdjustmentWindow.
#include "GoSurvey/Survey/TraverseCalc.hpp"
#include "GoSurvey/Survey/TraverseLeastSquares.hpp"
#include "LsaWidgets.hpp"
#include <QColor>
#include <QPlainTextEdit>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <vector>

struct AdjustmentEditorPalette {
  QColor background, text, keyword, option, number, comment, fieldCode;
  QColor gutterBackground, gutterText, error;
  QColor planLeg, planPoint, planEllipse, planSide, planCheck;
};

/// Navy on the Dark appearance (REQ-081), white paper on the Light appearance.
AdjustmentEditorPalette AdjustmentPalette(bool dark);

/// Window chrome and toolbar stylesheets for AdjustmentWindow.
QString AdjustmentChromeStyle(bool dark);
QString AdjustmentToolbarStyle(bool dark);

/// Pure helpers shared with AdjustmentWindow (keeps AdjustmentWindow compact).
class QSyntaxHighlighter;
class QTextDocument;
QSyntaxHighlighter* CreateAdjustmentReportHighlighter(QTextDocument* document);
QString AddAdjustmentDirectiveSuggestion(const QString& error);
int FindTraverseScaleLine(const QStringList& lines);
int TraverseScaleInsertLine(const QStringList& lines);
void KeepTraverseMetadataFromPrevious(TraverseData& now, const TraverseData& was);
QString FormatTableNumber(double value, int decimals);
/// As many digits as the value has, and at least \p decimals.
QString FormatRawNumber(double value, int decimals);
QString FormatStationLabel(const TraverseData& td, int id);
QString FormatAngleDisplay(double degrees, bool useDms);
/// The occupied station of a sight; an angle's fromStationId is its backsight.
inline int LsaSightFrom(const LsaMeasResidual& r) { return r.atStationId > 0 ? r.atStationId : r.fromStationId; }
QString CanonicalTraverseBaseName(const TraverseData& td, int stationId, const QString& fallback = {});

enum class AdjustmentToken : std::uint8_t { Keyword, Option, Number, Comment, FieldCode };
struct AdjustmentSpan { int start = 0; int length = 0; AdjustmentToken kind = AdjustmentToken::Keyword; };

/// Colour classes of one command line. Words that are none of these keep the normal text colour
/// and are not listed. Mirrors the 0.7.4 editor: a whole-line `//` comment, `#` options, command
/// keywords, numbers, and everything from a word that starts with a quote or backtick.
QVector<AdjustmentSpan> ClassifyAdjustmentLine(const QString& line);

class AdjustmentGutter;
class QSyntaxHighlighter;
class QComboBox;
class QCompleter;
class QHelpEvent;
class QLabel;
class QPushButton;
class QTimer;

/// Command text box with a line-number gutter, colours, and one marked error line.
class AdjustmentCodeEdit final : public QPlainTextEdit {
public:
  explicit AdjustmentCodeEdit(QWidget* parent = nullptr);
  void SetPalette(const AdjustmentEditorPalette& palette);
  /// \p line is 1-based; 0 clears the mark.
  void SetError(int line, const QString& message);
  int ErrorLine() const { return m_ErrorLine; }
  const QString& ErrorMessage() const { return m_ErrorMessage; }
  int GutterWidth() const;
  int FirstVisibleLine() const;  ///< 1-based number of the first line the viewport shows
  QWidget* Gutter() const;
  const AdjustmentEditorPalette& Palette() const { return m_Palette; }
  void SetCommandAids(bool enabled);
  void SetHoverContext(const TraverseData& preview, const QString& unit);
  void ShowSuggestions();
protected:
  void keyPressEvent(QKeyEvent* event) override;
  bool viewportEvent(QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
private:
  friend class AdjustmentGutter;
  void PaintGutter(QPaintEvent* event);
  void UpdateGutterWidth();
  void CompleteAtCursor(bool requested);
  void InsertCompletion(const QString& completion);
  bool ShowHoverHelp(QHelpEvent* event);
  AdjustmentEditorPalette m_Palette;
  AdjustmentGutter* m_Gutter;
  QSyntaxHighlighter* m_Highlighter;
  QCompleter* m_Completer = nullptr;
  const TraverseData* m_HoverPreview = nullptr;
  QString m_HoverUnit;
  bool m_CommandAids = false;
  int m_ErrorLine = 0;
  QString m_ErrorMessage;
};

/// The editable command text, its section navigator and a plain-language reading of the active line.
class AdjustmentCommandsPage final : public QWidget {
public:
  explicit AdjustmentCommandsPage(const TraverseData& preview, QWidget* parent = nullptr);
  AdjustmentCodeEdit* Editor() const { return m_Edit; }
  void SetValidation(int line, const QString& message);
  void SetUnitLabel(const QString& unit);
private:
  void RebuildSections();
  void DescribeActiveLine();
  void GoToLine(int line, bool startSection = false);
  void ApplySuggestedFix();
  const TraverseData& m_Preview;
  AdjustmentCodeEdit* m_Edit;
  QComboBox* m_Sections;
  QLabel* m_LineTitle;
  QLabel* m_LineValues;
  QLabel* m_Error;
  QPushButton* m_JumpToError;
  QPushButton* m_Fix;
  QLabel* m_Expected;
  QTimer* m_RebuildTimer;
  QString m_Unit;
  QString m_Replacement;
  int m_DiagnosticRevision = -1;
  std::vector<int> m_SectionLines;
};

/// Plan (north up) of the traverse as the text reads, with 1-sigma error ellipses once an
/// adjustment that matches the text is supplied.
class AdjustmentPlanView final : public QWidget {
public:
  explicit AdjustmentPlanView(QWidget* parent = nullptr);
  void SetPalette(const AdjustmentEditorPalette& palette);
  void SetUnitLabel(const QString& unit);
  /// \p adjustment is null when there is no current successful adjustment.
  void SetTraverse(const TraverseData& data, const LsaResult* adjustment);
  void SetHighlightedLeg(int fromId, int toId);
  void SetHighlightedStation(int stationId);
  void SetShowEllipses(bool show);
  void SetShowLabels(bool show);
  void SetShowSideShots(bool show);
  void SetShowShifts(bool show);
  /// How well each sight checks, by (from, to). A sight in neither direction is fine.
  void SetSightLevels(const std::map<std::pair<int, int>, LsaLevel>& levels);
  /// Plays the stations moving from where the raw traverse puts them to where the adjustment does.
  void PlaySettle(int milliseconds);
  std::function<void(int fromId, int toId)> sightClicked;
  std::function<void(int stationId)> stationClicked;
  /// The lines of the card for a sight, the first its title.
  std::function<QStringList(int fromId, int toId)> sightNote;
  bool HasEnoughStations() const { return m_Stations.size() >= 2; }
  int StationCount() const { return static_cast<int>(m_Stations.size()); }
  int LegCount() const;
  int SideShotCount() const;
  bool HasClosingLeg() const;
  int EllipseCount() const;
  double Scale() const { return m_Scale; }
  QPointF Center() const { return m_Center; }
  void ZoomExtents();
  void ZoomAt(const QPointF& widgetPos, double wheelSteps);
  void PanBy(const QPointF& pixels);
  QPointF ToScreen(double easting, double northing) const;
  /// Ellipses are drawn larger when they would be too small to see; 1 means true size.
  double EllipseFactor() const;
  double ShiftFactor() const;
  /// What hovering \p position says, or an empty string when it is not over a station.
  QString TooltipAt(const QPoint& position) const;
protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
  bool event(QEvent* event) override;
private:
  struct Station {
    int id = 0;
    QString name;
    QPointF position;
    QPointF raw;  ///< where the unadjusted traverse puts it
    double elevation = 0.0;
    bool hasElevation = false;
    bool isFixed = false;
    bool isTie = false;  ///< shot from several setups, never occupied
    bool hasEllipse = false;
    double semiMajor = 0, semiMinor = 0, azimuthDeg = 0;
  };
  struct Segment {
    int fromId = 0, toId = 0;
    QPointF from, to;
    enum Kind : std::uint8_t { Leg, Closing, Side, Check } kind = Leg;
    QString label;
    QString baseName;
    bool IsSide() const { return kind == Side || kind == Check; }
  };
  QPolygonF EllipseOutline(const Station& station, double factor) const;
  const Station* StationAt(const QPoint& position) const;
  const Station* StationById(int id) const;
  const Segment* SegmentAt(const QPoint& position) const;
  LsaLevel LevelOf(const Segment& segment) const;
  QPointF ScreenOf(const Station& station, double shiftFactor) const;
  void PaintGrid(QPainter& painter) const;
  void PaintFurniture(QPainter& painter, double ellipseFactor, double shiftFactor) const;
  void PaintSightCard(QPainter& painter, const Segment& segment) const;
  AdjustmentEditorPalette m_Palette;
  QString m_Unit = "ft";
  std::vector<Station> m_Stations;
  std::vector<Segment> m_Segments;
  int m_HighlightFromId = 0;
  int m_HighlightToId = 0;
  int m_HighlightStationId = 0;
  bool m_ShowEllipses = true;
  bool m_ShowLabels = true;
  bool m_ShowSideShots = true;
  bool m_ShowShifts = true;
  std::map<std::pair<int, int>, LsaLevel> m_Levels;
  QVariantAnimation* m_SettleMove;
  double m_Settle = 1.0;  ///< 0 = where the raw traverse puts the stations, 1 = adjusted
  bool m_Initialised = false, m_HavePrevious = false, m_Panning = false, m_UserNavigated = false;
  QPointF m_Center;
  double m_Scale = 1.0;
  QRectF m_Previous;
  QPoint m_LastMouse, m_PressedAt;
  bool m_Dragged = false;
};
