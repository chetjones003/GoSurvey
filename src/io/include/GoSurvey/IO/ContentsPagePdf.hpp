#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace contentspdf {

/// A picture without transparency: rows from the top, three bytes (red, green, blue) a pixel.
struct Image {
  int width = 0, height = 0;
  std::vector<std::uint8_t> rgb;
};

/// The page a client opens first in a turnover package (#1931). All text is UTF-8 and already worded.
struct Contents {
  struct File {
    std::string name;
    std::string about;  ///< what it holds; may be empty
    std::string size;
  };
  struct Group {
    std::string       title;
    std::vector<File> files;
  };
  Image       logo;  ///< of whoever sends it, at the head of the page; may be empty
  std::string title;
  std::string subtitle;
  std::string kind;  ///< what the document is, small above the title
  std::string date;
  std::vector<std::pair<std::string, std::string>> facts;  ///< label and value
  std::vector<Group>       groups;
  std::vector<std::string> notes;
};

/// Writes \p contents as a letter-size PDF. Long text wraps and long lists go on over more pages; nothing is
/// cut off.
bool Write(const std::string& pathUtf8, const Contents& contents, std::string& err);

}  // namespace contentspdf
