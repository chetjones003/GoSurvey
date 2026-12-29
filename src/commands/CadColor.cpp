#include "CadColor.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

uint32_t StorageToRgbPacked(const std::string& storage) {
  uint32_t rgb = 0;
  if (DxfColorStringToRgbPacked(storage, &rgb))
    return rgb;
  int aci = 7;
  (void)CadColorTryGetAci(storage, &aci);
  return DxfRgbPackedFromAci(aci);
}

} // namespace

bool CadColorIsPaperBlack(const std::string& storage) {
  int aci = 0;
  return !storage.empty() && storage.front() != '#' && CadColorTryGetAci(storage, &aci) && aci == 7;
}

bool CadColorStorageFromTyped(std::string_view typed, std::string* out) {
  if (out == nullptr || typed.empty())
    return false;
  std::string lower(typed);
  for (char& c : lower)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (lower == "bylayer") {
    *out = "ByLayer";
    return true;
  }
  if (lower == "byblock") {
    *out = "ByBlock";
    return true;
  }
  if (std::isdigit(static_cast<unsigned char>(lower[0]))) {
    for (char c : lower)
      if (!std::isdigit(static_cast<unsigned char>(c)))
        return false;
    if (lower.size() > 3)
      return false;
    const int aci = std::atoi(lower.c_str());
    if (aci < 1 || aci > 255)
      return false;
    *out = CadColorStorageFromAci(aci);
    return true;
  }
  if (lower[0] == '#') {
    uint32_t rgb = 0;
    if (lower.size() != 7 || !DxfColorStringToRgbPacked(lower, &rgb))
      return false;
    for (size_t i = 1; i < lower.size(); ++i)
      if (!std::isxdigit(static_cast<unsigned char>(lower[i])))
        return false;
    *out = CadColorStorageFromRgbPacked(rgb);
    return true;
  }
  std::string title = lower;
  title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
  int named = 0;
  if (!CadColorTryGetAci(title, &named))
    return false;
  *out = CadColorStorageFromAci(named);
  return true;
}

std::string CadColorDisplayLabel(const std::string& storage) {
  if (storage.empty() || storage == "---")
    return "---";
  if (CadColorIsByLayer(storage))
    return "By Layer";
  if (CadColorIsByBlock(storage))
    return "By Block";
  int aci = -1;
  if (CadColorTryGetAci(storage, &aci)) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "Color %d", aci);
    return std::string(buf);
  }
  return storage;
}

void CadColorResolveRgb(const std::string& storage, float defaultR, float defaultG, float defaultB,
                        float* outRgb3) {
  if (outRgb3 == nullptr)
    return;
  if (storage.empty() || CadColorIsByLayer(storage)) {
    outRgb3[0] = defaultR;
    outRgb3[1] = defaultG;
    outRgb3[2] = defaultB;
    return;
  }
  const uint32_t rgb = StorageToRgbPacked(storage);
  outRgb3[0] = static_cast<float>((rgb >> 16) & 0xFFu) / 255.f;
  outRgb3[1] = static_cast<float>((rgb >> 8) & 0xFFu) / 255.f;
  outRgb3[2] = static_cast<float>(rgb & 0xFFu) / 255.f;
}

std::string CadColorEffectiveStorage(const std::string& entityColor, const std::string& layerColor) {
  if (entityColor.empty() || CadColorIsByLayer(entityColor))
    return layerColor;
  return entityColor;
}

bool CadColorStorageMatches(const std::string& a, const std::string& b) {
  if (a == b)
    return true;
  if (CadColorIsByLayer(a) || CadColorIsByLayer(b) || CadColorIsByBlock(a) || CadColorIsByBlock(b))
    return false;
  int aciA = -1;
  int aciB = -1;
  if (!CadColorTryGetAci(a, &aciA) || !CadColorTryGetAci(b, &aciB))
    return false;
  return aciA == aciB;
}
