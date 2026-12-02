#pragma once
// Select Color (issue #1624): AutoCAD's 255-colour index palette beside the true-colour picker.

#include <cstdint>
#include <string>
#include <string_view>

class QString;
class QWidget;

/// What the dialog needs to know about colour storage strings (`ACI:N`, `#RRGGBB`, `ByLayer`, `ByBlock`). The
/// caller passes the CadColor functions, which Qt code may not include itself.
struct ColorStorageCodec {
  void (*resolveRgb)(const std::string& storage, float r, float g, float b, float* rgb3);
  std::string (*fromAci)(int aci);
  std::string (*fromRgbPacked)(std::uint32_t rgb);
  bool (*fromTyped)(std::string_view typed, std::string* out);
  bool (*tryGetAci)(const std::string& storage, int* aci);
  bool (*isByLayer)(std::string_view storage);
  bool (*isByBlock)(std::string_view storage);
};

/// Let the user choose a colour, starting from \p storage. On OK writes the choice to \p storage and returns
/// true. \p byLayerAndBlock offers the ByLayer and ByBlock buttons, which a layer's own colour cannot use.
bool PickColorStorage(QWidget* parent, const QString& title, std::string* storage, bool byLayerAndBlock,
                      const ColorStorageCodec& codec);
