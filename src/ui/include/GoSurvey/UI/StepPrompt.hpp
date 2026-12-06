#pragma once

#include <algorithm>
#include <cctype>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace GoSurvey::UI {

struct PromptOption {
  std::string label;
  std::string emphasized;
  std::string shortcut;
  std::string description;
};

struct PromptNote {
  std::string key;
  std::string text;
};

struct StepPrompt {
  std::string command;
  std::string instruction;
  std::string defaultValue;
  std::vector<PromptOption> options;
  std::vector<PromptNote> notes;
};

namespace prompt_detail {

inline std::string Trim(std::string text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

inline std::string Simplify(std::string text) {
  text = Trim(std::move(text));
  std::string result;
  bool space = false;
  for (unsigned char c : text) {
    if (std::isspace(c)) { space = !result.empty(); continue; }
    if (space) result.push_back(' ');
    result.push_back(static_cast<char>(c));
    space = false;
  }
  return result;
}

inline std::string Tidy(std::string text) {
  for (std::size_t pos = 0; (pos = text.find("ESC", pos)) != std::string::npos; pos += 3)
    text.replace(pos, 3, "Esc");
  text = Simplify(std::move(text));
  while (!text.empty()) {
    if (text.size() >= 3 && text.compare(text.size() - 3, 3, "—") == 0) text.erase(text.size() - 3);
    else if (std::string(":;,.|/-").find(text.back()) != std::string::npos) text.pop_back();
    else break;
  }
  while (!text.empty()) {
    if (text.size() >= 3 && text.compare(0, 3, "—") == 0) text.erase(0, 3);
    else if (std::string(":;,|/-=").find(text.front()) != std::string::npos) text.erase(text.begin());
    else break;
  }
  text = Trim(std::move(text));
  if (!text.empty() && std::islower(static_cast<unsigned char>(text.front())))
    text.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(text.front())));
  return text;
}

inline std::string LowerFirst(std::string text) {
  if (!text.empty()) text.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
  return text;
}

inline bool IsPointEntryNoise(const std::string& piece) {
  static const std::regex tokens(
      R"(@\s*from\s+[a-z ]+|@dx,dy(\s+from\s+base)?|x,y(,z)?|\b(easting|northing)\b|\bon (the )?(ray|line)\b|\b[xyz]\b|\b(click|pick|type|or)\b|[/|,;()]|\s+)",
      std::regex::icase);
  return std::regex_replace(piece, tokens, "").empty();
}

inline std::string VariantShortcut(const std::string& value) {
  const std::string word = Trim(value);
  std::size_t n = 0;
  while (n < word.size()) {
    const auto c = static_cast<unsigned char>(word[n]);
    if (c >= 128 || !(std::isupper(c) || std::isdigit(c))) break;
    ++n;
  }
  return n ? word.substr(0, n) : word;
}

inline std::string DisplayKeyword(const std::string& word) {
  if (word.size() > 3 && std::all_of(word.begin(), word.end(), [](unsigned char c) { return std::isupper(c); })) {
    std::string result = word;
    std::transform(result.begin() + 1, result.end(), result.begin() + 1,
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
  }
  return word;
}

inline std::vector<std::string> SplitPieces(const std::string& text) {
  static const std::regex separator(R"(\s+\|\s+|;\s+|\.\s+(?=[A-Z]))");
  std::vector<std::string> pieces;
  std::sregex_token_iterator it(text.begin(), text.end(), separator, -1), end;
  for (; it != end; ++it) {
    auto piece = Trim(*it);
    if (!piece.empty()) pieces.push_back(std::move(piece));
  }
  return pieces;
}

inline std::size_t DescribeOption(const std::string& piece, std::size_t end, const std::string& word,
                                 std::string& description) {
  const auto next = piece.find('[', end);
  description = Tidy(piece.substr(end, next == std::string::npos ? next : next - end));
  if (description.size() >= 4 && std::tolower(static_cast<unsigned char>(description[0])) == 'f' &&
      std::tolower(static_cast<unsigned char>(description[1])) == 'o' &&
      std::tolower(static_cast<unsigned char>(description[2])) == 'r' && description[3] == ' ')
    description.erase(0, 4);
  if (description.size() >= 4 && word.size() >= 4 &&
      std::equal(description.begin(), description.begin() + 4, word.begin(), [](unsigned char a, unsigned char b) {
        return std::tolower(a) == std::tolower(b);
      })) description.clear();
  if (!description.empty()) description = LowerFirst(std::move(description));
  return next == std::string::npos ? piece.size() : next;
}

inline std::string TakeOptions(const std::string& piece, StepPrompt& out) {
  static const std::regex bracket(R"(\[([^\]]+)\]([A-Za-z]*))");
  static const std::regex tiedByMark(R"(^\s*(=|—)\s*)");
  std::string rest;
  std::size_t from = 0;
  while (from < piece.size()) {
    std::smatch match;
    if (!std::regex_search(piece.begin() + from, piece.end(), match, bracket)) {
      rest += piece.substr(from);
      break;
    }
    const auto start = from + static_cast<std::size_t>(match.position());
    const auto close = start + static_cast<std::size_t>(match.length());
    rest += piece.substr(from, start - from);
    const std::string inner = Trim(match[1].str());
    const std::string suffix = match[2].str();
    if (inner.empty()) {
      rest += piece.substr(start, close - start);
      from = close;
      continue;
    }
    if (inner.find('/') != std::string::npos) {
      std::vector<std::string> options;
      std::size_t slot = 0;
      while (slot <= inner.size()) {
        const auto slash = inner.find('/', slot);
        options.push_back(Trim(inner.substr(slot, slash == std::string::npos ? slash : slash - slot)));
        if (slash == std::string::npos) break;
        slot = slash + 1;
      }
      if (std::none_of(options.begin(), options.end(), [](const std::string& option) { return !option.empty(); })) {
        rest += piece.substr(start, close - start);
        from = close;
        continue;
      }
      for (const auto& option : options)
        if (!option.empty()) {
          const auto label = DisplayKeyword(option);
          out.options.push_back({label, label, VariantShortcut(option), {}});
        }
      from = close;
      continue;
    }
    const std::string emphasized = suffix.empty() ? DisplayKeyword(inner) : inner;
    const std::string display = emphasized + suffix;
    std::string description;
    std::size_t consumed = close;
    if (!suffix.empty()) {
      std::smatch tied;
      const auto remainder = piece.substr(close);
      if (std::regex_search(remainder, tied, tiedByMark))
        consumed = DescribeOption(piece, close + static_cast<std::size_t>(tied.length()), display, description);
    } else {
      consumed = DescribeOption(piece, close, display, description);
    }
    out.options.push_back({display, emphasized, suffix.empty() ? VariantShortcut(inner) : inner, std::move(description)});
    from = consumed;
  }
  return rest;
}

inline bool ParseKeyHint(const std::string& piece, StepPrompt& out) {
  static const std::regex hint(
      R"(^(blank enter|ctrl\+enter|ctrl\+click|shift\+click|enter|tab|esc)\b(?:\s*(?:or|/)\s*esc\b)?\s*(?:=|—|-|:)?\s*(?:to\s+|for\s+|when\s+)?(.*)$)",
      std::regex::icase);
  std::smatch match;
  if (!std::regex_match(piece, match, hint)) return false;
  std::string key = match[1].str();
  std::string normalized = key;
  std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (normalized == "blank enter" || normalized == "enter") key = "Enter";
  else if (normalized == "tab") key = "Tab";
  else if (normalized == "esc") key = "Esc";
  auto action = LowerFirst(Tidy(match[2].str()));
  out.notes.push_back({key, std::move(action)});
  return true;
}

} // namespace prompt_detail

/// Reads the prompt dialect shared by the command line and dynamic input into toolkit-neutral data.
inline StepPrompt ReadStepPrompt(const std::string& raw, const std::string& fallbackCommand = {}) {
  using namespace prompt_detail;
  StepPrompt out;
  std::string text = Trim(raw);
  static const std::regex commandPrefix(R"(^([A-Z][A-Z0-9/]+)(?:(?:\s+[A-Za-z0-9()]+){0,3}\s*:\s+|\s+—\s+))");
  std::smatch command;
  if (std::regex_search(text, command, commandPrefix)) {
    out.command = command[1].str();
    text.erase(0, static_cast<std::size_t>(command.length()));
  } else out.command = fallbackCommand;

  static const std::regex aside(R"(\s*\(([^()]*)\))");
  for (std::sregex_iterator it(text.begin(), text.end(), aside), end; it != end;) {
    const auto match = *it;
    if (IsPointEntryNoise(match[1].str())) {
      const auto start = static_cast<std::size_t>(match.position());
      text.erase(start, static_cast<std::size_t>(match.length()));
      it = std::sregex_iterator(text.begin(), text.end(), aside);
    } else ++it;
  }

  auto pieces = SplitPieces(text);
  if (!pieces.empty()) {
    static const std::regex headBreak(R"(\s+—\s+|,\s+(?=enter\b))", std::regex::icase);
    std::vector<std::string> first;
    std::sregex_token_iterator it(pieces.front().begin(), pieces.front().end(), headBreak, -1), end;
    for (; it != end; ++it) if (!Trim(*it).empty()) first.push_back(Trim(*it));
    pieces.erase(pieces.begin());
    pieces.insert(pieces.begin(), first.begin(), first.end());
  }

  static const std::regex trailingDefault(R"(\s*<([^<>]*)>\s*:?\s*$)");
  static const std::regex escPiece(R"(^(enter\s*(or|/)\s*)?esc\b\s*(=|—|-|:)?\s*(to\s+)?(cancels?|quit|exit|abort)?(\s+pick)?\s*\.?$)", std::regex::icase);
  static const std::regex typedPoint(R"(\s+(or\s+)?(type\s+)?x,y(,z)?\b.*$)", std::regex::icase);
  static const std::regex trailingOr(R"(\s+or\s*$)", std::regex::icase);
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    std::string piece = pieces[i];
    std::smatch match;
    if (std::regex_search(piece, match, trailingDefault)) {
      if (out.defaultValue.empty()) out.defaultValue = Trim(match[1].str());
      piece.erase(static_cast<std::size_t>(match.position()));
    }
    if (std::regex_match(piece, escPiece)) continue;
    if (i == 0) {
      piece = TakeOptions(piece, out);
      piece = std::regex_replace(piece, typedPoint, "");
      piece = std::regex_replace(piece, trailingOr, "");
      const auto colon = piece.find(": ");
      if (colon != std::string::npos && colon > 0 && IsPointEntryNoise(piece.substr(colon + 2))) piece.erase(colon);
      out.instruction = Tidy(piece);
      if (IsPointEntryNoise(out.instruction)) out.instruction.clear();
      continue;
    }
    if (IsPointEntryNoise(piece)) continue;
    if (ParseKeyHint(piece, out)) continue;
    const auto rest = Tidy(TakeOptions(piece, out));
    if (!rest.empty() && !IsPointEntryNoise(rest)) out.notes.push_back({{}, rest});
  }
  return out;
}

/// Fills the short instruction shown when the raw prompt contains only point-entry noise or options.
inline void FillStepPromptInstruction(StepPrompt& prompt, bool pointEntry) {
  if (prompt.instruction.size() == 4 &&
      std::tolower(static_cast<unsigned char>(prompt.instruction[0])) == 'n' &&
      std::tolower(static_cast<unsigned char>(prompt.instruction[1])) == 'e' &&
      std::tolower(static_cast<unsigned char>(prompt.instruction[2])) == 'x' &&
      std::tolower(static_cast<unsigned char>(prompt.instruction[3])) == 't') {
    prompt.instruction = "Next point";
  }
  if (!prompt.instruction.empty()) return;
  prompt.instruction = pointEntry ? "Specify a point"
      : !prompt.options.empty() ? "Choose an option" : "Type a value";
}

} // namespace GoSurvey::UI
