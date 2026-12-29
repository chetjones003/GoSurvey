#include "DxfColors.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

// AutoCAD 2020 model-space palette — copied from ezdxf DXF_DEFAULT_COLORS (MIT License, mozman/ezdxf).
namespace {
constexpr uint32_t kAcad2020MsRgb[] = {
    0x000000,
    0xFF0000,
    0xFFFF00,
    0x00FF00,
    0x00FFFF,
    0x0000FF,
    0xFF00FF,
    0xFFFFFF,
    0x808080,
    0xC0C0C0,
    0xFF0000,
    0xFF7F7F,
    0xA50000,
    0xA55252,
    0x7F0000,
    0x7F3F3F,
    0x4C0000,
    0x4C2626,
    0x260000,
    0x261313,
    0xFF3F00,
    0xFF9F7F,
    0xA52900,
    0xA56752,
    0x7F1F00,
    0x7F4F3F,
    0x4C1300,
    0x4C2F26,
    0x260900,
    0x261713,
    0xFF7F00,
    0xFFBF7F,
    0xA55200,
    0xA57C52,
    0x7F3F00,
    0x7F5F3F,
    0x4C2600,
    0x4C3926,
    0x261300,
    0x261C13,
    0xFFBF00,
    0xFFDF7F,
    0xA57C00,
    0xA59152,
    0x7F5F00,
    0x7F6F3F,
    0x4C3900,
    0x4C4226,
    0x261C00,
    0x262113,
    0xFFFF00,
    0xFFFF7F,
    0xA5A500,
    0xA5A552,
    0x7F7F00,
    0x7F7F3F,
    0x4C4C00,
    0x4C4C26,
    0x262600,
    0x262613,
    0xBFFF00,
    0xDFFF7F,
    0x7CA500,
    0x91A552,
    0x5F7F00,
    0x6F7F3F,
    0x394C00,
    0x424C26,
    0x1C2600,
    0x212613,
    0x7FFF00,
    0xBFFF7F,
    0x52A500,
    0x7CA552,
    0x3F7F00,
    0x5F7F3F,
    0x264C00,
    0x394C26,
    0x132600,
    0x1C2613,
    0x3FFF00,
    0x9FFF7F,
    0x29A500,
    0x67A552,
    0x1F7F00,
    0x4F7F3F,
    0x134C00,
    0x2F4C26,
    0x092600,
    0x172613,
    0x00FF00,
    0x7FFF7F,
    0x00A500,
    0x52A552,
    0x007F00,
    0x3F7F3F,
    0x004C00,
    0x264C26,
    0x002600,
    0x132613,
    0x00FF3F,
    0x7FFF9F,
    0x00A529,
    0x52A567,
    0x007F1F,
    0x3F7F4F,
    0x004C13,
    0x264C2F,
    0x002609,
    0x135817,
    0x00FF7F,
    0x7FFFBF,
    0x00A552,
    0x52A57C,
    0x007F3F,
    0x3F7F5F,
    0x004C26,
    0x264C39,
    0x002613,
    0x13581C,
    0x00FFBF,
    0x7FFFDF,
    0x00A57C,
    0x52A591,
    0x007F5F,
    0x3F7F6F,
    0x004C39,
    0x264C42,
    0x00261C,
    0x135858,
    0x00FFFF,
    0x7FFFFF,
    0x00A5A5,
    0x52A5A5,
    0x007F7F,
    0x3F7F7F,
    0x004C4C,
    0x264C4C,
    0x002626,
    0x135858,
    0x00BFFF,
    0x7FDFFF,
    0x007CA5,
    0x5291A5,
    0x005F7F,
    0x3F6F7F,
    0x00394C,
    0x26427E,
    0x001C26,
    0x135858,
    0x007FFF,
    0x7FBFFF,
    0x0052A5,
    0x527CA5,
    0x003F7F,
    0x3F5F7F,
    0x00264C,
    0x26397E,
    0x001326,
    0x131C58,
    0x003FFF,
    0x7F9FFF,
    0x0029A5,
    0x5267A5,
    0x001F7F,
    0x3F4F7F,
    0x00134C,
    0x262F7E,
    0x000926,
    0x131758,
    0x0000FF,
    0x7F7FFF,
    0x0000A5,
    0x5252A5,
    0x00007F,
    0x3F3F7F,
    0x00004C,
    0x26267E,
    0x000026,
    0x131358,
    0x3F00FF,
    0x9F7FFF,
    0x2900A5,
    0x6752A5,
    0x1F007F,
    0x4F3F7F,
    0x13004C,
    0x2F267E,
    0x090026,
    0x171358,
    0x7F00FF,
    0xBF7FFF,
    0x5200A5,
    0x7C52A5,
    0x3F007F,
    0x5F3F7F,
    0x26004C,
    0x39267E,
    0x130026,
    0x1C1358,
    0xBF00FF,
    0xDF7FFF,
    0x7C00A5,
    0x9152A5,
    0x5F007F,
    0x6F3F7F,
    0x39004C,
    0x42264C,
    0x1C0026,
    0x581358,
    0xFF00FF,
    0xFF7FFF,
    0xA500A5,
    0xA552A5,
    0x7F007F,
    0x7F3F7F,
    0x4C004C,
    0x4C264C,
    0x260026,
    0x581358,
    0xFF00BF,
    0xFF7FDF,
    0xA5007C,
    0xA55291,
    0x7F005F,
    0x7F3F6F,
    0x4C0039,
    0x4C2642,
    0x26001C,
    0x581358,
    0xFF007F,
    0xFF7FBF,
    0xA50052,
    0xA5527C,
    0x7F003F,
    0x7F3F5F,
    0x4C0026,
    0x4C2639,
    0x260013,
    0x58131C,
    0xFF003F,
    0xFF7F9F,
    0xA50029,
    0xA55267,
    0x7F001F,
    0x7F3F4F,
    0x4C0013,
    0x4C262F,
    0x260009,
    0x581317,
    0x000000,
    0x656565,
    0x666666,
    0x999999,
    0xCCCCCC,
    0xFFFFFF,
};
static_assert(sizeof(kAcad2020MsRgb) / sizeof(kAcad2020MsRgb[0]) == 256, "palette size");

inline void UnpackRgb(uint32_t p, int* r, int* g, int* b) {
  *r = static_cast<int>((p >> 16) & 0xFF);
  *g = static_cast<int>((p >> 8) & 0xFF);
  *b = static_cast<int>(p & 0xFF);
}

inline int SqDist(uint32_t a, uint32_t b) {
  int ar, ag, ab, br, bg, bb;
  UnpackRgb(a, &ar, &ag, &ab);
  UnpackRgb(b, &br, &bg, &bb);
  const int dr = ar - br;
  const int dg = ag - bg;
  const int db = ab - bb;
  return dr * dr + dg * dg + db * db;
}
} // namespace

uint32_t DxfRgbPackedFromAci(int aci) {
  if (aci < 1 || aci > 255)
    return kAcad2020MsRgb[7]; // default white in palette slot 7
  return kAcad2020MsRgb[aci];
}

int DxfNearestAciFromRgbPacked(uint32_t rgbPacked) {
  rgbPacked &= 0xFFFFFFu;
  int best = 7;
  int bestD = SqDist(rgbPacked, kAcad2020MsRgb[7]);
  for (int i = 1; i <= 255; ++i) {
    const int d = SqDist(rgbPacked, kAcad2020MsRgb[i]);
    if (d < bestD) {
      bestD = d;
      best = i;
    }
  }
  return best;
}

void DxfRgbPackedToHex(uint32_t rgbPacked, char* out, size_t cap) {
  if (!out || cap < 8)
    return;
  rgbPacked &= 0xFFFFFFu;
  std::snprintf(out, cap, "#%06X", static_cast<unsigned>(rgbPacked));
}

bool DxfColorStringToRgbPacked(const std::string& color, uint32_t* rgbPacked) {
  if (rgbPacked == nullptr || color.empty() || color == "ByLayer" || color == "ByBlock")
    return false;
  if (color[0] == '#' && (color.size() == 7)) {
    char* end = nullptr;
    const unsigned long v = std::strtoul(color.c_str() + 1, &end, 16);
    if (end != color.c_str() + 7)
      return false;
    *rgbPacked = static_cast<uint32_t>(v) & 0xFFFFFFu;
    return true;
  }
  static const struct {
    const char* name;
    uint32_t rgb;
  } kNamed[] = {{"Red", 0xFF0000},  {"Yellow", 0xFFFF00}, {"Green", 0x00FF00},   {"Cyan", 0x00FFFF},
                {"Blue", 0x0000FF}, {"Magenta", 0xFF00FF}, {"White", 0xFFFFFF},   {"Gray", 0x808080},
                {"Black", 0x000000}, {"Orange", 0xFF8000}};
  for (const auto& e : kNamed) {
    if (color == e.name) {
      *rgbPacked = e.rgb;
      return true;
    }
  }
  return false;
}

namespace {

bool StartsWith(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

int NamedColorToAci(std::string_view name) {
  if (name == "Red")
    return 1;
  if (name == "Yellow")
    return 2;
  if (name == "Green")
    return 3;
  if (name == "Cyan")
    return 4;
  if (name == "Blue")
    return 5;
  if (name == "Magenta")
    return 6;
  if (name == "White")
    return 7;
  if (name == "Gray")
    return 8;
  if (name == "Black")
    return 250;
  if (name == "Orange")
    return 30;
  return -1;
}

bool ParseAciPrefix(const std::string& storage, int* outAci) {
  if (!StartsWith(storage, "ACI:"))
    return false;
  const char* p = storage.c_str() + 4;
  if (!std::isdigit(static_cast<unsigned char>(*p)))
    return false;
  char* end = nullptr;
  const long v = std::strtol(p, &end, 10);
  if (end == p || (end && *end != '\0'))
    return false;
  if (v < 1 || v > 255)
    return false;
  *outAci = static_cast<int>(v);
  return true;
}

}  // namespace

bool CadColorIsByLayer(std::string_view storage) {
  return storage == "ByLayer";
}

bool CadColorIsByBlock(std::string_view storage) {
  return storage == "ByBlock";
}

bool CadColorTryGetAci(const std::string& storage, int* outAci) {
  if (outAci == nullptr || storage.empty() || CadColorIsByLayer(storage) || CadColorIsByBlock(storage))
    return false;
  if (ParseAciPrefix(storage, outAci))
    return true;
  const int named = NamedColorToAci(storage);
  if (named >= 0) {
    *outAci = named;
    return true;
  }
  uint32_t rgb = 0;
  if (DxfColorStringToRgbPacked(storage, &rgb)) {
    *outAci = DxfNearestAciFromRgbPacked(rgb);
    return true;
  }
  return false;
}

std::string CadColorStorageFromAci(int aci) {
  if (aci < 1)
    aci = 1;
  if (aci > 255)
    aci = 255;
  char buf[16]{};
  std::snprintf(buf, sizeof(buf), "ACI:%d", aci);
  return std::string(buf);
}

std::string CadColorStorageFromRgbPacked(uint32_t rgbPacked) {
  char buf[16]{};
  DxfRgbPackedToHex(rgbPacked & 0xFFFFFFu, buf, sizeof(buf));
  return std::string(buf);
}
