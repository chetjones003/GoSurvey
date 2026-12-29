#include "GoSurvey/Survey/SurveyCalc.hpp"
#include "GoSurvey/Survey/TransparentMath.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <sstream>

namespace survey::calc {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kRadToDeg = 180.0 / kPi;

std::string ToLowerAscii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string ToUpperAscii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

struct SnapSpec {
  const char* token;
  const char* label;
  int ordinal;  // Matches CadSnap::Kind in src/viewport/CadSnap.hpp
};

const SnapSpec* LookupSnapToken(const std::string& lowerIdent) {
  static constexpr SnapSpec kSnaps[] = {
      {"end", "ENDPOINT", 0},
      {"mid", "MIDPOINT", 1},
      {"cen", "CENTER", 2},
      {"qua", "QUADRANT", 3},
      {"per", "PERPENDICULAR", 4},
      {"srv", "SURVEY POINT", 5},
      {"geo", "GEOMETRIC CENTER", 6},
      {"int", "INTERSECTION", 7},
      {"app", "APPARENT INTERSECTION", 8},
      {"srf", "SURFACE", 10},
      {"nea", "NEAREST", 17},
      {"sta", "STATION", 18},
      {"nod", "NODE", 19},
      {"cur", "POINT", -1},
  };
  for (const auto& s : kSnaps) {
    if (lowerIdent == s.token) return &s;
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Lexer + Recursive-Descent Parser
// ---------------------------------------------------------------------------

enum class TokKind { End, Number, Ident, Plus, Minus, Star, Slash, Caret, LParen, RParen, LBracket, RBracket, Comma };

struct Token {
  TokKind kind = TokKind::End;
  std::string text;
  double num = 0.0;
};

/// Length of the feet-and-inches literal at \p i (`12'`, `12'6`, `12'-7 1/2"`, `7 1/2"`), or 0 when the text
/// there is a plain number. A dash after the foot mark belongs to the literal only when an inch mark closes
/// it, so `12' - 7` still subtracts.
std::size_t FeetInchLiteralLength(const std::string& src, std::size_t i) {
  const std::size_t start = i;
  const auto digit = [&](std::size_t k) { return k < src.size() && std::isdigit(static_cast<unsigned char>(src[k])); };
  const auto skipSpaces = [&](std::size_t k) { while (k < src.size() && src[k] == ' ') ++k; return k; };
  const auto number = [&](std::size_t k) {  // digits[.digits]; returns k when there is none
    std::size_t e = k;
    while (digit(e)) ++e;
    if (e < src.size() && src[e] == '.') { ++e; while (digit(e)) ++e; }
    return digit(k) || (k < src.size() && src[k] == '.' && digit(k + 1)) ? e : k;
  };
  const auto fraction = [&](std::size_t k) {  // digits/digits; returns k when there is none
    std::size_t e = k;
    while (digit(e)) ++e;
    if (e == k || e >= src.size() || src[e] != '/' || !digit(e + 1)) return k;
    ++e;
    while (digit(e)) ++e;
    return e;
  };
  const auto inches = [&](std::size_t k) {  // a number, a fraction, or a number and a fraction
    if (const std::size_t f = fraction(k); f != k) return f;
    const std::size_t n = number(k);
    if (n == k) return k;
    std::size_t gap = skipSpaces(n);
    if (gap == n && gap < src.size() && src[gap] == '-') ++gap;
    const std::size_t f = gap != n ? fraction(gap) : gap;
    return gap != n && f != gap ? f : n;
  };
  if (const std::size_t in = inches(i); in != i && in < src.size() && src[in] == '"') return in + 1 - start;
  const std::size_t feet = number(i);
  if (feet == i || feet >= src.size() || src[feet] != '\'') return 0;
  i = feet + 1;
  std::size_t rest = skipSpaces(i);
  const bool dash = rest < src.size() && src[rest] == '-';
  if (dash) rest = skipSpaces(rest + 1);
  const std::size_t in = inches(rest);
  if (in == rest) return i - start;
  if (in < src.size() && src[in] == '"') return in + 1 - start;
  return dash ? i - start : in - start;
}

/// Length of the angle literal at \p i (`45d30'30"`, `45d30'`, `45d`), or 0 when the text there is not one.
std::size_t AngleLiteralLength(const std::string& src, std::size_t i) {
  const std::size_t start = i;
  const auto digit = [&](std::size_t k) { return k < src.size() && std::isdigit(static_cast<unsigned char>(src[k])); };
  const auto part = [&](std::size_t k, char mark) {  // digits[.digits] closed by the mark; returns k when there is none
    std::size_t e = k;
    while (digit(e)) ++e;
    if (e > k && e < src.size() && src[e] == '.') { ++e; while (digit(e)) ++e; }
    return e > k && e < src.size() && src[e] == mark ? e + 1 : k;
  };
  while (digit(i)) ++i;
  if (i == start || i >= src.size() || (src[i] != 'd' && src[i] != 'D')) return 0;
  ++i;
  i = part(i, '\'');
  i = part(i, '"');
  // `45dist` is a typing slip, not 45 degrees.
  return i < src.size() && std::isalnum(static_cast<unsigned char>(src[i])) ? 0 : i - start;
}

bool Tokenize(const std::string& src, std::vector<Token>* out, std::string* err) {
  out->clear();
  std::size_t i = 0;
  while (i < src.size()) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    if (std::isspace(c)) {
      ++i;
      continue;
    }
    if (std::isdigit(c) || (c == '.' && i + 1 < src.size() && std::isdigit(static_cast<unsigned char>(src[i + 1])))) {
      if (const std::size_t len = AngleLiteralLength(src, i); len > 0) {
        const std::string text = src.substr(i, len);
        double deg = 0.0;
        if (!survey::transparent::ParseAngleDeg(text, false, &deg)) {
          if (err) *err = "Invalid degrees, minutes and seconds in expression.";
          return false;
        }
        out->push_back({TokKind::Number, text, deg});
        i += len;
        continue;
      }
      if (const std::size_t len = FeetInchLiteralLength(src, i); len > 0) {
        const std::string text = src.substr(i, len);
        double feet = 0.0;
        if (!ParseFeetInches(text, &feet)) {
          if (err) *err = "Invalid feet and inches in expression.";
          return false;
        }
        out->push_back({TokKind::Number, text, feet});
        i += len;
        continue;
      }
      const char* start = src.c_str() + i;
      char* endPtr = nullptr;
      const double v = std::strtod(start, &endPtr);
      if (!endPtr || endPtr == start || !std::isfinite(v)) {
        if (err) *err = "Invalid number in expression.";
        return false;
      }
      const std::size_t len = static_cast<std::size_t>(endPtr - start);
      out->push_back({TokKind::Number, src.substr(i, len), v});
      i += len;
      continue;
    }
    if (std::isalpha(c) || c == '_') {
      const std::size_t start = i;
      while (i < src.size() && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
      out->push_back({TokKind::Ident, src.substr(start, i - start), 0.0});
      continue;
    }
    switch (src[i]) {
      case '+': out->push_back({TokKind::Plus, "+", 0.0}); break;
      case '-': out->push_back({TokKind::Minus, "-", 0.0}); break;
      case '*': out->push_back({TokKind::Star, "*", 0.0}); break;
      case '/': out->push_back({TokKind::Slash, "/", 0.0}); break;
      case '^': out->push_back({TokKind::Caret, "^", 0.0}); break;
      case '(': out->push_back({TokKind::LParen, "(", 0.0}); break;
      case ')': out->push_back({TokKind::RParen, ")", 0.0}); break;
      case '[': out->push_back({TokKind::LBracket, "[", 0.0}); break;
      case ']': out->push_back({TokKind::RBracket, "]", 0.0}); break;
      case ',': out->push_back({TokKind::Comma, ",", 0.0}); break;
      default:
        if (err) *err = std::string("Unexpected character '") + src[i] + "' in expression.";
        return false;
    }
    ++i;
  }
  out->push_back({TokKind::End, "", 0.0});
  return true;
}

class Parser {
 public:
  Parser(const std::vector<Token>& toks, CalcPlan& plan) : toks_(toks), plan_(plan) {}

  int Parse(std::string* err) {
    const int root = ParseAddSub(err);
    if (root < 0) return -1;
    if (Peek().kind != TokKind::End) {
      if (err) *err = "Unexpected token \"" + Peek().text + "\".";
      return -1;
    }
    return root;
  }

 private:
  const Token& Peek() const { return toks_[pos_]; }
  const Token& Advance() { return toks_[pos_++]; }

  int AddNode(CalcPlan::Node n) {
    plan_.nodes.push_back(std::move(n));
    return static_cast<int>(plan_.nodes.size()) - 1;
  }

  int ParseAddSub(std::string* err) {
    int left = ParseMulDiv(err);
    if (left < 0) return -1;
    while (Peek().kind == TokKind::Plus || Peek().kind == TokKind::Minus) {
      const TokKind k = Advance().kind;
      const int right = ParseMulDiv(err);
      if (right < 0) return -1;
      CalcPlan::Node n;
      n.op = (k == TokKind::Plus) ? CalcPlan::Node::Op::Add : CalcPlan::Node::Op::Sub;
      n.args = {left, right};
      left = AddNode(std::move(n));
    }
    return left;
  }

  int ParseMulDiv(std::string* err) {
    int left = ParsePow(err);
    if (left < 0) return -1;
    while (Peek().kind == TokKind::Star || Peek().kind == TokKind::Slash) {
      const TokKind k = Advance().kind;
      const int right = ParsePow(err);
      if (right < 0) return -1;
      CalcPlan::Node n;
      n.op = (k == TokKind::Star) ? CalcPlan::Node::Op::Mul : CalcPlan::Node::Op::Div;
      n.args = {left, right};
      left = AddNode(std::move(n));
    }
    return left;
  }

  int ParsePow(std::string* err) {
    int base = ParseUnary(err);
    if (base < 0) return -1;
    if (Peek().kind == TokKind::Caret) {
      Advance();
      const int exp = ParsePow(err);  // right-associative
      if (exp < 0) return -1;
      CalcPlan::Node n;
      n.op = CalcPlan::Node::Op::Pow;
      n.args = {base, exp};
      return AddNode(std::move(n));
    }
    return base;
  }

  int ParseUnary(std::string* err) {
    if (Peek().kind == TokKind::Plus) {
      Advance();
      return ParseUnary(err);
    }
    if (Peek().kind == TokKind::Minus) {
      Advance();
      const int inner = ParseUnary(err);
      if (inner < 0) return -1;
      CalcPlan::Node n;
      n.op = CalcPlan::Node::Op::Neg;
      n.args = {inner};
      return AddNode(std::move(n));
    }
    return ParsePrimary(err);
  }

  int ParsePrimary(std::string* err) {
    const Token& t = Peek();
    if (t.kind == TokKind::Number) {
      Advance();
      CalcPlan::Node n;
      n.op = CalcPlan::Node::Op::Number;
      n.num = t.num;
      return AddNode(std::move(n));
    }
    if (t.kind == TokKind::LParen) {
      Advance();
      const int inner = ParseAddSub(err);
      if (inner < 0) return -1;
      if (Peek().kind != TokKind::RParen) {
        if (err) *err = "Missing closing ')'.";
        return -1;
      }
      Advance();
      return inner;
    }
    if (t.kind == TokKind::LBracket) {
      Advance();
      std::vector<int> comps;
      comps.push_back(ParseAddSub(err));
      if (comps.back() < 0) return -1;
      while (Peek().kind == TokKind::Comma) {
        Advance();
        comps.push_back(ParseAddSub(err));
        if (comps.back() < 0) return -1;
      }
      if (Peek().kind != TokKind::RBracket) {
        if (err) *err = "Missing closing ']' in vector literal.";
        return -1;
      }
      Advance();
      if (comps.size() < 2 || comps.size() > 3) {
        if (err) *err = "Vector literal must have 2 or 3 components, e.g. [0, 1, 0].";
        return -1;
      }
      CalcPlan::Node n;
      n.op = CalcPlan::Node::Op::VectorLit;
      n.args = std::move(comps);
      return AddNode(std::move(n));
    }
    if (t.kind == TokKind::Ident) {
      const std::string rawName = Advance().text;
      const std::string low = ToLowerAscii(rawName);
      // Function call: ident(...)
      if (Peek().kind == TokKind::LParen) {
        Advance();
        std::vector<int> args;
        if (Peek().kind != TokKind::RParen) {
          args.push_back(ParseAddSub(err));
          if (args.back() < 0) return -1;
          while (Peek().kind == TokKind::Comma) {
            Advance();
            args.push_back(ParseAddSub(err));
            if (args.back() < 0) return -1;
          }
        }
        if (Peek().kind != TokKind::RParen) {
          if (err) *err = "Missing closing ')' in call to " + rawName + ".";
          return -1;
        }
        Advance();
        CalcPlan::Node n;
        n.op = CalcPlan::Node::Op::Func;
        n.funcName = low;
        n.args = std::move(args);
        return AddNode(std::move(n));
      }
      // Constants
      if (low == "pi") {
        CalcPlan::Node n;
        n.op = CalcPlan::Node::Op::Number;
        n.num = kPi;
        return AddNode(std::move(n));
      }
      if (low == "e") {
        CalcPlan::Node n;
        n.op = CalcPlan::Node::Op::Number;
        n.num = 2.71828182845904523536;
        return AddNode(std::move(n));
      }
      // 3-letter OSNAP placeholder (end, mid, cen, int, ...)
      if (const SnapSpec* snap = LookupSnapToken(low)) {
        const int slot = static_cast<int>(plan_.snapRequests.size());
        plan_.snapRequests.push_back({ToUpperAscii(low), snap->label, snap->ordinal});
        CalcPlan::Node n;
        n.op = CalcPlan::Node::Op::SnapSlot;
        n.slot = slot;
        return AddNode(std::move(n));
      }
      if (err) *err = "Unknown identifier \"" + rawName + "\".";
      return -1;
    }
    if (err) *err = "Expected number, function, vector [x,y,z], or snap (end, mid, cen, int, ...).";
    return -1;
  }

  const std::vector<Token>& toks_;
  CalcPlan& plan_;
  std::size_t pos_ = 0;
};

bool EvalNode(const CalcPlan& plan, int idx, const std::vector<Vec3>& picks,
              AngleUnit angleUnit, CalcValue* out, std::string* err) {
  if (idx < 0 || static_cast<std::size_t>(idx) >= plan.nodes.size()) {
    if (err) *err = "Invalid AST node.";
    return false;
  }
  const double toRad = angleUnit == AngleUnit::Radians
                           ? 1.0
                           : (angleUnit == AngleUnit::Grads ? (kPi / 200.0) : kDegToRad);
  const double fromRad = angleUnit == AngleUnit::Radians
                             ? 1.0
                             : (angleUnit == AngleUnit::Grads ? (200.0 / kPi) : kRadToDeg);
  const CalcPlan::Node& n = plan.nodes[static_cast<std::size_t>(idx)];
  switch (n.op) {
    case CalcPlan::Node::Op::Number:
      *out = {false, n.num, {}};
      return true;
    case CalcPlan::Node::Op::SnapSlot:
      if (n.slot < 0 || static_cast<std::size_t>(n.slot) >= picks.size()) {
        if (err) *err = "Missing picked snap point.";
        return false;
      }
      *out = {true, 0.0, picks[static_cast<std::size_t>(n.slot)]};
      return true;
    case CalcPlan::Node::Op::VectorLit: {
      CalcValue x{}, y{}, z{false, 0.0, {}};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &x, err) ||
          !EvalNode(plan, n.args[1], picks, angleUnit, &y, err))
        return false;
      if (n.args.size() == 3 && !EvalNode(plan, n.args[2], picks, angleUnit, &z, err))
        return false;
      if (x.isPoint || y.isPoint || z.isPoint) {
        if (err) *err = "Vector components must be scalars.";
        return false;
      }
      *out = {true, 0.0, {x.scalar, y.scalar, z.scalar}};
      return true;
    }
    case CalcPlan::Node::Op::Neg: {
      CalcValue v{};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &v, err)) return false;
      if (v.isPoint) *out = {true, 0.0, {-v.point.x, -v.point.y, -v.point.z}};
      else *out = {false, -v.scalar, {}};
      return true;
    }
    case CalcPlan::Node::Op::Add:
    case CalcPlan::Node::Op::Sub: {
      CalcValue a{}, b{};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &a, err) ||
          !EvalNode(plan, n.args[1], picks, angleUnit, &b, err))
        return false;
      const double sign = (n.op == CalcPlan::Node::Op::Add) ? 1.0 : -1.0;
      if (a.isPoint && b.isPoint) {
        *out = {true, 0.0, {a.point.x + sign * b.point.x, a.point.y + sign * b.point.y, a.point.z + sign * b.point.z}};
        return true;
      }
      if (!a.isPoint && !b.isPoint) {
        *out = {false, a.scalar + sign * b.scalar, {}};
        return true;
      }
      if (err) *err = "Cannot add or subtract a point and a scalar.";
      return false;
    }
    case CalcPlan::Node::Op::Mul: {
      CalcValue a{}, b{};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &a, err) ||
          !EvalNode(plan, n.args[1], picks, angleUnit, &b, err))
        return false;
      if (!a.isPoint && !b.isPoint) {
        *out = {false, a.scalar * b.scalar, {}};
        return true;
      }
      if (a.isPoint && !b.isPoint) {
        *out = {true, 0.0, {a.point.x * b.scalar, a.point.y * b.scalar, a.point.z * b.scalar}};
        return true;
      }
      if (!a.isPoint && b.isPoint) {
        *out = {true, 0.0, {b.point.x * a.scalar, b.point.y * a.scalar, b.point.z * a.scalar}};
        return true;
      }
      if (err) *err = "Use dot(a,b) or cross(a,b) to multiply two vectors.";
      return false;
    }
    case CalcPlan::Node::Op::Div: {
      CalcValue a{}, b{};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &a, err) ||
          !EvalNode(plan, n.args[1], picks, angleUnit, &b, err))
        return false;
      if (b.isPoint || std::fabs(b.scalar) < 1e-15) {
        if (err) *err = "Division by zero or vector.";
        return false;
      }
      if (a.isPoint) {
        *out = {true, 0.0, {a.point.x / b.scalar, a.point.y / b.scalar, a.point.z / b.scalar}};
        return true;
      }
      *out = {false, a.scalar / b.scalar, {}};
      return true;
    }
    case CalcPlan::Node::Op::Pow: {
      CalcValue a{}, b{};
      if (!EvalNode(plan, n.args[0], picks, angleUnit, &a, err) ||
          !EvalNode(plan, n.args[1], picks, angleUnit, &b, err))
        return false;
      if (a.isPoint || b.isPoint) {
        if (err) *err = "Exponentiation requires scalar operands.";
        return false;
      }
      const double r = std::pow(a.scalar, b.scalar);
      if (!std::isfinite(r)) {
        if (err) *err = "Exponentiation overflow or invalid domain.";
        return false;
      }
      *out = {false, r, {}};
      return true;
    }
    case CalcPlan::Node::Op::Func: {
      std::vector<CalcValue> vals(n.args.size());
      for (std::size_t i = 0; i < n.args.size(); ++i) {
        if (!EvalNode(plan, n.args[i], picks, angleUnit, &vals[i], err)) return false;
      }
      const std::string& fn = n.funcName;
      auto needCount = [&](std::size_t k) -> bool {
        if (vals.size() == k) return true;
        if (err) *err = fn + "() expects " + std::to_string(k) + " argument(s).";
        return false;
      };
      auto needScalar = [&](std::size_t i) -> bool {
        if (!vals[i].isPoint) return true;
        if (err) *err = fn + "() expects scalar argument.";
        return false;
      };
      auto needPoint = [&](std::size_t i) -> bool {
        if (vals[i].isPoint) return true;
        if (err) *err = fn + "() expects point/vector argument.";
        return false;
      };

      // 1-arg scalar functions (trig honors active AngleUnit)
      if (fn == "sin" || fn == "cos" || fn == "tan" || fn == "asin" || fn == "acos" || fn == "atan" ||
          fn == "sqrt" || fn == "sqr" || fn == "abs" || fn == "ln" || fn == "log" || fn == "exp" ||
          fn == "round" || fn == "floor" || fn == "ceil" || fn == "d2r" || fn == "r2d" || fn == "dms") {
        if (!needCount(1) || !needScalar(0)) return false;
        const double x = vals[0].scalar;
        double r = 0.0;
        if (fn == "sin") r = std::sin(x * toRad);
        else if (fn == "cos") r = std::cos(x * toRad);
        else if (fn == "tan") r = std::tan(x * toRad);
        else if (fn == "asin") { if (x < -1.0 || x > 1.0) { if (err) *err = "asin domain error."; return false; } r = std::asin(x) * fromRad; }
        else if (fn == "acos") { if (x < -1.0 || x > 1.0) { if (err) *err = "acos domain error."; return false; } r = std::acos(x) * fromRad; }
        else if (fn == "atan") r = std::atan(x) * fromRad;
        else if (fn == "sqrt") { if (x < 0.0) { if (err) *err = "sqrt of negative number."; return false; } r = std::sqrt(x); }
        else if (fn == "sqr") r = x * x;
        else if (fn == "abs") r = std::fabs(x);
        else if (fn == "ln") { if (x <= 0.0) { if (err) *err = "ln domain error."; return false; } r = std::log(x); }
        else if (fn == "log") { if (x <= 0.0) { if (err) *err = "log domain error."; return false; } r = std::log10(x); }
        else if (fn == "exp") r = std::exp(x);
        else if (fn == "round") r = std::round(x);
        else if (fn == "floor") r = std::floor(x);
        else if (fn == "ceil") r = std::ceil(x);
        else if (fn == "d2r") r = x * kDegToRad;
        else if (fn == "r2d") r = x * kRadToDeg;
        else if (fn == "dms") {
          char buf[64];
          std::snprintf(buf, sizeof(buf), "%.10g", x);
          if (!survey::transparent::ParseAngleDeg(buf, true, &r)) {
            if (err) *err = "dms() invalid DD.MMSS value.";
            return false;
          }
        }
        *out = {false, r, {}};
        return std::isfinite(r);
      }
      if (fn == "atan2") {
        if (!needCount(2) || !needScalar(0) || !needScalar(1)) return false;
        *out = {false, std::atan2(vals[0].scalar, vals[1].scalar) * fromRad, {}};
        return true;
      }
      if (fn == "dist" || fn == "d") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        *out = {false, std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z)), {}};
        return true;
      }
      if (fn == "hdist") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        *out = {false, std::hypot(vals[1].point.x - vals[0].point.x, vals[1].point.y - vals[0].point.y), {}};
        return true;
      }
      if (fn == "ang") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        double az = 0.0;
        if (!survey::transparent::AzimuthBetween({vals[0].point.x, vals[0].point.y},
                                                 {vals[1].point.x, vals[1].point.y}, &az)) {
          if (err) *err = "ang() points are coincident.";
          return false;
        }
        *out = {false, az, {}};
        return true;
      }
      if (fn == "mid") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        *out = {true, 0.0, {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)}};
        return true;
      }
      if (fn == "pld") {
        if (!needCount(3) || !needPoint(0) || !needPoint(1) || !needScalar(2)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        const double len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
        if (len < 1e-12) { if (err) *err = "pld() points are coincident."; return false; }
        const double t = vals[2].scalar / len;
        *out = {true, 0.0, {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)}};
        return true;
      }
      if (fn == "plt") {
        if (!needCount(3) || !needPoint(0) || !needPoint(1) || !needScalar(2)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        const double t = vals[2].scalar;
        *out = {true, 0.0, {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)}};
        return true;
      }
      if (fn == "len") {
        if (!needCount(1) || !needPoint(0)) return false;
        const Vec3& v = vals[0].point;
        *out = {false, std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), {}};
        return true;
      }
      if (fn == "unit") {
        if (!needCount(1) || !needPoint(0)) return false;
        const Vec3& v = vals[0].point;
        const double l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (l < 1e-12) { if (err) *err = "unit() of zero vector."; return false; }
        *out = {true, 0.0, {v.x / l, v.y / l, v.z / l}};
        return true;
      }
      if (fn == "dot") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        *out = {false, a.x * b.x + a.y * b.y + a.z * b.z, {}};
        return true;
      }
      if (fn == "cross") {
        if (!needCount(2) || !needPoint(0) || !needPoint(1)) return false;
        const Vec3& a = vals[0].point;
        const Vec3& b = vals[1].point;
        *out = {true, 0.0, {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}};
        return true;
      }
      if (err) *err = "Unknown function \"" + fn + "\".";
      return false;
    }
  }
  return false;
}

}  // namespace

bool ParseExpression(const std::string& expr, CalcPlan* outPlan, std::string* outError) {
  if (!outPlan) return false;
  *outPlan = {};
  outPlan->source = expr;
  std::vector<Token> toks;
  if (!Tokenize(expr, &toks, outError)) return false;
  if (toks.size() <= 1) {
    if (outError) *outError = "Expression is empty.";
    return false;
  }
  Parser p(toks, *outPlan);
  outPlan->root = p.Parse(outError);
  return outPlan->root >= 0;
}

bool EvaluatePlan(const CalcPlan& plan, const std::vector<Vec3>& pickedPoints,
                  CalcValue* outValue, std::string* outError, AngleUnit angleUnit) {
  if (!outValue || plan.root < 0) return false;
  return EvalNode(plan, plan.root, pickedPoints, angleUnit, outValue, outError);
}

bool EvaluateImmediate(const std::string& expr, CalcValue* outValue, std::string* outError,
                       AngleUnit angleUnit) {
  CalcPlan plan;
  if (!ParseExpression(expr, &plan, outError)) return false;
  if (!plan.snapRequests.empty()) {
    if (outError) *outError = "Expression requires viewport snap picks.";
    return false;
  }
  return EvaluatePlan(plan, {}, outValue, outError, angleUnit);
}

std::string FormatCalcValue(const CalcValue& v, int decimals) {
  char buf[160];
  if (v.isPoint) {
    std::snprintf(buf, sizeof(buf), "[%.*f, %.*f, %.*f]",
                  decimals, v.point.x, decimals, v.point.y, decimals, v.point.z);
  } else {
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v.scalar);
  }
  return std::string(buf);
}

std::string FormatFeetInches(double decimalFeet, int fractionDenom) {
  if (!std::isfinite(decimalFeet)) return "0'-0\"";
  const int denom = std::max(1, fractionDenom);
  const bool neg = decimalFeet < 0.0;
  const double totalInches = std::fabs(decimalFeet) * 12.0;
  long long totalTicks = static_cast<long long>(std::llround(totalInches * denom));
  const long long feet = totalTicks / (12LL * denom);
  totalTicks %= (12LL * denom);
  const long long inches = totalTicks / denom;
  long long fracNum = totalTicks % denom;
  std::ostringstream oss;
  if (neg) oss << "-";
  oss << feet << "'-" << inches;
  if (fracNum > 0) {
    const long long g = std::gcd(fracNum, static_cast<long long>(denom));
    oss << " " << (fracNum / g) << "/" << (denom / g);
  }
  oss << "\"";
  return oss.str();
}

bool ParseFeetInches(const std::string& raw, double* outDecimalFeet) {
  if (!outDecimalFeet) return false;
  std::string s = raw;
  // Trim
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  if (s.empty()) return false;

  double sign = 1.0;
  if (s.front() == '-') { sign = -1.0; s.erase(s.begin()); }
  else if (s.front() == '+') { s.erase(s.begin()); }

  auto parseNumberOrFrac = [](const std::string& part, double* out) -> bool {
    std::string work = part;
    for (char& c : work) if (c == '"' || c == '-') c = ' ';
    std::istringstream iss(work);
    std::vector<std::string> toks;
    std::string tok;
    while (iss >> tok) toks.push_back(tok);
    if (toks.empty() || toks.size() > 2) return false;
    double sum = 0.0;
    for (const std::string& t : toks) {
      const std::size_t sl = t.find('/');
      if (sl != std::string::npos) {
        char* e1 = nullptr; char* e2 = nullptr;
        const double num = std::strtod(t.substr(0, sl).c_str(), &e1);
        const double den = std::strtod(t.substr(sl + 1).c_str(), &e2);
        if (!e1 || *e1 != '\0' || !e2 || *e2 != '\0' || den <= 0.0) return false;
        sum += num / den;
      } else {
        char* e = nullptr;
        const double v = std::strtod(t.c_str(), &e);
        if (!e || *e != '\0' || !std::isfinite(v)) return false;
        sum += v;
      }
    }
    *out = sum;
    return true;
  };

  const std::size_t ftMark = s.find('\'');
  if (ftMark != std::string::npos) {
    char* endFt = nullptr;
    const double ft = std::strtod(s.substr(0, ftMark).c_str(), &endFt);
    if (!endFt || *endFt != '\0' || !std::isfinite(ft)) return false;
    std::string rest = s.substr(ftMark + 1);
    while (!rest.empty() && (rest.front() == '-' || std::isspace(static_cast<unsigned char>(rest.front()))))
      rest.erase(rest.begin());
    double inches = 0.0;
    if (!rest.empty() && rest != "\"") {
      if (!parseNumberOrFrac(rest, &inches)) return false;
    }
    *outDecimalFeet = sign * (ft + inches / 12.0);
    return true;
  }
  if (s.find('"') != std::string::npos) {
    double inches = 0.0;
    if (!parseNumberOrFrac(s, &inches)) return false;
    *outDecimalFeet = sign * (inches / 12.0);
    return true;
  }
  char* endPtr = nullptr;
  const double ft = std::strtod(s.c_str(), &endPtr);
  if (!endPtr || *endPtr != '\0' || !std::isfinite(ft)) return false;
  *outDecimalFeet = sign * ft;
  return true;
}

}  // namespace survey::calc
