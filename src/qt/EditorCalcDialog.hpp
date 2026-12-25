#pragma once

#include <QDialog>
#include <QString>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace survey::calc {
struct CalcPlan;
struct Vec3;
}  // namespace survey::calc

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QVBoxLayout;
class QWidget;

/// One selectable numeric or 3D point property extracted from a picked CAD/survey object.
struct QuickCalcObjectProp {
  QString label;    ///< e.g. "Radius", "Azimuth", "Scale X", "Elevation (Z)"
  QString detail;   ///< Formatted preview shown in popup menu, e.g. "25.0000" or "N 45°30'00\" E"
  bool isPoint = false;
  double scalar = 0.0;
  double px = 0.0;
  double py = 0.0;
  double pz = 0.0;
};

struct QuickCalcObjectInfo {
  QString objectTitle;  ///< e.g. "Circle", "Line", "Block: TREE", "Survey Point #104"
  std::vector<QuickCalcObjectProp> props;
};

/// Callbacks supplied by EditorWindow so EditorCalcDialog stays decoupled from Commands internals.
struct QuickCalcHost {
  /// Submits a value or expression (e.g. "125.5" or "'cal end + [0,1,0]") to the command line.
  std::function<void(const QString& text)> sendToCommandLine;
  /// Requests one snapped viewport point pick (world E, N, Z); snapKindOrdinal >= 0 arms one-shot OSNAP.
  std::function<void(const QString& statusPrompt, int snapKindOrdinal,
                     std::function<void(bool ok, double e, double n, double z)> done)>
      pickViewportPoint;
  /// Requests one viewport click on a drawing object and returns its inspectable properties.
  std::function<void(const QString& statusPrompt,
                     std::function<void(bool ok, QuickCalcObjectInfo info)> done)>
      pickObjectInfo;
  /// Returns the drawing's active combined scale factor (or 1.0).
  std::function<double()> combinedScaleFactor;
};

/// GoSurvey Surveyor Scientific & COGO Calculator (Ctrl+8 / QUICKCALC).
class EditorCalcDialog final : public QDialog {
 public:
  EditorCalcDialog(QuickCalcHost host, QWidget* parent = nullptr);

  void FocusExpression();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  enum class ShiftState { None, LeftAmber, RightCyan };
  enum class AngleMode { Deg, Rad, Grad };

  struct Register {
    double value = 0.0;
    bool hasScalar = true;
    double px = 0.0;
    double py = 0.0;
    double pz = 0.0;
    QString display;     ///< Formatted display string (empty = auto-format value/point)
    QString submitText;  ///< Raw value sent to command line or inserted on click
  };

  void LoadSettings();
  void SaveSettings() const;
  void OpenSettingsDialog();
  void SetShift(ShiftState s);
  void SetRpnMode(bool rpn);
  void SetAngleMode(AngleMode mode);
  void RebuildStackRows();
  void RefreshDisplay();
  QString FormatScalar(double v) const;
  QString FormatPoint(double x, double y, double z) const;
  QString RegisterDisplay(const Register& r) const;
  QString RegisterSubmit(const Register& r) const;
  void DispatchKey(const QString& primaryId, const QString& leftId, const QString& rightId);
  void ExecuteAction(const QString& actionId);
  void EvaluateExpression();
  void RunPlanSnapPicks(std::shared_ptr<survey::calc::CalcPlan> plan, std::size_t idx,
                        std::vector<survey::calc::Vec3> picks);
  bool CommitPendingInput();
  void ApplyUnaryScalar(const QString& label, const std::function<bool(double, double*, QString*)>& fn);
  void ApplyBinaryRpnOp(const QString& op);
  void PushRegister(const Register& reg);
  void PushScalar(double scalar, const QString& displayOverride = {}, const QString& submitOverride = {});
  void PushPoint(double x, double y, double z, const QString& displayOverride = {});
  void RecordTape(const QString& exprLabel, const QString& displayValue, const QString& rawSubmit);
  void StartPickSnap(const QString& snapLabel, int snapKindOrdinal);
  void StartPickObject();
  void StartPickPoint();
  void StartPickDistance();
  void StartPickAngle();

  QuickCalcHost m_Host;
  bool m_RpnMode = false;
  AngleMode m_AngleMode = AngleMode::Deg;
  ShiftState m_Shift = ShiftState::None;

  // Persisted calculator settings
  int m_VisibleStackLevels = 4;  // 1=X, 2=Y..X, 3=Z..X, 4=T..X
  bool m_ShowLastX = true;
  int m_DecimalPlaces = 4;       // -1 = Auto, else 2/3/4/6
  int m_FractionDenom = 16;      // 8, 16, 32
  bool m_AlwaysParseDdmmss = false;

  // Traditional 4-register RPN stack: [0]=X, [1]=Y, [2]=Z, [3]=T + LASTx + STO memory
  std::array<Register, 4> m_Regs{};
  Register m_LastX{};
  double m_Memory = 0.0;
  QString m_LastSubmitValue;
  QString m_AlgExprText;
  bool m_AlgJustEvaluated = false;
  QString m_FeedbackText;

  QPushButton* m_BtnAlg = nullptr;
  QPushButton* m_BtnRpn = nullptr;
  QPushButton* m_BtnDeg = nullptr;
  QPushButton* m_BtnRad = nullptr;
  QPushButton* m_BtnGrad = nullptr;
  QPushButton* m_BtnSettings = nullptr;
  QLabel* m_StatusBadge = nullptr;
  QLabel* m_AlgExprLine = nullptr;
  QLabel* m_FeedbackLine = nullptr;
  QWidget* m_StackContainer = nullptr;
  QVBoxLayout* m_StackLayout = nullptr;
  std::vector<QWidget*> m_StackRowWidgets;  // StackRowButton*
  QWidget* m_EntrySep = nullptr;
  QLineEdit* m_Input = nullptr;
  QLabel* m_PickStatus = nullptr;
  QWidget* m_EnterKey = nullptr;

  // Collapsible Tape drawer
  QWidget* m_Drawer = nullptr;
  QListWidget* m_History = nullptr;
  QPushButton* m_BtnTape = nullptr;
  std::vector<QWidget*> m_KeyWidgets;
};
