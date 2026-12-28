#include "EditorWindow.hpp"
#include "QtTheme.hpp"
#include "EditorViewport.hpp"
#include "EditorChrome.hpp"
#include "CadSnap.hpp"
#include "UserPrefs.hpp"
#include "WikiHelp.hpp"
#include <GoSurvey/UI/CommandBar.hpp>
#include <GoSurvey/UI/StepPrompt.hpp>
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

/// The widest the prompt at the cursor grows: a glance beside the command line, which holds the whole of it,
/// and a readable line when the command line is hidden.
constexpr int kDynamicPromptWidth = 190;
constexpr int kDynamicPromptWidthAlone = 340;

struct DynamicPromptView { QString command, instruction, defaultValue; std::vector<PromptChip> options; QStringList notes; };

DynamicPromptView ReadDynamicPrompt(const QString& raw, const QString& fallbackCommand, const QString& keyColor,
                                    bool pointEntry) {
  auto data = GoSurvey::UI::ReadStepPrompt(raw.toStdString(), fallbackCommand.toStdString());
  GoSurvey::UI::FillStepPromptInstruction(data, pointEntry);
  DynamicPromptView view{QString::fromStdString(data.command), QString::fromStdString(data.instruction),
                         QString::fromStdString(data.defaultValue), {}, {}};
  for (const auto& option : data.options) {
    const QString label = QString::fromStdString(option.label);
    const QString emphasizedText = QString::fromStdString(option.emphasized);
    const QString emphasis = emphasizedText.toHtmlEscaped();
    QString suffix = label.mid(emphasizedText.size());
    const QString description = QString::fromStdString(option.description);
    suffix = suffix.toHtmlEscaped();
    if (!description.isEmpty()) suffix += " " + description.toHtmlEscaped();
    view.options.push_back({QString("<span style=\"color:%1; font-weight:700;\">%2</span>%3").arg(keyColor, emphasis, suffix),
                            QString::fromStdString(option.shortcut)});
  }
  for (const auto& note : data.notes) {
    const QString key = QString::fromStdString(note.key).toHtmlEscaped();
    const QString text = QString::fromStdString(note.text).toHtmlEscaped();
    view.notes << (key.isEmpty() ? text : QString("<b>%1</b>%2").arg(key, text.isEmpty() ? QString() : " " + text));
  }
  return view;
}

/// The strip at the cursor: quiet, but solid enough to read over linework. It lies on
/// the drawing, not on the window, so it is dark over a dark drawing in either theme.
QString DynamicInputStyle(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    #dynamicInput { background:%1; border:0; border-radius:5px; }
    #dynamicInput QLabel { color:@n15/14@; background:transparent; font-size:11px; }
    #dynamicInput #dynamicFieldLabel { color:@n12@; font-size:10px; font-weight:600; }
    #dynamicInput #dynamicFieldLabel[axis="X"] { color:%2; }
    #dynamicInput #dynamicFieldLabel[axis="Y"] { color:%3; }
    #dynamicInput #dynamicFieldLabel[axis="Z"] { color:%4; }
    #dynamicInput #promptChip { color:@n17/16@; background:transparent; border:1px solid @n8/6@; border-radius:4px; padding:0 5px 1px 5px; }
    #dynamicInput QLineEdit { color:@n19@; background:transparent; border:0; border-bottom:1px solid transparent; border-radius:0; min-height:16px; padding:0 2px; font-size:11px; selection-background-color:@fill@; }
    #dynamicInput QLineEdit[live="true"] { color:@n17/16@; }
    #dynamicInput QLineEdit[live="false"] { border-bottom-color:@n9/7@; }
    #dynamicInput QLineEdit[locked="true"] { color:@link@; border-bottom-color:@strong@; font-weight:600; }
    #dynamicInput QLineEdit:focus { border-bottom-color:@strong@; }
    #dynamicInput[readoutOnly="true"] { background:@n19/2@; border:1px solid @n15/6@; border-radius:4px; }
    #dynamicInput[readoutOnly="true"] #dynamicAlignmentReadout { color:@n1/19@; border:none; padding:1px 4px; }
)").arg(dark ? "rgba(24,27,32,235)" : "rgba(246,248,251,240)", QtAxisInk('X', dark), QtAxisInk('Y', dark), QtAxisInk('Z', dark)), dark);
}

/// True for a default short enough to name in the input's placeholder (`5.000`, `World`), not a
/// remark (`accept origin only`) or a summary of settings (`D1=0.500, D2=0.500, Trim`).
bool IsShortDefault(const QString& value) {
  static const QRegularExpression wordy(R"([\s,=])");
  return !value.isEmpty() && value.size() <= 16 && !wordy.match(value).hasMatch();
}

QString MutedTextColor(bool dark) { return QtNeutral(dark, 12); }

QString OptionSeparator(bool dark) {
  return QString("<span style=\"color:%1;\">&nbsp;&nbsp;&middot;&nbsp;&nbsp;</span>").arg(MutedTextColor(dark));
}

}  // namespace

void EditorWindow::BuildDraftingInput() {
  const auto mode = [this](const char* name, const char* label, const char* icon, int key, bool AppCommandState::*member) {
    auto* button = new QToolButton(this);
    button->setObjectName(name); button->setText(label); button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setIcon(CadCommandIcon(icon));
    button->setIconSize(QSize(14, 14));
    button->setProperty("cadIcon", icon);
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
  mode("draftOrtho", "Ortho", "draft-ortho.svg", Qt::Key_F8, &AppCommandState::orthoMode);
  auto* polar = mode("draftPolar", "Polar", "draft-polar.svg", Qt::Key_F10, &AppCommandState::polarMode);
  const auto snapMenu = [this](QToolButton* button, const char* key, const std::vector<ObjectSnapMode>& modes) {
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    button->setToolTip(QString("%1 (%2). Right-click to choose which snaps are on.").arg(button->text(), key));
    connect(button, &QWidget::customContextMenuRequested, this, [this, button, &modes] { ShowSnapModes(button, modes); });
  };
  snapMenu(mode("draftOsnap", "Snap", "snap.svg", Qt::Key_F3, &AppCommandState::objectSnapEnabled), "F3", kObjectSnapModes);
  snapMenu(mode("draft3dSnap", "3D Snap", "solid-box.svg", Qt::Key_F4, &AppCommandState::objectSnap3dEnabled), "F4", kObjectSnap3dModes);
  mode("draftOtrack", "Track", "draft-track.svg", Qt::Key_F11, &AppCommandState::objectSnapTracking);
  polar->setContextMenuPolicy(Qt::CustomContextMenu);
  polar->setToolTip("Polar tracking (F10). Right-click for increment and additional angles.");
  connect(polar, &QWidget::customContextMenuRequested, this, [this] { ShowPolarSettings(); });
  m_Viewport->snapMenuRequested = [this](const QPoint& position) { ShowSnapOverride(position); };
  m_Viewport->submitLockedInput = [this] { return SubmitDraftingInput(true); };

  m_DynamicInput = new QFrame(m_Viewport);
  m_DynamicInput->setObjectName("dynamicInput");
  auto* layout = new QVBoxLayout(m_DynamicInput);
  layout->setContentsMargins(6, 1, 6, 2); layout->setSpacing(2);
  // One quiet line: what the step wants and its values. The command line names the command and holds the rest.
  auto* line = new QHBoxLayout; line->setSpacing(7); layout->addLayout(line);
  layout->setAlignment(line, Qt::AlignLeft);
  m_DynamicPrompt = new QLabel(m_DynamicInput);
  m_DynamicPrompt->setObjectName("dynamicPrompt");
  m_DynamicPrompt->setTextFormat(Qt::PlainText);
  line->addWidget(m_DynamicPrompt);
  m_DynamicFieldRow = new QWidget(m_DynamicInput);
  auto* row = new QHBoxLayout(m_DynamicFieldRow);
  row->setContentsMargins(0, 0, 0, 0); row->setSpacing(2);
  line->addWidget(m_DynamicFieldRow);
  for (int i = 0; i < 3; ++i) {
    m_DynamicLabels[i] = new QLabel(m_DynamicInput);
    m_DynamicLabels[i]->setObjectName("dynamicFieldLabel");
    m_DynamicFields[i] = new QLineEdit(m_DynamicInput);
    m_DynamicFields[i]->setObjectName(QString("dynamicField%1").arg(i));
    if (i > 0) row->addSpacing(5);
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
  m_DynamicOptions = new QWidget(m_DynamicInput);
  new WrapLayout(m_DynamicOptions, kDynamicPromptWidthAlone);
  layout->addWidget(m_DynamicOptions);
  m_DynamicOptions->setObjectName("dynamicOptions");
  // REQ-501.2: the alignment readout is a line of the same dynamic input, not a second cursor UI.
  m_DynamicAlignment = new QLabel(m_DynamicInput);
  m_DynamicAlignment->setObjectName("dynamicAlignmentReadout");
  m_DynamicAlignment->hide();
  layout->addWidget(m_DynamicAlignment);
  // The card rides beside the pointer and takes typing through keyboard focus, never the mouse. As a
  // child it would otherwise catch the pointer on a fast move, stop following it, and show the
  // viewport's blank cursor while hiding the painted crosshair: no cursor at all.
  m_DynamicInput->setAttribute(Qt::WA_TransparentForMouseEvents);
  for (QWidget* part : m_DynamicInput->findChildren<QWidget*>()) part->setAttribute(Qt::WA_TransparentForMouseEvents);
  m_DynamicInput->hide();
}

bool EditorWindow::DynamicInputAcceptsInput() const {
  return m_DynamicInput != nullptr && m_DynamicInput->isVisible() && m_DynamicInputForCommand;
}

void EditorWindow::ResetDraftingInput() {
  m_DynamicReset = true;
  for (auto& field : m_DynamicGroup.f) field = {};
  // A hidden field keeps its text; clear it so it cannot show the last value when it reappears (#1791).
  // A shown field is left alone: Refresh rewrites it, and clearing it here would move the caret mid-edit.
  for (auto* edit : m_DynamicFields)
    if (edit && !edit->isVisible()) { const QSignalBlocker block(edit); edit->clear(); }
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
  // A value prompt's field mirrors the command line, which every submit path clears; the field is
  // only redrawn while it is shown, so it can hold an earlier step's value (#1791).
  if (!m_DynamicGeometry.pointEntry) return m_Command->text();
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
      const auto point = ucs::WorldToTypedPoint(m_State.activeUcs, world);  // read back as typed (#1797)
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

void EditorWindow::RefreshDraftingInput(const std::optional<QString>& hint) {
  if (!m_DynamicInput) return;
  const auto previousCorner = std::exchange(m_Viewport->draftCorner, std::nullopt);
  for (const auto& entry : {std::pair{"draftOrtho", m_State.orthoMode}, {"draftPolar", m_State.polarMode},
                           {"draftOsnap", m_State.objectSnapEnabled}, {"draft3dSnap", m_State.objectSnap3dEnabled},
                           {"draftOtrack", m_State.objectSnapTracking}}) {
    auto* button = findChild<QToolButton*>(entry.first);
    const QSignalBlocker block(button); button->setChecked(entry.second);
  }
  auto prompt = CadDynInputPromptFor(m_State);
  if (prompt.ucsPolar) {
    prompt.haveBase = true; prompt.baseWorld = prompt.ucsPolarBase;
    prompt.initialMode = dyninput::Mode::RelativePolar;
  }
  // Refresh passes the current step's prompt, empty included: an empty one must not leave the last
  // command's prompt on the card (#1791). Cursor moves pass none and keep the prompt shown.
  if (m_DynamicReset || (hint && *hint != m_DynamicHint) ||
      prompt.initialMode != m_DynamicGroup.initial) {
    dyninput::Reset(m_DynamicGroup, prompt.initialMode, prompt.showZ);
    m_DynamicReset = false;
  }
  if (hint) m_DynamicHint = *hint;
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
  const bool showCommandInput = active && !bearingPickAwaitingCommand && !m_State.transparentSession;
  m_DynamicInputForCommand = showCommandInput;
  m_DynamicInput->setVisible(showCommandInput || showReadout);
  m_DynamicAlignment->setVisible(showReadout);
  if (showReadout && m_DynamicAlignment->text() != readout) m_DynamicAlignment->setText(readout);
  const bool onPaper = m_State.activeSpaceIndex >= 0;  // a sheet and its viewports are white
  const bool dark = !onPaper && m_Viewport->ModelBackgroundColor().lightness() < 128;
  if (const QVariant shown = m_DynamicInput->property("onDark"); !shown.isValid() || shown.toBool() != dark) {
    m_DynamicInput->setProperty("onDark", dark);
    m_DynamicInput->setStyleSheet(DynamicInputStyle(dark));
  }
  // Civil 3D shows the readout alone as a light tooltip in both themes; inside a command's card it is a line.
  if (m_DynamicInput->property("readoutOnly").toBool() != !showCommandInput) {
    m_DynamicInput->setProperty("readoutOnly", !showCommandInput);
    for (QWidget* styled : std::initializer_list<QWidget*>{m_DynamicInput, m_DynamicAlignment}) {
      styled->style()->unpolish(styled); styled->style()->polish(styled);
    }
  }
  if (!showCommandInput && !showReadout) return;
  if (!showCommandInput) {  // a grip drag with no command: the readout alone, beside the cursor
    for (QWidget* part : std::initializer_list<QWidget*>{m_DynamicPrompt, m_DynamicFieldRow, m_DynamicOptions})
      part->hide();
    m_DynamicPromptKey.clear();  // the card's lines come back with the next command
    m_DynamicInput->adjustSize();
    PlaceDynamicInput();
    return;
  }
  // The command line shows the options; with it hidden (Ctrl+9) they have to be here.
  const bool alone = m_CommandBar->isHidden();
  // This runs on every cursor move; read the prompt and size its lines only when the prompt changes.
  const QString command = QString::fromLatin1(AppCommandState::KindName(m_State.active));
  const QString promptKey = m_DynamicHint + QChar(0x1f) + command + QChar(0x1f) + QChar(dark ? 'd' : 'l') +
                            QChar(prompt.pointEntry ? 'p' : 'v') + QChar(alone ? 'a' : 'b') + QString::number(m_Viewport->width());
  if (promptKey != m_DynamicPromptKey) {
    m_DynamicPromptKey = promptKey;
    DynamicPromptView view = ReadDynamicPrompt(m_DynamicHint, command, QtAccentFor(dark).strong,
                                               prompt.pointEntry);
    m_DynamicDefault = view.defaultValue;
    const int width = std::clamp(m_Viewport->width() - 16, 120, alone ? kDynamicPromptWidthAlone : kDynamicPromptWidth);
    m_DynamicPrompt->ensurePolished();
    m_DynamicPrompt->setText(m_DynamicPrompt->fontMetrics().elidedText(view.instruction, Qt::ElideRight, width));
    m_DynamicPrompt->setVisible(!view.instruction.isEmpty());
    auto* options = static_cast<WrapLayout*>(m_DynamicOptions->layout());
    options->Clear();
    options->SetPreferredWidth(width);
    if (alone) {
      for (const PromptChip& chip : view.options) {
        auto* label = new PromptChipLabel(chip, m_DynamicOptions);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        options->addWidget(label);
        label->show();
      }
    }
    m_DynamicOptions->setVisible(alone && !view.options.empty());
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
    edit->setVisible(i < count);
    m_DynamicLabels[i]->setVisible(i < count && prompt.pointEntry);
    if (i >= count) continue;
    // A live value follows the cursor and reads quieter than one the user typed, which is held.
    // A coordinate's name is in its axis colour, as in Properties. Another value is named by the prompt beside it.
    const QString labelText = prompt.pointEntry ? QString::fromUtf8(dyninput::Label(m_DynamicGroup, i).c_str()) : QString();
    const QString axis = prompt.pointEntry && labelText.size() <= 2 ? labelText.right(1) : QString();
    m_DynamicLabels[i]->setText(labelText);
    if (m_DynamicLabels[i]->property("axis").toString() != axis) {
      m_DynamicLabels[i]->setProperty("axis", axis);
      m_DynamicLabels[i]->style()->unpolish(m_DynamicLabels[i]); m_DynamicLabels[i]->style()->polish(m_DynamicLabels[i]);
    }
    const bool locked = prompt.pointEntry && m_DynamicGroup.f[i].locked;
    const bool following = prompt.pointEntry && !locked;
    if (edit->property("locked").toBool() != locked || edit->property("live").toBool() != following) {
      edit->setProperty("locked", locked); edit->setProperty("live", following);
      edit->style()->unpolish(edit); edit->style()->polish(edit);
    }
    const QString placeholder = prompt.pointEntry ? QString() : m_DynamicDefault;
    if (edit->placeholderText() != placeholder) edit->setPlaceholderText(placeholder);
    QString text = m_Command->text();
    if (prompt.pointEntry) {
      const auto& field = m_DynamicGroup.f[i];
      text = field.locked ? QString::fromUtf8(field.text.c_str())
                          : QString::fromStdString(dyninput::ShownText(m_DynamicGroup, live, i, m_State.displayLinearPrecision));
    }
    if (edit->text() != text) {
      const QSignalBlocker block(edit); edit->setText(text);
      if (edit->hasFocus() && prompt.pointEntry && !m_DynamicGroup.f[i].locked) edit->selectAll();
    }
    edit->setFixedWidth(std::clamp(edit->fontMetrics().horizontalAdvance(text.isEmpty() ? placeholder : text) + 10,
                                   prompt.pointEntry ? 30 : 48, 145));
  }
  // The card may have just been shown: size it from the lines and widths set above, not from what they were before.
  m_DynamicFieldRow->layout()->activate();
  m_DynamicInput->layout()->activate();
  m_DynamicInput->adjustSize();
  PlaceDynamicInput();
}

// Below-right of the pointer; flipped to the other side near the drawing's right or bottom edge so the
// card never sits on the pointer and hides the crosshair. The bottom keeps clear of the command line.
void EditorWindow::PlaceDynamicInput() {
  const QPoint cursor = m_Viewport->CursorPosition();
  const QSize card = m_DynamicInput->size();
  int x = cursor.x() + 18;
  if (x + card.width() > m_Viewport->width()) x = cursor.x() - 18 - card.width();
  int y = cursor.y() + 18;
  const QRect bar = m_CommandBar && !m_CommandBar->isHidden() ? m_CommandBar->geometry() : QRect();
  const bool overBar = bar.isValid() && bar.top() > m_Viewport->height() / 2 && x < bar.right() && x + card.width() > bar.left();
  const int bottom = overBar ? bar.top() - 10 : m_Viewport->height() - 10;
  if (y + card.height() > bottom) y = cursor.y() - 18 - card.height();
  m_DynamicInput->move(std::clamp(x, 0, std::max(0, m_Viewport->width() - card.width())),
                       std::clamp(y, 0, std::max(0, bottom - card.height())));
  m_DynamicInput->raise();
}

void EditorWindow::RefreshCommandBarPrompt(const QString& hint) {
  const QString running = QString::fromLatin1(AppCommandState::KindName(m_State.active));
  const bool pointEntry = CadDynInputPromptFor(m_State).pointEntry;
  // The placeholder says what this step takes, not the same line for every state.
  const auto setPlaceholder = [this](const QString& text) {
    if (m_Command->placeholderText() != text) m_Command->setPlaceholderText(text);
  };
  const QString icon = running.isEmpty() ? QString() : CommandIconName(running);
  const QString transparentBadge = QString::fromStdString(stepengine::ActiveTransparentBadge(m_State));
  if (hint.trimmed().isEmpty()) {
    m_CommandBar->SetPrompt({running, icon, {}, {}, {}, transparentBadge});
    setPlaceholder(running.isEmpty() ? QString("Type a command") : pointEntry ? QString("Pick or type a point (or ' for transparent)")
                                                                              : QString("Type a value"));
    return;
  }
  // The same reading as the cursor's prompt, with each option a button that submits it.
  const bool dark = !qApp->property("cadLightTheme").toBool();
  DynamicPromptView view = ReadDynamicPrompt(hint, running, QtAccentFor(dark).strong, pointEntry);
  using stepengine::StepKind;
  const StepKind kind = m_State.activeSession ? m_State.activeSession->currentStep(m_State).kind : StepKind::Custom;
  QString wanted = !transparentBadge.isEmpty() ? QString("Enter value — Esc returns to %1").arg(running)
      : pointEntry ? "Pick or type a point (or ' for transparent)"
      : kind == StepKind::Distance ? "Type a distance (or 'ML / 'MR)"
      : kind == StepKind::Angle ? "Type an angle"
      : kind == StepKind::Text ? "Type the text"
      : kind == StepKind::KeywordOptions ? "Type an option"
      : kind == StepKind::SelectObjects ? "Select objects"
      : kind == StepKind::EntityPick ? "Pick an object"
      : "Type a value";
  if (!view.options.empty() && kind != StepKind::KeywordOptions) wanted += ", or an option";
  if (IsShortDefault(view.defaultValue)) wanted += " — Enter keeps " + view.defaultValue;
  setPlaceholder(wanted);
  QString html = "<b>" + view.instruction.toHtmlEscaped() + "</b>";
  if (!view.defaultValue.isEmpty())
    html += QString("&nbsp;<span style=\"color:%1;\">&lt;%2&gt;</span>").arg(MutedTextColor(dark), view.defaultValue.toHtmlEscaped());
  const QString notes = view.notes.isEmpty() ? QString()
      : QString("<span style=\"color:%1;\">%2</span>").arg(MutedTextColor(dark), view.notes.join(OptionSeparator(dark)));
  m_CommandBar->SetPrompt({running.isEmpty() ? view.command : running, icon, html, view.options, notes, transparentBadge});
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
      ClearPaperEntitySelection(m_State);
      m_State.selectedViewports.clear();
      m_State.selectedViewportIndex = m_State.selectedViewportLayout = -1;
    }
  }
  ClearPendingOneShotObjectSnap(m_State);
  ResetDraftingInput(); m_Command->clear(); m_Viewport->SetTransparentLiveText({}); m_Viewport->InvalidateGeometry(); Refresh();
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
  if (widget->objectName() == "promptChip" &&
      (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Space))
    return false;  // the focused option button picks itself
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
  if (ctrl && key->key() == Qt::Key_8) {
    if (event->type() == QEvent::ShortcutOverride) { key->accept(); return false; }
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) ToggleQuickCalc();
    return true;
  }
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
    if (widget == m_Command && DynamicInputAcceptsInput() && !m_Command->text().trimmed().startsWith('\'')) return SubmitDraftingInput();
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
      if (m_Viewport) m_Viewport->SetTransparentLiveText({});
      Submit(command);
      m_Command->setFocus(Qt::OtherFocusReason);
      return true;
    }
    if (widget != m_Command) return false;
    const QString line = m_Command->text();
    m_Command->clear();
    if (m_Viewport) m_Viewport->SetTransparentLiveText({});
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
    // Pressing Escape inside a dock/panel input field exits that field cleanly instead of hijacking it.
    const bool isDynamicField = (widget == m_DynamicFields[0] || widget == m_DynamicFields[1] ||
                                 widget == m_DynamicFields[2]);
    if (editing && widget != m_Command && !suggestionPopupWidget && !isDynamicField) {
      if (event->type() == QEvent::ShortcutOverride) { key->accept(); return false; }
      if (QWidget* focused = QApplication::focusWidget()) focused->clearFocus();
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
      // Typing `'` at any eligible prompt opens the Transparent Command quick-picker in the command bar.
      if (key->text() == QStringLiteral("'") && stepengine::ParentAcceptsAnyTransparent(m_State)) {
        if (widget == m_Command) return false;  // let m_Command receive `'` directly without re-entering this filter
        m_Command->setFocus(Qt::OtherFocusReason);
        m_Command->setText(QStringLiteral("'"));
        Q_EMIT m_Command->textEdited(QStringLiteral("'"));
        return true;
      }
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

void EditorWindow::ShowSnapModes(QToolButton* button, const std::vector<ObjectSnapMode>& modes) {
  QMenu menu(this); menu.setObjectName("snapModesMenu");
  menu.addSection("Snaps that stay on");
  for (const auto& mode : modes) {
    auto* action = menu.addAction(mode.label);
    action->setCheckable(true); action->setChecked(m_State.*mode.on);
    connect(action, &QAction::toggled, this, [this, on = mode.on](bool checked) {
      m_State.*on = checked;
      if (!SaveUserStartupPrefs(m_State)) m_Log.push_back("SNAP — the choice could not be saved for next time.");
    });
  }
  menu.addSeparator();
  connect(menu.addAction("Settings..."), &QAction::triggered, this, [this] { ShowSettings(); });
  menu.exec(button->mapToGlobal(QPoint(0, -menu.sizeHint().height()))); Refresh();
}

void EditorWindow::ShowPolarSettings() {
  QDialog dialog(this); dialog.setObjectName("polarSettingsDialog"); dialog.setWindowTitle("Polar tracking angles");
  dialog.setMinimumWidth(360);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(14, 12, 14, 12);
  layout->setSpacing(10);
  auto* summary = new QLabel("Angles follow the active UCS.\nThe pipe compass uses them too, and always stops at every 45°.", &dialog);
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
  QtSetTone(error, "error"); layout->addWidget(error);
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
