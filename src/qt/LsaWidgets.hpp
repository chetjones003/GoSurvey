#pragma once
// The LSA Editor's own controls: the dashboard strip, chip rows, the Undo toast, and the painters of its shot
// table, setup list and review list. They only display what AdjustmentWindow gives them.
#include <QColor>
#include <QStringList>
#include <QStyledItemDelegate>
#include <QVector>
#include <QWidget>
#include <cstdint>
#include <functional>

class QButtonGroup;
class QLabel;
class QPushButton;
class QTimer;
class QVariantAnimation;

/// How a reading or a sight compares with its limit.
enum class LsaLevel : std::uint8_t { Fine, Watch, Over, Off };

inline QColor LsaFaded(QColor color, int alpha) { color.setAlpha(alpha); return color; }

/// The colours the LSA Editor paints with, taken from the application theme.
struct LsaInk {
  explicit LsaInk(bool isDark);
  static LsaInk Current();
  QColor Level(LsaLevel level) const;
  bool dark;
  QColor base, cardTop, cardBottom, edge, text, soft, faint, track, accent, fine, watch, over, good;
};

/// One leg's bar in a spread card.
struct LsaBar {
  int leg = 0;
  QString label;
  double value = 0.0;
  LsaLevel level = LsaLevel::Fine;
};

struct LsaSpreadCard {
  QString title, unit;
  int decimals = 1;
  double limit = 0.0;
  QVector<LsaBar> bars;
};

struct LsaDashboardData {
  enum class Fit : std::uint8_t { CannotAdjust, Ready, Running, Unrated, Passed, Tight, Loose, Failed };
  QString mode, modeDetail, modeNote;
  LsaSpreadCard spreads[3];
  Fit fit = Fit::CannotAdjust;
  double sigma0 = 0.0, lower = 0.0, upper = 0.0;
  int flagged = 0;
  QString fitNote;
  QVector<double> history;  ///< The fit of each run so far, oldest first.
};

/// The strip above the workspace: what the job is, how well each leg repeats, and how the adjustment fits.
class LsaDashboard final : public QWidget {
public:
  explicit LsaDashboard(QWidget* parent = nullptr);
  void SetData(const LsaDashboardData& data);
  void SetSelectedLeg(int leg);
  std::function<void(int leg)> legClicked;
  std::function<void()> runClicked;
  std::function<void()> fitClicked;
protected:
  void paintEvent(QPaintEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
private:
  QRectF CardRect(int index) const;
  QRectF BarSlot(const QRectF& card, int bar, int count) const;
  void PaintSpread(QPainter& painter, int index);
  void PaintFit(QPainter& painter, const QRectF& card);
  LsaDashboardData m_Data;
  int m_HoverCard = -1, m_HoverBar = -1, m_SelectedLeg = -1;
  double m_Needle = 0.0;
  QVariantAnimation* m_NeedleMove;
};

/// A row of exclusive buttons with optional counts. A chip whose count is 0 hides unless it is the first or chosen.
class LsaChipBar final : public QWidget {
public:
  explicit LsaChipBar(const QStringList& labels, QWidget* parent = nullptr);
  int currentIndex() const;
  /// Does not call \ref changed.
  void setCurrentIndex(int index);
  void SetCounts(const QVector<int>& counts);
  QPushButton* Chip(int index) const;
  std::function<void(int index)> changed;
private:
  QStringList m_Labels;
  QButtonGroup* m_Group;
};

/// "Omitted 2 shots - Undo", sliding up over the bottom of its parent and leaving by itself.
class LsaToast final : public QWidget {
public:
  explicit LsaToast(QWidget* parent);
  void Show(const QString& text, bool canUndo);
  /// Changes the text of a toast that is up; does nothing otherwise.
  void SetText(const QString& text);
  void Restyle();
  std::function<void()> undo;
protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
private:
  void Place();
  QLabel* m_Text;
  QPushButton* m_Undo;
  QTimer* m_Leave;
  QVariantAnimation* m_Slide;
  double m_Rise = 0.0;
};

/// Item data the painters below read.
enum LsaRole : int {
  LsaOffsetRole = Qt::UserRole + 40,  ///< double: this reading off its round's mean, 1 = its limit
  LsaLevelRole,                       ///< int(LsaLevel)
  LsaDittoRole,                       ///< bool: same as the shot above, so written quietly
  LsaChangedRole,                     ///< bool: differs from the shot above
  LsaResidualRole,                    ///< double: standardized residual
  LsaGroupRole,                       ///< QString: a setup's heading; marks a heading row
  LsaNoteRole,                        ///< QString: second line or quiet text
  LsaCollapsedRole,                   ///< bool
  LsaShotCountRole,                   ///< int
  LsaRatioRole,                       ///< double: worst reading against its limit
  LsaRailRole,                        ///< int: 0 no rail, 1 first setup, 2 middle, 3 last, 4 only one
};

/// Paints shots, with a dot under each reading for its offset, and setup headings.
class LsaShotDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  /// The "Select shots" part of a heading, in viewport coordinates.
  static QRect SelectButton(const QRect& row, int viewportWidth);
};

/// Paints the setups as stops on the traverse.
class LsaSetupDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

/// Paints one review finding: its level, what is wrong, and where.
class LsaFindingDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
