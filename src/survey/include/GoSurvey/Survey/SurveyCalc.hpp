#pragma once

// Surveyor expression calculator ('CAL and Ctrl+8 QuickCalc) + unit conversion helpers.
// Supports scalar and 3D point/vector arithmetic, trig in degrees, geometry functions
// (dist, ang, mid, pld, plt, len, unit, dot, cross), and 3-letter OSNAP placeholders
// (end, mid, cen, int, qua, per, nea, nod, geo, srv, app, srf, sta, cur).

#include <string>
#include <vector>

namespace survey::calc {

struct Vec3 {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

struct CalcValue {
  bool isPoint = false;
  double scalar = 0.0;
  Vec3 point{};
};

/// One snap pick required before an expression can be evaluated.
struct SnapRequest {
  std::string token;       ///< Uppercase 3-letter token, e.g. "END", "CEN", "INT"
  std::string label;       ///< Human label, e.g. "ENDPOINT", "CENTER", "INTERSECTION"
  int snapKindOrdinal = -1;///< Maps 1:1 to CadSnap::Kind int value (-1 = any point pick)
};

/// Opaque compiled expression plan (holds AST + ordered list of snap picks).
struct CalcPlan {
  std::string source;
  std::vector<SnapRequest> snapRequests;
  /// Internal AST node storage (kept flat so CalcPlan is trivially copyable/movable).
  struct Node {
    enum class Op : unsigned char {
      Number,
      SnapSlot,
      VectorLit,
      Neg,
      Add,
      Sub,
      Mul,
      Div,
      Pow,
      Func,
    } op = Op::Number;
    double num = 0.0;
    int slot = -1;
    std::string funcName;
    std::vector<int> args;
  };
  std::vector<Node> nodes;
  int root = -1;
};

/// Angle unit used by trig functions (sin, cos, tan, asin, acos, atan, atan2).
enum class AngleUnit : unsigned char { Degrees, Radians, Grads };

/// Parses \p expr into \p outPlan. Collects any 3-letter OSNAP placeholders left-to-right.
[[nodiscard]] bool ParseExpression(const std::string& expr, CalcPlan* outPlan,
                                   std::string* outError = nullptr);

/// Evaluates \p plan using \p pickedPoints (must have size == plan.snapRequests.size()).
[[nodiscard]] bool EvaluatePlan(const CalcPlan& plan, const std::vector<Vec3>& pickedPoints,
                                CalcValue* outValue, std::string* outError = nullptr,
                                AngleUnit angleUnit = AngleUnit::Degrees);

/// Convenience for expressions with no snap placeholders.
[[nodiscard]] bool EvaluateImmediate(const std::string& expr, CalcValue* outValue,
                                     std::string* outError = nullptr,
                                     AngleUnit angleUnit = AngleUnit::Degrees);

/// Formats a CalcValue cleanly for command log / calculator display.
[[nodiscard]] std::string FormatCalcValue(const CalcValue& v, int decimals = 4);

// --- Surveyor Unit Conversions ---

/// Formats decimal feet as architectural feet-inches-fraction, e.g. 12.625 -> "12'-7 1/2\"".
[[nodiscard]] std::string FormatFeetInches(double decimalFeet, int fractionDenom = 16);

/// Parses architectural feet-inches strings like "12'-7 1/2\"", "12' 7.5\"", "12'6", "7.5\"" into decimal feet.
[[nodiscard]] bool ParseFeetInches(const std::string& raw, double* outDecimalFeet);

constexpr double kMetersPerUsSurveyFoot = 1200.0 / 3937.0;
constexpr double kMetersPerIntlFoot = 0.3048;
constexpr double kSqFtPerAcre = 43560.0;
constexpr double kSqMPerHectare = 10000.0;

}  // namespace survey::calc
