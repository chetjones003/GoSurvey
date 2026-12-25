#include "EditorChrome.hpp"
#include <GoSurvey/Qt/QtTheme.hpp>
#include <QEnterEvent>
#include <QMouseEvent>
#include "EditorWindow.hpp"
#include <GoSurvey/Qt/WindowChrome.hpp>
#include <QApplication>
#include <QClipboard>
#include <QMetaObject>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QPainter>
#include <QPainterPath>
#include <QEvent>
#include <QSettings>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QToolButton>
#include <QPixmap>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

void EditorWindow::BuildTitleBar(QMenu* applicationMenu) {
  auto* strip = CreateWindowTitleBar(*this);
  auto* row = new QHBoxLayout(strip);
  row->setContentsMargins(10, 0, 6, 0);
  row->setSpacing(4);
  auto* app = new QToolButton(strip);
  app->setObjectName("applicationMenu");
  app->setText("GoSurvey");
  app->setAccessibleName("GoSurvey application menu");
  app->setToolTip("GoSurvey application menu (Alt+F)");
  app->setIcon(windowIcon());
  app->setIconSize(QSize(18, 18));
  app->setFixedHeight(28);
  app->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  app->setMenu(applicationMenu);
  app->setPopupMode(QToolButton::InstantPopup);
  row->addWidget(app);
  connect(new QShortcut(QKeySequence("Alt+F"), this), &QShortcut::activated, app, &QToolButton::showMenu);

  auto* quick = new QFrame(strip);
  quick->setObjectName("titleQuickActions");
  auto* tools = new QHBoxLayout(quick);
  tools->setContentsMargins(6, 0, 0, 0);
  tools->setSpacing(3);
  for (const auto& command : {"NEW", "OPEN", "QSAVE", "UNDO", "REDO"}) {
    const auto actions = findChildren<QAction*>("command_" + QString(command));
    if (actions.empty()) continue;
    if (QString(command) == "UNDO") {
      auto* divider = new QFrame(quick);
      divider->setObjectName("titleQuickDivider");
      divider->setFixedSize(1, 14);
      tools->addWidget(divider, 0, Qt::AlignVCenter);
    }
    auto* tool = new QToolButton(quick);
    tool->setObjectName("quick_" + QString(command));
    tool->setDefaultAction(actions.first());
    tool->setIconSize(QSize(16, 16));
    tool->setFixedSize(28, 27);
    tool->setAutoRaise(true);
    tools->addWidget(tool);
  }
  row->addWidget(quick);
  row->addStretch(1);
  auto* drawingTitle = new QLabel(strip);
  drawingTitle->setObjectName("titleActiveDrawing");
  drawingTitle->setTextFormat(Qt::PlainText);
  drawingTitle->setAlignment(Qt::AlignCenter);
  drawingTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  drawingTitle->setAttribute(Qt::WA_TransparentForMouseEvents);
  row->addWidget(drawingTitle, 2);
  row->addStretch(1);
  if (!m_DevelopmentBranchLabel.isEmpty()) {
    auto* branch = new QLabel(m_DevelopmentBranchLabel, strip);
    branch->setObjectName("titleBranch");
    branch->setTextFormat(Qt::PlainText);
    branch->setAttribute(Qt::WA_TransparentForMouseEvents);
    branch->setMaximumWidth(240);
    row->addWidget(branch);
  }
  AddWindowCaptionButtons(*this, *row, true, true, true);
  setMenuWidget(strip);
}

bool EditorWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
#ifdef _WIN32
  auto* msg = static_cast<MSG*>(message);
  if (msg->message == WM_COPYDATA) {
    constexpr ULONG_PTR kOpenDrawingCopyData = 0x47534457; // "GSDW"
    const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(msg->lParam);
    if (data != nullptr && data->dwData == kOpenDrawingCopyData && data->lpData != nullptr &&
        data->cbData >= sizeof(wchar_t) && data->cbData % sizeof(wchar_t) == 0) {
      const auto* widePath = static_cast<const wchar_t*>(data->lpData);
      int charCount = static_cast<int>(data->cbData / sizeof(wchar_t));
      while (charCount > 0 && widePath[charCount - 1] == L'\0')
        --charCount;
      const QString path = QString::fromWCharArray(widePath, charCount);
      if (!path.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, path] {
          showNormal();
          raise();
          activateWindow();
          OpenDrawing(path);
        }, Qt::QueuedConnection);
        *result = TRUE;
        return true;
      }
    }
    *result = FALSE;
    return true;
  }
  if (HandleWindowFrameEvent(*this, message, result)) return true;
  if (msg->message == WM_ENTERSIZEMOVE) {
    BeginInteractiveResize();
  } else if (msg->message == WM_EXITSIZEMOVE) {
    EndInteractiveResize();
  }
  if (msg->message == WM_GETMINMAXINFO) {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
      auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam); // NOLINT(performance-no-int-to-ptr): Win32 encodes MINMAXINFO* in LPARAM.
      info->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top};
      info->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left, monitor.rcWork.bottom - monitor.rcWork.top};
      info->ptMinTrackSize = {qRound(minimumWidth() * devicePixelRatioF()), qRound(minimumHeight() * devicePixelRatioF())};
      *result = 0; return true;
    }
  }
#endif
  return QMainWindow::nativeEvent(type, message, result);
}

namespace {

/// The command line's small controls, drawn in one weight and the theme's quiet text colour so they read
/// as a set.
enum class CommandBarGlyphKind { DragGrip, OptionsMenu, HistoryShow, HistoryHide, ResizeGrip, Prompt };

QPixmap CommandBarGlyph(CommandBarGlyphKind kind, qreal dpr) {
  const bool light = qApp->property("cadLightTheme").toBool();
  const QColor color(QtNeutral(!light, 12));
  QPixmap pixmap(QSize(16, 16) * dpr);
  pixmap.setDevicePixelRatio(dpr);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  QPen pen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  switch (kind) {
  case CommandBarGlyphKind::DragGrip:
    painter.setPen(Qt::NoPen); painter.setBrush(color);
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 2; ++c) painter.drawEllipse(QPointF(6 + c * 4, 4 + r * 4), 1.25, 1.25);
    break;
  case CommandBarGlyphKind::OptionsMenu:
    painter.setPen(pen);
    for (double y : {4.5, 8.0, 11.5}) painter.drawLine(QPointF(3, y), QPointF(13, y));
    break;
  case CommandBarGlyphKind::HistoryShow:
  case CommandBarGlyphKind::HistoryHide: {
    painter.setPen(pen);
    const bool up = kind == CommandBarGlyphKind::HistoryShow;
    const double tip = up ? 5.5 : 10.5, base = up ? 10.0 : 6.0;
    painter.drawPolyline(QPolygonF{QPointF(4, base), QPointF(8, tip), QPointF(12, base)});
    break;
  }
  case CommandBarGlyphKind::ResizeGrip:
    painter.setPen(pen);
    painter.drawLine(QPointF(6.5, 4), QPointF(6.5, 12));
    painter.drawLine(QPointF(9.5, 4), QPointF(9.5, 12));
    break;
  case CommandBarGlyphKind::Prompt:
    painter.setPen(QPen(QColor(QtAccentFor(!light).strong), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(QPolygonF{QPointF(3, 4), QPointF(7.5, 8), QPointF(3, 12)});
    painter.drawLine(QPointF(9.5, 12), QPointF(14, 12));
    break;
  }
  return pixmap;
}

}  // namespace

FloatingCommandBar::FloatingCommandBar(QWidget* viewport) : QFrame(viewport) {
  setObjectName("floatingCommandBar"); setAttribute(Qt::WA_StyledBackground);
  setMouseTracking(true);
  setCursor(Qt::ArrowCursor);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  // The last few messages, above the command line; they fade away.
  m_Recent = new QLabel(this); m_Recent->setObjectName("commandRecent"); m_Recent->setTextFormat(Qt::RichText);
  m_Recent->setWordWrap(true);
  m_Recent->setToolTip("Recent messages. Press F2 for the full command log.");
  m_Recent->setCursor(Qt::ArrowCursor);
  m_Recent->setAttribute(Qt::WA_NoMousePropagation);
  m_Recent->setMaximumHeight(72); m_Recent->hide(); layout->addWidget(m_Recent);
  auto* opacity = new QGraphicsOpacityEffect(m_Recent); opacity->setOpacity(1); m_Recent->setGraphicsEffect(opacity);
  m_Fade = new QPropertyAnimation(opacity, "opacity", this); m_Fade->setDuration(1000); m_Fade->setStartValue(1.0); m_Fade->setEndValue(0.0);
  connect(m_Fade, &QPropertyAnimation::finished, this, [this] { m_Recent->hide(); Place(); });

  // One card: the log (F2), what the running command asks for, and the input.
  m_Card = new QFrame(this); m_Card->setObjectName("commandRow");
  m_Card->setCursor(Qt::ArrowCursor);
  m_Card->setAttribute(Qt::WA_NoMousePropagation);  // a click between the controls is not a pick in the drawing
  m_Card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);  // never stretched by the lines above
  auto* card = new QVBoxLayout(m_Card); card->setContentsMargins(0, 0, 0, 0); card->setSpacing(0);

  m_LogPanel = new QWidget(m_Card); m_LogPanel->setObjectName("commandLogPanel"); m_LogPanel->setAttribute(Qt::WA_StyledBackground);
  auto* logLayout = new QVBoxLayout(m_LogPanel); logLayout->setContentsMargins(0, 0, 0, 0); logLayout->setSpacing(0);
  m_LogHeader = new QWidget(m_LogPanel); m_LogHeader->setObjectName("commandLogHeader"); m_LogHeader->setAttribute(Qt::WA_StyledBackground);
  m_LogHeader->installEventFilter(this);
  auto* logHeader = new QHBoxLayout(m_LogHeader); logHeader->setContentsMargins(10, 4, 6, 3); logHeader->setSpacing(6);
  auto* logTitle = new QLabel("Command log", m_LogHeader); logTitle->setObjectName("commandLogTitle"); logHeader->addWidget(logTitle);
  logHeader->addStretch(1);
  auto* copy = new QToolButton(m_LogHeader); copy->setObjectName("commandLogCopy"); copy->setText("Copy all");
  copy->setToolTip("Copy the whole log to the clipboard"); copy->setCursor(Qt::ArrowCursor); logHeader->addWidget(copy);
  connect(copy, &QToolButton::clicked, this, [this] { QApplication::clipboard()->setText(m_Transcript->toPlainText()); });
  logLayout->addWidget(m_LogHeader);
  m_Transcript = new QPlainTextEdit(m_LogPanel); m_Transcript->setObjectName("commandConsole");
  m_Transcript->setReadOnly(true); m_Transcript->setMaximumBlockCount(5000); m_Transcript->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  m_Transcript->setCursor(Qt::IBeamCursor); m_Transcript->setFrameShape(QFrame::NoFrame);
  QFont transcriptFont("Cascadia Mono"); transcriptFont.setFamilies({"Cascadia Mono", "Consolas"}); transcriptFont.setPointSize(9);
  m_Transcript->setFont(transcriptFont); logLayout->addWidget(m_Transcript);
  m_LogColors = new LogHighlighter(m_Transcript->document());
  m_LogPanel->hide(); card->addWidget(m_LogPanel);

  m_PromptRow = new QWidget(m_Card); m_PromptRow->setObjectName("commandHint"); m_PromptRow->setAttribute(Qt::WA_StyledBackground);
  m_PromptLayout = new WrapLayout(m_PromptRow); m_PromptLayout->setContentsMargins(10, 7, 10, 6);
  m_PromptRow->hide(); card->addWidget(m_PromptRow);

  auto* row = new QHBoxLayout; row->setContentsMargins(4, 4, 6, 4); row->setSpacing(4); card->addLayout(row);
  auto* grip = new QLabel(m_Card); grip->setFixedSize(16, 24); grip->setAlignment(Qt::AlignCenter); grip->setToolTip("Drag horizontally to move the command line"); grip->setCursor(Qt::SizeHorCursor);
  m_Grip = grip; grip->setObjectName("commandDragGrip"); row->addWidget(grip); grip->installEventFilter(this);
  // Idle it is a prompt sign; while a command runs it is that command's icon and name, as on the cursor.
  m_Icon = new QLabel(m_Card); m_Icon->setObjectName("commandIcon"); m_Icon->setFixedSize(20, 24); m_Icon->setAlignment(Qt::AlignCenter); row->addWidget(m_Icon);
  m_Badge = new QLabel(m_Card); m_Badge->setObjectName("commandBadge"); m_Badge->hide(); row->addWidget(m_Badge);
  m_TransparentSep = new QLabel(QString(QChar(0x203a)), m_Card);
  m_TransparentSep->setObjectName("commandTransparentSep"); m_TransparentSep->hide(); row->addWidget(m_TransparentSep);
  m_TransparentBadge = new QLabel(m_Card);
  m_TransparentBadge->setObjectName("commandTransparentBadge");
  m_TransparentBadge->setToolTip("Active transparent command. Press Esc to return to parent command.");
  m_TransparentBadge->hide(); row->addWidget(m_TransparentBadge);
  m_Input = new QLineEdit(m_Card); m_Input->setObjectName("commandInput"); m_Input->setPlaceholderText("Type a command"); row->addWidget(m_Input, 1);
  m_Input->installEventFilter(this);
  auto* history = new QToolButton(m_Card); history->setObjectName("commandHistoryToggle"); history->setIconSize(QSize(16, 16)); history->setFixedSize(24, 24); history->setAutoRaise(true); history->setToolTip("Command log (F2)");
  connect(history, &QToolButton::clicked, this, [this] { ToggleConsole(); }); row->addWidget(history);
  auto* options = new QToolButton(m_Card); options->setObjectName("commandOptions"); options->setIconSize(QSize(16, 16));
  options->setFixedSize(24, 24); options->setAutoRaise(true); options->setAccessibleName("Command line options");
  options->setToolTip("Command line options");
  auto* menu = new QMenu(options); menu->addAction("Command log (F2)", this, [this] { ToggleConsole(); });
  menu->addAction("Hide command line (Ctrl+9)", this, [this] { ToggleVisible(); });
  options->setMenu(menu); options->setPopupMode(QToolButton::InstantPopup); row->addWidget(options);
  auto* size = new QLabel(m_Card); size->setFixedSize(14, 24); size->setAlignment(Qt::AlignCenter); size->setToolTip("Drag to resize command line"); size->setCursor(Qt::SizeHorCursor);
  m_SizeGrip = size; size->setObjectName("commandResizeGrip"); row->addWidget(size); size->installEventFilter(this);
  layout->addWidget(m_Card);
  RefreshGlyphs();
  RefreshLogHeader();
  QSettings settings; m_PreferredWidth = settings.value("editor/commandWidth", 680).toInt(); m_Anchor = settings.value("editor/commandAnchor", 0.5).toDouble();
  m_LogHeight = settings.value("editor/commandLogHeight", 190).toInt();
  viewport->installEventFilter(this);
  auto* fade = new QTimer(this); fade->setSingleShot(true); fade->setInterval(8000); fade->setObjectName("recentCommandTimer");
  connect(fade, &QTimer::timeout, m_Fade, [this] { m_Fade->start(); });
  Place(); show();
  new CardShadow(this);
}

void FloatingCommandBar::Place() {
  // Read before any resize: a new width wraps the lines again and moves the end of the log.
  auto* logScroll = m_Transcript->verticalScrollBar();
  const bool atNewest = logScroll->value() == logScroll->maximum();
  const int availableWidth = std::max(1, parentWidget()->width() - 24);
  const bool compactHistory = m_AdaptiveFullWidth && !m_LogPanel->isHidden();
  const int width = compactHistory ? std::min(380, availableWidth) : m_AdaptiveFullWidth ? availableWidth :
      std::clamp(m_PreferredWidth, std::min(320, availableWidth), availableWidth);
  setFixedWidth(width);
  // The log leaves room for the prompt, the input and some drawing above them.
  const int logHeight = m_AdaptiveFullWidth ? 84 : std::clamp(m_LogHeight, 84, std::max(84, parentWidget()->height() - 220));
  // Whole lines only: the log scrolls by lines, so a remainder would show as a cut or an empty last line.
  constexpr int kLogPadding = 10;  // #commandConsole, top and bottom
  const QTextBlock firstBlock = m_Transcript->document()->firstBlock();
  const qreal laidOut = firstBlock.layout()->lineCount() > 0 ? firstBlock.layout()->lineAt(0).height() : 0.0;
  const int line = std::max(1, laidOut > 0 ? qCeil(laidOut) : QFontMetrics(m_Transcript->font()).lineSpacing());
  // One pixel spare: a page that fits its lines exactly counts as one line too short.
  const int chrome = kLogPadding + 2 * qCeil(m_Transcript->document()->documentMargin()) + 1;
  m_Transcript->setFixedHeight(chrome + std::max(1, (logHeight - chrome) / line) * line);
  // The nested layouts keep the heights of the last width and prompt until told otherwise.
  m_LogPanel->layout()->invalidate(); m_PromptLayout->invalidate(); m_Card->layout()->invalidate(); layout()->invalidate();
  layout()->activate();
  if (!m_Recent->isHidden()) {
    UpdateRecentMessage(width);
    layout()->activate();
  }
  // Wrapped lines make the height depend on the width; the plain size hint leaves the command row stretched.
  const int height = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width) : sizeHint().height();
  resize(width, height);
  if (compactHistory) {
    // Keep expanded history in the upper-left so drawing geometry and the ViewCube stay visible.
    move(12, 12);
  } else {
    move(12 + qRound(std::clamp(m_Anchor, 0.0, 1.0) * std::max(0, parentWidget()->width() - width - 24)),
         std::max(0, parentWidget()->height() - height - 6));
  }
  raise();
  if (atNewest) {
    // Again once the lines have wrapped to the new width.
    logScroll->setValue(logScroll->maximum());
    QTimer::singleShot(0, logScroll, [logScroll] { logScroll->setValue(logScroll->maximum()); });
  }
}

void FloatingCommandBar::UpdateRecentMessage(int width) {
  if (m_Lines.isEmpty()) return;
  const LogColors colors = LogColors::Current();
  const auto fits = [&](const QStringList& lines) {
    QStringList rows;
    // One reply can hold several lines; each is a row here, as it is in the full log.
    for (const QString& reply : lines)
      for (const QString& line : reply.split('\n', Qt::SkipEmptyParts)) rows << "<div>" + LogLineHtml(line, colors) + "</div>";
    m_Recent->setText(rows.join(QString()));
    return m_Recent->heightForWidth(width) <= m_Recent->maximumHeight();
  };
  // A running command keeps every reply to the last entry: a refusal can come before the next request.
  const bool running = !m_Badge->isHidden();
  QStringList lines = m_AdaptiveFullWidth && !running ? QStringList{m_Lines.constLast()} : m_Lines;
  while (!fits(lines)) {
    if (lines.size() > 1) {
      lines.removeFirst();
      continue;
    }
    // One message too long for the strip: show its start; the log holds the rest.
    const QString whole = lines.constFirst();
    const auto start = [&whole](qsizetype length) { return QStringList{whole.left(length).trimmed() + QChar(0x2026)}; };
    qsizetype shown = 0, tooLong = whole.size();
    while (tooLong - shown > 1) {
      const qsizetype middle = (shown + tooLong) / 2;
      (fits(start(middle)) ? shown : tooLong) = middle;
    }
    fits(start(shown));
    return;
  }
}
void FloatingCommandBar::SetAdaptiveFullWidth(bool enabled) {
  if (m_AdaptiveFullWidth == enabled) return;
  m_AdaptiveFullWidth = enabled;
  m_Grip->setVisible(!enabled);
  m_SizeGrip->setVisible(!enabled);
  RefreshLogHeader();
  Place();
}
/// The compact log of a narrow window has one height, so its header does not offer to change it.
void FloatingCommandBar::RefreshLogHeader() {
  m_LogHeader->setCursor(m_AdaptiveFullWidth ? Qt::ArrowCursor : Qt::SizeVerCursor);
  m_LogHeader->setToolTip(m_AdaptiveFullWidth ? QString() : QString("Drag to change the height of the log"));
}
void FloatingCommandBar::Append(const QString& line) {
  if (line.startsWith("Block library — loaded ") && m_Transcript->toPlainText().contains(line))
    return;
  const bool backgroundInfo = line.startsWith("Block library — loaded ");
  m_Fade->stop(); m_Fade->targetObject()->setProperty("opacity", 1.0);
  m_Transcript->appendPlainText(line);
  if (backgroundInfo) {
    m_Recent->hide();
    Place();
    return;
  }
  if (!m_Badge->isHidden() && ReadLogLine(line).entered) {
    m_Lines.clear();  // the running command's replies start again after each entry
  } else if (m_Lines.isEmpty() || m_Lines.constLast() != line) {
    m_Lines.append(line);
    while (m_Lines.size() > 3) m_Lines.removeFirst();
  }
  m_Recent->setVisible(m_LogPanel->isHidden() && !m_Lines.isEmpty());
  findChild<QTimer*>("recentCommandTimer")->start(); Place();
}
void FloatingCommandBar::ToggleConsole() {
  if (isHidden()) show();
  m_LogPanel->setVisible(m_LogPanel->isHidden()); m_Recent->hide(); Place();
  RefreshGlyphs();
  if (!m_LogPanel->isHidden()) {
    m_Transcript->ensureCursorVisible();
    QTimer::singleShot(0, m_Transcript, [this] {
      m_Transcript->verticalScrollBar()->setValue(m_Transcript->verticalScrollBar()->maximum());
    });
  }
}
void FloatingCommandBar::ToggleVisible() { setVisible(isHidden()); if (isVisible()) { Place(); m_Input->setFocus(); } }
void FloatingCommandBar::RefreshGlyphs() {
  if (!m_Grip || !m_SizeGrip || !m_LogPanel) return;  // a style change during construction
  const qreal dpr = devicePixelRatioF();
  static_cast<QLabel*>(m_Grip)->setPixmap(CommandBarGlyph(CommandBarGlyphKind::DragGrip, dpr));
  static_cast<QLabel*>(m_SizeGrip)->setPixmap(CommandBarGlyph(CommandBarGlyphKind::ResizeGrip, dpr));
  findChild<QToolButton*>("commandOptions")->setIcon(QIcon(CommandBarGlyph(CommandBarGlyphKind::OptionsMenu, dpr)));
  findChild<QToolButton*>("commandHistoryToggle")->setIcon(QIcon(CommandBarGlyph(
      m_LogPanel->isHidden() ? CommandBarGlyphKind::HistoryShow : CommandBarGlyphKind::HistoryHide, dpr)));
  RefreshCommandIcon();
}

void FloatingCommandBar::RefreshCommandIcon() {
  m_Icon->setPixmap(m_IconName.isEmpty() ? CommandBarGlyph(CommandBarGlyphKind::Prompt, devicePixelRatioF())
                                         : CadCommandIcon("ribbon:" + m_IconName).pixmap(18, 18));
}

void FloatingCommandBar::changeEvent(QEvent* event) {
  // A theme switch restyles the bar; its drawn glyphs take the new theme's colour with it.
  if (event->type() == QEvent::StyleChange) {
    RefreshGlyphs();
    if (m_LogColors) m_LogColors->RefreshTheme();
  }
  QFrame::changeEvent(event);
}

bool FloatingCommandBar::event(QEvent* event) {
  // A screen with another scale factor needs the glyphs drawn again, or they turn blurry.
  if (event->type() == QEvent::DevicePixelRatioChange) RefreshGlyphs();
  return QFrame::event(event);
}

/// A command that starts logs what was typed and what it asks for; the prompt row says both, so the strip need not.
void FloatingCommandBar::DropOpeningRequest() {
  for (qsizetype i = m_Lines.size() - 1; i >= 0; --i) {
    if (!ReadLogLine(m_Lines.at(i)).entered) continue;
    m_Lines.remove(0, i + 1);
    break;
  }
  static const QRegularExpression request(QStringLiteral("^[A-Z0-9][A-Z0-9 ]* (?:\\x{2014}|-) (?:specify|select|pick|click|enter|type)\\b"));
  if (!m_Lines.isEmpty() && request.match(m_Lines.constLast()).hasMatch()) m_Lines.removeLast();
  if (m_Lines.isEmpty()) m_Recent->hide();
}

void FloatingCommandBar::SetPrompt(const Prompt& prompt) {
  QStringList parts{prompt.command, prompt.icon, prompt.instruction, prompt.notes, prompt.transparentBadge};
  for (const PromptChip& chip : prompt.options) parts << chip.html << chip.shortcut;
  const QString key = parts.join(QChar(0x1f));
  if (key == m_PromptKey) return;
  m_PromptKey = key;
  if (!prompt.command.isEmpty() && prompt.command != m_Badge->text()) DropOpeningRequest();
  m_Badge->setText(prompt.command);
  m_Badge->setVisible(!prompt.command.isEmpty());
  const bool hasTrans = !prompt.transparentBadge.isEmpty();
  m_TransparentSep->setVisible(hasTrans && !prompt.command.isEmpty());
  m_TransparentBadge->setText(prompt.transparentBadge);
  m_TransparentBadge->setVisible(hasTrans);
  m_IconName = prompt.icon;
  RefreshCommandIcon();
  m_PromptLayout->Clear();
  const auto add = [this](QWidget* widget) { m_PromptLayout->addWidget(widget); widget->show(); };
  const auto addText = [&](const char* name, const QString& html) {
    if (html.isEmpty()) return;
    auto* label = new PromptText(html, m_PromptRow);
    label->setObjectName(name);
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    add(label);
  };
  addText("commandInstruction", prompt.instruction);
  for (const PromptChip& chip : prompt.options)
    add(new PromptChipLabel(chip, m_PromptRow, [this, shortcut = chip.shortcut] { if (optionSelected) optionSelected(shortcut); }));
  addText("commandNotes", prompt.notes);
  m_PromptRow->setVisible(m_PromptLayout->count() > 0);
  Place();
}
// An ignored Return from QLineEdit must stop here rather than reaching the viewport's
// repeat/finish-command handler and submitting a second, empty command.
void FloatingCommandBar::keyPressEvent(QKeyEvent* event) { event->accept(); }

void FloatingCommandBar::enterEvent(QEnterEvent* event) {
  if (refreshViewportCursor) refreshViewportCursor();
  QFrame::enterEvent(event);
}

void FloatingCommandBar::leaveEvent(QEvent* event) {
  if (refreshViewportCursor) refreshViewportCursor();
  QFrame::leaveEvent(event);
}

void FloatingCommandBar::mouseMoveEvent(QMouseEvent* event) {
  if (refreshViewportCursor) refreshViewportCursor();
  QFrame::mouseMoveEvent(event);
}

bool FloatingCommandBar::eventFilter(QObject* watched, QEvent* event) {
  if (watched == parentWidget() && event->type() == QEvent::Resize) Place();
  if (watched == m_Input && (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
    // The whole card shows the focus; the input has no box of its own inside it.
    m_Card->setProperty("focused", event->type() == QEvent::FocusIn);
    m_Card->style()->unpolish(m_Card); m_Card->style()->polish(m_Card);
  }
  if (watched == m_LogHeader && !m_AdaptiveFullWidth) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
      m_Dragging = true; m_DragStart = mouse->globalPosition().toPoint(); m_StartLogHeight = m_Transcript->height(); return true;
    }
    if (event->type() == QEvent::MouseMove && m_Dragging) {
      m_LogHeight = std::max(84, m_StartLogHeight + m_DragStart.y() - mouse->globalPosition().toPoint().y());
      Place(); return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && m_Dragging) {
      m_Dragging = false; m_LogHeight = m_Transcript->height();
      QSettings settings; settings.setValue("editor/commandLogHeight", m_LogHeight); return true;
    }
  }
  if (watched == m_Grip || watched == m_SizeGrip) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto* mouse = static_cast<QMouseEvent*>(event); if (mouse->button() != Qt::LeftButton) return false;
      m_Dragging = true; m_DragStart = mouse->globalPosition().toPoint(); m_StartX = x(); m_StartWidth = width(); return true;
    }
    if (event->type() == QEvent::MouseMove && m_Dragging) {
      const int delta = static_cast<QMouseEvent*>(event)->globalPosition().toPoint().x() - m_DragStart.x();
      if (watched == m_SizeGrip) m_PreferredWidth = std::clamp(m_StartWidth + delta, 320, std::max(320, parentWidget()->width() - 24));
      else m_Anchor = std::clamp(double(m_StartX + delta - 12) / std::max(1, parentWidget()->width() - width() - 24), 0.0, 1.0);
      Place(); return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && m_Dragging) {
      m_Dragging = false; QSettings settings; settings.setValue("editor/commandWidth", m_PreferredWidth); settings.setValue("editor/commandAnchor", m_Anchor); return true;
    }
  }
  return QFrame::eventFilter(watched, event);
}
