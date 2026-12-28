#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace StringUtil {

/// Leading / trailing ASCII whitespace removed (survey + CAD token hygiene).
[[nodiscard]] std::string trimCopy(std::string_view s);

/// Lowercase mapping for ASCII letters only; rest copied unchanged (command aliases, layer names).
[[nodiscard]] std::string toLowerAsciiCopy(std::string_view s);

/// The comma-separated fields of a command's arguments, trimmed. A field may stand in double quotes, so a name can hold a
/// comma; a quote inside is doubled.
[[nodiscard]] std::vector<std::string> splitCommaFields(std::string_view s);

/// \p name as one field \ref splitCommaFields reads back whole. Unchanged when it needs no quotes.
[[nodiscard]] std::string commaField(std::string_view name);

} // namespace StringUtil
