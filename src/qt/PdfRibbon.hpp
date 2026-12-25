#pragma once
// The PDF window's ribbon (REQ-455): tabs of raised panel cards with captions, large and small buttons, and whole panels
// that collapse into menus holding the very same actions (live selectors included) and then into a "More" menu, so
// narrowing the window never loses a command. The drawing pieces (RibbonWidgets.hpp) and the style rules
// (QtAppearance.cpp) are the main window's; the page's layout is a copy kept here (decision of the user, issue #1037).
#include "QtTheme.hpp"
#include "RibbonWidgets.hpp"
#include <GoSurvey/Qt/PropertiesSection.hpp>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QWidgetAction>
#include <type_traits>
#include <algorithm>
#include <vector>

namespace pdfribbon {
/// Gives an action or a button its two-tone artwork, and the name PdfWindow redraws it from when the appearance changes.
template <class Target>
void SetCadIcon(Target* target, const QString& icon) {
  const QString art = "ribbon:" + icon;
  target->setIcon(CadCommandIcon(art));
  target->setProperty("cadIcon", art);
}

/// The PDF window's own rules; everything else, dialogs included, follows the application stylesheet.
inline QString WindowStyleSheet(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    QMainWindow { background:@n3/2@; color:@n19@; }
    QMainWindow::separator { background:@n5/4@; width:3px; height:3px; }
    QMainWindow > QScrollArea { background:@n1/4@; border:0; }
    #pdfCommandBar { background:@n3/2@; border-top:1px solid @n5/4@; border-bottom:1px solid @n5@; padding:0; }
    #pdfRibbon QLabel, #pdfRibbon QCheckBox { font-size:11px; }
    #pdfRibbon #ribbonPanelLabel { font-size:10px; }
    #pdfRibbon QPushButton { border-radius:5px; padding:1px 10px; min-height:14px; font-size:11px; }
    #pdfRibbon #pdfScaleLabel { background:@n2/1@; border:1px solid @n5/4@; border-radius:4px; padding:1px 8px; color:@n19@; font-weight:600; }
    #pdfSnapStatus { color:@strong@; font-weight:600; }
    #pdfFindBar { background:@n3/2@; border-bottom:1px solid @n5/4@; spacing:4px; }
    #pdfFindBar QToolButton { padding:3px; border-radius:5px; }
    #pdfFindStatus { color:@n14/13@; font-size:11px; padding-left:6px; }
    QDockWidget#pdfThumbnails { background:@n3/1@; border:1px solid @n6/5@; }
    #pdfSideStrip, #pdfSidePanel, #pdfSidePages, #pdfToolChest, #pdfProperties, #pdfSidePages QScrollArea, #pdfComparePanel { background:@n3/1@; border:0; }
    #pdfThumbnailList { background:@n3/1@; color:@n17/18@; border:0; padding:4px; selection-background-color:transparent; }
    #pdfToolChest QToolButton { color:@n18@; font-size:11px; border:1px solid transparent; border-radius:5px; padding:1px 4px; background:transparent; text-align:left; }
    #pdfToolChest QToolButton:hover { background:@n6/2@; border-color:@n8/5@; color:@n20@; }
    #pdfToolChest QToolButton:checked { background:@selection@; border-color:@strong@; color:@n20/19@; }
    #pdfComparePanel QGroupBox QPushButton { padding:2px 8px; font-size:11px; }
    #pdfCompareStatus, #pdfCompareResultCount { color:@n14/13@; font-size:11px; }
    QStatusBar QFrame[statusGroup="true"] { background:@n2/1@; border:1px solid @n5/4@; border-radius:6px; }
    QStatusBar QFrame[statusGroup="true"] QToolButton { padding:0; border-radius:4px; }
    QStatusBar QFrame[statusGroup="true"] QSpinBox { background:transparent; border:1px solid transparent; border-radius:4px; padding:0 2px; min-height:16px; font-size:11px; font-weight:600; }
    QStatusBar QFrame[statusGroup="true"] QSpinBox:hover { border-color:@n7/5@; }
    QStatusBar QFrame[statusGroup="true"] QSpinBox:focus { border-color:@strong@; }
    #pdfStatusPageLabel, #pdfStatusPageCount { color:@n14/13@; }
    #pdfActiveTool { padding-left:8px; }
    QProgressBar#pdfAuditProgress { min-height:8px; max-height:8px; }
    #pdfAuditSummary[pdfAuditRunning="true"] { background:@selection@; border-color:@strong@; }
  )") + PropertiesCardStyle("#pdfSidePages", dark), dark);
}

class Page final : public QWidget {
  struct Panel { QWidget* expanded; QToolButton* collapsed; QMenu* menu; int priority; };
  std::vector<Panel> m_Panels;
  std::vector<int> m_PriorityOrder;
  std::vector<int> m_OverflowPanelIndices;
  QHBoxLayout* m_Row;
  QToolButton* m_More;
  QMenu* m_Overflow;

  // The integer and decimal spin boxes mirror the same way; only the decimals differ.
  template <class Spin>
  void MirrorSpinBoxes(QWidget* panel, QMenu* menu) {
    for (auto* source : panel->findChildren<Spin*>()) {
      auto* mirror = new Spin(menu); mirror->setRange(source->minimum(), source->maximum());
      if constexpr (std::is_same_v<Spin, QDoubleSpinBox>) mirror->setDecimals(source->decimals());
      mirror->setSingleStep(source->singleStep()); mirror->setPrefix(source->prefix()); mirror->setSuffix(source->suffix());
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { const QSignalBlocker block(mirror); mirror->setValue(source->value()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &Spin::valueChanged, source, &Spin::setValue);
    }
  }
  // A collapsed panel keeps its live controls in its menu: each gets a mirror that reads the real control when the
  // menu opens and writes back to it, so no state is duplicated and no widget leaves the ribbon's layout.
  void MirrorControls(QWidget* panel, QMenu* menu) {
    for (auto* source : panel->findChildren<QComboBox*>()) {
      auto* widget = new QWidget(menu); auto* row = new QHBoxLayout(widget); row->setContentsMargins(8, 3, 8, 3);
      row->addWidget(new QLabel(source->accessibleName(), widget));
      auto* mirror = new QComboBox(widget); mirror->setMinimumWidth(150); row->addWidget(mirror);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(widget); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] {
        const QSignalBlocker block(mirror); mirror->clear();
        for (int i = 0; i < source->count(); ++i) mirror->addItem(source->itemIcon(i), source->itemText(i));
        mirror->setCurrentIndex(source->currentIndex());
        mirror->setEnabled(source->isEnabled());
      });
      connect(mirror, &QComboBox::activated, source, [source](int index) { source->setCurrentIndex(index); });
    }
    MirrorSpinBoxes<QDoubleSpinBox>(panel, menu);
    MirrorSpinBoxes<QSpinBox>(panel, menu);
    for (auto* source : panel->findChildren<QCheckBox*>()) {
      auto* mirror = new QCheckBox(source->text(), menu);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { const QSignalBlocker block(mirror); mirror->setChecked(source->isChecked()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &QCheckBox::toggled, source, &QCheckBox::setChecked);
    }
    for (auto* source : panel->findChildren<QPushButton*>()) {
      auto* mirror = new QPushButton(source->text(), menu); mirror->setFlat(true);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { mirror->setText(source->text()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &QPushButton::clicked, source, [source, menu] { menu->hide(); source->click(); });
    }
  }

  // A whole card that opens a menu: a collapsed panel, or "More".
  QToolButton* MakeCard(const QString& name, const QString& text, int width) {
    auto* card = new RibbonLargeButton(this, 0); card->setObjectName(name); card->setText(text);
    card->setProperty("ribbonCard", true); card->setAutoRaise(true); card->setPopupMode(QToolButton::InstantPopup);
    card->setIconSize(QSize(kRibbonLargeIcon, kRibbonLargeIcon)); card->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    card->setFixedSize(width, kRibbonPanelHeight);
    return card;
  }

public:
  explicit Page(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(0); setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); setFixedHeight(kRibbonPageHeight);
    m_Row = new QHBoxLayout(this); m_Row->setContentsMargins(kRibbonPageMargin, kRibbonPageMargin, kRibbonPageMargin, kRibbonPageMargin); m_Row->setSpacing(kRibbonPanelGap);
    m_More = MakeCard("pdfRibbonMore", "More", 56);
    SetCadIcon(m_More, "layers.svg");
    m_Overflow = new QMenu(m_More); m_More->setMenu(m_Overflow); m_More->hide();
    m_Row->addWidget(m_More); m_Row->addStretch();
  }
  void AddPanel(QWidget* panel, const QString& title, const QList<QAction*>& actions, int priority) {
    panel->setParent(this); panel->setProperty("ribbonPanel", true);
    panel->ensurePolished();
    for (auto* child : panel->findChildren<QWidget*>()) child->ensurePolished();
    panel->layout()->invalidate(); panel->layout()->activate();
    panel->setFixedSize(panel->sizeHint().width() + 2, kRibbonPanelHeight);
    const QString label = TwoLineTitle(title);
    auto* collapsed = MakeCard("collapsed_" + panel->objectName(), label, std::clamp(qRound((fontMetrics().size(0, label).width() + 12) * 1.1), 56, 121));
    collapsed->setToolTip(title); collapsed->setAccessibleName(title);
    auto* menu = new QMenu(title, collapsed); menu->setToolTipsVisible(true); collapsed->setMenu(menu);
    if (!actions.empty()) { collapsed->setIcon(actions.front()->icon()); menu->setIcon(actions.front()->icon()); }
    for (auto* action : actions) menu->addAction(action);
    MirrorControls(panel, menu);
    m_Row->insertWidget(m_Row->count() - 2, panel); m_Row->insertWidget(m_Row->count() - 2, collapsed);
    m_Panels.push_back({panel, collapsed, menu, priority});
    m_PriorityOrder.push_back(static_cast<int>(m_Panels.size() - 1));
    std::stable_sort(m_PriorityOrder.begin(), m_PriorityOrder.end(), [this](int a, int b) { return m_Panels[a].priority > m_Panels[b].priority; });
    Fit();
  }
  void Fit() {
    if (m_Panels.empty()) return;
    constexpr int kBase = 2 * kRibbonPageMargin - kRibbonPanelGap; // no gap follows the last panel
    const auto cost = [this](int i) { return m_Panels[i].collapsed->width() + kRibbonPanelGap; };
    int used = kBase;
    for (int i = 0; i < static_cast<int>(m_Panels.size()); ++i) used += cost(i);
    std::vector<bool> shown(m_Panels.size(), true);
    if (used > width()) {
      std::fill(shown.begin(), shown.end(), false); used = kBase + m_More->width() + kRibbonPanelGap;
      for (const int i : m_PriorityOrder) if (used + cost(i) <= width()) { shown[i] = true; used += cost(i); }
    }
    std::vector<int> overflowPanels;
    for (int i = 0; i < static_cast<int>(m_Panels.size()); ++i) if (!shown[i]) overflowPanels.push_back(i);
    if (overflowPanels != m_OverflowPanelIndices) {
      m_Overflow->clear();
      for (const int i : overflowPanels) m_Overflow->addMenu(m_Panels[i].menu);
      m_OverflowPanelIndices = std::move(overflowPanels);
    }
    if (m_More->isHidden() == !m_OverflowPanelIndices.empty()) m_More->setVisible(!m_OverflowPanelIndices.empty());
    std::vector<bool> expanded(m_Panels.size(), false);
    for (const int i : m_PriorityOrder) {
      if (!shown[i]) continue;
      auto& p = m_Panels[i]; const int extra = p.expanded->width() - p.collapsed->width();
      if (used + extra <= width()) { expanded[i] = true; used += extra; }
    }
    for (int i = 0; i < static_cast<int>(m_Panels.size()); ++i) {
      auto& p = m_Panels[i];
      if (p.expanded->isHidden() == expanded[i]) p.expanded->setVisible(expanded[i]);
      const bool collapsedVisible = shown[i] && !expanded[i];
      if (p.collapsed->isHidden() == collapsedVisible) p.collapsed->setVisible(collapsedVisible);
    }
  }
protected:
  void resizeEvent(QResizeEvent* event) override { QWidget::resizeEvent(event); Fit(); }
  void showEvent(QShowEvent* event) override { QWidget::showEvent(event); Fit(); }
};

// One panel being filled: large buttons across the card, or small ones in three short rows, over the panel's name.
// Finish() hands the panel to its page.
struct PanelBuilder {
  QWidget* panel = nullptr;
  QGridLayout* grid = nullptr;
  QList<QAction*> actions;
  QString title;
  int col = 0, row = 0;

  PanelBuilder(QWidget* parent, const QString& tab, const QString& name) : title(name) {
    panel = new QWidget(parent); panel->setObjectName("pdfRibbonPanel_" + tab + "_" + name);
    auto* column = new QVBoxLayout(panel); column->setContentsMargins(6, kRibbonPanelTopMargin, 6, kRibbonCaptionBottomSpace); column->setSpacing(1);
    grid = new QGridLayout; grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(3); grid->setVerticalSpacing(1);
    column->addLayout(grid, 1);
    for (int r = 0; r < kRows; ++r) grid->setRowMinimumHeight(r, 22); // so every caption sits on the same line
    auto* caption = new QLabel(name, panel); caption->setObjectName("ribbonPanelLabel"); caption->setAlignment(Qt::AlignCenter);
    column->addWidget(caption);
  }
  // The action keeps its one-line name for menus; the button breaks it over two lines.
  QToolButton* Large(QAction* action) {
    auto* button = Prepare(new RibbonLargeButton(panel, kRibbonPanelTopMargin), action);
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon); button->setIconSize(QSize(kRibbonLargeIcon, kRibbonLargeIcon));
    const auto label = [button, action] { button->setText(TwoLineTitle(action->iconText())); };
    label(); QObject::connect(action, &QAction::changed, button, label);
    button->setMinimumWidth(52); button->setFixedHeight(68);
    if (row) { row = 0; ++col; }
    grid->addWidget(button, 0, col++, kRows, 1);
    return button;
  }
  QToolButton* Small(QAction* action) {
    auto* button = Prepare(new QToolButton(panel), action);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); button->setIconSize(QSize(20, 20)); button->setFixedHeight(20);
    Next(button);
    return button;
  }
  // A native control (spin box, combo, check box, label) occupies the next small cell.
  void Widget(QWidget* widget) { widget->setParent(panel); widget->setMaximumHeight(22); Next(widget); }
  void Finish(Page* page, int priority) { page->AddPanel(panel, title, actions, priority); }
private:
  static constexpr int kRows = 3;
  QToolButton* Prepare(QToolButton* button, QAction* action) {
    actions.append(action);
    button->setObjectName("tool_" + action->objectName());
    button->setDefaultAction(action); button->setAutoRaise(true); button->setAttribute(Qt::WA_AlwaysShowToolTips);
    button->setAccessibleName(action->text()); return button;
  }
  void Next(QWidget* widget) {
    grid->addWidget(widget, row++, col);
    if (row == kRows) { row = 0; ++col; }
  }
};
}  // namespace pdfribbon
