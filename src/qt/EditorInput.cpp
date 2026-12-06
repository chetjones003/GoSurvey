#include "EditorWindow.hpp"
#include "QtAccent.hpp"
#include "EditorViewport.hpp"
#include "EditorChrome.hpp"
#include "CadSnap.hpp"
#include "UserPrefs.hpp"
#include "WikiHelp.hpp"
#include <GoSurvey/UI/CommandBar.hpp>
#include <QApplication>
#include <QAbstractSpinBox>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QStandardItemModel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QListWidget>
#include <QSplitter>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextEdit>
#include <QTextBrowser>
#include <QTextDocumentFragment>
#include <QStyle>
#include <QRegularExpression>
#include <QUrl>
#include <QColor>
#include <QToolButton>
#include <QVBoxLayout>
#include <QCursor>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace {

/// What F1 should document for the widget under the cursor: a ribbon/menu action's command route
/// and tooltip, or a plain widget's tooltip (status-bar toggles).
struct HelpHoverTopic {
  QString command;
  QString tooltip;
};

HelpHoverTopic HelpTopicForAction(const QAction* action) {
  if (!action) return {};
  return {action->property("ribbonCommand").toString(), action->toolTip()};
}

HelpHoverTopic HelpTopicForWidget(QWidget* widget) {
  for (QWidget* w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget()) {
    if (auto* button = qobject_cast<QToolButton*>(w); button && button->defaultAction())
      return HelpTopicForAction(button->defaultAction());
    if (!w->toolTip().isEmpty()) return {{}, w->toolTip()};
  }
  return {};
}

}  // namespace

namespace {

/// The widest the dynamic input's text lines grow before they wrap.
constexpr int kDynamicPromptWidth = 380;

/// A step prompt read into the one shape the dynamic input shows. Commands write their prompts in
/// several dialects ("LINE: First point — click or X,Y | ESC cancel", "Specify origin of UCS or
/// [Named/World] <World>:", "new total length:"); the command line keeps the raw text, and the
/// cursor shows this tidy form so every command's prompt looks the same.
struct DynamicPromptView {
  QString command;      ///< the command it belongs to, upper case
  QString instruction;  ///< what to do now, sentence case, without a trailing colon
  QString defaultValue; ///< what a blank Enter takes, when the prompt names it
  QStringList options;  ///< rich text, one per keyword option, keys emphasised
  QStringList notes;    ///< rich text, key hints and remarks
};

QString TidyPromptPiece(QString text) {
  text.replace("ESC", "Esc");
  text = text.simplified();
  while (!text.isEmpty() && QString(":;,.|/—-").contains(text.back())) text.chop(1);
  while (!text.isEmpty() && QString(":;,|/—-=").contains(text.front())) text.remove(0, 1);
  text = text.trimmed();
  if (!text.isEmpty() && text.front().isLower()) text.front() = text.front().toUpper();
  return text;
}

/// True for a piece that only says how a point may be given (click, X,Y, @dx,dy): the fields
/// beside it already say that.
bool IsPointEntryNoise(const QString& piece) {
  static const QRegularExpression tokens(
      R"((?i)@\s*from\s+[a-z ]+|@dx,dy(\s+from\s+base)?|x,y(,z)?|\b(easting|northing)\b|\bon (the )?(ray|line)\b|\b[xyz]\b|\b(click|pick|type|or)\b|[/|,;()]|\s+)");
  return QString(piece).remove(tokens).isEmpty();
}

/// `(click, X,Y or @dx,dy)`: a bracketed aside that only says how to give a point.
QString RemovePointEntryAsides(QString text) {
  static const QRegularExpression aside(R"(\s*\(([^()]*)\))");
  for (auto match = aside.match(text); match.hasMatch();) {
    if (IsPointEntryNoise(match.captured(1))) {
      text.remove(match.capturedStart(), match.capturedLength());
      match = aside.match(text, match.capturedStart());
    } else {
      match = aside.match(text, match.capturedEnd());
    }
  }
  return text;
}

QString LowerFirst(QString text) {
  if (!text.isEmpty()) text.front() = text.front().toLower();
  return text;
}

QString TitleKeyword(const QString& word) {
  // `CLOSE` reads as a shout; `Close` is the same keyword, and typing is case-insensitive. Short
  // capitals are acronyms (`UCS`, `3P`) and stay as they are.
  static const QRegularExpression capitals("^[A-Z]+$");
  if (word.size() > 3 && capitals.match(word).hasMatch()) return word.front() + word.mid(1).toLower();
  return word;
}

/// What clicking an option submits: its leading capitals and digits (`Radius`→`R`, `No trim`→`N`).
QString OptionShortcut(const QString& word) {
  return QString::fromStdString(cmdbar::VariantShortcut(word.toUtf8().toStdString()));
}

/// Takes every `[...]` option out of \p piece, appending each to \p out, and returns what is left.
/// With \p links, each option is a link whose target is the text it submits.
QString TakeOptions(QString piece, QStringList& out, const QString& keyColor, bool links) {
  static const QRegularExpression bracket(R"(\[([^\]]+)\]([A-Za-z]*))");
  QString shortcut;
  const auto key = [&](const QString& text) {
    const QString style = QString("color:%1; font-weight:700; text-decoration:none;").arg(keyColor);
    return links ? QString("<a href=\"%1\" style=\"%2\">%3</a>").arg(shortcut.toHtmlEscaped(), style, text.toHtmlEscaped())
                 : QString("<span style=\"%1\">%2</span>").arg(style, text.toHtmlEscaped());
  };
  // `[T] — pick cutting edges instead`, `[R]eference = two-point ref length`: the words up to the next
  // option describe this one. Returns where the description ends.
  static const QRegularExpression tiedByMark(R"(^\s*(=|—)\s*)");
  const auto describe = [&](int end, const QString& word, QString& description) {
    const int next = piece.indexOf('[', end);
    description = TidyPromptPiece(piece.mid(end, next < 0 ? -1 : next - end));
    if (description.startsWith("For ", Qt::CaseInsensitive)) description = description.mid(4);
    if (description.left(4).compare(word.left(4), Qt::CaseInsensitive) == 0) description.clear();
    return next < 0 ? static_cast<int>(piece.size()) : next;
  };
  const auto withDescription = [](const QString& option, const QString& description) {
    return description.isEmpty() ? option : option + " " + LowerFirst(description).toHtmlEscaped();
  };
  QString rest;
  int from = 0;
  for (auto match = bracket.match(piece); match.hasMatch(); match = bracket.match(piece, from)) {
    rest += piece.mid(from, match.capturedStart() - from);
    const QString inner = match.captured(1).trimmed();
    const QString suffix = match.captured(2);
    int end = match.capturedEnd();
    QString description;
    if (inner.contains('/')) {
      for (const auto& word : inner.split('/', Qt::SkipEmptyParts)) {
        shortcut = OptionShortcut(word.trimmed());
        out << key(TitleKeyword(word.trimmed()));
      }
    } else if (!suffix.isEmpty()) {
      shortcut = inner;
      if (tiedByMark.match(piece.mid(end)).hasMatch()) end = describe(end, inner + suffix, description);
      out << withDescription(key(inner) + suffix.toHtmlEscaped(), description);
    } else {
      // The same shortcut the command line's tested option parser gives: `[Undo]` submits `U`.
      shortcut = OptionShortcut(inner);
      const QString word = TitleKeyword(inner);
      end = describe(end, word, description);
      out << withDescription(key(word), description);
    }
    from = end;
  }
  rest += piece.mid(from);
  return rest;
}

/// `Enter done`, `blank Enter cancels`, `Ctrl+Enter or click outside to place`: a key and what it does.
bool TakeKeyHint(const QString& piece, QStringList& out) {
  static const QRegularExpression hint(
      R"(^(?i)(blank enter|ctrl\+enter|ctrl\+click|shift\+click|enter|tab|esc)\b(?:\s*(?:or|/)\s*esc\b)?\s*(?:=|—|-|:)?\s*(?:to\s+|for\s+|when\s+)?(.*)$)");
  const auto match = hint.match(piece);
  if (!match.hasMatch()) return false;
  QString keyName = match.captured(1);
  keyName = keyName.compare("blank enter", Qt::CaseInsensitive) == 0 ? "Enter" : keyName;
  for (const char* name : {"Enter", "Tab", "Esc"})
    if (keyName.compare(QLatin1String(name), Qt::CaseInsensitive) == 0) keyName = name;
  const QString action = LowerFirst(TidyPromptPiece(match.captured(2)));
  out << QString("<b>%1</b>%2").arg(keyName.toHtmlEscaped(), action.isEmpty() ? QString() : " " + action.toHtmlEscaped());
  return true;
}

DynamicPromptView ReadDynamicPrompt(const QString& raw, const QString& fallbackCommand, const QString& keyColor,
                                     bool links = false) {
  DynamicPromptView view;
  QString text = raw.trimmed();
  // `LINE: …`, `CIRCLE (3P): …`, `ROTATE ref: …`, `SECTION — …`: a leading command name in capitals.
  // The badge names the command alone; a qualifier after it (`bearing pick`, `(3P)`) is not its name.
  static const QRegularExpression commandPrefix(
      R"(^([A-Z][A-Z0-9/]+)(?:(?:\s+[A-Za-z0-9()]+){0,3}\s*:\s+|\s+—\s+))");
  if (const auto match = commandPrefix.match(text); match.hasMatch()) {
    view.command = match.captured(1);
    text = text.mid(match.capturedEnd());
  } else {
    view.command = fallbackCommand;
  }
  text = RemovePointEntryAsides(text);
  // Pieces are split at `|`, `;` and sentence ends (`… when done. ESC cancels.`).
  static const QRegularExpression pieceBreak(R"(\s+\|\s+|;\s+|\.\s+(?=[A-Z]))");
  QStringList pieces = text.split(pieceBreak, Qt::SkipEmptyParts);
  if (!pieces.isEmpty()) {
    // `First point — click or X,Y`: the instruction, then a remark. Later pieces keep their dashes,
    // which tie an option to what it does (`[T] — pick cutting edges`).
    // `Select objects, ENTER to continue` carries its key hint in the same piece.
    static const QRegularExpression headBreak(R"(\s+—\s+|,\s+(?=(?i)enter\b))");
    const QStringList head = pieces.takeFirst().split(headBreak, Qt::SkipEmptyParts);
    pieces = head + pieces;
  }
  static const QRegularExpression trailingDefault(R"(\s*<([^<>]*)>\s*:?\s*$)");
  // `ESC cancel`, `Enter/ESC`: the same for every command, so not worth a line. `ESC back to the
  // window` says something, and stays as a key hint.
  static const QRegularExpression escPiece(
      R"(^(?i)(enter\s*(or|/)\s*)?esc\b\s*(=|—|-|:)?\s*(to\s+)?(cancels?|quit|exit|abort)?(\s+pick)?\s*\.?$)");
  static const QRegularExpression typedPoint(R"((?i)\s+(or\s+)?(type\s+)?x,y(,z)?\b.*$)");
  static const QRegularExpression trailingOr(R"((?i)\s+or\s*$)");
  for (int i = 0; i < pieces.size(); ++i) {
    QString piece = pieces[i];
    if (const auto match = trailingDefault.match(piece); match.hasMatch()) {
      if (view.defaultValue.isEmpty()) view.defaultValue = match.captured(1).trimmed();
      piece.truncate(match.capturedStart());
    }
    if (escPiece.match(piece).hasMatch()) continue;
    if (i == 0) {
      piece = TakeOptions(piece, view.options, keyColor, links);
      piece.remove(typedPoint);
      piece.remove(trailingOr);
      // `Next: click`: a lower-case lead word whose remainder only says how to give the point.
      if (const int colon = piece.indexOf(": "); colon > 0 && IsPointEntryNoise(piece.mid(colon + 2)))
        piece.truncate(colon);
      view.instruction = TidyPromptPiece(piece);
      if (IsPointEntryNoise(view.instruction)) view.instruction.clear();
      continue;
    }
    if (IsPointEntryNoise(piece)) continue;
    if (TakeKeyHint(piece, view.notes)) continue;
    const QString rest = TidyPromptPiece(TakeOptions(piece, view.options, keyColor, links));
    if (!rest.isEmpty() && !IsPointEntryNoise(rest)) view.notes << rest.toHtmlEscaped();
  }
  return view;
}

/// The instruction a prompt shows when its own text gives none worth reading. The raw text would only
/// repeat the options and notes already shown beside it.
void FillInstruction(DynamicPromptView& view, bool pointEntry) {
  if (view.instruction.compare("Next", Qt::CaseInsensitive) == 0) view.instruction = "Next point";
  if (!view.instruction.isEmpty()) return;
  view.instruction = pointEntry ? QString("Specify a point")
                   : !view.options.isEmpty() ? QString("Choose an option") : QString("Type a value");
}

/// True for a default short enough to name in the input's placeholder (`5.000`, `World`), not a
/// remark (`accept origin only`) or a summary of settings (`D1=0.500, D2=0.500, Trim`).
bool IsShortDefault(const QString& value) {
  static const QRegularExpression wordy(R"([\s,=])");
  return !value.isEmpty() && value.size() <= 16 && !wordy.match(value).hasMatch();
}

QString MutedTextColor(bool dark) { return dark ? "#93a1ad" : "#66727e"; }

QString OptionSeparator(bool dark) {
  return QString("<span style=\"color:%1;\">&nbsp;&nbsp;&middot;&nbsp;&nbsp;</span>").arg(MutedTextColor(dark));
}

}  // namespace

void EditorWindow::BuildDraftingInput() {
  const auto mode = [this](const char* name, const char* label, int key, bool AppCommandState::*member) {
    auto* button = new QToolButton(this);
    button->setObjectName(name); button->setText(label); button->setCheckable(true);
    button->setProperty("draftingMode", true);
    button->setToolTip(QString("%1 (F%2)").arg(label).arg(key - Qt::Key_F1 + 1));
    button->setProperty("draftingKey", key);
    statusBar()->addPermanentWidget(button);
    connect(button, &QToolButton::clicked, this, [this, member](bool on) {
      m_State.*member = on;
      if (on && member == &AppCommandState::orthoMode) m_State.polarMode = false;
      if (on && member == &AppCommandState::polarMode) m_State.orthoMode = false;
      Refresh();
    });
    return button;
  };
  mode("draftOrtho", "ORTHO", Qt::Key_F8, &AppCommandState::orthoMode);
  auto* polar = mode("draftPolar", "POLAR", Qt::Key_F10, &AppCommandState::polarMode);
  mode("draftOsnap", "OSNAP", Qt::Key_F3, &AppCommandState::objectSnapEnabled);
  mode("draft3dSnap", "3D OSNAP", Qt::Key_F4, &AppCommandState::objectSnap3dEnabled);
  polar->setContextMenuPolicy(Qt::CustomContextMenu);
  polar->setToolTip("Polar tracking (F10). Right-click for increment and additional angles.");
  connect(polar, &QWidget::customContextMenuRequested, this, [this] { ShowPolarSettings(); });
  m_Viewport->snapMenuRequested = [this](const QPoint& position) { ShowSnapOverride(position); };
  m_Viewport->submitLockedInput = [this] { return SubmitDraftingInput(true); };

  m_DynamicInput = new QFrame(m_Viewport);
  m_DynamicInput->setObjectName("dynamicInput");
  auto* layout = new QVBoxLayout(m_DynamicInput);
  layout->setContentsMargins(8, 6, 8, 7); layout->setSpacing(5);
  // The header names the command and says what it wants, the same way for every command.
  auto* header = new QHBoxLayout; header->setSpacing(7); layout->addLayout(header);
  m_DynamicCommand = new QLabel(m_DynamicInput);
  m_DynamicCommand->setObjectName("dynamicCommand");
  header->addWidget(m_DynamicCommand, 0, Qt::AlignTop);
  m_DynamicPrompt = new QLabel(m_DynamicInput);
  m_DynamicPrompt->setObjectName("dynamicPrompt");
  m_DynamicPrompt->setTextFormat(Qt::RichText);
  m_DynamicPrompt->setWordWrap(true); m_DynamicPrompt->setMaximumWidth(kDynamicPromptWidth);
  header->addWidget(m_DynamicPrompt, 1);
  m_DynamicFieldRow = new QWidget(m_DynamicInput);
  auto* row = new QHBoxLayout(m_DynamicFieldRow);
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(4);
  layout->addWidget(m_DynamicFieldRow);
  for (int i = 0; i < 3; ++i) {
    m_DynamicLabels[i] = new QLabel(m_DynamicInput);
    m_DynamicLabels[i]->setObjectName("dynamicFieldLabel");
    m_DynamicFields[i] = new QLineEdit(m_DynamicInput);
    m_DynamicFields[i]->setObjectName(QString("dynamicField%1").arg(i));
    m_DynamicFields[i]->setMinimumWidth(65); m_DynamicFields[i]->setMaximumWidth(145);
    if (i > 0) row->addSpacing(6);
    row->addWidget(m_DynamicLabels[i]); row->addWidget(m_DynamicFields[i]);
    connect(m_DynamicFields[i], &QLineEdit::textEdited, this, [this, i](const QString& text) {
      if (m_DynamicGeometry.pointEntry) {
        dyninput::EditText(m_DynamicGroup, i, text.toUtf8().toStdString());
        RefreshDraftingInput();
        UpdateCommandLineFromDraftingInput();
        if (m_DynamicGroup.requestFocus >= 0) {
          const int slot = m_DynamicGroup.requestFocus;
          m_DynamicGroup.requestFocus = -1;
          m_DynamicFields[slot]->setFocus(); m_DynamicFields[slot]->selectAll();
        }
      } else {
        const QSignalBlocker block(m_Command);
        m_Command->setText(text);
      }
    });
    connect(m_DynamicFields[i], &QLineEdit::returnPressed, this, [this] { SubmitDraftingInput(); });
  }
  row->addStretch(1);  // the fields stay at the left when the header is the wider line
  for (auto** label : {&m_DynamicOptions, &m_DynamicNotes}) {
    *label = new QLabel(m_DynamicInput);
    (*label)->setTextFormat(Qt::RichText);
    layout->addWidget(*label);
  }
  m_DynamicOptions->setObjectName("dynamicOptions");
  m_DynamicNotes->setObjectName("dynamicNotes");
  // REQ-501.2: the alignment readout is a line of the same dynamic input, not a second cursor UI.
  m_DynamicAlignment = new QLabel(m_DynamicInput);
  m_DynamicAlignment->setObjectName("dynamicAlignmentReadout");
  m_DynamicAlignment->hide();
  layout->addWidget(m_DynamicAlignment);
  m_DynamicInput->hide();
}

bool EditorWindow::DynamicInputAcceptsInput() const {
  return m_DynamicInput != nullptr && m_DynamicInput->isVisible() && m_DynamicInputForCommand;
}

void EditorWindow::ResetDraftingInput() {
  m_DynamicReset = true;
  for (auto& field : m_DynamicGroup.f) field = {};
  m_Viewport->draftCorner.reset();
}

void EditorWindow::UpdateDraftingInputFromCommandLine(const QString& text) {
  if (!DynamicInputAcceptsInput()) return;
  if (m_DynamicGeometry.pointEntry) {
    // Rebuild from the complete value so cumulative edits do not append duplicate mode transitions.
    dyninput::Reset(m_DynamicGroup, m_DynamicGeometry.initialMode, m_DynamicGeometry.showZ);
    dyninput::EditText(m_DynamicGroup, 0, text.toUtf8().toStdString());
    m_DynamicGroup.requestFocus = -1;
  } else if (m_DynamicFields[0]) {
    const QSignalBlocker block(m_DynamicFields[0]);
    m_DynamicFields[0]->setText(text);
  }
  RefreshDraftingInput();
}

QString EditorWindow::DraftingInputText() const {
  if (!m_DynamicGeometry.pointEntry) return m_DynamicFields[0]->text();
  const auto live = CadDynInputLive(m_State, m_DynamicGeometry, m_DynamicGroup.mode,
      m_DynamicCursor.x, m_DynamicCursor.y, m_DynamicCursor.z);
  QString text = QString::fromStdString(
      dyninput::Compose(m_DynamicGroup, live, m_DynamicGeometry.directDistance));
  const bool locked = std::any_of(m_DynamicGroup.f.begin(), m_DynamicGroup.f.end(),
      [](const dyninput::Field& field) { return field.locked; });
  if (m_DynamicGeometry.ucsPolar && locked) {
    // UCS axis prompts measure from their pending origin, not the command's ordinary @ base.
    bool distanceOk = true, angleOk = true;
    const double distance = m_DynamicGroup.f[0].locked
        ? QString::fromStdString(m_DynamicGroup.f[0].text).toDouble(&distanceOk) : live.v[0];
    const double angle = m_DynamicGroup.f[1].locked
        ? 90.0 - QString::fromStdString(m_DynamicGroup.f[1].text).toDouble(&angleOk) : live.v[1];
    if (distanceOk && angleOk && std::isfinite(distance) && std::isfinite(angle)) {
      const double radians = angle * 3.14159265358979323846 / 180.0;
      const auto world = ray3d::Add(m_DynamicGeometry.baseWorld,
          ucs::UcsVectorToWorld(m_State.activeUcs,
              {distance * std::cos(radians), distance * std::sin(radians), 0}));
      const auto point = ucs::WorldToUcs(m_State.activeUcs, world);
      text = QString("%1,%2,%3").arg(point.x, 0, 'g', 17).arg(point.y, 0, 'g', 17).arg(point.z, 0, 'g', 17);
    }
  }
  return text;
}

QString EditorWindow::DraftingInputDisplayText() const {
  if (!m_DynamicGeometry.pointEntry || !dyninput::IsPolar(m_DynamicGroup.mode))
    return DraftingInputText();

  const auto& distanceField = m_DynamicGroup.f[0];
  const auto& angleField = m_DynamicGroup.f[1];
  if (!distanceField.locked && !angleField.locked) return {};
  if (m_DynamicGeometry.directDistance && distanceField.locked && !angleField.locked)
    return QString::fromStdString(distanceField.text).trimmed();

  const auto live = CadDynInputLive(m_State, m_DynamicGeometry, m_DynamicGroup.mode,
      m_DynamicCursor.x, m_DynamicCursor.y, m_DynamicCursor.z);
  const QString distance = distanceField.locked
      ? QString::fromStdString(distanceField.text).trimmed()
      : QString::number(live.v[0], 'f', m_State.displayLinearPrecision);
  const double liveAngle = std::fmod(450.0 - live.v[1], 360.0);
  const QString angle = angleField.locked
      ? QString::fromStdString(angleField.text).trimmed()
      : QString::number(liveAngle, 'f', m_State.displayLinearPrecision);
  const QString relative = dyninput::IsRelative(m_DynamicGroup.mode) ? "@" : "";
  return relative + distance + "<" + angle;
}

void EditorWindow::UpdateCommandLineFromDraftingInput() {
  if (!DynamicInputAcceptsInput()) return;
  const QString text = DraftingInputDisplayText();
  if (m_Command->text() == text) return;
  m_Command->setText(text);
}

void EditorWindow::RefreshDraftingInput(const QString& hint) {
  if (!m_DynamicInput) return;
  const auto previousCorner = std::exchange(m_Viewport->draftCorner, std::nullopt);
  for (const auto& entry : {std::pair{"draftOrtho", m_State.orthoMode}, {"draftPolar", m_State.polarMode},
                           {"draftOsnap", m_State.objectSnapEnabled}, {"draft3dSnap", m_State.objectSnap3dEnabled}}) {
    auto* button = findChild<QToolButton*>(entry.first);
    const QSignalBlocker block(button); button->setChecked(entry.second);
  }
  auto prompt = CadDynInputPromptFor(m_State);
  if (prompt.ucsPolar) {
    prompt.haveBase = true; prompt.baseWorld = prompt.ucsPolarBase;
    prompt.initialMode = dyninput::Mode::RelativePolar;
  }
  if (m_DynamicReset || (!hint.isEmpty() && hint != m_DynamicHint) ||
      prompt.initialMode != m_DynamicGroup.initial) {
    dyninput::Reset(m_DynamicGroup, prompt.initialMode, prompt.showZ);
    m_DynamicReset = false;
  }
  if (!hint.isEmpty()) m_DynamicHint = hint;
  m_DynamicGeometry = prompt;
  m_DynamicGroup.showZ = prompt.showZ;
  const bool active = m_State.activeDrawingIdx > 0 && m_State.active != AppCommandState::Kind::None &&
      m_State.active != AppCommandState::Kind::Pan && m_State.active != AppCommandState::Kind::Orbit;
  const auto* angSt = stepengine::ActiveSegmentAngleState(m_State);
  const bool bearingPickAwaitingCommand =
      angSt && angSt->pickPhase == stepengine::SegmentAnglePickPhase::WaitAdjustOrCommit;
  if (bearingPickAwaitingCommand && m_DynamicInput->isVisible()) m_Command->clear();
  // REQ-501.2: near an alignment, a point being entered or a grip being dragged reads its station, offset and bearing.
  const QString readout = QString::fromUtf8(m_State.alignmentCursorReadout.c_str());
  const bool gripDrag = m_State.activeDrawingIdx > 0 && m_State.entityGripMoveActive;
  const bool showReadout = !readout.isEmpty() && ((active && !bearingPickAwaitingCommand && prompt.pointEntry) || gripDrag);
  const bool showCommandInput = active && !bearingPickAwaitingCommand;
  m_DynamicInputForCommand = showCommandInput;
  m_DynamicInput->setVisible(showCommandInput || showReadout);
  m_DynamicAlignment->setVisible(showReadout);
  if (showReadout && m_DynamicAlignment->text() != readout) m_DynamicAlignment->setText(readout);
  // Civil 3D shows the readout alone as a light tooltip in both themes; inside a command's card it is a line.
  if (m_DynamicInput->property("readoutOnly").toBool() != !showCommandInput) {
    m_DynamicInput->setProperty("readoutOnly", !showCommandInput);
    for (QWidget* styled : std::initializer_list<QWidget*>{m_DynamicInput, m_DynamicAlignment}) {
      styled->style()->unpolish(styled); styled->style()->polish(styled);
    }
  }
  if (!showCommandInput && !showReadout) return;
  if (!showCommandInput) {  // a grip drag with no command: the readout alone, beside the cursor
    for (QWidget* part : std::initializer_list<QWidget*>{m_DynamicCommand, m_DynamicPrompt, m_DynamicFieldRow,
                                                          m_DynamicOptions, m_DynamicNotes})
      part->hide();
    m_DynamicPromptKey.clear();  // the card's lines come back with the next command
    m_DynamicInput->adjustSize();
    const QPoint at = m_Viewport->CursorPosition();
    m_DynamicInput->move(std::clamp(at.x() + 20, 0, std::max(0, m_Viewport->width() - m_DynamicInput->width())),
        std::clamp(at.y() + 24, 0, std::max(0, m_Viewport->height() - m_DynamicInput->height() - 85)));
    m_DynamicInput->raise();
    return;
  }
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QString muted = MutedTextColor(dark);
  const QString separator = OptionSeparator(dark);
  // This runs on every cursor move; read the prompt and size its lines only when the prompt changes.
  const QString command = QString::fromLatin1(AppCommandState::KindName(m_State.active));
  const QString promptKey = m_DynamicHint + QChar(0x1f) + command + QChar(0x1f) + QChar(dark ? 'd' : 'l') +
                            QChar(prompt.pointEntry ? 'p' : 'v') + QString::number(m_Viewport->width());
  // A wrapped label sizes itself narrower than its text; wrap only a line that will not fit in \p width.
  const auto fit = [](QLabel* label, const QString& html, int width) {
    label->setVisible(!html.isEmpty());
    if (label->text() != html) label->setText(html);
    QFont bold = label->font(); bold.setBold(true);
    const bool wrap =
        QFontMetrics(bold).horizontalAdvance(QTextDocumentFragment::fromHtml(html).toPlainText()) + 6 > width;
    label->setWordWrap(wrap);
    if (wrap) label->setFixedWidth(width);
    else { label->setMinimumWidth(0); label->setMaximumWidth(QWIDGETSIZE_MAX); }
  };
  if (promptKey != m_DynamicPromptKey) {
    m_DynamicPromptKey = promptKey;
    m_DynamicPrompt->show();
    DynamicPromptView view = ReadDynamicPrompt(m_DynamicHint, command, QtAccentFor(dark).strong);
    FillInstruction(view, prompt.pointEntry);
    m_DynamicDefault = view.defaultValue;
    m_DynamicCommand->setVisible(!view.command.isEmpty());
    m_DynamicCommand->setText(view.command);
    // The card stays inside a narrow viewport: its lines take what is left after its frame and margins,
    // and the instruction what is left beside the badge.
    const QMargins frame = m_DynamicInput->layout()->contentsMargins();
    const int lineWidth = std::clamp(m_Viewport->width() - frame.left() - frame.right() - 4, 120, kDynamicPromptWidth);
    const int badge = view.command.isEmpty() ? 0 : m_DynamicCommand->sizeHint().width() + 7;
    fit(m_DynamicPrompt, view.instruction.toHtmlEscaped() + (view.defaultValue.isEmpty() ? QString()
        : QString("&nbsp;<span style=\"color:%1; font-weight:400;\">&lt;%2&gt;</span>").arg(muted, view.defaultValue.toHtmlEscaped())),
        std::max(120, lineWidth - badge));
    fit(m_DynamicOptions, view.options.join(separator), lineWidth);
    fit(m_DynamicNotes, view.notes.join(separator), lineWidth);
  }
  // Every prompt that takes a typed value shows its box at the cursor, not only point prompts.
  const auto stepKind = m_State.activeSession ? m_State.activeSession->currentStep(m_State).kind
                                              : stepengine::StepKind::Custom;
  const bool valueStep = stepKind == stepengine::StepKind::Distance || stepKind == stepengine::StepKind::Angle ||
      stepKind == stepengine::StepKind::Text || stepKind == stepengine::StepKind::KeywordOptions;
  const int count = prompt.pointEntry ? dyninput::FieldCount(m_DynamicGroup)
                                      : (valueStep || !m_Command->text().isEmpty() ? 1 : 0);
  m_DynamicFieldRow->setVisible(count > 0);
  const auto live = CadDynInputLive(m_State, prompt, m_DynamicGroup.mode,
      m_DynamicCursor.x, m_DynamicCursor.y, m_DynamicCursor.z);
  // RECT's preview draws the typed size rather than the cursor, so Enter holds no surprise.
  if (ray3d::Vec3 corner{}; CadDynInputTypedCorner(m_State, prompt, m_DynamicGroup, live, &corner))
    m_Viewport->draftCorner = ray3d::Vec3{corner.x - m_State.drawing.worldDocumentOriginX,
        corner.y - m_State.drawing.worldDocumentOriginY, corner.z};
  if (m_Viewport->draftCorner || previousCorner) m_Viewport->update();
  for (int i = 0; i < 3; ++i) {
    auto* edit = m_DynamicFields[i];
    const QString valueLabel = stepKind == stepengine::StepKind::Distance ? QString("Distance")
        : stepKind == stepengine::StepKind::Angle ? QString("Angle") : QString();
    edit->setVisible(i < count);
    m_DynamicLabels[i]->setVisible(i < count && (prompt.pointEntry || !valueLabel.isEmpty()));
    if (i >= count) continue;
    // A live value follows the cursor and reads quieter than one the user typed, which is held.
    const bool locked = prompt.pointEntry && m_DynamicGroup.f[i].locked;
    const bool following = prompt.pointEntry && !locked;
    if (edit->property("locked").toBool() != locked || edit->property("live").toBool() != following) {
      edit->setProperty("locked", locked); edit->setProperty("live", following);
      edit->style()->unpolish(edit); edit->style()->polish(edit);
    }
    const QString placeholder = prompt.pointEntry ? QString() : m_DynamicDefault;
    if (edit->placeholderText() != placeholder) edit->setPlaceholderText(placeholder);
    QString text = m_Command->text();
    if (!prompt.pointEntry) m_DynamicLabels[i]->setText(valueLabel);
    if (prompt.pointEntry) {
      m_DynamicLabels[i]->setText(QString::fromUtf8(dyninput::Label(m_DynamicGroup, i).c_str()));
      const auto& field = m_DynamicGroup.f[i];
      double value = dyninput::ShownValue(m_DynamicGroup, live, i);
      if (dyninput::IsPolar(m_DynamicGroup.mode) && i == 1) value = std::fmod(450.0 - value, 360.0);
      text = field.locked ? QString::fromUtf8(field.text.c_str())
                          : QString::number(value, 'f', m_State.displayLinearPrecision);
    }
    if (edit->text() != text) {
      const QSignalBlocker block(edit); edit->setText(text);
      if (edit->hasFocus() && prompt.pointEntry && !m_DynamicGroup.f[i].locked) edit->selectAll();
    }
    edit->setFixedWidth(std::clamp(edit->fontMetrics().horizontalAdvance(text.isEmpty() ? placeholder : text) + 22,
                                   prompt.pointEntry ? 65 : 90, 145));
  }
  m_DynamicInput->adjustSize();
  // Stay inside the drawing even when the pointer is near its right/bottom edge.
  const QPoint cursor = m_Viewport->CursorPosition();
  m_DynamicInput->move(std::clamp(cursor.x() + 20, 0, std::max(0, m_Viewport->width() - m_DynamicInput->width())),
      std::clamp(cursor.y() + 24, 0, std::max(0, m_Viewport->height() - m_DynamicInput->height() - 85)));
  m_DynamicInput->raise();
}

void EditorWindow::RefreshCommandBarPrompt(const QString& hint) {
  const QString running = QString::fromLatin1(AppCommandState::KindName(m_State.active));
  const bool pointEntry = CadDynInputPromptFor(m_State).pointEntry;
  // The placeholder says what this step takes, not the same line for every state.
  const auto setPlaceholder = [this](const QString& text) {
    if (m_Command->placeholderText() != text) m_Command->setPlaceholderText(text);
  };
  if (hint.trimmed().isEmpty()) {
    m_CommandBar->SetPrompt(running, {});
    setPlaceholder(running.isEmpty() ? QString("Type a command") : pointEntry ? QString("Pick or type a point")
                                                                              : QString("Type a value"));
    return;
  }
  // The same reading as the cursor's prompt, with each option a link that submits it.
  const bool dark = !qApp->property("cadLightTheme").toBool();
  DynamicPromptView view = ReadDynamicPrompt(hint, running, QtAccentFor(dark).strong, /*links=*/true);
  FillInstruction(view, pointEntry);
  using stepengine::StepKind;
  const StepKind kind = m_State.activeSession ? m_State.activeSession->currentStep(m_State).kind : StepKind::Custom;
  QString wanted = pointEntry ? "Pick or type a point"
      : kind == StepKind::Distance ? "Type a distance"
      : kind == StepKind::Angle ? "Type an angle"
      : kind == StepKind::Text ? "Type the text"
      : kind == StepKind::KeywordOptions ? "Type an option"
      : kind == StepKind::SelectObjects ? "Select objects"
      : kind == StepKind::EntityPick ? "Pick an object"
      : "Type a value";
  if (!view.options.isEmpty() && kind != StepKind::KeywordOptions) wanted += ", or an option";
  if (IsShortDefault(view.defaultValue)) wanted += " — Enter keeps " + view.defaultValue;
  setPlaceholder(wanted);
  QString html = "<b>" + view.instruction.toHtmlEscaped() + "</b>";
  if (!view.defaultValue.isEmpty())
    html += QString("&nbsp;<span style=\"color:%1;\">&lt;%2&gt;</span>").arg(MutedTextColor(dark), view.defaultValue.toHtmlEscaped());
  if (!view.options.isEmpty()) html += "&nbsp;&nbsp;&nbsp;&nbsp;" + view.options.join(OptionSeparator(dark));
  if (!view.notes.isEmpty())
    html += QString("&nbsp;&nbsp;&nbsp;&nbsp;<span style=\"color:%1;\">%2</span>")
                .arg(MutedTextColor(dark), view.notes.join(OptionSeparator(dark)));
  m_CommandBar->SetPrompt(view.command, html);
}

bool EditorWindow::SubmitDraftingInput(bool click) {
  if (!DynamicInputAcceptsInput()) return false;
  const bool locked = std::any_of(m_DynamicGroup.f.begin(), m_DynamicGroup.f.end(),
      [](const dyninput::Field& f) { return f.locked; });
  if (click && (!m_DynamicGeometry.pointEntry || !locked)) { ResetDraftingInput(); return false; }
  const QString text = DraftingInputText();
  ResetDraftingInput(); m_Command->clear(); Submit(text);
  return true;
}

void EditorWindow::CancelDraftingInput() {
  m_State.showCreatePointsWindow = false;
  if (m_Viewport->CancelGripEdit()) {}
  else if (m_State.selBoxWaitingSecond) m_Viewport->CancelSelectionBox();
  else if (m_State.sectionPlaneGripDrag >= 0) AbortSectionPlaneGripDrag(m_State);
  else if (m_State.gizmoDragActive && !IsGizmoCommandKind(m_State.active)) CancelGizmoDrag(m_State);
  else if (const auto* angSt = stepengine::ActiveSegmentAngleState(m_State);
           angSt && angSt->pickPhase != stepengine::SegmentAnglePickPhase::Idle)
    CancelSegmentAnglePick(m_State, &m_Log);
  else if (m_State.active != AppCommandState::Kind::None || m_State.paperLengthenPhase || m_State.paperExtendPhase ||
           m_State.paperBreakPhase || m_State.paperStretchPhase || m_State.paperFilletPhase || m_State.paperChamferPhase)
    CancelActiveCommand(m_State, m_Log);
  else if (InFloatingModelSpace(m_State) && m_State.selection.empty() && m_State.selectedSurveyPointIndices.empty()) {
    ExitFloatingModelSpace(m_State, m_Log);
  } else {
    ClearSelection(m_State);
    ClearPendingViewportZoom(m_State);
    if (CadViewIsSheet(m_State)) {
      m_State.selectedViewports.clear();
      m_State.selectedViewportIndex = m_State.selectedViewportLayout = -1;
    }
  }
  ClearPendingOneShotObjectSnap(m_State);
  ResetDraftingInput(); m_Command->clear(); m_Viewport->InvalidateGeometry(); Refresh();
}

bool EditorWindow::DraftingInputEvent(QObject* watched, QEvent* event) {
  auto* widget = qobject_cast<QWidget*>(watched);
  const bool suggestionPopupWidget = widget && m_CommandSuggestions &&
      (widget == m_CommandSuggestions || m_CommandSuggestions->isAncestorOf(widget));
  const bool ownSuggestionsPopup = QApplication::activePopupWidget() == m_CommandSuggestions;
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_F1 &&
      !(static_cast<QKeyEvent*>(event)->modifiers() & Qt::ControlModifier) && // Ctrl+F1 minimizes the ribbon
      !QApplication::activeModalWidget()) {
    // F1 over a ribbon flyout entry documents that entry; the menus must close before the modal opens.
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    const QAction* action = menu ? menu->activeAction() : nullptr;
    // Only menus opened from this window: walk submenus up to the widget that owns the menu.
    QWidget* owner = menu ? menu->parentWidget() : nullptr;
    while (qobject_cast<QMenu*>(owner)) owner = owner->parentWidget();
    const bool ownMenu = owner && (owner == this || isAncestorOf(owner));
    if (ownMenu && action && action->property("ribbonCommand").isValid()) {
      const HelpHoverTopic topic = HelpTopicForAction(action);
      while (auto* open = qobject_cast<QMenu*>(QApplication::activePopupWidget())) open->close();
      ShowContextualHelp(topic.command, topic.tooltip);
      return true;
    }
  }
  if (!widget || !(widget == this || isAncestorOf(widget) || suggestionPopupWidget) ||
      QApplication::activeModalWidget() ||
      (QApplication::activePopupWidget() && !ownSuggestionsPopup)) return false;
  if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) return false;
  auto* key = static_cast<QKeyEvent*>(event);
  bool editing = false;
  for (auto* focus = widget; focus; focus = focus->parentWidget()) {
    const auto* line = qobject_cast<QLineEdit*>(focus);
    const auto* text = qobject_cast<QTextEdit*>(focus);
    const auto* plain = qobject_cast<QPlainTextEdit*>(focus);
    if ((line && !line->isReadOnly()) || (text && !text->isReadOnly()) ||
        (plain && !plain->isReadOnly()) || qobject_cast<QAbstractSpinBox*>(focus) ||
        qobject_cast<QComboBox*>(focus)) { editing = true; break; }
    if (focus->isWindow()) break;
  }
  const bool ctrl = key->modifiers().testFlag(Qt::ControlModifier);
  if (event->type() == QEvent::KeyPress && ctrl && key->key() == Qt::Key_Z &&
      widget == m_Command && m_Command->text().isEmpty()) {
    DoUndo(m_State, m_Log);
    ResetDraftingInput();
    Refresh();
    return true;
  }
  if ((widget == m_Command || suggestionPopupWidget) &&
      (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
      event->type() == QEvent::ShortcutOverride) {
    key->accept();
    return false;
  }
  if ((widget == m_Command || suggestionPopupWidget) &&
      (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
    if (m_State.activeDrawingIdx == 0) {
      if (widget == m_Command) m_Command->clear();
      if (m_CommandSuggestions) m_CommandSuggestions->hide();
      if (m_CommandBar) m_CommandBar->Append("Open or create a drawing before entering commands.");
      return true;
    }
    if (widget == m_Command && (m_DrawingSavePrompt || m_SetFileDialogPending)) {
      const QString line = m_Command->text();
      if (m_CommandSuggestions) m_CommandSuggestions->hide();
      m_Command->clear();
      Submit(line, true);
      return true;
    }
    if (widget == m_Command && DynamicInputAcceptsInput()) return SubmitDraftingInput();
    if (m_CommandSuggestions && m_CommandSuggestions->isVisible() &&
        m_CommandSuggestionModel && m_CommandSuggestionModel->rowCount() > 0) {
      QModelIndex selected = m_CommandSuggestions->currentIndex();
      if (!selected.isValid()) selected = m_CommandSuggestionModel->index(0, 0);
      const QString typedLine = m_Command->text();
      const QString typedCommand = typedLine.trimmed();
      const auto exactSuggestions = FuzzyCommandSuggestions(typedCommand.toStdString(), 1);
      const bool exactRegisteredCommand = !exactSuggestions.empty() && exactSuggestions.front().exactMatch;
      // OPEN and CUT are routed by EditorWindow::Submit rather than the command registry, so they need the
      // same exact-name precedence when a fuzzy suggestion such as OPENPACK or CREATEDATASHORTCUT is highlighted.
      const bool exactRoutedVerb = typedCommand.compare(QStringLiteral("OPEN"), Qt::CaseInsensitive) == 0 ||
                                   typedCommand.compare(QStringLiteral("CUT"), Qt::CaseInsensitive) == 0 ||
                                   typedCommand.compare(QStringLiteral("SAVE"), Qt::CaseInsensitive) == 0 ||
                                   typedCommand.compare(QStringLiteral("SAVEAS"), Qt::CaseInsensitive) == 0 ||
                                   typedCommand.compare(QStringLiteral("QSAVE"), Qt::CaseInsensitive) == 0 ||
                                   typedCommand.compare(QStringLiteral("FILEDIA"), Qt::CaseInsensitive) == 0;
      const bool hasArguments = typedCommand.contains(' ') || typedCommand.contains('\t');
      QString command;
      if (exactRoutedVerb)
        command = typedCommand.toUpper();
      else if (exactRegisteredCommand)
        command = QString::fromStdString(exactSuggestions.front().name);
      else if (hasArguments)
        command = typedLine;
      else
        command = selected.data(Qt::DisplayRole).toString();
      m_CommandSuggestions->hide();
      m_Command->clear();
      Submit(command);
      m_Command->setFocus(Qt::OtherFocusReason);
      return true;
    }
    if (widget != m_Command) return false;
    const QString line = m_Command->text();
    m_Command->clear();
    Submit(line);
    return true;  // Keep this Enter from bubbling to the window's blank-Enter handler.
  }
  const bool editShortcut = ctrl && (key->key() == Qt::Key_Z || key->key() == Qt::Key_Y ||
      key->key() == Qt::Key_C || key->key() == Qt::Key_V || key->key() == Qt::Key_X);
  if (editShortcut && event->type() == QEvent::ShortcutOverride) {
    key->accept(); return false; // Block QAction activation, then route the following KeyPress once.
  }
  if (!editing && event->type() == QEvent::KeyPress && editShortcut) {
    if (key->key() == Qt::Key_Z && !key->modifiers().testFlag(Qt::ShiftModifier)) DoUndo(m_State, m_Log);
    else if (key->key() == Qt::Key_Z || key->key() == Qt::Key_Y) DoRedo(m_State, m_Log);
    else if (key->key() == Qt::Key_C) CopySelectionToClipboard(m_State, m_Log);
    else if (key->key() == Qt::Key_V) StartPasteCommand(m_State, m_Log);
    else if (key->key() == Qt::Key_X) CutSelection();
    ResetDraftingInput(); Refresh(); return true;
  }
  bool modeKey = false;
  for (auto* button : findChildren<QToolButton*>()) {
    if (button->property("draftingKey").toInt() != key->key()) continue;
    modeKey = true;
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) button->click();
    break;
  }
  if (modeKey) {
    key->accept();
    return event->type() == QEvent::ShortcutOverride ? false : true;
  }
  if (key->key() == Qt::Key_Escape) {
    if (event->type() == QEvent::KeyPress && (widget == m_Command || suggestionPopupWidget) && m_CommandSuggestions &&
        m_CommandSuggestions->isVisible()) {
      m_CommandSuggestions->hide();
      m_Command->clear();
      key->accept();
      return true;
    }
    if (event->type() == QEvent::ShortcutOverride) { key->accept(); return false; }
    CancelDraftingInput(); key->accept(); return true;
  }
  if (event->type() != QEvent::KeyPress) return false;
  if (key->key() == Qt::Key_F1 && !(key->modifiers() & Qt::ControlModifier)) {
    // The highlighted (or hovered) fuzzy match wins while the command line is offering suggestions;
    // otherwise document whatever is under the cursor, then the running or last command.
    if (m_CommandSuggestions && m_CommandSuggestions->isVisible() && m_CommandSuggestionModel &&
        m_CommandSuggestionModel->rowCount() > 0) {
      QModelIndex row = m_CommandSuggestions->indexAt(m_CommandSuggestions->viewport()->mapFromGlobal(QCursor::pos()));
      if (!row.isValid()) row = m_CommandSuggestions->currentIndex();
      if (!row.isValid()) row = m_CommandSuggestionModel->index(0, 0);
      ShowContextualHelp(row.data(Qt::DisplayRole).toString());
      return true;
    }
    const HelpHoverTopic topic = HelpTopicForWidget(QApplication::widgetAt(QCursor::pos()));
    ShowContextualHelp(topic.command, topic.tooltip);
    return true;
  }
  if (!editing && key->key() == Qt::Key_Delete) {
    StartDeleteCommand(m_State, m_Log); Refresh(); return true;
  }
  if (!editing) {
    if (const auto* ds = m_State.sessionAs<stepengine::DimSession>();
        ds && ds->linear && ds->phase == stepengine::DimPhase::WaitDimLinePt &&
        (key->key() == Qt::Key_H || key->key() == Qt::Key_V) && !ctrl) {
      CadDimLinearApplyHVHotkey(m_State, key->key() == Qt::Key_V, m_Log); Refresh(); return true;
    }
  }
  for (int i = 0; i < 3; ++i) if (widget == m_DynamicFields[i]) {
    // Consume Return here: propagation after returnPressed would submit a second blank line.
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) return SubmitDraftingInput();
    if (!m_DynamicGeometry.pointEntry) break;
    if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
      const int count = dyninput::FieldCount(m_DynamicGroup);
      const int slot = (i + (key->key() == Qt::Key_Backtab ? count - 1 : 1)) % count;
      m_DynamicGroup.focus = slot; m_DynamicFields[slot]->setFocus(); m_DynamicFields[slot]->selectAll();
      return true;
    }
    if (key->key() == Qt::Key_Backspace && !m_DynamicGroup.f[i].locked &&
        dyninput::BackspaceAtEmpty(m_DynamicGroup, i)) { RefreshDraftingInput(); return true; }
  }
  // While a point is being entered the dynamic fields own the keyboard, as AutoCAD's do: not only with the
  // drawing focused, but also from an empty command line (where focus stays after typing the command) and
  // from any other panel that is not itself being typed into. Without this, coordinates and Tab went to
  // the command line and the fields beside the cursor were display-only.
  const bool fieldsOwnKeys = widget == m_Viewport ||
      (m_DynamicGeometry.pointEntry && widget == m_Command && m_Command->text().isEmpty()) ||
      (m_DynamicGeometry.pointEntry && !editing);
  if (fieldsOwnKeys && DynamicInputAcceptsInput() &&
      !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
    if (widget == m_Viewport && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter))
      return SubmitDraftingInput();
    const bool spaceAsEnter = widget != m_Viewport && key->key() == Qt::Key_Space;
    if (key->key() == Qt::Key_Tab || (!spaceAsEnter && !key->text().isEmpty() && key->text()[0].isPrint())) {
      auto* edit = m_DynamicFields[0]; edit->setFocus(); edit->selectAll();
      if (key->key() != Qt::Key_Tab) QApplication::sendEvent(edit, key);
      return true;
    }
  }
  if (!editing && !ctrl && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter ||
                           key->key() == Qt::Key_Space)) {
    Submit(""); return true;
  }
  return false;
}

void EditorWindow::ShowSnapOverride(const QPoint& position) {
  QMenu menu(this); menu.setObjectName("snapOverrideMenu");
  menu.addSection("Snap once — next pick");
  const std::pair<const char*, CadSnap::Kind> kinds[] = {
      {"Endpoint", CadSnap::Kind::Endpoint}, {"Midpoint", CadSnap::Kind::Midpoint},
      {"Center", CadSnap::Kind::Center}, {"Quadrant", CadSnap::Kind::Quadrant},
      {"Station", CadSnap::Kind::Station}, {"Node", CadSnap::Kind::Node},
      {"Perpendicular", CadSnap::Kind::Perpendicular}, {"Survey", CadSnap::Kind::SurveyCenter},
      {"Geometric center", CadSnap::Kind::GeometricCenter}, {"Intersection", CadSnap::Kind::Intersection},
      {"Apparent intersection", CadSnap::Kind::ApparentIntersection}, {"Surface", CadSnap::Kind::Surface},
      {"Solid edge", CadSnap::Kind::Edge}, {"Solid face", CadSnap::Kind::Face},
      {"Center of face", CadSnap::Kind::CenterOfFace}, {"Connection point", CadSnap::Kind::Connection}, {"Point cloud", CadSnap::Kind::PointCloud},
      {"Nearest", CadSnap::Kind::Nearest}};
  for (const auto& [label, kind] : kinds) {
    if (kind == CadSnap::Kind::Perpendicular && !CadSnap::CommandHasPerpendicularSnapReference(m_State, true, true)) continue;
    connect(menu.addAction(label), &QAction::triggered, this, [this, kind, label] {
      m_State.objectSnapKindOverrideValid = true;
      m_State.objectSnapKindOverrideKind = static_cast<int>(kind);
      m_Log.push_back(std::string(label) + " snap locked for the next pick.");
    });
  }
  menu.exec(position); Refresh();
}

void EditorWindow::ShowPolarSettings() {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  QDialog dialog(this); dialog.setObjectName("polarSettingsDialog"); dialog.setWindowTitle("Polar tracking angles");
  dialog.setMinimumWidth(360);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(14, 12, 14, 12);
  layout->setSpacing(10);
  auto* summary = new QLabel("Angles follow the active UCS.\nThe pipe compass uses these same presets.", &dialog);
  summary->setObjectName("polarSettingsSummary"); layout->addWidget(summary);
  auto* form = new QFormLayout;
  form->setHorizontalSpacing(10);
  form->setVerticalSpacing(8);
  layout->addLayout(form);
  auto* increment = new QComboBox(&dialog); increment->setObjectName("polarIncrement");
  for (double value : {90., 45., 30., 22.5, 18., 15., 10., 5.}) increment->addItem(QString::number(value), value);
  int index = increment->findData(m_State.polarIncrementDeg);
  if (index < 0) { increment->addItem(QString::number(m_State.polarIncrementDeg), m_State.polarIncrementDeg); index = increment->count() - 1; }
  increment->setCurrentIndex(index); form->addRow("Increment (degrees)", increment);
  auto* extras = new QLineEdit(&dialog); extras->setObjectName("polarExtraAngles");
  QStringList angles; for (double value : m_State.polarExtraAnglesDeg) angles << QString::number(value, 'g', 17);
  extras->setText(angles.join(", ")); extras->setPlaceholderText("e.g. 12.5, 67.5"); form->addRow("Additional angles", extras);
  auto* error = new QLabel(&dialog); error->setObjectName("polarSettingsError"); error->setWordWrap(true);
  error->setStyleSheet(dark ? "color:#ff8f8f;" : "color:#b33128;"); layout->addWidget(error);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    std::vector<double> values;
    if (!extras->text().trimmed().isEmpty()) for (const auto& token : extras->text().split(',')) {
      bool ok = false; const double value = token.trimmed().toDouble(&ok);
      if (!ok || !std::isfinite(value)) {
        error->setText("Enter finite angles separated by commas."); dialog.adjustSize(); return;
      }
      values.push_back(value);
    }
    const double oldIncrement = m_State.polarIncrementDeg; const auto oldExtras = m_State.polarExtraAnglesDeg;
    m_State.polarIncrementDeg = increment->currentData().toDouble(); m_State.polarExtraAnglesDeg = values;
    if (!SaveUserStartupPrefs(m_State)) {
      m_State.polarIncrementDeg = oldIncrement; m_State.polarExtraAnglesDeg = oldExtras;
      error->setText("Could not save angle preferences. Previous settings are unchanged.");
      dialog.adjustSize(); return;
    }
    dialog.accept();
  });
  dialog.exec(); Refresh();
}
