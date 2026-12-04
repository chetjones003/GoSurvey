#pragma once

#include <QIcon>
#include <QString>
#include <Qt>
#include <cstdint>
#include <functional>
#include <vector>

class QDockWidget;
class QLineEdit;
class QPoint;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace toolspace {

// Custom item data roles for Toolspace presentation (kept well above Qt::UserRole + 6 used by actions).
constexpr int kRoleRowKind = Qt::UserRole + 10;    ///< RowKind (uint8)
constexpr int kRoleBadgeCount = Qt::UserRole + 11; ///< int: >= 0 shows right-aligned count pill
constexpr int kRoleTagText = Qt::UserRole + 12;    ///< QString: inline pill tag ("current", "read-only", "link", "active")
constexpr int kRoleTagTone = Qt::UserRole + 13;    ///< TagTone (uint8)
constexpr int kRoleGlyph = Qt::UserRole + 14;      ///< Glyph (uint8)

enum class RowKind : std::uint8_t {
  Standard = 0,
  Root,       ///< Active drawing root or top-level major chapter (Projects, Drawings, General, Point, Surface)
  Category,   ///< Collection folder (Survey Points, Point Groups, Surfaces, Blocks, Styles, etc.)
  Leaf,       ///< Concrete item (named surface, block, layer, tracked file, style)
  SubtleLeaf, ///< Quiet informational sub-node (empty Masks, Watersheds, Boundaries, Commands, etc.)
  EmptyState, ///< Muted non-interactive placeholder ("No project is open", "No drawing is open")
};

enum class TagTone : std::uint8_t {
  Neutral = 0, ///< read-only
  Accent,      ///< current / active
  Info,        ///< link
};

enum class Glyph : std::uint8_t {
  None = 0,
  Drawing,
  Project,
  Folder,
  LinkedFolder,
  SurveyPoints,
  PointGroups,
  Surface,
  SurfaceSub,
  Mask,
  Watershed,
  Boundary,
  Breakline,
  Contour,
  GridDem,
  DrawingObjects,
  EditTool,
  QueryFilter,
  Commands,
  Blocks,
  BlockItem,
  FeatureLines,
  Alignments,
  Settings,
  TextStyle,
  Layer,
  DimensionStyle,
  MultileaderStyle,
  TableStyle,
  PointStyle,
  SurfaceStyle,
  PdfFile,
  PointCloudFile,
  GenericFile,
  Info,
};

struct QuickAction {
  QString label;
  QString toolTip;
  bool primary = false;
  bool enabled = true;
  std::function<void()> trigger;
};

struct SelectionSummary {
  QString title;       ///< Selected item's display name (or status when empty)
  QString subtitle;    ///< Concise type descriptor ("TIN Surface", "Drawing", "Dimension Style")
  std::vector<QuickAction> actions;
};

struct PanelWidgets {
  QWidget* container = nullptr;      ///< Root widget hosted inside QDockWidget#toolspaceDock
  QTabWidget* tabs = nullptr;        ///< QTabWidget#toolspaceTabs (Project, Prospector, Settings)
  QTreeWidget* prospectorTree = nullptr;
  QTreeWidget* projectTree = nullptr;
  QTreeWidget* settingsTree = nullptr;
  QPushButton* refreshButton = nullptr;
  QPushButton* addPdfButton = nullptr;
  QPushButton* projectHealthButton = nullptr;
  QLineEdit* projectFilter = nullptr;
  QLineEdit* prospectorFilter = nullptr;
  QLineEdit* settingsFilter = nullptr;
};

struct PanelCallbacks {
  std::function<void(QTreeWidget*, const QPoint&)> contextMenu;
  std::function<void(QTreeWidgetItem*)> itemActivated;
  std::function<SelectionSummary(QTreeWidget*, QTreeWidgetItem*)> describeSelection;
  std::function<void()> refreshProject;
  std::function<void()> addPdf;
  std::function<void()> projectHealth;
};

/// Builds the complete Toolspace dock contents: bespoke segmented capsule tabs, filter bars,
/// expand/collapse controls, compact Project action bar, custom-rendered trees, and contextual
/// selection action footer.
PanelWidgets BuildPanel(QWidget* parent, const PanelCallbacks& callbacks);

enum class DockEmblem : std::uint8_t {
  Toolspace = 0,
  Properties,
  Reports,
  Layers,
  Alignment,
};

/// Installs a bespoke high-DPI title bar widget on \p dock (replaces Qt's default dock title strip).
void InstallDockTitleBar(QDockWidget* dock, const QString& title = QStringLiteral("Toolspace"),
                         DockEmblem emblem = DockEmblem::Toolspace);

/// Re-applies theme styling to a dock's bespoke title bar installed with InstallDockTitleBar().
void ApplyDockTitleBarAppearance(QDockWidget* dock, bool dark);

/// Re-applies theme stylesheet, crisp vector icons, title bar, and repaints all Toolspace widgets.
void ApplyAppearance(QDockWidget* dock, bool dark);

/// Refreshes the contextual quick-action footer for the currently active tab and selection.
void RefreshSelectionFooter(QWidget* root);

/// Returns a crisp high-DPI vector icon for one Toolspace tree node glyph in the active theme.
QIcon NodeIcon(Glyph glyph, bool dark);

/// Configures visual metadata (glyph icon, hierarchy row kind, optional count badge and tag) on a row.
void StyleItem(QTreeWidgetItem* item, Glyph glyph, RowKind kind, bool dark,
               int badgeCount = -1, const QString& tagText = {}, TagTone tagTone = TagTone::Neutral);

/// Re-applies the current text filter on \p tree (call after rebuilding a tree's items).
void ApplyTreeFilter(QTreeWidget* tree, const QString& filterText);

}  // namespace toolspace
