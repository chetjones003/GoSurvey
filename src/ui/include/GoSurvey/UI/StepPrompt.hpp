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
  text = Simplify(std::move(text));
  while (text.size() >= 3 && text.compare(text.size() - 3, 3, "—") == 0) text.erase(text.size() - 3);
  while (!text.empty() && std::string(":;,.|/—-").find(text.back()) != std::string::npos) text.pop_back();
  while (text.size() >= 3 && text.compare(0, 3, "—") == 0) text.erase(0, 3);
  while (!text.empty() && std::string(":;,|/—-=").find(text.front()) != std::string::npos) text.erase(text.begin());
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

inline void ParseOptions(std::string piece, StepPrompt& out) {
  static const std::regex bracket(R"(\[([^\]]+)\]([A-Za-z]*))");
  static const std::regex tiedByMark(R"(^\s*(=|—)\s*)");
  for (std::sregex_iterator it(piece.begin(), piece.end(), bracket), end; it != end; ++it) {
    const auto& match = *it;
    const std::string inner = Trim(match[1].str());
    const std::string suffix = match[2].str();
    const std::size_t after = static_cast<std::size_t>(match.position() + match.length());
    if (inner.find('/') != std::string::npos) {
      std::size_t from = 0;
      while (from <= inner.size()) {
        const auto slash = inner.find('/', from);
        const auto option = Trim(inner.substr(from, slash == std::string::npos ? slash : slash - from));
        if (!option.empty()) out.options.push_back({DisplayKeyword(option), VariantShortcut(option), {}});
        if (slash == std::string::npos) break;
        from = slash + 1;
      }
      continue;
    }
    const std::string display = DisplayKeyword(inner) + suffix;
    std::string description;
    if (!suffix.empty()) {
      std::smatch tied;
      const auto remainder = piece.substr(after);
      if (std::regex_search(remainder, tied, tiedByMark)) description = Tidy(remainder.substr(tied.length()));
    } else {
      const auto next = piece.find('[', after);
      description = Tidy(piece.substr(after, next == std::string::npos ? next : next - after));
    }
    if (description.size() >= 4 && std::tolower(static_cast<unsigned char>(description[0])) == 'f' &&
        std::tolower(static_cast<unsigned char>(description[1])) == 'o' &&
        std::tolower(static_cast<unsigned char>(description[2])) == 'r' && description[3] == ' ')
      description.erase(0, 4);
    if (description.size() >= 4 && display.size() >= 4 &&
        std::equal(description.begin(), description.begin() + 4, display.begin(), [](unsigned char a, unsigned char b) {
          return std::tolower(a) == std::tolower(b);
        })) description.clear();
    out.options.push_back({display, suffix.empty() ? VariantShortcut(inner) : inner,
                           description.empty() ? std::string{} : LowerFirst(std::move(description))});
  }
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

  // ESC hints are often sentence-style rather than pipe-delimited.
  std::size_t esc = 0;
  while ((esc = text.find(" ESC ", esc)) != std::string::npos) {
    text.replace(esc, 5, " | ESC ");
    esc += 7;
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
      ParseOptions(piece, out);
      const auto bracket = piece.find('[');
      if (bracket != std::string::npos && piece.find(']', bracket) != std::string::npos) piece.erase(bracket);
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
    ParseOptions(piece, out);
    const auto bracket = piece.find('[');
    if (bracket != std::string::npos && piece.find(']', bracket) != std::string::npos) piece.erase(bracket);
    const auto rest = Tidy(std::move(piece));
    if (!rest.empty() && !IsPointEntryNoise(rest)) out.notes.push_back({{}, rest});
  }
  return out;
}

} // namespace GoSurvey::UI
