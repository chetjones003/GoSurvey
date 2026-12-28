#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

/// Tells whether something has changed since it was last looked at (FNV-1a over 8-byte words). Not for security, and not
/// the same on machines of another byte order.
class ContentHash {
 public:
  template <class T>
  ContentHash& add(const T& value) {
    static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "a struct may have padding: add its members");
    std::uint64_t word = 0;
    static_assert(sizeof(T) <= sizeof(word));
    std::memcpy(&word, &value, sizeof(T));
    hash_ = (hash_ ^ word) * 1099511628211ull;
    hash_ ^= hash_ >> 32;  // or the high bits of a double would only ever reach the high bits of the hash
    return *this;
  }
  template <class T>
  ContentHash& add(const std::vector<T>& values) {
    add(values.size());
    for (const T& v : values)
      add(v);
    return *this;
  }
  ContentHash& add(const std::string& text) {
    add(text.size());
    for (const char c : text)
      add(c);
    return *this;
  }
  /// Never 0, which can then stand for "not known".
  [[nodiscard]] std::uint64_t value() const { return hash_ == 0 ? 1 : hash_; }

 private:
  std::uint64_t hash_ = 14695981039346656037ull;
};
