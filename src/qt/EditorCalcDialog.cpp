#include "EditorCalcDialog.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Survey/SurveyCalc.hpp>
#include <GoSurvey/Survey/TransparentMath.hpp>

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr double kCalcPi = 3.14159265358979323846;

enum class KeyStyle { Standard, Digit, EnterWide, ShiftAmber, ShiftCyan, ClearKey };

/// Clean clickable register row: left-aligned register tag (T / Z / Y / X / LASTx),
/// right-aligned tabular value.
class StackRowButton final : public QAbstractButton {
 public:
  StackRowButton(const QString& tag, bool isPrimaryX, bool isLastX, bool dark, QWidget* parent)
      : QAbstractButton(parent),
        m_Tag(tag),
        m_IsPrimaryX(isPrimaryX),
        m_IsLastX(isLastX),
        m_Dark(dark) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFixedHeight(isPrimaryX ? 23 : (isLastX ? 18 : 19));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void SetValueText(const QString& v) {
    if (m_Value == v) return;
    m_Value = v;
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = rect();
    if (underMouse()) {
      p.setPen(Qt::NoPen);
      p.setBrush(m_Dark ? QColor(255, 255, 255, 14) : QColor(0, 0, 0, 12));
      p.drawRoundedRect(r.adjusted(1, 0, -1, 0), 4.0, 4.0);
    }

    // Left register tag
    QFont tf("Consolas");
    tf.setPixelSize(m_IsPrimaryX ? 11 : 10);
    tf.setWeight(QFont::Bold);
    p.setFont(tf);
    QColor tagCol = m_Dark ? QColor("#7c8799") : QColor("#6b7687");
    if (m_IsPrimaryX) tagCol = m_Dark ? QColor("#e9b13d") : QColor("#a86a00");
    else if (m_IsLastX) tagCol = m_Dark ? QColor("#607085") : QColor("#7c8799");
    p.setPen(tagCol);
    p.drawText(QRectF(r.left() + 4.0, r.top(), 46.0, r.height()),
               Qt::AlignLeft | Qt::AlignVCenter, m_Tag);

    // Right value
    QFont vf("Consolas");
    vf.setPixelSize(m_IsPrimaryX ? 14 : (m_IsLastX ? 11 : 12));
    vf.setWeight(m_IsPrimaryX ? QFont::Bold : QFont::Medium);
    p.setFont(vf);
    QColor valCol = m_Dark ? QColor("#aeb8c7") : QColor("#434c59");
    if (m_IsPrimaryX) valCol = m_Dark ? QColor("#f5f7fa") : QColor("#14181f");
    else if (m_IsLastX) valCol = m_Dark ? QColor("#7b8799") : QColor("#768191");
    p.setPen(valCol);
    p.drawText(QRectF(r.left() + 52.0, r.top(), r.width() - 56.0, r.height()),
               Qt::AlignRight | Qt::AlignVCenter, m_Value);
  }

 private:
  QString m_Tag;
  QString m_Value;
  bool m_IsPrimaryX = false;
  bool m_IsLastX = false;
  bool m_Dark = true;
};

/// Native GoSurvey dual-shift calculator keycap.
class CalcKeyButton final : public QAbstractButton {
 public:
  CalcKeyButton(const QString& primary, const QString& leftAmber, const QString& rightCyan,
                const QString& tooltip, KeyStyle style, bool dark, QWidget* parent)
      : QAbstractButton(parent),
        m_Primary(primary),
        m_LeftAmber(leftAmber),
        m_RightCyan(rightCyan),
        m_Style(style),
        m_Dark(dark) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setToolTip(tooltip);
    setMinimumSize(style == KeyStyle::EnterWide ? 108 : 52, 46);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void SetHighlightShift(int shiftMode) {
    if (m_ActiveShift == shiftMode) return;
    m_ActiveShift = shiftMode;
    update();
  }

  void SetPrimaryText(const QString& text) {
    if (m_Primary == text) return;
    m_Primary = text;
    update();
  }

  QSize sizeHint() const override {
    return QSize(m_Style == KeyStyle::EnterWide ? 120 : 58, 48);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = rect();
    const bool hovered = underMouse();
    const bool down = isDown();

    if (!m_LeftAmber.isEmpty()) {
      QFont tf("Segoe UI");
      tf.setPixelSize(9);
      tf.setWeight(QFont::DemiBold);
      p.setFont(tf);
      const QColor amber = m_Dark ? (m_ActiveShift == 1 ? QColor("#ffd479") : QColor("#d99c38"))
                                  : (m_ActiveShift == 1 ? QColor("#9a5c00") : QColor("#b06d0c"));
      p.setPen(amber);
      p.drawText(QRectF(r.left(), r.top(), r.width(), 13.0), Qt::AlignHCenter | Qt::AlignVCenter, m_LeftAmber);
    }

    const QRectF cap(r.left() + 1.0, r.top() + 14.0 + (down ? 0.5 : 0.0),
                     r.width() - 2.0, r.height() - 15.0);

    QColor bg = m_Dark ? QColor("#252a33") : QColor("#ffffff");
    QColor border = m_Dark ? QColor("#353c48") : QColor("#d3d8e0");
    QColor textCol = m_Dark ? QColor("#eef1f6") : QColor("#1e232b");

    if (m_Style == KeyStyle::Digit) {
      bg = m_Dark ? QColor("#1f242c") : QColor("#f6f8fb");
      border = m_Dark ? QColor("#303742") : QColor("#cfd5de");
      textCol = m_Dark ? QColor("#f6f8fb") : QColor("#14181f");
    } else if (m_Style == KeyStyle::EnterWide) {
      bg = m_Dark ? QColor("#33291b") : QColor("#fdf1dc");
      border = m_Dark ? QColor("#a36d1c") : QColor("#d99326");
      textCol = m_Dark ? QColor("#ffd991") : QColor("#7c4b00");
    } else if (m_Style == KeyStyle::ShiftAmber) {
      bg = m_ActiveShift == 1 ? QColor("#eea834") : QColor("#cf881e");
      border = m_ActiveShift == 1 ? QColor("#ffd78a") : QColor("#e3a341");
      textCol = QColor("#15181e");
    } else if (m_Style == KeyStyle::ShiftCyan) {
      bg = m_ActiveShift == 2 ? QColor("#5ec4ef") : QColor("#3896bf");
      border = m_ActiveShift == 2 ? QColor("#a3e3ff") : QColor("#63bae0");
      textCol = QColor("#10161d");
    } else if (m_Style == KeyStyle::ClearKey) {
      bg = m_Dark ? QColor("#2f2326") : QColor("#fbecee");
      border = m_Dark ? QColor("#5e3c42") : QColor("#dfb1b8");
      textCol = m_Dark ? QColor("#f4b6be") : QColor("#8f2431");
    }

    if (hovered && m_Style != KeyStyle::ShiftAmber && m_Style != KeyStyle::ShiftCyan) {
      bg = m_Dark ? bg.lighter(118) : bg.darker(104);
      border = m_Dark ? QColor("#546073") : QColor("#9aa6b8");
    }
    if (down && m_Style != KeyStyle::ShiftAmber && m_Style != KeyStyle::ShiftCyan) {
      bg = m_Dark ? bg.darker(110) : bg.darker(108);
    }

    if (m_ActiveShift == 1 && !m_LeftAmber.isEmpty()) {
      border = QColor("#e3a341");
    } else if (m_ActiveShift == 2 && !m_RightCyan.isEmpty()) {
      border = QColor("#5bc0eb");
    }

    p.setPen(QPen(border, 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(cap, 6.0, 6.0);

    QFont pf("Segoe UI");
    pf.setPixelSize(m_Style == KeyStyle::Digit ? 13 : 11);
    pf.setWeight(m_Style == KeyStyle::Digit || m_Style == KeyStyle::EnterWide ? QFont::Bold : QFont::DemiBold);
    p.setFont(pf);
    p.setPen(textCol);
    const QRectF primaryRect = m_RightCyan.isEmpty()
                                   ? cap
                                   : QRectF(cap.left(), cap.top() + 1.0, cap.width(), cap.height() - 12.0);
    p.drawText(primaryRect, Qt::AlignCenter, m_Primary);

    if (!m_RightCyan.isEmpty()) {
      QFont bf("Segoe UI");
      bf.setPixelSize(9);
      bf.setWeight(QFont::DemiBold);
      p.setFont(bf);
      const QColor cyan = m_Dark ? (m_ActiveShift == 2 ? QColor("#a8e6ff") : QColor("#6bbbe3"))
                                 : (m_ActiveShift == 2 ? QColor("#0d638a") : QColor("#1e7ca8"));
      p.setPen(cyan);
      p.drawText(QRectF(cap.left(), cap.bottom() - 12.0, cap.width(), 11.0),
                 Qt::AlignHCenter | Qt::AlignVCenter, m_RightCyan);
    }
  }

 private:
  QString m_Primary;
  QString m_LeftAmber;
  QString m_RightCyan;
  KeyStyle m_Style;
  bool m_Dark = true;
  int m_ActiveShift = 0;
};

QString BuildTooltip(const QString& primary, const QString& primaryDesc,
                     const QString& left, const QString& leftDesc,
                     const QString& right, const QString& rightDesc) {
  QStringList lines;
  if (!primaryDesc.isEmpty())
    lines << QString("<b>%1</b> — %2").arg(primary.toHtmlEscaped(), primaryDesc.toHtmlEscaped());
  if (!leftDesc.isEmpty())
    lines << QString("<span style=\"color:#e9b13d;\"><b>↰ %1</b></span> — %2")
                 .arg(left.toHtmlEscaped(), leftDesc.toHtmlEscaped());
  if (!rightDesc.isEmpty())
    lines << QString("<span style=\"color:#5bc0eb;\"><b>↱ %1</b></span> — %2")
                 .arg(right.toHtmlEscaped(), rightDesc.toHtmlEscaped());
  return lines.join("<br>");
}

double DecimalToDdmmss(double deg) {
  const double sign = deg < 0.0 ? -1.0 : 1.0;
  const double a = std::fabs(deg);
  long long tot = static_cast<long long>(std::llround(a * 3600.0));
  const long long d = tot / 3600;
  tot %= 3600;
  const long long m = tot / 60;
  const long long s = tot % 60;
  return sign * (static_cast<double>(d) + static_cast<double>(m) / 100.0 + static_cast<double>(s) / 10000.0);
}

bool IsInsideStructuredEntry(const QString& text) {
  // 2'6" or 45d30'30" is finished at its closing inch/second mark, so the next operator key acts on the stack.
  static const QRegularExpression finished(R"(^[0-9dD°'.\s/-]*"$)");
  if (finished.match(text).hasMatch()) return false;
  for (QChar ch : text) {
    if (ch == '\'' || ch == '"' || ch == '[' || ch == '(' || ch.isLetter()) return true;
  }
  return false;
}

}  // namespace

EditorCalcDialog::EditorCalcDialog(QuickCalcHost host, QWidget* parent)
    : QDialog(parent, Qt::Tool), m_Host(std::move(host)) {
  setObjectName("surveyorQuickCalc");
  setWindowTitle("Surveyor Calculator (Ctrl+8)");
  setFixedWidth(382);

  LoadSettings();

  const bool dark = !qApp->property("cadLightTheme").toBool();
  setStyleSheet(QtApplyTheme(R"(
    #surveyorQuickCalc { background:@n2@; }
    #calcDisplay {
      background:@n1@;
      border:1px solid @n5@;
      border-radius:6px;
    }
    #calcSegGroup {
      background:@n2@;
      border:1px solid @n5@;
      border-radius:4px;
    }
    QPushButton[calcSeg="true"] {
      background:transparent;
      color:@n12@;
      border:0;
      border-radius:3px;
      padding:2px 6px;
      font-size:10px;
      font-weight:700;
    }
    QPushButton[calcSeg="true"]:hover { color:@n18@; }
    QPushButton[calcSeg="true"]:checked {
      background:@selection@;
      color:@strong@;
    }
    QPushButton[calcIconBtn="true"] {
      background:@n2@;
      color:@n13@;
      border:1px solid @n5@;
      border-radius:4px;
      padding:2px 6px;
      font-size:11px;
      font-weight:700;
    }
    QPushButton[calcIconBtn="true"]:hover { color:@n19@; border-color:@n7@; }
    #calcStatusBadge {
      color:@n12@;
      font-family:Consolas, monospace;
      font-size:10px;
      font-weight:700;
      background:transparent;
    }
    #calcAlgExpr {
      color:@n12@;
      font-family:Consolas, monospace;
      font-size:12px;
      font-weight:500;
      padding:2px 4px 0 4px;
      background:transparent;
    }
    #calcFeedback {
      color:@strong@;
      font-family:Consolas, monospace;
      font-size:10.5px;
      background:transparent;
    }
    #calcEntrySep { background:@n4@; max-height:1px; }
    #calcInput {
      color:@n19@;
      background:transparent;
      border:0;
      font-family:Consolas, monospace;
      font-size:16px;
      font-weight:700;
      padding:2px 4px 0 4px;
      selection-background-color:@fill@;
    }
    QPushButton[calcTool="true"] {
      background:@n3@;
      color:@n17@;
      border:1px solid @n5@;
      border-radius:5px;
      padding:4px 6px;
      font-size:11px;
      font-weight:600;
    }
    QPushButton[calcTool="true"]:hover {
      background:@n4@;
      border-color:@n7@;
      color:@n19@;
    }
    QPushButton[calcTool="true"]:checked {
      background:@selection@;
      border-color:@edge@;
      color:@strong@;
    }
    QPushButton[calcSnap="true"] {
      background:@n3@;
      color:#72c0e6;
      border:1px solid @n5@;
      border-radius:4px;
      padding:3px 2px;
      font-family:Consolas, monospace;
      font-size:10.5px;
      font-weight:700;
    }
    QPushButton[calcSnap="true"]:hover {
      background:@n4@;
      border-color:#5bc0eb;
      color:#a8e6ff;
    }
    QPushButton[calcPrimary="true"] {
      background:@fill@;
      color:#14171c;
      border:1px solid @strong@;
      border-radius:5px;
      padding:4px 10px;
      font-size:11px;
      font-weight:700;
    }
    QPushButton[calcPrimary="true"]:hover { background:@strong@; }
    #calcDivider { background:@n5@; max-height:1px; }
    #calcHistory {
      background:@n1@;
      border:1px solid @n5@;
      border-radius:6px;
      color:@n17@;
      font-family:Consolas, monospace;
      font-size:11px;
    }
  )", dark));

  auto* lay = new QVBoxLayout(this);
  lay->setContentsMargins(10, 10, 10, 10);
  lay->setSpacing(7);

  // --- GoSurvey Display Card ---
  auto* disp = new QFrame(this);
  disp->setObjectName("calcDisplay");
  auto* dispLay = new QVBoxLayout(disp);
  dispLay->setContentsMargins(10, 8, 10, 8);
  dispLay->setSpacing(3);

  auto* modeRow = new QHBoxLayout;
  modeRow->setSpacing(6);

  auto makeSeg = [&](const QString& label, const QString& tip, bool checked, QWidget* parent) {
    auto* b = new QPushButton(label, parent);
    b->setProperty("calcSeg", true);
    b->setCheckable(true);
    b->setChecked(checked);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    return b;
  };

  auto* entryGroup = new QFrame(disp);
  entryGroup->setObjectName("calcSegGroup");
  auto* entryLay = new QHBoxLayout(entryGroup);
  entryLay->setContentsMargins(2, 2, 2, 2);
  entryLay->setSpacing(1);
  m_BtnAlg = makeSeg("ALG", "Algebraic mode: type full expressions (e.g. sin(45)*120) and press Enter", !m_RpnMode, entryGroup);
  m_BtnRpn = makeSeg("RPN", "RPN stack mode: type a value and press Enter (or +, -, *, /) to operate on X and Y", m_RpnMode, entryGroup);
  entryLay->addWidget(m_BtnAlg);
  entryLay->addWidget(m_BtnRpn);
  modeRow->addWidget(entryGroup);

  auto* angleGroup = new QFrame(disp);
  angleGroup->setObjectName("calcSegGroup");
  auto* angleLay = new QHBoxLayout(angleGroup);
  angleLay->setContentsMargins(2, 2, 2, 2);
  angleLay->setSpacing(1);
  m_BtnDeg = makeSeg("DEG", "Degrees mode for sin, cos, tan, asin, acos, atan", m_AngleMode == AngleMode::Deg, angleGroup);
  m_BtnRad = makeSeg("RAD", "Radians mode for sin, cos, tan, asin, acos, atan", m_AngleMode == AngleMode::Rad, angleGroup);
  m_BtnGrad = makeSeg("GRAD", "Gradians (400 gon) mode for sin, cos, tan, asin, acos, atan", m_AngleMode == AngleMode::Grad, angleGroup);
  angleLay->addWidget(m_BtnDeg);
  angleLay->addWidget(m_BtnRad);
  angleLay->addWidget(m_BtnGrad);
  modeRow->addWidget(angleGroup);

  modeRow->addStretch(1);
  m_StatusBadge = new QLabel(disp);
  m_StatusBadge->setObjectName("calcStatusBadge");
  modeRow->addWidget(m_StatusBadge);

  m_BtnSettings = new QPushButton("⚙", disp);
  m_BtnSettings->setProperty("calcIconBtn", true);
  m_BtnSettings->setFocusPolicy(Qt::NoFocus);
  m_BtnSettings->setCursor(Qt::PointingHandCursor);
  m_BtnSettings->setToolTip("Open Calculator Settings");
  modeRow->addWidget(m_BtnSettings);
  dispLay->addLayout(modeRow);

  // Stack register container (visible in RPN mode: T, Z, Y, X, and optional LASTx)
  m_StackContainer = new QWidget(disp);
  m_StackLayout = new QVBoxLayout(m_StackContainer);
  m_StackLayout->setContentsMargins(0, 2, 0, 2);
  m_StackLayout->setSpacing(1);
  dispLay->addWidget(m_StackContainer);

  // Algebraic expression readout line (visible in ALG mode)
  m_AlgExprLine = new QLabel(" ", disp);
  m_AlgExprLine->setObjectName("calcAlgExpr");
  m_AlgExprLine->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_AlgExprLine->setTextInteractionFlags(Qt::TextSelectableByMouse);
  dispLay->addWidget(m_AlgExprLine);

  m_FeedbackLine = new QLabel(disp);
  m_FeedbackLine->setObjectName("calcFeedback");
  m_FeedbackLine->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_FeedbackLine->hide();
  dispLay->addWidget(m_FeedbackLine);

  auto* entrySep = new QFrame(disp);
  entrySep->setObjectName("calcEntrySep");
  entrySep->setFixedHeight(1);
  m_EntrySep = entrySep;
  dispLay->addWidget(entrySep);

  m_Input = new QLineEdit(disp);
  m_Input->setObjectName("calcInput");
  m_Input->setAlignment(Qt::AlignRight);
  m_Input->setPlaceholderText("");
  m_Input->setToolTip("Type a number, feet-inches (12'-7 1/2\"), DMS (45d30'30\"), or expression and press Enter.");
  m_Input->installEventFilter(this);
  dispLay->addWidget(m_Input);
  lay->addWidget(disp);

  m_PickStatus = new QLabel(this);
  m_PickStatus->hide();
  QtSetTone(m_PickStatus, "warning");
  lay->addWidget(m_PickStatus);

  // --- Native GoSurvey Drawing & Action Toolbar ---
  auto* toolRow = new QHBoxLayout;
  toolRow->setSpacing(4);

  auto addToolBtn = [&](const QString& label, const QString& tip, const char* prop,
                        std::function<void()> onClick, bool checkable = false) {
    auto* b = new QPushButton(label, this);
    b->setProperty(prop, true);
    b->setCheckable(checkable);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    connect(b, &QPushButton::clicked, this, std::move(onClick));
    toolRow->addWidget(b);
    return b;
  };

  addToolBtn("Pick Obj",
             "Click any drawing object (Circle, Arc, Line, Polyline, Block, Text, Survey Point) to grab its radius, angle, length, scale, area, or elevation",
             "calcTool", [this] { StartPickObject(); });
  addToolBtn("Dist/Brg", "Pick 2 points in the drawing for Distance, Bearing & Grade", "calcTool",
             [this] { StartPickDistance(); });
  addToolBtn("3-Pt ∠", "Pick 3 points (BS → OCC → FS) for turned horizontal angle", "calcTool",
             [this] { StartPickAngle(); });
  m_BtnTape = addToolBtn("Tape", "Show or hide the calculation history tape", "calcTool",
                         [this] { ExecuteAction("TAPE"); }, true);
  addToolBtn("Copy", "Copy X register (or current input) to clipboard", "calcTool",
             [this] { ExecuteAction("COPY"); });
  addToolBtn("Send", "Send X register (or 'cal expression) to the active command line", "calcPrimary",
             [this] { ExecuteAction("SEND"); });
  lay->addLayout(toolRow);

  // --- Top Snap Row (1-click live OSNAP picks directly into calculator) ---
  auto* snapRow = new QHBoxLayout;
  snapRow->setSpacing(4);
  struct SnapBtnDef { const char* label; const char* name; int ordinal; const char* tip; };
  constexpr SnapBtnDef kSnaps[] = {
      {"END", "ENDPOINT", 0, "Pick an Endpoint in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"MID", "MIDPOINT", 1, "Pick a Midpoint in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"CEN", "CENTER", 2, "Pick a Circle/Arc Center in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"INT", "INTERSECTION", 7, "Pick an Intersection in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"PER", "PERPENDICULAR", 4, "Pick a Perpendicular point in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"SRV", "SURVEY POINT", 5, "Pick a Survey Point in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"NEA", "NEAREST", 17, "Pick a Nearest point in the drawing (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
      {"PT", "POINT", -1, "Pick any point in the drawing using active snaps (pushes [E,N,Z] to X in RPN, or inserts into ALG expression)"},
  };
  for (const auto& s : kSnaps) {
    auto* b = new QPushButton(s.label, this);
    b->setProperty("calcSnap", true);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(s.tip);
    const QString name = s.name;
    const int ord = s.ordinal;
    connect(b, &QPushButton::clicked, this, [this, name, ord] {
      StartPickSnap(name, ord);
    });
    snapRow->addWidget(b);
  }
  lay->addLayout(snapRow);

  // --- Collapsible Calculation Tape ---
  m_Drawer = new QWidget(this);
  auto* drawerLay = new QVBoxLayout(m_Drawer);
  drawerLay->setContentsMargins(0, 0, 0, 0);
  drawerLay->setSpacing(0);
  m_History = new QListWidget(m_Drawer);
  m_History->setObjectName("calcHistory");
  m_History->setFixedHeight(84);
  m_History->setToolTip("Calculation tape. Double-click any line to insert its value.");
  drawerLay->addWidget(m_History);
  m_Drawer->hide();
  lay->addWidget(m_Drawer);

  auto* div = new QFrame(this);
  div->setObjectName("calcDivider");
  div->setFixedHeight(1);
  lay->addWidget(div);

  auto addKey = [&](QGridLayout* grid, int r, int c, int colSpan,
                    const QString& prim, const QString& primId, const QString& primDesc,
                    const QString& left, const QString& leftId, const QString& leftDesc,
                    const QString& right, const QString& rightId, const QString& rightDesc,
                    KeyStyle style = KeyStyle::Standard) {
    const QString tip = BuildTooltip(prim, primDesc, left, leftDesc, right, rightDesc);
    auto* btn = new CalcKeyButton(prim, left, right, tip, style, dark, this);
    m_KeyWidgets.push_back(btn);
    if (style == KeyStyle::EnterWide) m_EnterKey = btn;
    connect(btn, &QAbstractButton::clicked, this, [this, primId, leftId, rightId] {
      DispatchKey(primId, leftId, rightId);
    });
    grid->addWidget(btn, r, c, 1, colSpan);
  };

  // --- Upper Scientific & Entry Deck (6 columns × 2 rows) ---
  auto* upper = new QGridLayout;
  upper->setSpacing(4);
  upper->setContentsMargins(0, 0, 0, 0);

  addKey(upper, 0, 0, 1, "SIN", "FN:sin", "Sine (uses active DEG / RAD / GRAD mode)",
         "ASIN", "FN:asin", "Inverse sine (returns active angle mode)",
         "", "", "");
  addKey(upper, 0, 1, 1, "COS", "FN:cos", "Cosine (uses active DEG / RAD / GRAD mode)",
         "ACOS", "FN:acos", "Inverse cosine (returns active angle mode)",
         "π", "TOK:pi", "Insert π (3.14159265359)");
  addKey(upper, 0, 2, 1, "TAN", "FN:tan", "Tangent (uses active DEG / RAD / GRAD mode)",
         "ATAN", "FN:atan", "Inverse tangent (returns active angle mode)",
         "", "", "");
  addKey(upper, 0, 3, 1, "√x", "FN:sqrt", "Square root",
         "x²", "OP:SQR", "Square value (x²)",
         "ABS", "FN:abs", "Absolute value");
  addKey(upper, 0, 4, 1, "yˣ", "TOK:^", "Raise to power (y^x)",
         "LOG", "FN:log", "Base-10 logarithm",
         "LN", "FN:ln", "Natural logarithm");
  addKey(upper, 0, 5, 1, "1/x", "OP:INV", "Reciprocal (1/x)",
         "10ˣ", "OP:10X", "10 raised to x",
         "eˣ", "FN:exp", "Exponential (e^x)");

  addKey(upper, 1, 0, 2, "ENTER", "ENTER", "Process input and push onto X (clears entry line)",
         "LASTx", "LASTX", "Recall LASTx register",
         "x<>y", "SWAP", "Swap X and Y registers", KeyStyle::EnterWide);
  addKey(upper, 1, 2, 1, "+/-", "NEG", "Toggle sign (+/-)",
         "RND", "FN:round", "Round to nearest integer",
         ",", "TOK:,", "Insert comma separator");
  addKey(upper, 1, 3, 1, "'", "TOK:'", "Insert feet / arc-minutes symbol (') e.g. 12'-7 1/2\" or 45d30'",
         "d", "TOK:d", "Insert 'd' for DMS angle entry (e.g. 45d30'30\")",
         "-", "TOK:-", "Insert dash for DMS or feet-inches (e.g. 45-30-30 or 12'-6\")");
  addKey(upper, 1, 4, 1, "\"", "TOK:\"", "Insert inches / arc-seconds symbol (\") e.g. 12'-7 1/2\" or 45d30'30\"",
         "(", "TOK:(", "Insert opening parenthesis '('",
         ")", "TOK:)", "Insert closing parenthesis ')'");
  addKey(upper, 1, 5, 1, "⌫", "BS", "Backspace one character (or drop X if entry is empty)",
         "␣", "TOK: ", "Insert space (for fractional inches like 12' 7 1/2\")",
         "DROP", "DROP", "Drop X register", KeyStyle::ClearKey);

  lay->addLayout(upper);

  // --- Lower 5-Column Numeric & Surveyor Conversion Deck ---
  auto* lower = new QGridLayout;
  lower->setSpacing(4);
  lower->setContentsMargins(0, 2, 0, 0);

  addKey(lower, 0, 0, 1, "'CAL", "RUNCAL", "Run current expression as transparent 'cal in command bar",
         "dist()", "TOK:dist(", "Insert dist(p1, p2) 3D distance function",
         "ang()", "TOK:ang(", "Insert ang(p1, p2) azimuth function");
  addKey(lower, 0, 1, 1, "7", "TOK:7", "Digit 7",
         "→FT-IN", "CONV:FTIN", "Convert decimal feet to architectural feet-inches (12.625 → 12'-7 1/2\")",
         "→DEC FT", "CONV:DECFT", "Parse feet-inches (e.g. 12'-7 1/2\") to decimal feet", KeyStyle::Digit);
  addKey(lower, 0, 2, 1, "8", "TOK:8", "Digit 8",
         "HMS→", "CONV:HMS2DD", "Convert DD.MMSS (45.3030) or DMS (45-30-30) to decimal degrees",
         "→HMS", "CONV:DD2HMS", "Convert decimal degrees to DMS (45°30′30″ / 45.3030)", KeyStyle::Digit);
  addKey(lower, 0, 3, 1, "9", "TOK:9", "Digit 9",
         "→M US", "CONV:FT2MUS", "Convert US Survey Feet to Meters (× 1200/3937)",
         "→US FT", "CONV:M2FTUS", "Convert Meters to US Survey Feet (× 3937/1200)", KeyStyle::Digit);
  addKey(lower, 0, 4, 1, "÷", "OP:/", "Divide",
         "÷CSF", "CONV:DIVCSF", "Grid → Ground: divide by drawing Combined Scale Factor",
         "%", "CONV:PCT", "Divide by 100 (percent)");

  addKey(lower, 1, 0, 1, "↰", "SHIFT_L", "Amber Shift — activates top gold legends",
         "", "", "", "", "", "", KeyStyle::ShiftAmber);
  addKey(lower, 1, 1, 1, "4", "TOK:4", "Digit 4",
         "→M INT", "CONV:FT2MINT", "Convert International Feet to Meters (× 0.3048)",
         "→INT FT", "CONV:M2FTINT", "Convert Meters to International Feet (÷ 0.3048)", KeyStyle::Digit);
  addKey(lower, 1, 2, 1, "5", "TOK:5", "Digit 5",
         "→ACRE", "CONV:SF2AC", "Convert square feet to acres (÷ 43,560)",
         "→SQ FT", "CONV:AC2SF", "Convert acres to square feet (× 43,560)", KeyStyle::Digit);
  addKey(lower, 1, 3, 1, "6", "TOK:6", "Digit 6",
         "→HA", "CONV:SM2HA", "Convert square meters to hectares (÷ 10,000)",
         "→SQ M", "CONV:HA2SM", "Convert hectares to square meters (× 10,000)", KeyStyle::Digit);
  addKey(lower, 1, 4, 1, "×", "OP:*", "Multiply",
         "×CSF", "CONV:MULCSF", "Ground → Grid: multiply by drawing Combined Scale Factor",
         "pld()", "TOK:pld(", "Insert pld(p1, p2, dist) point along line");

  addKey(lower, 2, 0, 1, "↱", "SHIFT_R", "Cyan Shift — activates bottom blue legends",
         "", "", "", "", "", "", KeyStyle::ShiftCyan);
  addKey(lower, 2, 1, 1, "1", "TOK:1", "Digit 1",
         "[", "TOK:[", "Insert '[' to start a 3D vector offset (e.g. [0, 1, 0])",
         "]", "TOK:]", "Insert ']' to close a 3D vector offset", KeyStyle::Digit);
  addKey(lower, 2, 2, 1, "2", "TOK:2", "Digit 2",
         "hdist()", "TOK:hdist(", "Insert hdist(p1, p2) horizontal 2D distance function",
         "len()", "TOK:len(", "Insert len(vec) vector length function", KeyStyle::Digit);
  addKey(lower, 2, 3, 1, "3", "TOK:3", "Digit 3",
         "unit()", "TOK:unit(", "Insert unit(vec) unit direction vector function",
         "plt()", "TOK:plt(", "Insert plt(p1, p2, t) point at fraction t along line", KeyStyle::Digit);
  addKey(lower, 2, 4, 1, "−", "OP:-", "Subtract",
         "SLOPE%", "CONV:RATIO2PCT", "Convert H:V slope ratio (e.g. 4 for 4:1) to % grade",
         "H:V", "CONV:PCT2RATIO", "Convert % grade (e.g. 2.5) to H:V slope ratio (40:1)");

  addKey(lower, 3, 0, 1, "C", "CLR", "Clear entry line (if empty, clears X to 0)",
         "CLR ALL", "CLRALL", "Clear entry, X/Y/Z/T/LASTx, memory, and tape",
         "R↓", "ROLL", "Roll stack down (X → T, Y → X, Z → Y, T → Z)", KeyStyle::ClearKey);
  addKey(lower, 3, 1, 1, "0", "TOK:0", "Digit 0",
         "dms()", "TOK:dms(", "Insert dms(DD.MMSS) converter function",
         "mid()", "TOK:mid(", "Insert mid(p1, p2) midpoint function", KeyStyle::Digit);
  addKey(lower, 3, 2, 1, ".", "TOK:.", "Decimal point",
         "/", "TOK:/", "Insert fraction slash '/' (for feet-inches like 12' 7 1/2\")",
         " ", "TOK: ", "Insert space", KeyStyle::Digit);
  addKey(lower, 3, 3, 1, "ANS", "ANS", "Insert X register into entry line",
         "STO", "STO", "Store X register into memory",
         "RCL", "RCL", "Recall value stored in memory");
  addKey(lower, 3, 4, 1, "+", "OP:+", "Add",
         "GRADE∠", "CONV:PCT2ANG", "Convert % grade to vertical angle (DMS)",
         "∠→%", "CONV:ANG2PCT", "Convert vertical angle (deg) to % grade");

  lay->addLayout(lower);

  connect(m_BtnAlg, &QPushButton::clicked, this, [this] { SetRpnMode(false); });
  connect(m_BtnRpn, &QPushButton::clicked, this, [this] { SetRpnMode(true); });
  connect(m_BtnDeg, &QPushButton::clicked, this, [this] { SetAngleMode(AngleMode::Deg); });
  connect(m_BtnRad, &QPushButton::clicked, this, [this] { SetAngleMode(AngleMode::Rad); });
  connect(m_BtnGrad, &QPushButton::clicked, this, [this] { SetAngleMode(AngleMode::Grad); });
  connect(m_BtnSettings, &QPushButton::clicked, this, [this] { OpenSettingsDialog(); });
  connect(m_Input, &QLineEdit::returnPressed, this, [this] { ExecuteAction("ENTER"); });
  connect(m_History, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
    if (!item) return;
    const QString v = item->data(Qt::UserRole).toString();
    if (!v.isEmpty()) {
      m_Input->insert(v);
      m_Input->setFocus(Qt::OtherFocusReason);
    }
  });

  RebuildStackRows();
  SetRpnMode(m_RpnMode);
}

bool EditorCalcDialog::eventFilter(QObject* watched, QEvent* event) {
  if (watched == m_Input && event->type() == QEvent::KeyPress) {
    auto* ke = static_cast<QKeyEvent*>(event);
    const int key = ke->key();
    const QString txt = m_Input->text();
    const QString trimmed = txt.trimmed();

    if (key == Qt::Key_Escape) {
      if (!txt.isEmpty()) {
        m_Input->clear();
        m_AlgJustEvaluated = false;
        m_FeedbackText.clear();
        RefreshDisplay();
        return true;
      }
      return false;
    }

    if (key == Qt::Key_Backspace && txt.isEmpty() && m_RpnMode) {
      ExecuteAction("DROP");
      return true;
    }

    if (m_RpnMode) {
      // Seamless RPN keyboard operators when not typing a vector/snap/ft-in expression
      const bool structured = IsInsideStructuredEntry(trimmed);
      const bool hasSpace = trimmed.contains(' ');
      if (!structured) {
        if (key == Qt::Key_Plus) {
          ExecuteAction("OP:+");
          return true;
        }
        if (key == Qt::Key_Asterisk) {
          ExecuteAction("OP:*");
          return true;
        }
        if (key == Qt::Key_Slash && !hasSpace) {
          ExecuteAction("OP:/");
          return true;
        }
        if (key == Qt::Key_Minus && !trimmed.contains('-')) {
          ExecuteAction("OP:-");
          return true;
        }
      }
    } else {
      // Standard Algebraic calculator keyboard entry:
      // - After '=' evaluates, typing a digit/decimal/paren/letter starts a fresh entry
      // - Typing +, -, *, /, ^ chains directly onto the displayed result
      const bool isOp = (key == Qt::Key_Plus || key == Qt::Key_Minus ||
                         key == Qt::Key_Asterisk || key == Qt::Key_Slash ||
                         key == Qt::Key_AsciiCircum);
      if (isOp) {
        m_AlgJustEvaluated = false;
        if (trimmed.isEmpty() && !m_LastSubmitValue.isEmpty()) {
          const QString op = ke->text();
          m_Input->setText(m_LastSubmitValue + op);
          return true;
        }
      } else if (m_AlgJustEvaluated) {
        const QString ch = ke->text();
        if (!ch.isEmpty() && ch[0].isPrint() && !(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
          m_AlgJustEvaluated = false;
          m_Input->clear();
        } else if (key == Qt::Key_Backspace) {
          m_AlgJustEvaluated = false;
        }
      }
    }
  }
  return QDialog::eventFilter(watched, event);
}

void EditorCalcDialog::LoadSettings() {
  QSettings s("GoSurvey", "SurveyorCalc");
  m_RpnMode = s.value("rpnMode", false).toBool();
  const int am = s.value("angleMode", 0).toInt();
  m_AngleMode = am == 1 ? AngleMode::Rad : (am == 2 ? AngleMode::Grad : AngleMode::Deg);
  m_VisibleStackLevels = std::clamp(s.value("visibleStackLevels", 4).toInt(), 1, 4);
  m_ShowLastX = s.value("showLastX", true).toBool();
  m_DecimalPlaces = s.value("decimalPlaces", 4).toInt();
  m_FractionDenom = s.value("fractionDenom", 16).toInt();
  if (m_FractionDenom != 8 && m_FractionDenom != 16 && m_FractionDenom != 32) m_FractionDenom = 16;
  m_AlwaysParseDdmmss = s.value("alwaysParseDdmmss", false).toBool();
}

void EditorCalcDialog::SaveSettings() const {
  QSettings s("GoSurvey", "SurveyorCalc");
  s.setValue("rpnMode", m_RpnMode);
  s.setValue("angleMode", m_AngleMode == AngleMode::Rad ? 1 : (m_AngleMode == AngleMode::Grad ? 2 : 0));
  s.setValue("visibleStackLevels", m_VisibleStackLevels);
  s.setValue("showLastX", m_ShowLastX);
  s.setValue("decimalPlaces", m_DecimalPlaces);
  s.setValue("fractionDenom", m_FractionDenom);
  s.setValue("alwaysParseDdmmss", m_AlwaysParseDdmmss);
}

void EditorCalcDialog::OpenSettingsDialog() {
  QDialog dlg(this);
  dlg.setWindowTitle("Calculator Settings");
  dlg.setFixedWidth(340);
  const bool dark = !qApp->property("cadLightTheme").toBool();
  dlg.setStyleSheet(QtApplyTheme(R"(
    QDialog { background:@n2@; color:@n18@; }
    QLabel { color:@n16@; font-size:12px; font-weight:600; }
    QComboBox, QSpinBox {
      background:@n3@; color:@n19@; border:1px solid @n5@;
      border-radius:5px; padding:4px 8px; font-size:12px;
    }
    QCheckBox { color:@n17@; font-size:12px; spacing:8px; }
    QPushButton {
      background:@n3@; color:@n18@; border:1px solid @n5@;
      border-radius:5px; padding:5px 14px; font-size:12px; font-weight:600;
    }
    QPushButton:hover { background:@n4@; border-color:@n7@; }
  )", dark));

  auto* v = new QVBoxLayout(&dlg);
  v->setContentsMargins(16, 14, 16, 14);
  v->setSpacing(10);

  auto* grid = new QGridLayout;
  grid->setHorizontalSpacing(12);
  grid->setVerticalSpacing(8);

  grid->addWidget(new QLabel("Visible stack registers:", &dlg), 0, 0);
  auto* comboStack = new QComboBox(&dlg);
  comboStack->addItem("1  (X)", 1);
  comboStack->addItem("2  (Y, X)", 2);
  comboStack->addItem("3  (Z, Y, X)", 3);
  comboStack->addItem("4  (T, Z, Y, X)", 4);
  comboStack->setCurrentIndex(std::clamp(m_VisibleStackLevels - 1, 0, 3));
  grid->addWidget(comboStack, 0, 1);

  grid->addWidget(new QLabel("Display decimals:", &dlg), 1, 0);
  auto* comboDec = new QComboBox(&dlg);
  comboDec->addItem("Auto", -1);
  comboDec->addItem("2 places (0.00)", 2);
  comboDec->addItem("3 places (0.000)", 3);
  comboDec->addItem("4 places (0.0000)", 4);
  comboDec->addItem("6 places (0.000000)", 6);
  const int decIdx = comboDec->findData(m_DecimalPlaces);
  comboDec->setCurrentIndex(decIdx >= 0 ? decIdx : 3);
  grid->addWidget(comboDec, 1, 1);

  grid->addWidget(new QLabel("Feet-inches rounding:", &dlg), 2, 0);
  auto* comboFrac = new QComboBox(&dlg);
  comboFrac->addItem("Nearest 1/8\"", 8);
  comboFrac->addItem("Nearest 1/16\"", 16);
  comboFrac->addItem("Nearest 1/32\"", 32);
  const int fracIdx = comboFrac->findData(m_FractionDenom);
  comboFrac->setCurrentIndex(fracIdx >= 0 ? fracIdx : 1);
  grid->addWidget(comboFrac, 2, 1);

  v->addLayout(grid);

  auto* chkLastX = new QCheckBox("Show LASTx register in display", &dlg);
  chkLastX->setChecked(m_ShowLastX);
  v->addWidget(chkLastX);

  auto* chkDms = new QCheckBox("Auto-parse DD.MMSS on Enter (45.3030 → 45°30′30″)", &dlg);
  chkDms->setChecked(m_AlwaysParseDdmmss);
  v->addWidget(chkDms);

  auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
  connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  v->addWidget(btns);

  if (dlg.exec() == QDialog::Accepted) {
    m_VisibleStackLevels = std::clamp(comboStack->currentData().toInt(), 1, 4);
    m_ShowLastX = chkLastX->isChecked();
    m_DecimalPlaces = comboDec->currentData().toInt();
    m_FractionDenom = comboFrac->currentData().toInt();
    m_AlwaysParseDdmmss = chkDms->isChecked();
    SaveSettings();
    RebuildStackRows();
    RefreshDisplay();
    adjustSize();
  }
  m_Input->setFocus(Qt::OtherFocusReason);
}

void EditorCalcDialog::FocusExpression() {
  m_Input->setFocus(Qt::OtherFocusReason);
  m_Input->selectAll();
}

void EditorCalcDialog::SetShift(ShiftState s) {
  m_Shift = s;
  const int mode = (s == ShiftState::LeftAmber) ? 1 : (s == ShiftState::RightCyan ? 2 : 0);
  for (QWidget* w : m_KeyWidgets) {
    static_cast<CalcKeyButton*>(w)->SetHighlightShift(mode);
  }
  RefreshDisplay();
}

void EditorCalcDialog::SetRpnMode(bool rpn) {
  m_RpnMode = rpn;
  m_AlgJustEvaluated = false;
  m_BtnAlg->setChecked(!rpn);
  m_BtnRpn->setChecked(rpn);
  if (m_StackContainer) m_StackContainer->setVisible(rpn);
  if (m_EntrySep) m_EntrySep->setVisible(rpn);
  if (m_AlgExprLine) m_AlgExprLine->setVisible(!rpn);
  if (m_EnterKey) static_cast<CalcKeyButton*>(m_EnterKey)->SetPrimaryText(rpn ? "ENTER" : "=");
  SaveSettings();
  RefreshDisplay();
  adjustSize();
  m_Input->setFocus(Qt::OtherFocusReason);
}

void EditorCalcDialog::SetAngleMode(AngleMode mode) {
  m_AngleMode = mode;
  m_BtnDeg->setChecked(mode == AngleMode::Deg);
  m_BtnRad->setChecked(mode == AngleMode::Rad);
  m_BtnGrad->setChecked(mode == AngleMode::Grad);
  SaveSettings();
  RefreshDisplay();
  m_Input->setFocus(Qt::OtherFocusReason);
}

QString EditorCalcDialog::FormatScalar(double v) const {
  if (!std::isfinite(v)) return "ERR";
  if (m_DecimalPlaces < 0) return QString::number(v, 'g', 10);
  return QString::number(v, 'f', m_DecimalPlaces);
}

QString EditorCalcDialog::FormatPoint(double x, double y, double z) const {
  const int dec = m_DecimalPlaces < 0 ? 3 : std::min(m_DecimalPlaces, 4);
  if (std::fabs(z) < 1e-9) {
    return QString("[%1, %2]").arg(x, 0, 'f', dec).arg(y, 0, 'f', dec);
  }
  return QString("[%1, %2, %3]").arg(x, 0, 'f', dec).arg(y, 0, 'f', dec).arg(z, 0, 'f', dec);
}

QString EditorCalcDialog::RegisterDisplay(const Register& r) const {
  if (!r.display.isEmpty()) return r.display;
  if (!r.hasScalar) return FormatPoint(r.px, r.py, r.pz);
  return FormatScalar(r.value);
}

QString EditorCalcDialog::RegisterSubmit(const Register& r) const {
  if (!r.submitText.isEmpty()) return r.submitText;
  if (!r.hasScalar) {
    return QString("%1,%2,%3").arg(r.px, 0, 'g', 12).arg(r.py, 0, 'g', 12).arg(r.pz, 0, 'g', 12);
  }
  return QString::number(r.value, 'g', 12);
}

void EditorCalcDialog::RebuildStackRows() {
  for (QWidget* w : m_StackRowWidgets) {
    m_StackLayout->removeWidget(w);
    delete w;
  }
  m_StackRowWidgets.clear();

  const bool dark = !qApp->property("cadLightTheme").toBool();

  // Optional LASTx row at the top of the register block
  if (m_ShowLastX) {
    auto* row = new StackRowButton("LASTx", false, true, dark, m_StackContainer);
    row->setToolTip("LASTx register — click to insert into entry line");
    connect(row, &QAbstractButton::clicked, this, [this] {
      m_Input->insert(RegisterSubmit(m_LastX));
      m_Input->setFocus(Qt::OtherFocusReason);
    });
    m_StackLayout->addWidget(row);
    m_StackRowWidgets.push_back(row);
  }

  // Traditional T, Z, Y, X rows (top down to X)
  static const char* kRegNames[4] = {"X", "Y", "Z", "T"};
  for (int regIdx = m_VisibleStackLevels - 1; regIdx >= 0; --regIdx) {
    auto* row = new StackRowButton(kRegNames[regIdx], regIdx == 0, false, dark, m_StackContainer);
    row->setToolTip(QString("%1 register — click to insert into entry line").arg(kRegNames[regIdx]));
    connect(row, &QAbstractButton::clicked, this, [this, regIdx] {
      m_Input->insert(RegisterSubmit(m_Regs[static_cast<std::size_t>(regIdx)]));
      m_Input->setFocus(Qt::OtherFocusReason);
    });
    m_StackLayout->addWidget(row);
    m_StackRowWidgets.push_back(row);
  }
}

void EditorCalcDialog::RefreshDisplay() {
  const double csf = m_Host.combinedScaleFactor ? m_Host.combinedScaleFactor() : 1.0;
  if (m_Shift == ShiftState::LeftAmber) {
    m_StatusBadge->setText("↰ SHIFT");
    m_StatusBadge->setStyleSheet("color:#e9b13d; font-family:Consolas,monospace; font-size:10px; font-weight:700;");
  } else if (m_Shift == ShiftState::RightCyan) {
    m_StatusBadge->setText("↱ SHIFT");
    m_StatusBadge->setStyleSheet("color:#5bc0eb; font-family:Consolas,monospace; font-size:10px; font-weight:700;");
  } else if (std::fabs(csf - 1.0) > 1e-9) {
    m_StatusBadge->setText(QString("CSF %1").arg(csf, 0, 'f', 6));
    m_StatusBadge->setStyleSheet("");
  } else {
    m_StatusBadge->setText("");
    m_StatusBadge->setStyleSheet("");
  }

  if (m_RpnMode) {
    std::size_t rowIdx = 0;
    if (m_ShowLastX && rowIdx < m_StackRowWidgets.size()) {
      static_cast<StackRowButton*>(m_StackRowWidgets[rowIdx++])->SetValueText(RegisterDisplay(m_LastX));
    }
    for (int regIdx = m_VisibleStackLevels - 1; regIdx >= 0 && rowIdx < m_StackRowWidgets.size(); --regIdx) {
      static_cast<StackRowButton*>(m_StackRowWidgets[rowIdx++])
          ->SetValueText(RegisterDisplay(m_Regs[static_cast<std::size_t>(regIdx)]));
    }
  } else if (m_AlgExprLine) {
    m_AlgExprLine->setText(m_AlgExprText.isEmpty() ? " " : m_AlgExprText);
  }

  if (!m_FeedbackText.isEmpty()) {
    m_FeedbackLine->setText(m_FeedbackText);
    m_FeedbackLine->show();
  } else {
    m_FeedbackLine->hide();
  }
}

void EditorCalcDialog::DispatchKey(const QString& primaryId, const QString& leftId, const QString& rightId) {
  if (primaryId == "SHIFT_L") {
    SetShift(m_Shift == ShiftState::LeftAmber ? ShiftState::None : ShiftState::LeftAmber);
    return;
  }
  if (primaryId == "SHIFT_R") {
    SetShift(m_Shift == ShiftState::RightCyan ? ShiftState::None : ShiftState::RightCyan);
    return;
  }
  QString chosen = primaryId;
  if (m_Shift == ShiftState::LeftAmber && !leftId.isEmpty()) chosen = leftId;
  else if (m_Shift == ShiftState::RightCyan && !rightId.isEmpty()) chosen = rightId;
  SetShift(ShiftState::None);
  ExecuteAction(chosen);
}

void EditorCalcDialog::PushRegister(const Register& reg) {
  m_Regs[3] = m_Regs[2];
  m_Regs[2] = m_Regs[1];
  m_Regs[1] = m_Regs[0];
  m_Regs[0] = reg;
  m_LastSubmitValue = RegisterSubmit(reg);
}

void EditorCalcDialog::PushScalar(double scalar, const QString& displayOverride,
                                  const QString& submitOverride) {
  Register r;
  r.value = scalar;
  r.hasScalar = true;
  r.display = displayOverride;
  r.submitText = submitOverride.isEmpty() ? QString::number(scalar, 'g', 12) : submitOverride;
  PushRegister(r);
}

void EditorCalcDialog::PushPoint(double x, double y, double z, const QString& displayOverride) {
  Register r;
  r.hasScalar = false;
  r.px = x;
  r.py = y;
  r.pz = z;
  r.display = displayOverride;
  r.submitText = QString("%1,%2,%3").arg(x, 0, 'g', 12).arg(y, 0, 'g', 12).arg(z, 0, 'g', 12);
  PushRegister(r);
}

void EditorCalcDialog::RecordTape(const QString& exprLabel, const QString& displayValue,
                                  const QString& rawSubmit) {
  m_LastSubmitValue = rawSubmit;
  auto* item = new QListWidgetItem(exprLabel + " = " + displayValue, m_History);
  item->setData(Qt::UserRole, rawSubmit);
  m_History->scrollToBottom();
  RefreshDisplay();
}

bool EditorCalcDialog::CommitPendingInput() {
  if (m_Input->text().trimmed().isEmpty()) return true;
  EvaluateExpression();
  return m_Input->text().trimmed().isEmpty();
}

void EditorCalcDialog::ApplyUnaryScalar(const QString& label,
                                        const std::function<bool(double, double*, QString*)>& fn) {
  m_FeedbackText.clear();
  double x = 0.0;
  if (m_RpnMode) {
    if (!m_Input->text().trimmed().isEmpty()) {
      if (!CommitPendingInput()) return;
    }
    if (!m_Regs[0].hasScalar) {
      m_FeedbackText = "X is not a scalar";
      RefreshDisplay();
      return;
    }
    x = m_Regs[0].value;
  } else {
    const QString txt = m_Input->text().trimmed();
    if (!txt.isEmpty()) {
      bool ok = false;
      const double v = txt.toDouble(&ok);
      if (ok && std::isfinite(v)) {
        x = v;
      } else {
        const auto unit = m_AngleMode == AngleMode::Rad
                              ? survey::calc::AngleUnit::Radians
                              : (m_AngleMode == AngleMode::Grad ? survey::calc::AngleUnit::Grads
                                                                : survey::calc::AngleUnit::Degrees);
        survey::calc::CalcValue cv;
        if (survey::calc::EvaluateImmediate(txt.toStdString(), &cv, nullptr, unit) && !cv.isPoint) {
          x = cv.scalar;
        } else {
          m_FeedbackText = "Enter a number first";
          RefreshDisplay();
          return;
        }
      }
    } else if (m_Regs[0].hasScalar) {
      x = m_Regs[0].value;
    }
  }
  double r = 0.0;
  QString customDisplay;
  if (!fn(x, &r, &customDisplay)) {
    m_FeedbackText = label + ": domain error";
    RefreshDisplay();
    return;
  }
  m_LastX = m_Regs[0];
  const QString raw = QString::number(r, 'g', 12);
  const QString disp = customDisplay.isEmpty() ? FormatScalar(r) : customDisplay;
  m_Regs[0] = {r, true, 0.0, 0.0, 0.0, customDisplay, raw};
  if (!m_RpnMode) {
    m_AlgExprText = QString("%1(%2) = %3").arg(label).arg(x, 0, 'g', 10).arg(disp);
    m_Input->setText(raw);
    m_AlgJustEvaluated = true;
  }
  RecordTape(QString("%1(%2)").arg(label).arg(x, 0, 'g', 10), disp, raw);
}

void EditorCalcDialog::ApplyBinaryRpnOp(const QString& op) {
  m_FeedbackText.clear();
  if (!m_Input->text().trimmed().isEmpty()) {
    if (!CommitPendingInput()) return;
  }
  const Register& xReg = m_Regs[0];
  const Register& yReg = m_Regs[1];
  Register res{};
  QString opSym = op == "-" ? "−" : (op == "*" ? "×" : (op == "/" ? "÷" : "+"));

  if (xReg.hasScalar && yReg.hasScalar) {
    double r = 0.0;
    if (op == "+") r = yReg.value + xReg.value;
    else if (op == "-") r = yReg.value - xReg.value;
    else if (op == "*") r = yReg.value * xReg.value;
    else if (op == "/") {
      if (std::fabs(xReg.value) < 1e-15) {
        m_FeedbackText = "Divide by zero";
        RefreshDisplay();
        return;
      }
      r = yReg.value / xReg.value;
    }
    res.hasScalar = true;
    res.value = r;
    res.submitText = QString::number(r, 'g', 12);
  } else if (!xReg.hasScalar && !yReg.hasScalar && (op == "+" || op == "-")) {
    const double sgn = (op == "+") ? 1.0 : -1.0;
    res.hasScalar = false;
    res.px = yReg.px + sgn * xReg.px;
    res.py = yReg.py + sgn * xReg.py;
    res.pz = yReg.pz + sgn * xReg.pz;
    res.submitText = QString("%1,%2,%3").arg(res.px, 0, 'g', 12).arg(res.py, 0, 'g', 12).arg(res.pz, 0, 'g', 12);
  } else if (!yReg.hasScalar && xReg.hasScalar && (op == "*" || op == "/")) {
    if (op == "/" && std::fabs(xReg.value) < 1e-15) {
      m_FeedbackText = "Divide by zero";
      RefreshDisplay();
      return;
    }
    const double f = (op == "*") ? xReg.value : (1.0 / xReg.value);
    res.hasScalar = false;
    res.px = yReg.px * f;
    res.py = yReg.py * f;
    res.pz = yReg.pz * f;
    res.submitText = QString("%1,%2,%3").arg(res.px, 0, 'g', 12).arg(res.py, 0, 'g', 12).arg(res.pz, 0, 'g', 12);
  } else if (yReg.hasScalar && !xReg.hasScalar && op == "*") {
    res.hasScalar = false;
    res.px = xReg.px * yReg.value;
    res.py = xReg.py * yReg.value;
    res.pz = xReg.pz * yReg.value;
    res.submitText = QString("%1,%2,%3").arg(res.px, 0, 'g', 12).arg(res.py, 0, 'g', 12).arg(res.pz, 0, 'g', 12);
  } else {
    m_FeedbackText = "Incompatible point / scalar operation";
    RefreshDisplay();
    return;
  }

  const QString exprLabel = RegisterDisplay(yReg) + " " + opSym + " " + RegisterDisplay(xReg);
  m_LastX = m_Regs[0];
  m_Regs[0] = res;
  m_Regs[1] = m_Regs[2];
  m_Regs[2] = m_Regs[3];
  // Classic HP 4-level stack: T replicates on binary pop
  RecordTape(exprLabel, RegisterDisplay(res), RegisterSubmit(res));
}

void EditorCalcDialog::EvaluateExpression() {
  m_FeedbackText.clear();
  const QString raw = m_Input->text().trimmed();
  if (raw.isEmpty()) {
    // Classic RPN ENTER on empty entry duplicates X onto the stack
    if (m_RpnMode) {
      PushRegister(m_Regs[0]);
      RefreshDisplay();
    }
    return;
  }

  auto finishScalar = [&](const QString& exprLabel, double scalar, const QString& dispOverride) {
    const QString s = QString::number(scalar, 'g', 12);
    const QString disp = dispOverride.isEmpty() ? FormatScalar(scalar) : dispOverride;
    m_LastX = m_Regs[0];
    PushScalar(scalar, dispOverride, s);
    if (m_RpnMode) {
      m_Input->clear();
    } else {
      m_AlgExprText = exprLabel + " =";
      m_Input->setText(dispOverride.isEmpty() ? FormatScalar(scalar) : dispOverride);
      m_AlgJustEvaluated = true;
    }
    RecordTape(exprLabel, disp, s);
  };

  // 1. Optional auto-parse DD.MMSS when enabled and input looks like a plain decimal number
  if (m_AlwaysParseDdmmss) {
    bool isPlain = false;
    raw.toDouble(&isPlain);
    if (isPlain && raw.contains('.')) {
      double deg = 0.0;
      if (survey::transparent::ParseAngleDeg(raw.toStdString(), true, &deg)) {
        finishScalar(raw + " (DMS)", deg, QString("%1°").arg(FormatScalar(deg)));
        return;
      }
    }
  }

  // 2. Plain number fast path
  {
    bool ok = false;
    const double v = raw.toDouble(&ok);
    if (ok && std::isfinite(v)) {
      if (m_RpnMode) {
        PushScalar(v);
        m_Input->clear();
        RefreshDisplay();
      } else {
        finishScalar(raw, v, {});
      }
      return;
    }
  }

  // 3. Full math / trig / vector expression
  const auto unit = m_AngleMode == AngleMode::Rad
                        ? survey::calc::AngleUnit::Radians
                        : (m_AngleMode == AngleMode::Grad ? survey::calc::AngleUnit::Grads
                                                          : survey::calc::AngleUnit::Degrees);
  survey::calc::CalcPlan plan;
  std::string err;
  if (!survey::calc::ParseExpression(raw.toStdString(), &plan, &err)) {
    double ft = 0.0;
    if (survey::calc::ParseFeetInches(raw.toStdString(), &ft)) {
      finishScalar(raw, ft, QString("%1 ft").arg(FormatScalar(ft)));
      return;
    }
    double deg = 0.0;
    if (survey::transparent::ParseAngleDeg(raw.toStdString(), false, &deg)) {
      finishScalar(raw, deg, QString("%1°").arg(FormatScalar(deg)));
      return;
    }
    m_FeedbackText = "ERR: " + QString::fromStdString(err);
    RefreshDisplay();
    return;
  }

  if (!plan.snapRequests.empty()) {
    // Resolve every snap pick directly inside the calculator with one-shot OSNAP armed!
    auto sharedPlan = std::make_shared<survey::calc::CalcPlan>(std::move(plan));
    RunPlanSnapPicks(sharedPlan, 0, {});
    return;
  }

  survey::calc::CalcValue val;
  if (!survey::calc::EvaluatePlan(plan, {}, &val, &err, unit)) {
    m_FeedbackText = "ERR: " + QString::fromStdString(err);
    RefreshDisplay();
    return;
  }

  const QString pretty = val.isPoint ? FormatPoint(val.point.x, val.point.y, val.point.z)
                                     : FormatScalar(val.scalar);
  const QString submit = val.isPoint
                             ? QString("%1,%2,%3")
                                   .arg(val.point.x, 0, 'g', 12)
                                   .arg(val.point.y, 0, 'g', 12)
                                   .arg(val.point.z, 0, 'g', 12)
                             : QString::number(val.scalar, 'g', 12);
  m_LastX = m_Regs[0];
  if (val.isPoint) {
    PushPoint(val.point.x, val.point.y, val.point.z);
  } else {
    PushScalar(val.scalar, {}, submit);
  }
  if (m_RpnMode) {
    m_Input->clear();
  } else {
    m_AlgExprText = raw + " =";
    m_Input->setText(pretty);
    m_AlgJustEvaluated = true;
  }
  RecordTape(raw, pretty, submit);
}

void EditorCalcDialog::RunPlanSnapPicks(std::shared_ptr<survey::calc::CalcPlan> plan, std::size_t idx,
                                        std::vector<survey::calc::Vec3> picks) {
  if (!plan || !m_Host.pickViewportPoint) return;
  if (idx >= plan->snapRequests.size()) {
    m_PickStatus->hide();
    const auto unit = m_AngleMode == AngleMode::Rad
                          ? survey::calc::AngleUnit::Radians
                          : (m_AngleMode == AngleMode::Grad ? survey::calc::AngleUnit::Grads
                                                            : survey::calc::AngleUnit::Degrees);
    survey::calc::CalcValue val;
    std::string err;
    if (!survey::calc::EvaluatePlan(*plan, picks, &val, &err, unit)) {
      m_FeedbackText = "ERR: " + QString::fromStdString(err);
      RefreshDisplay();
      return;
    }
    const QString src = QString::fromStdString(plan->source);
    const QString pretty = val.isPoint ? FormatPoint(val.point.x, val.point.y, val.point.z)
                                       : FormatScalar(val.scalar);
    const QString submit = val.isPoint
                               ? QString("%1,%2,%3")
                                     .arg(val.point.x, 0, 'g', 12)
                                     .arg(val.point.y, 0, 'g', 12)
                                     .arg(val.point.z, 0, 'g', 12)
                               : QString::number(val.scalar, 'g', 12);
    m_LastX = m_Regs[0];
    if (val.isPoint) {
      PushPoint(val.point.x, val.point.y, val.point.z);
    } else {
      PushScalar(val.scalar, {}, submit);
    }
    if (m_RpnMode) {
      m_Input->clear();
    } else {
      m_AlgExprText = src + " =";
      m_Input->setText(pretty);
      m_AlgJustEvaluated = true;
    }
    RecordTape(src, pretty, submit);
    raise();
    activateWindow();
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }

  const auto& req = plan->snapRequests[idx];
  const QString prompt = QString("Pick %1 (%2 of %3) in drawing (Esc to cancel)...")
                             .arg(QString::fromStdString(req.label))
                             .arg(idx + 1)
                             .arg(plan->snapRequests.size());
  m_PickStatus->setText(prompt);
  m_PickStatus->show();
  m_Host.pickViewportPoint(prompt, req.snapKindOrdinal,
                           [this, plan, idx, picks = std::move(picks)](bool ok, double e, double n, double z) mutable {
                             if (!ok) {
                               m_PickStatus->hide();
                               m_FeedbackText = "Snap pick cancelled";
                               RefreshDisplay();
                               raise();
                               m_Input->setFocus(Qt::OtherFocusReason);
                               return;
                             }
                             picks.push_back({e, n, z});
                             RunPlanSnapPicks(plan, idx + 1, std::move(picks));
                           });
}

void EditorCalcDialog::ExecuteAction(const QString& id) {
  m_FeedbackText.clear();
  if (id.startsWith("TOK:")) {
    const QString tok = id.mid(4);
    if (!m_RpnMode && m_AlgJustEvaluated) {
      m_AlgJustEvaluated = false;
      if (tok != "^" && tok != "," && tok != ")" && tok != "'" && tok != "\"") {
        m_Input->clear();
      }
    }
    m_Input->insert(tok);
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id.startsWith("OP:")) {
    const QString op = id.mid(3);
    if (op == "SQR") {
      ApplyUnaryScalar("x²", [](double x, double* r, QString*) { *r = x * x; return true; });
      return;
    }
    if (op == "INV") {
      ApplyUnaryScalar("1/x", [](double x, double* r, QString*) {
        if (std::fabs(x) < 1e-15) return false;
        *r = 1.0 / x;
        return true;
      });
      return;
    }
    if (op == "10X") {
      ApplyUnaryScalar("10ˣ", [](double x, double* r, QString*) {
        *r = std::pow(10.0, x);
        return std::isfinite(*r);
      });
      return;
    }
    if (m_RpnMode) {
      if (op == "+" || op == "-" || op == "*" || op == "/") {
        ApplyBinaryRpnOp(op);
      }
    } else {
      m_AlgJustEvaluated = false;
      if (m_Input->text().trimmed().isEmpty()) {
        m_Input->setText(RegisterSubmit(m_Regs[0]) + op);
      } else {
        m_Input->insert(op);
      }
      m_Input->setFocus(Qt::OtherFocusReason);
    }
    return;
  }
  if (id.startsWith("FN:")) {
    const QString fn = id.mid(3);
    const auto unit = m_AngleMode == AngleMode::Rad
                          ? survey::calc::AngleUnit::Radians
                          : (m_AngleMode == AngleMode::Grad ? survey::calc::AngleUnit::Grads
                                                            : survey::calc::AngleUnit::Degrees);
    if (m_RpnMode) {
      // Vector length shortcut: √x on a Point register returns 3D vector length!
      if (fn == "sqrt" && m_Input->text().trimmed().isEmpty() && !m_Regs[0].hasScalar) {
        m_LastX = m_Regs[0];
        const double len = std::sqrt(m_Regs[0].px * m_Regs[0].px + m_Regs[0].py * m_Regs[0].py + m_Regs[0].pz * m_Regs[0].pz);
        const QString raw = QString::number(len, 'g', 12);
        const QString lbl = "len(" + RegisterDisplay(m_Regs[0]) + ")";
        m_Regs[0] = {len, true, 0.0, 0.0, 0.0, {}, raw};
        RecordTape(lbl, FormatScalar(len), raw);
        return;
      }
      ApplyUnaryScalar(fn, [fn, unit](double v, double* r, QString*) {
        survey::calc::CalcValue cv;
        if (!survey::calc::EvaluateImmediate((fn + "(" + QString::number(v, 'g', 15) + ")").toStdString(),
                                             &cv, nullptr, unit))
          return false;
        *r = cv.scalar;
        return true;
      });
      return;
    }
    if (m_AlgJustEvaluated) {
      m_AlgJustEvaluated = false;
      m_Input->clear();
    }
    m_Input->insert(fn + "(");
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id.startsWith("CONV:")) {
    const QString c = id.mid(5);
    const double csf = m_Host.combinedScaleFactor ? m_Host.combinedScaleFactor() : 1.0;
    const int fracDenom = m_FractionDenom;
    if (c == "FTIN") {
      ApplyUnaryScalar("→FT-IN", [fracDenom](double ft, double* r, QString* disp) {
        *r = ft;
        *disp = QString::fromStdString(survey::calc::FormatFeetInches(ft, fracDenom));
        return true;
      });
    } else if (c == "DECFT") {
      double ft = 0.0;
      const QString src = m_Input->text().trimmed();
      if (survey::calc::ParseFeetInches(src.toStdString(), &ft)) {
        m_LastX = m_Regs[0];
        const QString s = QString::number(ft, 'g', 12);
        const QString disp = QString("%1 ft").arg(FormatScalar(ft));
        PushScalar(ft, disp, s);
        m_Input->clear();
        RecordTape(src, disp, s);
      } else {
        m_FeedbackText = "Type ft-in (e.g. 12'-7 1/2\") then ↱ →DEC FT";
        RefreshDisplay();
      }
    } else if (c == "HMS2DD") {
      double deg = 0.0;
      const bool fromInput = !m_Input->text().trimmed().isEmpty();
      const QString src = fromInput ? m_Input->text().trimmed() : RegisterSubmit(m_Regs[0]);
      if (survey::transparent::ParseAngleDeg(src.toStdString(), true, &deg)) {
        m_LastX = m_Regs[0];
        const QString s = QString::number(deg, 'g', 12);
        const QString disp = QString("%1°").arg(FormatScalar(deg));
        if (fromInput) PushScalar(deg, disp, s);
        else m_Regs[0] = {deg, true, 0.0, 0.0, 0.0, disp, s};
        m_Input->clear();
        RecordTape("HMS→ " + src, disp, s);
      } else {
        m_FeedbackText = "Invalid DMS / DD.MMSS value";
        RefreshDisplay();
      }
    } else if (c == "DD2HMS") {
      ApplyUnaryScalar("→HMS", [](double deg, double* r, QString* disp) {
        *r = DecimalToDdmmss(deg);
        *disp = QString("%1  (%2)")
                    .arg(QString::fromStdString(survey::transparent::FormatAngleDms(deg)))
                    .arg(*r, 0, 'f', 4);
        return true;
      });
    } else if (c == "FT2MUS") {
      ApplyUnaryScalar("USft→m", [this](double x, double* r, QString* d) { *r = x * survey::calc::kMetersPerUsSurveyFoot; *d = FormatScalar(*r) + " m"; return true; });
    } else if (c == "M2FTUS") {
      ApplyUnaryScalar("m→USft", [this](double x, double* r, QString* d) { *r = x / survey::calc::kMetersPerUsSurveyFoot; *d = FormatScalar(*r) + " USft"; return true; });
    } else if (c == "FT2MINT") {
      ApplyUnaryScalar("ft→m", [this](double x, double* r, QString* d) { *r = x * survey::calc::kMetersPerIntlFoot; *d = FormatScalar(*r) + " m"; return true; });
    } else if (c == "M2FTINT") {
      ApplyUnaryScalar("m→ft", [this](double x, double* r, QString* d) { *r = x / survey::calc::kMetersPerIntlFoot; *d = FormatScalar(*r) + " ft"; return true; });
    } else if (c == "SF2AC") {
      ApplyUnaryScalar("sf→ac", [this](double x, double* r, QString* d) { *r = x / survey::calc::kSqFtPerAcre; *d = FormatScalar(*r) + " ac"; return true; });
    } else if (c == "AC2SF") {
      ApplyUnaryScalar("ac→sf", [this](double x, double* r, QString* d) { *r = x * survey::calc::kSqFtPerAcre; *d = FormatScalar(*r) + " sq ft"; return true; });
    } else if (c == "SM2HA") {
      ApplyUnaryScalar("m²→ha", [this](double x, double* r, QString* d) { *r = x / survey::calc::kSqMPerHectare; *d = FormatScalar(*r) + " ha"; return true; });
    } else if (c == "HA2SM") {
      ApplyUnaryScalar("ha→m²", [this](double x, double* r, QString* d) { *r = x * survey::calc::kSqMPerHectare; *d = FormatScalar(*r) + " m²"; return true; });
    } else if (c == "RATIO2PCT") {
      ApplyUnaryScalar("H:V→%", [](double x, double* r, QString* d) { if (std::fabs(x) < 1e-12) return false; *r = 100.0 / x; *d = QString("%1%").arg(*r, 0, 'f', 3); return true; });
    } else if (c == "PCT2RATIO") {
      ApplyUnaryScalar("%→H:V", [](double x, double* r, QString* d) { if (std::fabs(x) < 1e-12) return false; *r = 100.0 / x; *d = QString("%1:1").arg(*r, 0, 'f', 2); return true; });
    } else if (c == "PCT2ANG") {
      ApplyUnaryScalar("%→∠", [](double x, double* r, QString* d) {
        *r = std::atan(x / 100.0) * (180.0 / kCalcPi);
        *d = QString::fromStdString(survey::transparent::FormatAngleDms(*r));
        return true;
      });
    } else if (c == "ANG2PCT") {
      ApplyUnaryScalar("∠→%", [](double x, double* r, QString* d) {
        *r = std::tan(x * (kCalcPi / 180.0)) * 100.0;
        *d = QString("%1%").arg(*r, 0, 'f', 3);
        return true;
      });
    } else if (c == "MULCSF") {
      ApplyUnaryScalar("×CSF", [this, csf](double x, double* r, QString* d) { *r = x * csf; *d = FormatScalar(*r) + " (Grid)"; return true; });
    } else if (c == "DIVCSF") {
      ApplyUnaryScalar("÷CSF", [this, csf](double x, double* r, QString* d) { if (csf <= 0.0) return false; *r = x / csf; *d = FormatScalar(*r) + " (Ground)"; return true; });
    } else if (c == "PCT") {
      ApplyUnaryScalar("%", [](double x, double* r, QString*) { *r = x / 100.0; return true; });
    }
    return;
  }

  if (id == "ENTER") { EvaluateExpression(); m_Input->setFocus(Qt::OtherFocusReason); return; }
  if (id == "BS") {
    if (!m_Input->text().isEmpty()) m_Input->backspace();
    else if (m_RpnMode) ExecuteAction("DROP");
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id == "DROP") {
    m_Regs[0] = m_Regs[1];
    m_Regs[1] = m_Regs[2];
    m_Regs[2] = m_Regs[3];
    m_Regs[3] = {};
    RefreshDisplay();
    return;
  }
  if (id == "CLR") {
    m_AlgJustEvaluated = false;
    if (!m_Input->text().isEmpty()) m_Input->clear();
    else if (m_RpnMode) m_Regs[0] = {};
    else m_AlgExprText.clear();
    RefreshDisplay();
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id == "CLRALL") {
    m_Input->clear();
    m_Regs = {};
    m_LastX = {};
    m_Memory = 0.0;
    m_AlgExprText.clear();
    m_AlgJustEvaluated = false;
    m_FeedbackText.clear();
    m_LastSubmitValue.clear();
    m_History->clear();
    RefreshDisplay();
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id == "NEG") {
    if (!m_Input->text().trimmed().isEmpty()) {
      const QString t = m_Input->text();
      m_Input->setText(t.startsWith('-') ? t.mid(1) : "-" + t);
      m_Input->setFocus(Qt::OtherFocusReason);
      return;
    }
    if (!m_Regs[0].hasScalar) {
      m_LastX = m_Regs[0];
      m_Regs[0].px = -m_Regs[0].px;
      m_Regs[0].py = -m_Regs[0].py;
      m_Regs[0].pz = -m_Regs[0].pz;
      m_Regs[0].display.clear();
      m_Regs[0].submitText = QString("%1,%2,%3").arg(m_Regs[0].px, 0, 'g', 12).arg(m_Regs[0].py, 0, 'g', 12).arg(m_Regs[0].pz, 0, 'g', 12);
      RefreshDisplay();
      return;
    }
    ApplyUnaryScalar("+/-", [](double x, double* r, QString*) { *r = -x; return true; });
    return;
  }
  if (id == "STO") {
    if (!m_Input->text().trimmed().isEmpty()) CommitPendingInput();
    if (m_Regs[0].hasScalar) {
      m_Memory = m_Regs[0].value;
      m_FeedbackText = QString("STO = %1").arg(FormatScalar(m_Memory));
      RefreshDisplay();
    }
    return;
  }
  if (id == "RCL") {
    if (m_RpnMode && m_Input->text().trimmed().isEmpty()) {
      PushScalar(m_Memory);
      RefreshDisplay();
    } else {
      m_Input->insert(QString::number(m_Memory, 'g', 12));
      m_Input->setFocus(Qt::OtherFocusReason);
    }
    return;
  }
  if (id == "ANS") {
    m_Input->insert(RegisterSubmit(m_Regs[0]));
    m_Input->setFocus(Qt::OtherFocusReason);
    return;
  }
  if (id == "LASTX") {
    if (m_RpnMode && m_Input->text().trimmed().isEmpty()) {
      PushRegister(m_LastX);
      RefreshDisplay();
    } else {
      m_Input->insert(RegisterSubmit(m_LastX));
      m_Input->setFocus(Qt::OtherFocusReason);
    }
    return;
  }
  if (id == "SWAP") {
    std::swap(m_Regs[0], m_Regs[1]);
    RefreshDisplay();
    return;
  }
  if (id == "ROLL") {
    const Register x = m_Regs[0];
    m_Regs[0] = m_Regs[1];
    m_Regs[1] = m_Regs[2];
    m_Regs[2] = m_Regs[3];
    m_Regs[3] = x;
    RefreshDisplay();
    return;
  }
  if (id == "TAPE") {
    const bool show = !m_Drawer->isVisible();
    m_Drawer->setVisible(show);
    if (m_BtnTape) m_BtnTape->setChecked(show);
    adjustSize();
    return;
  }
  if (id == "COPY") {
    const QString v = !m_Input->text().trimmed().isEmpty()
                          ? m_Input->text().trimmed()
                          : RegisterSubmit(m_Regs[0]);
    if (!v.isEmpty()) {
      QApplication::clipboard()->setText(v);
      m_FeedbackText = "Copied: " + v;
      RefreshDisplay();
    }
    return;
  }
  if (id == "RUNCAL") {
    const QString ex = m_Input->text().trimmed();
    if (!ex.isEmpty() && m_Host.sendToCommandLine) m_Host.sendToCommandLine("'cal " + ex);
    return;
  }
  if (id == "SEND") {
    if (!m_Host.sendToCommandLine) return;
    const QString ex = m_Input->text().trimmed();
    if (!ex.isEmpty()) {
      survey::calc::CalcPlan plan;
      if (survey::calc::ParseExpression(ex.toStdString(), &plan) && !plan.snapRequests.empty()) {
        m_Host.sendToCommandLine("'cal " + ex);
        return;
      }
      EvaluateExpression();
    }
    const QString out = RegisterSubmit(m_Regs[0]);
    if (!out.isEmpty()) m_Host.sendToCommandLine(out);
    return;
  }
}

void EditorCalcDialog::StartPickSnap(const QString& snapLabel, int snapKindOrdinal) {
  if (!m_Host.pickViewportPoint) return;
  const QString prompt = QString("Pick %1 in drawing (Esc to cancel)...").arg(snapLabel);
  m_PickStatus->setText(prompt);
  m_PickStatus->show();
  m_Host.pickViewportPoint(prompt, snapKindOrdinal, [this, snapLabel](bool ok, double e, double n, double z) {
    m_PickStatus->hide();
    if (!ok) {
      raise();
      m_Input->setFocus(Qt::OtherFocusReason);
      return;
    }
    const QString pretty = FormatPoint(e, n, z);
    const QString submit = QString("%1,%2,%3").arg(e, 0, 'g', 12).arg(n, 0, 'g', 12).arg(z, 0, 'g', 12);
    if (m_RpnMode) {
      // Commit any pending typed number first, then push the snapped 3D point onto X
      if (!m_Input->text().trimmed().isEmpty()) CommitPendingInput();
      m_LastX = m_Regs[0];
      PushPoint(e, n, z);
      RecordTape(snapLabel, pretty, submit);
    } else {
      if (m_AlgJustEvaluated) {
        m_AlgJustEvaluated = false;
        m_Input->clear();
      }
      const QString vecLit = QString("[%1, %2, %3]").arg(e, 0, 'f', 4).arg(n, 0, 'f', 4).arg(z, 0, 'f', 4);
      m_Input->insert(vecLit);
      m_LastX = m_Regs[0];
      PushPoint(e, n, z);
      RecordTape(snapLabel, pretty, submit);
    }
    raise();
    activateWindow();
    m_Input->setFocus(Qt::OtherFocusReason);
  });
}

void EditorCalcDialog::StartPickObject() {
  if (!m_Host.pickObjectInfo) return;
  const QString prompt = "Click any object (Circle, Arc, Line, Polyline, Block, Text, Point) — Esc to cancel...";
  m_PickStatus->setText(prompt);
  m_PickStatus->show();
  m_Host.pickObjectInfo(prompt, [this](bool ok, QuickCalcObjectInfo info) {
    m_PickStatus->hide();
    if (!ok || info.props.empty()) {
      m_FeedbackText = ok ? "No object found at click" : "Object pick cancelled";
      RefreshDisplay();
      raise();
      m_Input->setFocus(Qt::OtherFocusReason);
      return;
    }

    const bool dark = !qApp->property("cadLightTheme").toBool();
    QDialog popup(this, Qt::Popup | Qt::FramelessWindowHint);
    popup.setAttribute(Qt::WA_TranslucentBackground, true);
    popup.setObjectName("calcObjPopup");

    auto* outerLay = new QVBoxLayout(&popup);
    outerLay->setContentsMargins(0, 0, 0, 0);
    auto* card = new QFrame(&popup);
    card->setObjectName("calcObjCard");
    outerLay->addWidget(card);

    popup.setStyleSheet(QtApplyTheme(R"(
      #calcObjCard {
        background:@n2@;
        border:1px solid @n6@;
        border-radius:8px;
      }
      #calcObjHeader {
        background:@n1@;
        border-top-left-radius:7px;
        border-top-right-radius:7px;
        border-bottom:1px solid @n5@;
      }
      #calcObjTitle {
        color:@strong@;
        font-family:Segoe UI;
        font-size:12px;
        font-weight:700;
      }
      #calcObjHint {
        color:@n11@;
        font-family:Segoe UI;
        font-size:10px;
        font-weight:500;
      }
      QPushButton[calcObjRow="true"] {
        background:transparent;
        border:1px solid transparent;
        border-radius:5px;
        padding:0;
      }
      QPushButton[calcObjRow="true"]:hover {
        background:@selection@;
        border-color:@edge@;
      }
      QLabel[calcObjKey="true"] {
        color:@n15@;
        font-family:Segoe UI;
        font-size:11.5px;
        font-weight:600;
        background:transparent;
      }
      QLabel[calcObjVal="true"] {
        color:@n19@;
        font-family:Consolas, monospace;
        font-size:12px;
        font-weight:700;
        background:transparent;
      }
      QLabel[calcObjPtVal="true"] {
        color:#72c0e6;
        font-family:Consolas, monospace;
        font-size:11.5px;
        font-weight:700;
        background:transparent;
      }
    )", dark));

    auto* cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(0, 0, 0, 6);
    cardLay->setSpacing(2);

    auto* hdr = new QFrame(card);
    hdr->setObjectName("calcObjHeader");
    auto* hdrLay = new QHBoxLayout(hdr);
    hdrLay->setContentsMargins(12, 8, 12, 7);
    hdrLay->setSpacing(10);
    auto* titleLbl = new QLabel(info.objectTitle, hdr);
    titleLbl->setObjectName("calcObjTitle");
    auto* hintLbl = new QLabel(m_RpnMode ? "Click → push to X" : "Click → insert", hdr);
    hintLbl->setObjectName("calcObjHint");
    hdrLay->addWidget(titleLbl);
    hdrLay->addStretch(1);
    hdrLay->addWidget(hintLbl);
    cardLay->addWidget(hdr);

    auto* listWrap = new QWidget(card);
    auto* listLay = new QVBoxLayout(listWrap);
    listLay->setContentsMargins(6, 4, 6, 0);
    listLay->setSpacing(2);
    cardLay->addWidget(listWrap);

    int chosenIdx = -1;
    for (int i = 0; i < static_cast<int>(info.props.size()); ++i) {
      const QuickCalcObjectProp& prop = info.props[static_cast<std::size_t>(i)];
      auto* rowBtn = new QPushButton(listWrap);
      rowBtn->setProperty("calcObjRow", true);
      rowBtn->setCursor(Qt::PointingHandCursor);
      rowBtn->setFocusPolicy(Qt::NoFocus);
      rowBtn->setMinimumHeight(28);
      auto* rowLay = new QHBoxLayout(rowBtn);
      rowLay->setContentsMargins(8, 4, 8, 4);
      rowLay->setSpacing(18);
      auto* keyLbl = new QLabel(prop.label, rowBtn);
      keyLbl->setProperty("calcObjKey", true);
      keyLbl->setAttribute(Qt::WA_TransparentForMouseEvents);
      auto* valLbl = new QLabel(prop.detail, rowBtn);
      valLbl->setProperty(prop.isPoint ? "calcObjPtVal" : "calcObjVal", true);
      valLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
      valLbl->setAttribute(Qt::WA_TransparentForMouseEvents);
      rowLay->addWidget(keyLbl);
      rowLay->addStretch(1);
      rowLay->addWidget(valLbl);
      connect(rowBtn, &QPushButton::clicked, &popup, [&popup, &chosenIdx, i] {
        chosenIdx = i;
        popup.accept();
      });
      listLay->addWidget(rowBtn);
    }

    popup.setMinimumWidth(268);
    popup.adjustSize();
    popup.move(QCursor::pos() + QPoint(8, 8));
    popup.exec();

    if (chosenIdx >= 0 && chosenIdx < static_cast<int>(info.props.size())) {
      const QuickCalcObjectProp& prop = info.props[static_cast<std::size_t>(chosenIdx)];
      const QString tapeLabel = info.objectTitle + " · " + prop.label;
      if (prop.isPoint) {
        const QString pretty = FormatPoint(prop.px, prop.py, prop.pz);
        const QString submit = QString("%1,%2,%3")
                                   .arg(prop.px, 0, 'g', 12)
                                   .arg(prop.py, 0, 'g', 12)
                                   .arg(prop.pz, 0, 'g', 12);
        if (m_RpnMode) {
          if (!m_Input->text().trimmed().isEmpty()) CommitPendingInput();
          m_LastX = m_Regs[0];
          PushPoint(prop.px, prop.py, prop.pz);
        } else {
          if (m_AlgJustEvaluated) {
            m_AlgJustEvaluated = false;
            m_Input->clear();
          }
          const QString vecLit = QString("[%1, %2, %3]")
                                     .arg(prop.px, 0, 'f', 4)
                                     .arg(prop.py, 0, 'f', 4)
                                     .arg(prop.pz, 0, 'f', 4);
          m_Input->insert(vecLit);
          m_LastX = m_Regs[0];
          PushPoint(prop.px, prop.py, prop.pz);
        }
        RecordTape(tapeLabel, pretty, submit);
      } else {
        const QString raw = QString::number(prop.scalar, 'g', 12);
        const QString disp = FormatScalar(prop.scalar);
        if (m_RpnMode) {
          if (!m_Input->text().trimmed().isEmpty()) CommitPendingInput();
          m_LastX = m_Regs[0];
          PushScalar(prop.scalar, {}, raw);
        } else {
          if (m_AlgJustEvaluated) {
            m_AlgJustEvaluated = false;
            m_Input->clear();
          }
          m_Input->insert(raw);
          m_AlgExprText = tapeLabel + " = " + prop.detail;
          m_LastX = m_Regs[0];
          PushScalar(prop.scalar, {}, raw);
        }
        RecordTape(tapeLabel, disp, raw);
      }
    }
    raise();
    activateWindow();
    m_Input->setFocus(Qt::OtherFocusReason);
  });
}

void EditorCalcDialog::StartPickPoint() {
  StartPickSnap("POINT", -1);
}

void EditorCalcDialog::StartPickDistance() {
  if (!m_Host.pickViewportPoint) return;
  m_PickStatus->setText("Pick Point 1 for Distance / Bearing...");
  m_PickStatus->show();
  m_Host.pickViewportPoint("QuickCalc: Pick point 1", -1, [this](bool ok1, double e1, double n1, double z1) {
    if (!ok1) { m_PickStatus->hide(); return; }
    m_PickStatus->setText("Pick Point 2 for Distance / Bearing...");
    m_Host.pickViewportPoint("QuickCalc: Pick point 2", -1, [=](bool ok2, double e2, double n2, double z2) {
      m_PickStatus->hide();
      if (!ok2) return;
      const double hd = std::hypot(e2 - e1, n2 - n1);
      const double dz = z2 - z1;
      double az = 0.0;
      const QString brg = survey::transparent::AzimuthBetween({e1, n1}, {e2, n2}, &az)
                              ? QString::fromStdString(survey::transparent::FormatBearingDms(az))
                              : QString("--");
      const double gradePct = hd > 1e-9 ? (dz / hd) * 100.0 : 0.0;
      const QString raw = QString::number(hd, 'g', 12);
      const QString disp = QString("%1 ft · %2 · %3%").arg(FormatScalar(hd)).arg(brg).arg(gradePct, 0, 'f', 2);
      PushScalar(hd, disp, raw);
      if (!m_RpnMode) {
        m_AlgExprText = "Dist · " + disp;
        m_Input->setText(raw);
        m_AlgJustEvaluated = true;
      }
      RecordTape("Dist", disp, raw);
      raise();
      activateWindow();
      m_Input->setFocus(Qt::OtherFocusReason);
    });
  });
}

void EditorCalcDialog::StartPickAngle() {
  if (!m_Host.pickViewportPoint) return;
  m_PickStatus->setText("Pick Backsight point (1 of 3)...");
  m_PickStatus->show();
  m_Host.pickViewportPoint("QuickCalc: Pick Backsight", -1, [this](bool ok1, double bx, double by, double) {
    if (!ok1) { m_PickStatus->hide(); return; }
    m_PickStatus->setText("Pick Occupied vertex (2 of 3)...");
    m_Host.pickViewportPoint("QuickCalc: Pick Occupied", -1, [=](bool ok2, double ox, double oy, double) {
      if (!ok2) { m_PickStatus->hide(); return; }
      m_PickStatus->setText("Pick Foresight point (3 of 3)...");
      m_Host.pickViewportPoint("QuickCalc: Pick Foresight", -1, [=](bool ok3, double fx, double fy, double) {
        m_PickStatus->hide();
        if (!ok3) return;
        double bsAz = 0.0, fsAz = 0.0;
        if (!survey::transparent::AzimuthBetween({ox, oy}, {bx, by}, &bsAz) ||
            !survey::transparent::AzimuthBetween({ox, oy}, {fx, fy}, &fsAz)) {
          m_FeedbackText = "ERR: coincident points";
          RefreshDisplay();
          return;
        }
        const double ar = survey::transparent::NormalizeAzimuthDeg(fsAz - bsAz);
        const QString raw = QString::number(ar, 'g', 12);
        const QString disp = QString("%1 (%2°)").arg(QString::fromStdString(survey::transparent::FormatAngleDms(ar))).arg(FormatScalar(ar));
        PushScalar(ar, disp, raw);
        if (!m_RpnMode) {
          m_AlgExprText = "3-Pt ∠ · " + disp;
          m_Input->setText(raw);
          m_AlgJustEvaluated = true;
        }
        RecordTape("AR", disp, raw);
        raise();
        activateWindow();
        m_Input->setFocus(Qt::OtherFocusReason);
      });
    });
  });
}
