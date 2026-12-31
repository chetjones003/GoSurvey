#include "LibreDwgCivilWriter.hpp"

#include "GoSurvey/Survey/Alignment.hpp"
#include "LibreDwgCivil.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>
#include <bits.h>
#include <decode.h>
void dwg_set_next_objhandle(Dwg_Object* obj);
void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);
}

namespace libredwgcivil {

// Generated from resources/templates/civil3d-r2018-seed.dwg by cmake/EmbedCivilSeed.cmake.
extern const unsigned char kCivil3dR2018SeedBytes[];
extern const std::size_t kCivil3dR2018SeedBytesSize;

namespace {

// --- Compact DWG bitstream writer/reader helpers ---

struct BitBuf {
  std::vector<unsigned char> bytes;
  std::size_t nbits = 0;

  void Bits(unsigned width, uint32_t value) {
    while (width != 0) {
      --width;
      const std::size_t off = nbits++ % 8;
      if (off == 0) bytes.push_back(0);
      bytes.back() |= static_cast<unsigned char>(((value >> width) & 1u) << (7 - off));
    }
  }
  void Bit(uint32_t b) { Bits(1, b & 1u); }
  void AppendBits(const unsigned char* src, std::size_t startBit, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
      const std::size_t s = startBit + i;
      Bit((src[s / 8] >> (7 - (s % 8))) & 1u);
    }
  }
  void AppendHex(const char* hex) {
    for (const char* p = hex; *p; ++p) {
      uint32_t v = 0;
      if (*p >= '0' && *p <= '9') v = static_cast<uint32_t>(*p - '0');
      else if (*p >= 'a' && *p <= 'f') v = static_cast<uint32_t>(*p - 'a' + 10);
      else if (*p >= 'A' && *p <= 'F') v = static_cast<uint32_t>(*p - 'A' + 10);
      else continue;
      Bits(4, v);
    }
  }
  void RawU32(uint32_t v) {
    for (unsigned i = 0; i < 32; i += 8) Bits(8, (v >> i) & 0xffu);
  }
  void RawDouble(double d) {
    uint64_t u = 0;
    std::memcpy(&u, &d, sizeof(u));
    for (unsigned i = 0; i < 64; i += 8) Bits(8, static_cast<uint32_t>((u >> i) & 0xffu));
  }
  void BS(uint32_t v) {
    if (v == 0) Bits(2, 2);
    else if (v < 256) { Bits(2, 1); Bits(8, v); }
    else if (v == 256) Bits(2, 3);
    else { Bits(2, 0); Bits(8, v & 0xffu); Bits(8, (v >> 8) & 0xffu); }
  }
  void BL(uint32_t v) {
    if (v == 0) Bits(2, 2);
    else if (v < 256) { Bits(2, 1); Bits(8, v); }
    else { Bits(2, 0); RawU32(v); }
  }
  void BD(double d) {
    if (d == 0.0) Bits(2, 2);
    else if (d == 1.0) Bits(2, 1);
    else { Bits(2, 0); RawDouble(d); }
  }
  [[nodiscard]] bool TU(const std::u16string& s) {
    if (s.size() > 0xffffu) return false;
    BS(static_cast<uint32_t>(s.size()));
    for (char16_t ch : s) {
      Bits(8, static_cast<uint32_t>(ch & 0xffu));
      Bits(8, static_cast<uint32_t>((ch >> 8) & 0xffu));
    }
    return true;
  }
  void Handle(uint32_t code, uint64_t val) {
    Bits(4, code & 0xfu);
    if (val == 0) {
      Bits(4, 0);
      return;
    }
    unsigned char tmp[8];
    unsigned sz = 0;
    uint64_t x = val;
    while (x != 0) {
      tmp[sz++] = static_cast<unsigned char>(x & 0xffu);
      x >>= 8;
    }
    Bits(4, sz);
    for (unsigned i = sz; i > 0; --i) Bits(8, tmp[i - 1]);
  }
  [[nodiscard]] bool FinishWithStrings(const BitBuf& strings) {
    if (strings.nbits == 0) {
      Bit(0);
      return true;
    }
    if (strings.nbits > 0x3fffffffu) return false;
    AppendBits(strings.bytes.data(), 0, strings.nbits);
    const uint32_t sz = static_cast<uint32_t>(strings.nbits);
    if (sz > 0x7fffu) {
      const uint32_t hi = (sz >> 15) & 0x7fffu;
      const uint32_t lo = (sz & 0x7fffu) | 0x8000u;
      // R2007+ reads backward from Bit(1): the 0x8000-flagged low word sits immediately before Bit(1),
      // preceded by the high word, matching enc_macros.h's bit_write_RL((lo << 16) | hi).
      Bits(8, hi & 0xffu); Bits(8, (hi >> 8) & 0xffu);
      Bits(8, lo & 0xffu); Bits(8, (lo >> 8) & 0xffu);
    } else {
      Bits(8, sz & 0xffu); Bits(8, (sz >> 8) & 0xffu);
    }
    Bit(1);
    return true;
  }
};

uint32_t ReadBits(const unsigned char* b, std::size_t total, std::size_t* p, unsigned n) {
  uint32_t v = 0;
  for (unsigned i = 0; i < n && *p < total; ++i, ++(*p))
    v = (v << 1) | ((b[*p / 8] >> (7 - (*p % 8))) & 1u);
  return v;
}

uint32_t ReadBL(const unsigned char* b, std::size_t total, std::size_t* p) {
  const uint32_t c = ReadBits(b, total, p, 2);
  if (c == 2) return 0;
  if (c == 1) return ReadBits(b, total, p, 8);
  if (c == 0) {
    uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) v |= ReadBits(b, total, p, 8) << (i * 8);
    return v;
  }
  return 256;
}

uint32_t ReadBS(const unsigned char* b, std::size_t total, std::size_t* p) {
  const uint32_t c = ReadBits(b, total, p, 2);
  if (c == 2) return 0;
  if (c == 1) return ReadBits(b, total, p, 8);
  if (c == 3) return 256;
  uint32_t v = ReadBits(b, total, p, 8);
  v |= ReadBits(b, total, p, 8) << 8;
  return v;
}

std::u16string Utf8ToU16(std::string_view s) {
  std::u16string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp = 0;
    if (c < 0x80u) {
      cp = c;
      ++i;
    } else if ((c & 0xe0u) == 0xc0u && i + 1 < s.size()) {
      cp = ((c & 0x1fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3fu);
      i += 2;
    } else if ((c & 0xf0u) == 0xe0u && i + 2 < s.size()) {
      cp = ((c & 0x0fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3fu) << 6) |
           (static_cast<unsigned char>(s[i + 2]) & 0x3fu);
      i += 3;
    } else if ((c & 0xf8u) == 0xf0u && i + 3 < s.size()) {
      cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3fu) << 12) |
           ((static_cast<unsigned char>(s[i + 2]) & 0x3fu) << 6) |
           (static_cast<unsigned char>(s[i + 3]) & 0x3fu);
      i += 4;
    } else {
      cp = '?';
      ++i;
    }
    if (cp == 0) continue;
    if (cp <= 0xffffu) {
      if (cp >= 0xd800u && cp <= 0xdfffu) cp = '?';
      out.push_back(static_cast<char16_t>(cp));
    } else if (cp <= 0x10ffffu) {
      cp -= 0x10000u;
      out.push_back(static_cast<char16_t>(0xd800u | (cp >> 10)));
      out.push_back(static_cast<char16_t>(0xdc00u | (cp & 0x3ffu)));
    }
  }
  return out;
}

const char* ClassName(const Dwg_Data* d, const Dwg_Object* o) {
  if (d == nullptr || o == nullptr || o->type < 500 || o->type - 500 >= d->num_classes ||
      d->dwg_class[o->type - 500].dxfname == nullptr)
    return "";
  return d->dwg_class[o->type - 500].dxfname;
}

int FindClassType(const Dwg_Data* d, const char* dxfname) {
  if (d == nullptr || dxfname == nullptr) return -1;
  for (unsigned i = 0; i < d->num_classes; ++i) {
    if (d->dwg_class[i].dxfname != nullptr && std::strcmp(d->dwg_class[i].dxfname, dxfname) == 0)
      return static_cast<int>(500 + i);
  }
  return -1;
}

Dwg_Object* FindFirstByClass(Dwg_Data* d, const char* dxfname) {
  if (d == nullptr) return nullptr;
  for (unsigned i = 0; i < d->num_objects; ++i) {
    if (std::strcmp(ClassName(d, &d->object[i]), dxfname) == 0) return &d->object[i];
  }
  return nullptr;
}

std::vector<std::pair<uint32_t, uint64_t>> ReadOpaqueHandles(const Dwg_Object* o) {
  std::vector<std::pair<uint32_t, uint64_t>> out;
  if (o == nullptr || o->unknown_bits == nullptr) return out;
  const std::size_t prefix = o->common_size + o->bitsize_pos;
  if (o->bitsize < prefix) return out;
  std::size_t p = o->bitsize - prefix;
  while (p + 8 <= o->num_unknown_bits) {
    const uint32_t code = ReadBits(o->unknown_bits, o->num_unknown_bits, &p, 4);
    const uint32_t sz = ReadBits(o->unknown_bits, o->num_unknown_bits, &p, 4);
    if (sz > 8 || p + static_cast<std::size_t>(sz) * 8 > o->num_unknown_bits) break;
    uint64_t val = 0;
    for (uint32_t j = 0; j < sz; ++j)
      val = (val << 8) | ReadBits(o->unknown_bits, o->num_unknown_bits, &p, 8);
    uint64_t absH = val;
    if (code == 6) absH = o->handle.value + 1;
    else if (code == 8) absH = o->handle.value - 1;
    else if (code == 10) absH = o->handle.value + val;
    else if (code == 12) absH = o->handle.value - val;
    out.push_back({code, absH});
  }
  return out;
}

uint64_t FindLeafStyleHandle(Dwg_Data* d, const char* dxfname) {
  if (d == nullptr) return 0;
  for (unsigned i = 0; i < d->num_objects; ++i) {
    const Dwg_Object* o = &d->object[i];
    if (std::strcmp(ClassName(d, o), dxfname) != 0) continue;
    const auto hs = ReadOpaqueHandles(o);
    if (hs.empty()) continue;
    const Dwg_Object* owner = dwg_resolve_handle_silent(d, hs[0].second);
    if (owner != nullptr && std::strcmp(ClassName(d, owner), dxfname) == 0)
      return o->handle.value;
  }
  return 0;
}

uint64_t FindSitelessFeatureContainerHandle(Dwg_Data* d) {
  const Dwg_Object* parcelNode = FindFirstByClass(d, "AECC_ALIGNMENT_PARCEL_NODE");
  if (parcelNode == nullptr) return 0;
  const uint64_t parcelH = parcelNode->handle.value;
  for (unsigned i = 0; i < d->num_objects; ++i) {
    const Dwg_Object* o = &d->object[i];
    if (std::strcmp(ClassName(d, o), "AECC_FEATURE_STYLE") != 0) continue;
    const auto hs = ReadOpaqueHandles(o);
    if (!hs.empty() && hs[0].second == parcelH) return o->handle.value;
  }
  return 0;
}

uint64_t FallbackLayerZeroHandle(const Dwg_Data* d) {
  if (d != nullptr && d->header_vars.CLAYER != nullptr && d->header_vars.CLAYER->absolute_ref != 0)
    return d->header_vars.CLAYER->absolute_ref;
  if (d != nullptr) {
    if (BITCODE_H h = dwg_find_tablehandle(const_cast<Dwg_Data*>(d), "0", "LAYER"))
      return h->absolute_ref;
  }
  return 0x10;
}

[[nodiscard]] bool SetOpaquePayload(Dwg_Object* obj, const BitBuf& dataAndStrings, const BitBuf& handles,
                                    bool hasStrings) {
  if (obj == nullptr) return false;
  BitBuf full;
  full.AppendBits(dataAndStrings.bytes.data(), 0, dataAndStrings.nbits);
  full.AppendBits(handles.bytes.data(), 0, handles.nbits);
  unsigned char* buf = static_cast<unsigned char*>(std::calloc(full.bytes.size() + 8, 1));
  if (buf == nullptr) return false;
  std::memcpy(buf, full.bytes.data(), full.bytes.size());
  if (obj->unknown_bits != nullptr) std::free(obj->unknown_bits);
  obj->unknown_bits = buf;
  obj->num_unknown_bits = static_cast<BITCODE_RL>(full.nbits);
  obj->handlestream_size = static_cast<BITCODE_RL>(handles.nbits);
  obj->has_strings = hasStrings ? 1 : 0;
  obj->size = 0;
  obj->bitsize = 0;
  return true;
}

std::string LowerAsciiStr(std::string_view s) {
  std::string out(s);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

std::string U16ToAsciiLower(const std::u16string& s) {
  std::string out;
  out.reserve(s.size());
  for (char16_t ch : s) {
    if (ch >= u'A' && ch <= u'Z') out.push_back(static_cast<char>(ch - u'A' + u'a'));
    else if (ch < 0x80u) out.push_back(static_cast<char>(ch));
    else out.push_back('?');
  }
  return out;
}

std::unordered_map<std::string, uint64_t> CollectSeedStyleHandles(Dwg_Data* d, const char* dxfname) {
  std::unordered_map<std::string, uint64_t> byName;
  if (d == nullptr || dxfname == nullptr) return byName;
  for (unsigned i = 0; i < d->num_objects; ++i) {
    const Dwg_Object* o = &d->object[i];
    if (std::strcmp(ClassName(d, o), dxfname) != 0 || o->unknown_bits == nullptr) continue;
    const std::size_t prefix = o->common_size + o->bitsize_pos;
    if (o->bitsize < prefix || o->has_strings == 0) continue;
    const std::size_t dataBits = o->bitsize - prefix;
    const std::size_t trailer = o->stringstream_size >= 32768 ? 33 : 17;
    if (dataBits < trailer + static_cast<std::size_t>(o->stringstream_size)) continue;
    const std::size_t strStart = dataBits - trailer - static_cast<std::size_t>(o->stringstream_size);
    if (const auto name = DecodeStyleName(o->unknown_bits, o->num_unknown_bits, strStart, o->stringstream_size)) {
      if (!name->empty()) byName.emplace(U16ToAsciiLower(*name), o->handle.value);
    }
  }
  return byName;
}

void RollbackAppendedObjects(Dwg_Data* d, Dwg_Object_BLOCK_HEADER* mspace, BITCODE_BL prevNumObjects,
                             BITCODE_BL prevNumOwned) {
  if (d == nullptr) return;
  if (mspace != nullptr && mspace->num_owned > prevNumOwned) {
    mspace->num_owned = prevNumOwned;
    if (prevNumOwned == 0) {
      mspace->first_entity = nullptr;
      mspace->last_entity = nullptr;
    } else if (mspace->entities != nullptr && mspace->entities[prevNumOwned - 1] != nullptr) {
      const uint64_t lastH = mspace->entities[prevNumOwned - 1]->absolute_ref;
      mspace->last_entity = dwg_add_handleref(d, 4, lastH, nullptr);
    }
  }
  for (BITCODE_BL i = prevNumObjects; i < d->num_objects; ++i) {
    d->object[i].type = DWG_TYPE_UNUSED;
    d->object[i].fixedtype = DWG_TYPE_UNUSED;
  }
}

uint64_t AppendCustomEntity(Dwg_Data* d, Dwg_Object_BLOCK_HEADER* mspace, const char* dxfname,
                            uint64_t layerHandle, uint64_t xdicHandle = 0,
                            uint64_t ltypeHandle = 0, uint64_t plotStyleHandle = 0) {
  const int clsType = FindClassType(d, dxfname);
  if (clsType < 0 || mspace == nullptr) return 0;
  const unsigned idx = d->num_objects;
  const int added = dwg_add_object(d);
  if (added > 0) return 0;
  if (added < 0) dwg_resolve_objectrefs_silent(d);
  Dwg_Object* obj = &d->object[idx];
  if (dwg_setup_UNKNOWN_ENT(obj) != 0) return 0;
  obj->type = static_cast<BITCODE_BS>(clsType);
  obj->dxfname = d->dwg_class[clsType - 500].dxfname;
  dwg_set_next_objhandle(obj);

  Dwg_Object_Entity* ent = obj->tio.entity;
  dwg_add_entity_defaults(d, ent);
  ent->entmode = 2;  // ModelSpace
  ent->is_xdic_missing = (xdicHandle == 0) ? 1 : 0;
  if (xdicHandle != 0) ent->xdicobjhandle = dwg_add_handleref(d, 3, xdicHandle, obj);
  ent->layer = dwg_add_handleref(d, 5, layerHandle, obj);
  if (ltypeHandle != 0) {
    ent->ltype = dwg_add_handleref(d, 5, ltypeHandle, obj);
    ent->ltype_flags = 3;
  }
  if (plotStyleHandle != 0) {
    ent->plotstyle = dwg_add_handleref(d, 5, plotStyleHandle, obj);
    ent->plotstyle_flags = 3;
  }
  dwg_insert_entity(mspace, obj);
  return obj->handle.value;
}

uint64_t AppendCustomObject(Dwg_Data* d, const char* dxfname, uint64_t ownerHandle) {
  const int clsType = FindClassType(d, dxfname);
  if (clsType < 0) return 0;
  const unsigned idx = d->num_objects;
  const int added = dwg_add_object(d);
  if (added > 0) return 0;
  if (added < 0) dwg_resolve_objectrefs_silent(d);
  Dwg_Object* obj = &d->object[idx];
  if (dwg_setup_UNKNOWN_OBJ(obj) != 0) return 0;
  obj->type = static_cast<BITCODE_BS>(clsType);
  obj->dxfname = d->dwg_class[clsType - 500].dxfname;
  dwg_set_next_objhandle(obj);

  Dwg_Object_Object* o = obj->tio.object;
  o->is_xdic_missing = 1;
  o->ownerhandle = dwg_add_handleref(d, 4, ownerHandle, obj);
  return obj->handle.value;
}

uint64_t AppendEmptyDictionary(Dwg_Data* d, uint64_t ownerHandle) {
  const unsigned idx = d->num_objects;
  const int added = dwg_add_object(d);
  if (added > 0) return 0;
  if (added < 0) dwg_resolve_objectrefs_silent(d);
  Dwg_Object* obj = &d->object[idx];
  if (dwg_setup_DICTIONARY(obj) != 0) return 0;
  dwg_set_next_objhandle(obj);

  Dwg_Object_Object* o = obj->tio.object;
  o->is_xdic_missing = 1;
  if (ownerHandle != 0) o->ownerhandle = dwg_add_handleref(d, 4, ownerHandle, obj);
  Dwg_Object_DICTIONARY* dict = o->tio.DICTIONARY;
  dict->numitems = 0;
  dict->is_hardowner = 0;
  dict->cloning = 1;
  return obj->handle.value;
}

// Verified Civil 3D 2026 binary prefixes for AECC_TIN_SURFACE (921 bits) and AECC_ALIGNMENT (354 bits).
constexpr unsigned char kTinPrefix921[116] = {
    0x54,0x30,0xe3,0x1d,0x50,0x54,0x20,0x11,0x7c,0x08,0x41,0x50,0x60,0xa4,0x78,0x04,
    0x0c,0x04,0x25,0x1e,0x01,0x0d,0x82,0x61,0xe0,0x10,0x23,0xff,0xff,0xff,0xff,0xff,
    0xff,0xbd,0xfc,0x81,0x10,0x00,0x0b,0x40,0x8b,0xc5,0x1d,0x3c,0x43,0x1b,0xfc,0xbf,
    0xe0,0x27,0x1e,0x01,0x02,0x3f,0xff,0xff,0xff,0xff,0xff,0xfb,0xdf,0xc2,0x81,0xe0,
    0x10,0x14,0x21,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x54,0xd4,0xd4,0xa0,0x28,0x0a,0x02,0x80,0xa0,0x28,0x0c,0x80,0xa5,
    0xe8,0x4a,0x20,0xb3,0x8b,0xe8,0x92,0x22,0x76,0xa4,0x99,0x1f,0xc4,0x24,0xc7,0x1a,
    0x29,0x17,0x43,0x00,
};

constexpr unsigned char kAlignPrefix354[45] = {
    0x54,0x25,0x41,0x50,0x80,0x45,0xf0,0x21,0x05,0x40,0x48,0x11,0x00,0x00,0xb4,0x08,
    0x80,0x12,0x78,0x22,0x1d,0x07,0xe1,0x7c,0x50,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x02,0x03,0x69,0x01,0x80,
};

// --- Watertight TIN superstructure builder ---

struct TinPt3 {
  double x = 0.0, y = 0.0, z = 0.0;
};

struct TinTriRec {
  uint32_t v[3] = {0, 0, 0};
  uint32_t n[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
  uint32_t flags = 0;
};

struct WatertightTin {
  std::vector<TinPt3> realPts;  // World coordinates of used vertices (matches verts[4..])
  std::vector<TinPt3> verts;    // [0..3]=SW,SE,NE,NW corners, [4..]=realPts
  std::vector<TinTriRec> tris;
  std::vector<uint32_t> incidentTri;
};

double Cross2(const TinPt3& a, const TinPt3& b, const TinPt3& c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool PointInTri2D(const TinPt3& p, const TinPt3& a, const TinPt3& b, const TinPt3& c) {
  const double c1 = Cross2(a, b, p);
  const double c2 = Cross2(b, c, p);
  const double c3 = Cross2(c, a, p);
  return c1 >= -1e-12 && c2 >= -1e-12 && c3 >= -1e-12;
}

double LoopSignedArea2(const std::vector<TinPt3>& verts, const std::vector<uint32_t>& loop) {
  if (loop.size() < 3) return 0.0;
  const auto& origin = verts[loop.front()];
  double sum = 0.0;
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const auto& a = verts[loop[i]];
    const auto& b = verts[loop[(i + 1) % loop.size()]];
    sum += (a.x - origin.x) * (b.y - origin.y) - (b.x - origin.x) * (a.y - origin.y);
  }
  return sum;
}

// Ear-clips a CW interior hole loop into CCW hidden triangles (flags=1).
bool EarClipHoleLoop(const std::vector<TinPt3>& verts, std::vector<uint32_t> loop,
                     std::vector<TinTriRec>& outTris) {
  // Hole edges u->v run CW around the hole interior, so (v, u, prev) or (next, cur, prev) is CCW inside the hole.
  std::size_t guard = loop.size() * loop.size() + 16;
  while (loop.size() > 3 && guard-- > 0) {
    bool clipped = false;
    const std::size_t n = loop.size();
    for (std::size_t i = 0; i < n; ++i) {
      const uint32_t prev = loop[(i + n - 1) % n];
      const uint32_t curr = loop[i];
      const uint32_t next = loop[(i + 1) % n];
      // CCW triangle filling the hole corner is (next, curr, prev).
      if (Cross2(verts[next], verts[curr], verts[prev]) <= 1e-12) continue;
      bool containsOther = false;
      for (std::size_t j = 0; j < n; ++j) {
        const uint32_t q = loop[j];
        if (q == prev || q == curr || q == next) continue;
        if (PointInTri2D(verts[q], verts[next], verts[curr], verts[prev])) {
          containsOther = true;
          break;
        }
      }
      if (containsOther) continue;
      outTris.push_back({{next, curr, prev}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1u});
      loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
      clipped = true;
      break;
    }
    if (!clipped) return false;
  }
  if (loop.size() != 3) return false;
  if (Cross2(verts[loop[2]], verts[loop[1]], verts[loop[0]]) <= 1e-12) return false;
  outTris.push_back({{loop[2], loop[1], loop[0]}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1u});
  return true;
}

// Fills reflex concave pockets on a CCW outer boundary loop with hidden triangles until convex.
bool ConvexifyOuterLoop(const std::vector<TinPt3>& verts, std::vector<uint32_t>& loop,
                        std::vector<TinTriRec>& outTris) {
  std::size_t guard = loop.size() * loop.size() + 16;
  while (loop.size() > 3 && guard-- > 0) {
    bool foundReflex = false;
    bool clipped = false;
    const std::size_t n = loop.size();
    for (std::size_t i = 0; i < n; ++i) {
      const uint32_t prev = loop[(i + n - 1) % n];
      const uint32_t curr = loop[i];
      const uint32_t next = loop[(i + 1) % n];
      const double cr = Cross2(verts[prev], verts[curr], verts[next]);
      if (cr >= -1e-12) continue;  // Convex or collinear boundary vertex.
      foundReflex = true;
      // Exterior pocket triangle (next, curr, prev) has Cross2 = -cr > 0 (CCW!).
      bool containsOther = false;
      for (std::size_t j = 0; j < n; ++j) {
        const uint32_t q = loop[j];
        if (q == prev || q == curr || q == next) continue;
        if (PointInTri2D(verts[q], verts[next], verts[curr], verts[prev])) {
          containsOther = true;
          break;
        }
      }
      if (containsOther) continue;
      outTris.push_back({{next, curr, prev}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1u});
      loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
      clipped = true;
      break;
    }
    if (!foundReflex) break;
    if (!clipped) return false;
  }
  return loop.size() >= 3;
}

std::optional<WatertightTin> BuildWatertightTinMesh(const double* vertsXyz, std::size_t rawVertCount,
                                                    const uint32_t* indices, std::size_t indexCount,
                                                    double ox, double oy) {
  const std::size_t rawTriCount = indexCount / 3;
  if (vertsXyz == nullptr || indices == nullptr || rawVertCount < 3 || rawTriCount < 1)
    return std::nullopt;

  // Compact to vertices referenced by non-degenerate triangles.
  std::vector<uint32_t> remap(rawVertCount, UINT32_MAX);
  std::vector<TinPt3> realPts;
  std::vector<std::array<uint32_t, 3>> visTris;
  visTris.reserve(rawTriCount);

  auto addRealVert = [&](uint32_t oldIdx) -> uint32_t {
    if (remap[oldIdx] != UINT32_MAX) return remap[oldIdx];
    const std::size_t o = static_cast<std::size_t>(oldIdx) * 3;
    const double x = vertsXyz[o] + ox;
    const double y = vertsXyz[o + 1] + oy;
    const double z = vertsXyz[o + 2];
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        std::fabs(x) > 1e10 || std::fabs(y) > 1e10 || std::fabs(z) > 1e10)
      return UINT32_MAX;
    const uint32_t id = static_cast<uint32_t>(realPts.size());
    realPts.push_back({x, y, z});
    remap[oldIdx] = id;
    return id;
  };

  for (std::size_t t = 0; t < rawTriCount; ++t) {
    const uint32_t ia = indices[t * 3 + 0];
    const uint32_t ib = indices[t * 3 + 1];
    const uint32_t ic = indices[t * 3 + 2];
    if (ia >= static_cast<uint32_t>(rawVertCount) || ib >= static_cast<uint32_t>(rawVertCount) ||
        ic >= static_cast<uint32_t>(rawVertCount) || ia == ib || ib == ic || ia == ic)
      continue;
    const TinPt3 pa{vertsXyz[ia * 3] + ox, vertsXyz[ia * 3 + 1] + oy, vertsXyz[ia * 3 + 2]};
    const TinPt3 pb{vertsXyz[ib * 3] + ox, vertsXyz[ib * 3 + 1] + oy, vertsXyz[ib * 3 + 2]};
    const TinPt3 pc{vertsXyz[ic * 3] + ox, vertsXyz[ic * 3 + 1] + oy, vertsXyz[ic * 3 + 2]};
    const double cr = Cross2(pa, pb, pc);
    if (!std::isfinite(cr) || std::fabs(cr) <= 1e-12) continue;
    uint32_t a = addRealVert(ia);
    uint32_t b = addRealVert(ib);
    uint32_t c = addRealVert(ic);
    if (a == UINT32_MAX || b == UINT32_MAX || c == UINT32_MAX) return std::nullopt;
    if (cr < 0.0) std::swap(b, c);
    visTris.push_back({a, b, c});
  }
  if (realPts.size() < 3 || visTris.empty()) return std::nullopt;

  WatertightTin out;
  out.realPts = realPts;
  double minX = (std::numeric_limits<double>::max)(), maxX = -(std::numeric_limits<double>::max)();
  double minY = (std::numeric_limits<double>::max)(), maxY = -(std::numeric_limits<double>::max)();
  for (const auto& p : realPts) {
    minX = (std::min)(minX, p.x); maxX = (std::max)(maxX, p.x);
    minY = (std::min)(minY, p.y); maxY = (std::max)(maxY, p.y);
  }
  const double dx = (std::max)(10.0, maxX - minX);
  const double dy = (std::max)(10.0, maxY - minY);
  const double pad = (std::max)(dx, dy) * 1.5;

  out.verts.reserve(4 + realPts.size());
  out.verts.push_back({minX - pad, minY - pad, 0.0});
  out.verts.push_back({maxX + pad, minY - pad, 0.0});
  out.verts.push_back({maxX + pad, maxY + pad, 0.0});
  out.verts.push_back({minX - pad, maxY + pad, 0.0});
  out.verts.insert(out.verts.end(), realPts.begin(), realPts.end());

  std::map<std::pair<uint32_t, uint32_t>, int> edgeCount;
  out.tris.reserve(visTris.size() * 2 + 16);
  for (const auto& t : visTris) {
    const uint32_t a = t[0] + 4, b = t[1] + 4, c = t[2] + 4;
    if (++edgeCount[{a, b}] > 1 || ++edgeCount[{b, c}] > 1 || ++edgeCount[{c, a}] > 1)
      return std::nullopt;  // non-manifold duplicate directed edge
    out.tris.push_back({{a, b, c}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 0u});
  }

  // Extract boundary directed half-edges (u->v with no opposite v->u) into closed loops.
  std::map<uint32_t, std::vector<uint32_t>> adj;
  for (const auto& [e, cnt] : edgeCount) {
    if (edgeCount.find({e.second, e.first}) == edgeCount.end())
      adj[e.first].push_back(e.second);
  }
  // Reject pinch vertices (degree > 1 on boundary) for safe manifold ear-clipping.
  for (const auto& [u, nbrs] : adj) {
    if (nbrs.size() != 1) return std::nullopt;
  }

  std::unordered_set<uint32_t> visited;
  std::vector<uint32_t> outerLoop;
  std::vector<std::vector<uint32_t>> holeLoops;
  for (const auto& [start, nbrs] : adj) {
    if (visited.count(start) != 0) continue;
    std::vector<uint32_t> loop;
    uint32_t cur = start;
    while (visited.insert(cur).second) {
      loop.push_back(cur);
      const auto it = adj.find(cur);
      if (it == adj.end() || it->second.empty()) return std::nullopt;
      cur = it->second[0];
    }
    if (cur != start || loop.size() < 3) return std::nullopt;
    const double area2 = LoopSignedArea2(out.verts, loop);
    if (area2 > 1e-12) {
      if (!outerLoop.empty()) return std::nullopt;  // multiple disconnected outer islands
      outerLoop = std::move(loop);
    } else if (area2 < -1e-12) {
      holeLoops.push_back(std::move(loop));
    } else {
      return std::nullopt;
    }
  }
  if (outerLoop.empty()) return std::nullopt;

  for (const auto& hole : holeLoops) {
    if (!EarClipHoleLoop(out.verts, hole, out.tris)) return std::nullopt;
  }
  if (!ConvexifyOuterLoop(out.verts, outerLoop, out.tris)) return std::nullopt;

  // Fan convex outerLoop to the 4 superstructure corners (0=SW, 1=SE, 2=NE, 3=NW).
  const double cx = 0.5 * (minX + maxX), cy = 0.5 * (minY + maxY);
  auto cornerForEdge = [&](const TinPt3& p, const TinPt3& q) -> uint32_t {
    const double mx = 0.5 * (p.x + q.x) - cx;
    const double my = 0.5 * (p.y + q.y) - cy;
    const double nx = (q.y - p.y), ny = -(q.x - p.x);
    uint32_t best = 0;
    double bestScore = -(std::numeric_limits<double>::max)();
    for (uint32_t k = 0; k < 4; ++k) {
      if (Cross2(q, p, out.verts[k]) <= 1e-12) continue;
      const double sc = (out.verts[k].x - cx - mx) * nx + (out.verts[k].y - cy - my) * ny;
      if (sc > bestScore) { bestScore = sc; best = k; }
    }
    return best;
  };

  std::vector<uint32_t> edgeCorner(outerLoop.size());
  for (std::size_t i = 0; i < outerLoop.size(); ++i) {
    const uint32_t u = outerLoop[i];
    const uint32_t v = outerLoop[(i + 1) % outerLoop.size()];
    const uint32_t k = cornerForEdge(out.verts[u], out.verts[v]);
    edgeCorner[i] = k;
    out.tris.push_back({{v, u, k}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1u});
  }
  for (std::size_t i = 0; i < outerLoop.size(); ++i) {
    uint32_t k1 = edgeCorner[i];
    const uint32_t k2 = edgeCorner[(i + 1) % outerLoop.size()];
    const uint32_t v = outerLoop[(i + 1) % outerLoop.size()];
    int steps = 0;
    while (k1 != k2) {
      if (++steps > 4) return std::nullopt;
      const uint32_t kn = (k1 + 1) % 4;
      if (Cross2(out.verts[v], out.verts[k1], out.verts[kn]) <= 1e-12) return std::nullopt;
      out.tris.push_back({{v, k1, kn}, {UINT32_MAX, UINT32_MAX, UINT32_MAX}, 1u});
      k1 = kn;
    }
  }

  // Compute exact neighbor indices and incident triangle per vertex, verifying watertightness.
  std::map<std::pair<uint32_t, uint32_t>, uint32_t> dirEdgeOwner;
  out.incidentTri.assign(out.verts.size(), UINT32_MAX);
  for (uint32_t ti = 0; ti < static_cast<uint32_t>(out.tris.size()); ++ti) {
    const auto& tr = out.tris[ti];
    if (Cross2(out.verts[tr.v[0]], out.verts[tr.v[1]], out.verts[tr.v[2]]) <= 1e-12)
      return std::nullopt;
    for (int e = 0; e < 3; ++e) {
      out.incidentTri[tr.v[e]] = ti;
      if (!dirEdgeOwner.emplace(std::make_pair(tr.v[e], tr.v[(e + 1) % 3]), ti).second)
        return std::nullopt;  // duplicate directed half-edge
    }
  }
  for (uint32_t ti = 0; ti < static_cast<uint32_t>(out.tris.size()); ++ti) {
    auto& tr = out.tris[ti];
    for (int e = 0; e < 3; ++e) {
      const uint32_t u = tr.v[e], v = tr.v[(e + 1) % 3];
      const auto it = dirEdgeOwner.find({v, u});
      if (it != dirEdgeOwner.end()) {
        tr.n[e] = it->second;
      } else {
        // Only the 4 superstructure outer edges (0->1, 1->2, 2->3, 3->0) may lack a neighbor.
        const bool isOuterBox = (u < 4 && v < 4 && ((u + 1) % 4 == v));
        if (!isOuterBox) return std::nullopt;
        tr.n[e] = UINT32_MAX;
      }
    }
  }
  for (uint32_t inc : out.incidentTri) {
    if (inc == UINT32_MAX) return std::nullopt;
  }
  return out;
}

}  // namespace

Dwg_Data* LoadNativeCivil3dSeedDwg() {
  if (kCivil3dR2018SeedBytesSize == 0) return nullptr;
  Dwg_Data* dwg = static_cast<Dwg_Data*>(std::calloc(1, sizeof(Dwg_Data)));
  if (dwg == nullptr) return nullptr;

  Bit_Chain dat{};
  dat.chain = static_cast<unsigned char*>(std::malloc(kCivil3dR2018SeedBytesSize));
  if (dat.chain == nullptr) {
    std::free(dwg);
    return nullptr;
  }
  std::memcpy(dat.chain, kCivil3dR2018SeedBytes, kCivil3dR2018SeedBytesSize);
  dat.size = kCivil3dR2018SeedBytesSize;
  dat.byte = 0;
  dat.bit = 0;
  dat.opts = 0;

  const int err = dwg_decode(&dat, dwg);
  std::free(dat.chain);
  if (err >= DWG_ERR_CRITICAL) {
    dwg_free(dwg);
    std::free(dwg);
    return nullptr;
  }
  dwg->header.version = R_2018;
  dwg->header.from_version = R_2018;
  return dwg;
}

bool HasNativeCivil3dSeed(const Dwg_Data* dwg) {
  return dwg != nullptr && FindClassType(dwg, "AECC_COGO_POINT") >= 500 &&
         FindClassType(dwg, "AECC_TIN_SURFACE") >= 500 &&
         FindClassType(dwg, "AECC_ALIGNMENT") >= 500 &&
         FindClassType(dwg, "AECC_FEATURE_LINE") >= 500;
}

std::size_t WriteNativeCivil3dCogoPoints(
    Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
    const std::vector<NativeCogoPointInput>& inputPoints,
    std::vector<std::string>& log,
    std::vector<std::pair<std::size_t, uint64_t>>* outPointHandles) {
  if (dwg == nullptr || hdr == nullptr || inputPoints.empty()) return 0;
  Dwg_Object* pnode = FindFirstByClass(dwg, "AECC_POINT_NODE");
  Dwg_Object* pgnode = FindFirstByClass(dwg, "AECC_POINT_GROUP_NODE");
  Dwg_Object* allPg = FindFirstByClass(dwg, "AECC_POINT_PG");
  if (pnode == nullptr || pgnode == nullptr || allPg == nullptr) return 0;

  const auto pnodeH = ReadOpaqueHandles(pnode);
  const auto pgnodeH = ReadOpaqueHandles(pgnode);
  if (pnodeH.size() < 2 || pgnodeH.size() < 4) return 0;
  const uint64_t rootTree = pnodeH.front().second;
  const uint64_t classNode = pnodeH.back().second;
  const uint64_t defaultLabelStyle = pgnodeH[2].second;
  const uint64_t defaultMarkerStyle = pgnodeH[3].second;
  const uint64_t pnodeHVal = pnode->handle.value;
  const uint64_t allPgHVal = allPg->handle.value;
  const auto seedMarkerStyles = CollectSeedStyleHandles(dwg, "AECC_POINT_STYLE");
  const auto seedLabelStyles = CollectSeedStyleHandles(dwg, "AECC_LABEL_COLLECTOR_STYLE");

  struct PointOut {
    std::size_t inputIndex = 0;
    int number = 0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::u16string rawDesc;
    bool labelVisible = true;
    uint64_t layerHandle = 0;
    uint64_t ltypeHandle = 0;
    uint64_t plotStyleHandle = 0;
    uint64_t markerStyleHandle = 0;
    uint64_t labelStyleHandle = 0;
  };
  std::vector<PointOut> pts;
  pts.reserve(inputPoints.size());
  std::unordered_set<int> usedNumbers;
  int maxNum = 0;
  for (const NativeCogoPointInput& sp : inputPoints) {
    if (sp.number > maxNum) maxNum = sp.number;
  }
  const uint64_t fallbackLayer = FallbackLayerZeroHandle(dwg);

  for (std::size_t idx = 0; idx < inputPoints.size(); ++idx) {
    const NativeCogoPointInput& sp = inputPoints[idx];
    if (!std::isfinite(sp.worldX) || !std::isfinite(sp.worldY) || !std::isfinite(sp.worldZ)) {
      log.push_back("DWG export — using portable point blocks because a survey point has a non-finite coordinate.");
      return 0;
    }
    std::u16string rawDesc16 = Utf8ToU16(sp.rawDescription);
    if (rawDesc16.size() > 0xffffu) return 0;
    int num = sp.number;
    if (num <= 0 || !usedNumbers.insert(num).second) {
      constexpr int kMaxInt = (std::numeric_limits<int>::max)();
      bool assigned = false;
      for (std::size_t tries = 0; tries <= usedNumbers.size(); ++tries) {
        maxNum = (maxNum == kMaxInt) ? 1 : (maxNum + 1);
        if (usedNumbers.insert(maxNum).second) {
          num = maxNum;
          assigned = true;
          break;
        }
      }
      if (!assigned) return 0;
    }
    PointOut out;
    out.inputIndex = idx;
    out.number = num;
    out.x = sp.worldX;
    out.y = sp.worldY;
    out.z = NormalizeCivilElevation(sp.worldZ);
    out.rawDesc = std::move(rawDesc16);
    out.labelVisible = sp.labelVisible;
    out.layerHandle = sp.layerHandle != 0 ? sp.layerHandle : fallbackLayer;
    out.ltypeHandle = sp.ltypeHandle;
    out.plotStyleHandle = sp.plotStyleHandle;
    out.markerStyleHandle = defaultMarkerStyle;
    if (!sp.styleName.empty()) {
      if (const auto it = seedMarkerStyles.find(LowerAsciiStr(sp.styleName)); it != seedMarkerStyles.end())
        out.markerStyleHandle = it->second;
    }
    out.labelStyleHandle = defaultLabelStyle;
    if (!sp.labelStyleName.empty()) {
      if (const auto it = seedLabelStyles.find(LowerAsciiStr(sp.labelStyleName)); it != seedLabelStyles.end())
        out.labelStyleHandle = it->second;
    }
    pts.push_back(std::move(out));
  }
  // 1. Build AECC_POINT_NODE payload completely before mutating dwg.
  BitBuf pnodeMain, pnodeStrs, pnodeHdls;
  {
    pnodeMain.Bits(16, 0x2f81);
    pnodeMain.Bits(19, 0x9152);
    pnodeMain.BL(static_cast<uint32_t>(pts.size()));
    for (const auto& pt : pts) {
      pnodeMain.BL(1);
      pnodeMain.BD(pt.x);
      pnodeMain.BD(pt.y);
      pnodeMain.BD(pt.z);
      pnodeMain.BL(static_cast<uint32_t>(pt.number));
      pnodeMain.BS(pt.labelVisible ? 0x4a4u : 0x484u);
    }
    // Table 1 (marker styles) & Table 2 (label styles)
    pnodeMain.BL(static_cast<uint32_t>(pts.size()));
    for (const auto& pt : pts) pnodeMain.BL(static_cast<uint32_t>(pt.number));
    pnodeMain.BL(static_cast<uint32_t>(pts.size()));
    for (const auto& pt : pts) pnodeMain.BL(static_cast<uint32_t>(pt.number));
    // Tables 3, 4, 5 empty
    pnodeMain.BL(0); pnodeMain.BL(0); pnodeMain.BL(0);
    // Table 6 (raw descriptions)
    std::vector<const PointOut*> withDesc;
    withDesc.reserve(pts.size());
    for (const auto& pt : pts) {
      if (!pt.rawDesc.empty()) withDesc.push_back(&pt);
    }
    pnodeMain.BL(static_cast<uint32_t>(withDesc.size()));
    uint32_t tok = 1;
    for (const auto* pt : withDesc) {
      pnodeMain.BL(static_cast<uint32_t>(pt->number));
      pnodeMain.BL(0x80000000u | tok++);
    }
    for (int i = 0; i < 13; ++i) pnodeMain.BL(0);

    if (!pnodeStrs.TU(u"")) return 0;
    for (const auto* pt : withDesc) {
      if (!pnodeStrs.TU(pt->rawDesc)) return 0;
    }
    if (!pnodeMain.FinishWithStrings(pnodeStrs)) return 0;

    pnodeHdls.Handle(4, rootTree);
    for (const auto& pt : pts) pnodeHdls.Handle(5, pt.markerStyleHandle);
    for (const auto& pt : pts) pnodeHdls.Handle(5, pt.labelStyleHandle);
    pnodeHdls.Handle(4, classNode);
  }

  // 2. Build _All Points AECC_POINT_PG payload before mutating dwg.
  bool hasPgUpdate = false;
  bool pgHasStrings = false;
  BitBuf pgData, pgHdls;
  if (Dwg_Object* pg = dwg_resolve_handle_silent(dwg, allPgHVal); pg != nullptr && pg->unknown_bits != nullptr) {
    const std::size_t prefix = pg->common_size + pg->bitsize_pos;
    if (pg->bitsize >= prefix) {
      const std::size_t dataBits = pg->bitsize - prefix;
      const std::size_t trailer = pg->has_strings ? (pg->stringstream_size >= 32768 ? 33 : 17) : 1;
      const std::size_t strBytesBits = pg->has_strings ? static_cast<std::size_t>(pg->stringstream_size) : 0;
      if (pg->num_unknown_bits >= dataBits && dataBits >= trailer + strBytesBits) {
        const std::size_t strStart = dataBits - trailer - strBytesBits;
        std::size_t p = 0;
        (void)ReadBS(pg->unknown_bits, strStart, &p);
        (void)ReadBL(pg->unknown_bits, strStart, &p);
        std::size_t tmp = p + 4;
        const uint32_t pre = ReadBits(pg->unknown_bits, strStart, &tmp, 10);
        const std::size_t flagsOff = (pre == 0x100u) ? (p + 14) : (p + 157);
        std::size_t q = flagsOff + 11;
        if (q <= strStart) {
          (void)ReadBL(pg->unknown_bits, strStart, &q);  // displayPriority
          const std::size_t countStart = q;
          const uint32_t oldCnt = ReadBL(pg->unknown_bits, strStart, &q);
          const std::size_t oldBytesBits = static_cast<std::size_t>(oldCnt) * 32;
          if (oldBytesBits <= strStart - q) {
            const std::size_t afterOld = q + oldBytesBits;
            pgData.AppendBits(pg->unknown_bits, 0, countStart);
            pgData.BL(static_cast<uint32_t>(pts.size()));
            for (const auto& pt : pts) pgData.RawU32(static_cast<uint32_t>(pt.number));
            pgData.AppendBits(pg->unknown_bits, afterOld, dataBits - afterOld);
            pgHdls.AppendBits(pg->unknown_bits, dataBits, pg->num_unknown_bits - dataBits);
            pgHasStrings = pg->has_strings != 0;
            hasPgUpdate = true;
          }
        }
      }
    }
  }

  // 3. Emit AECC_COGO_POINT entities first so any allocation failure rolls back cleanly before mutating managers.
  const BITCODE_BL prevNumObjects = dwg->num_objects;
  const BITCODE_BL prevNumOwned = hdr->num_owned;
  std::vector<std::pair<std::size_t, uint64_t>> createdHandles;
  createdHandles.reserve(pts.size());
  for (const auto& pt : pts) {
    const uint64_t entH = AppendCustomEntity(dwg, hdr, "AECC_COGO_POINT", pt.layerHandle, 0,
                                             pt.ltypeHandle, pt.plotStyleHandle);
    Dwg_Object* ent = entH != 0 ? dwg_resolve_handle_silent(dwg, entH) : nullptr;
    BitBuf em, eh;
    em.Bits(16, 0x2f81);
    em.Bits(2, 0);
    em.BL(static_cast<uint32_t>(pt.number));
    em.Bits(6, 0x0a);
    em.Bit(0);  // has_strings = 0
    eh.Handle(5, pt.layerHandle);
    if (pt.ltypeHandle != 0) eh.Handle(5, pt.ltypeHandle);
    if (pt.plotStyleHandle != 0) eh.Handle(5, pt.plotStyleHandle);
    if (ent == nullptr || !SetOpaquePayload(ent, em, eh, false)) {
      RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
      return 0;
    }
    createdHandles.emplace_back(pt.inputIndex, entH);
  }

  if (!SetOpaquePayload(dwg_resolve_handle_silent(dwg, pnodeHVal), pnodeMain, pnodeHdls, true)) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return 0;
  }
  if (hasPgUpdate && !SetOpaquePayload(dwg_resolve_handle_silent(dwg, allPgHVal), pgData, pgHdls, pgHasStrings)) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return 0;
  }

  if (outPointHandles != nullptr) *outPointHandles = std::move(createdHandles);
  log.push_back("DWG export — wrote " + std::to_string(pts.size()) +
                " native Civil 3D COGO point(s) (AECC_COGO_POINT).");
  return pts.size();
}

bool WriteNativeCivil3dTinSurface(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                  const NativeTinSurfaceInput& surface, uint32_t uniqueIndex,
                                  uint64_t* outEntityHandle) {
  if (dwg == nullptr || hdr == nullptr || surface.vertsXyz == nullptr || surface.indices == nullptr) return false;
  const uint64_t surfStyleH = FindLeafStyleHandle(dwg, "AECC_SURFACE_STYLE");
  if (surfStyleH == 0) return false;
  const uint64_t layerHandle = surface.layerHandle != 0 ? surface.layerHandle : FallbackLayerZeroHandle(dwg);

  std::u16string name16 = Utf8ToU16(surface.name);
  if (name16.empty()) name16 = u"Surface";
  if (name16.size() > 0xffffu) return false;

  const auto mesh = BuildWatertightTinMesh(surface.vertsXyz, surface.vertCount,
                                           surface.indices, surface.indexCount,
                                           surface.originX, surface.originY);
  if (!mesh.has_value()) return false;

  // Build payload completely before inserting objects into dwg.
  BitBuf main, strs;
  unsigned char prefixCopy[sizeof(kTinPrefix921)];
  std::memcpy(prefixCopy, kTinPrefix921, sizeof(prefixCopy));
  // Patch 4 bytes inside the 128-bit surface GUID at bits [793..921) (bytes 105..108).
  prefixCopy[105] ^= static_cast<unsigned char>((uniqueIndex + 1u) & 0xffu);
  prefixCopy[106] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 8) & 0xffu);
  prefixCopy[107] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 16) & 0xffu);
  prefixCopy[108] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 24) & 0xffu);
  main.AppendBits(prefixCopy, 0, 921);

  // AddPoints edit operation
  main.BL(static_cast<uint32_t>(mesh->realPts.size()));
  for (const auto& p : mesh->realPts) {
    main.BD(p.x);
    main.BD(p.y);
    main.BD(p.z);
  }

  // Verified bridge between AddPoints and vertex/triangle tables
  main.Bits(24, 0);
  main.Bits(24, 0);
  main.AppendHex("a15ac3fffffffe8814080000f0a935354cc0");
  main.Bits(6, 0x31);
  main.BL(static_cast<uint32_t>(mesh->verts.size()));
  main.AppendHex("90140903");

  // Vertex records: [flags_u32, incidentTri_u32, x, y, z]
  for (std::size_t i = 0; i < mesh->verts.size(); ++i) {
    main.RawU32(i < 4 ? 0xee6c0040u : 0x00000080u);
    main.RawU32(mesh->incidentTri[i]);
    main.RawDouble(mesh->verts[i].x);
    main.RawDouble(mesh->verts[i].y);
    main.RawDouble(mesh->verts[i].z);
  }

  // Triangle records: [v0, v1, v2, n0, n1, n2, flags, 0xffffffff]
  main.BL(static_cast<uint32_t>(mesh->tris.size()));
  for (const auto& t : mesh->tris) {
    main.RawU32(t.v[0]); main.RawU32(t.v[1]); main.RawU32(t.v[2]);
    main.RawU32(t.n[0]); main.RawU32(t.n[1]); main.RawU32(t.n[2]);
    main.RawU32(t.flags);
    main.RawU32(UINT32_MAX);
  }

  // Verified 25-bit tail + 5 TU strings
  main.AppendHex("a85f02");
  main.Bit(0);

  if (!strs.TU(u"") || !strs.TU(u"") || !strs.TU(name16) || !strs.TU(u"") || !strs.TU(u"") ||
      !main.FinishWithStrings(strs))
    return false;

  const BITCODE_BL prevNumObjects = dwg->num_objects;
  const BITCODE_BL prevNumOwned = hdr->num_owned;
  const uint64_t xdicH = AppendEmptyDictionary(dwg, 0);
  const uint64_t tinH = xdicH != 0
                            ? AppendCustomEntity(dwg, hdr, "AECC_TIN_SURFACE", layerHandle, xdicH,
                                                 surface.ltypeHandle, surface.plotStyleHandle)
                            : 0;
  if (tinH == 0) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return false;
  }
  if (Dwg_Object* xdic = dwg_resolve_handle_silent(dwg, xdicH)) {
    xdic->tio.object->ownerhandle = dwg_add_handleref(dwg, 4, tinH, xdic);
  }
  Dwg_Object* tin = dwg_resolve_handle_silent(dwg, tinH);

  BitBuf hdls;
  hdls.Handle(3, xdicH);
  hdls.Handle(5, layerHandle);
  if (surface.ltypeHandle != 0) hdls.Handle(5, surface.ltypeHandle);
  if (surface.plotStyleHandle != 0) hdls.Handle(5, surface.plotStyleHandle);
  hdls.Handle(4, 0);
  hdls.Handle(3, 0);
  hdls.Handle(5, 0);
  hdls.Handle(5, surfStyleH);
  if (tin == nullptr || !SetOpaquePayload(tin, main, hdls, true)) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return false;
  }
  if (outEntityHandle != nullptr) *outEntityHandle = tinH;
  return true;
}

bool WriteNativeCivil3dAlignment(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                 const alignment::Alignment& al,
                                 double originX, double originY,
                                 uint64_t layerHandle, uint32_t uniqueIndex,
                                 uint64_t* outEntityHandle) {
  if (dwg == nullptr || hdr == nullptr || al.Entities().empty()) return false;
  const uint64_t alignStyleH = FindLeafStyleHandle(dwg, "AECC_ALIGNMENT_STYLE");
  if (alignStyleH == 0) return false;
  if (layerHandle == 0) layerHandle = FallbackLayerZeroHandle(dwg);

  std::u16string name16 = Utf8ToU16(al.name);
  if (name16.empty()) name16 = u"Alignment";
  const std::u16string desc16 = Utf8ToU16(al.description);
  if (name16.size() > 0xffffu || desc16.size() > 0xffffu) return false;

  enum class SegKind { Line, Curve3Pt, FreeScs };
  struct Seg {
    SegKind kind = SegKind::Line;
    uint32_t id = 0, prev = 0, next = 0;
    double ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
    double spiralIn = 0, radius = 0, spiralOut = 0;
  };
  std::vector<Seg> segs;
  const double ox = originX;
  const double oy = originY;
  const auto& ents = al.Entities();
  const auto continuity = al.CheckContinuity();
  auto junctionOk = [&](std::size_t afterIdx) -> bool {
    if (afterIdx >= continuity.size()) return false;
    const auto& c = continuity[afterIdx];
    return c.c0 && c.c1 && c.c2;
  };
  constexpr double kPi = 3.14159265358979323846;

  for (std::size_t ei = 0; ei < ents.size(); ++ei) {
    const auto& ae = ents[ei];
    const double sta0 = al.EntityStartStation(static_cast<int>(ei));
    const double sta1 = al.EntityEndStation(static_cast<int>(ei));

    // Recognize valid tangent-continuous Line + SpiralIn + Arc + SpiralOut + Line -> FreeScs.
    if (ae.kind == alignment::EntityKind::Spiral && ei > 0 && !segs.empty() && segs.back().kind == SegKind::Line &&
        ei + 3 < ents.size() &&
        ents[ei + 1].kind == alignment::EntityKind::Arc &&
        ents[ei + 2].kind == alignment::EntityKind::Spiral &&
        ents[ei + 3].kind == alignment::EntityKind::Line) {
      const auto& spIn = ents[ei];
      const auto& arc = ents[ei + 1];
      const auto& spOut = ents[ei + 2];
      const double radTol = 1e-4 * (std::max)(1.0, arc.radius);
      const bool validRadii = spIn.length > 1e-6 && arc.radius > 1e-6 && arc.length > 1e-6 && spOut.length > 1e-6 &&
                              spIn.startRadius == 0.0 && std::fabs(spIn.radius - arc.radius) <= radTol &&
                              spOut.radius == 0.0 && std::fabs(spOut.startRadius - arc.radius) <= radTol;
      const bool sameTurn = spIn.right == arc.right && spOut.right == arc.right;
      const double totalDeflection =
          (spIn.length + spOut.length) / (2.0 * (std::max)(1e-9, arc.radius)) +
          arc.length / (std::max)(1e-9, arc.radius);
      const bool validTurnAngle = totalDeflection > 1e-4 && totalDeflection < kPi - 1e-4;
      const bool continuous =
          junctionOk(ei - 1) && junctionOk(ei) && junctionOk(ei + 1) && junctionOk(ei + 2);
      if (validRadii && sameTurn && validTurnAngle && continuous) {
        Seg s;
        s.kind = SegKind::FreeScs;
        s.spiralIn = spIn.length;
        s.radius = arc.radius;
        s.spiralOut = spOut.length;
        segs.push_back(s);
        ei += 2;  // loop increment advances to ents[ei + 3] (the trailing Line)
        continue;
      }
      return false;  // Non-standard spiral transition -> let caller fall back cleanly without distorting geometry.
    }

    if (ae.kind == alignment::EntityKind::Line) {
      const alignment::Point2 endPt = al.GetPointAtStation(sta1);
      const double ax = ae.start.x + ox, ay = ae.start.y + oy;
      const double bx = endPt.x + ox, by = endPt.y + oy;
      if (std::hypot(bx - ax, by - ay) <= 1e-9) continue;
      Seg s;
      s.kind = SegKind::Line;
      s.ax = ax; s.ay = ay; s.bx = bx; s.by = by;
      segs.push_back(s);
    } else if (ae.kind == alignment::EntityKind::Arc) {
      // Split arcs with sweep >= 270 deg into two halves so every 3-point curve is well-conditioned.
      const double sweep = ae.radius > 1e-9 ? ae.length / ae.radius : 0.0;
      const int pieces = sweep > 4.5 ? 2 : 1;
      for (int p = 0; p < pieces; ++p) {
        const double sA = sta0 + ae.length * (static_cast<double>(p) / pieces);
        const double sM = sta0 + ae.length * ((static_cast<double>(p) + 0.5) / pieces);
        const double sB = sta0 + ae.length * (static_cast<double>(p + 1) / pieces);
        const alignment::Point2 pA = al.GetPointAtStation(sA);
        const alignment::Point2 pM = al.GetPointAtStation(sM);
        const alignment::Point2 pB = al.GetPointAtStation(sB);
        const double ax = pA.x + ox, ay = pA.y + oy;
        const double bx = pM.x + ox, by = pM.y + oy;
        const double cx = pB.x + ox, cy = pB.y + oy;
        const double area2 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (!(std::fabs(area2) > 1e-9)) return false;
        Seg s;
        s.kind = SegKind::Curve3Pt;
        s.ax = ax; s.ay = ay; s.bx = bx; s.by = by; s.cx = cx; s.cy = cy;
        segs.push_back(s);
      }
    } else {
      // Unpaired standalone spiral: not representable as a simple FreeScs -> let caller fall back.
      return false;
    }
  }
  if (segs.empty()) return false;

  for (std::size_t i = 0; i < segs.size(); ++i) {
    segs[i].id = static_cast<uint32_t>(i + 1);
    segs[i].prev = i > 0 ? static_cast<uint32_t>(i) : 0u;
    segs[i].next = i + 1 < segs.size() ? static_cast<uint32_t>(i + 2) : 0u;
  }

  BitBuf main, strs, hdls;
  unsigned char prefixCopy[sizeof(kAlignPrefix354)];
  std::memcpy(prefixCopy, kAlignPrefix354, sizeof(prefixCopy));
  prefixCopy[16] ^= static_cast<unsigned char>((uniqueIndex + 1u) & 0xffu);
  prefixCopy[17] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 8) & 0xffu);
  prefixCopy[18] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 16) & 0xffu);
  prefixCopy[19] ^= static_cast<unsigned char>(((uniqueIndex + 1u) >> 24) & 0xffu);
  main.AppendBits(prefixCopy, 0, 354);
  main.BD(std::isfinite(al.startingStation) ? al.startingStation : 0.0);
  main.AppendHex("07101");
  main.BL(static_cast<uint32_t>(segs.size()));
  main.Bits(2, 0);

  for (std::size_t i = 0; i < segs.size(); ++i) {
    const auto& s = segs[i];
    if (s.kind == SegKind::Line) {
      if (i > 0) main.Bits(2, 0);
      main.Bits(16, 0x0101);
      main.Bits(5, 0);
      main.Bits(22, 0x000204u);
      main.BL(0);  // FixedLineTwoPoints
      main.BL(s.id); main.BL(s.prev); main.BL(s.next);
      main.RawDouble(s.ax); main.RawDouble(s.ay);
      main.RawDouble(s.bx); main.RawDouble(s.by);
    } else if (s.kind == SegKind::Curve3Pt) {
      main.AppendHex("00804000102");
      main.Bits(2, 0);
      main.BD(-1.0); main.BD(-1.0); main.BL(1); main.BD(-1.0);
      main.BL(2);  // FixedCurveThreePoints
      main.Bit(0);
      main.BL(s.id); main.BL(s.prev); main.BL(s.next);
      main.RawDouble(s.ax); main.RawDouble(s.ay);
      main.RawDouble(s.bx); main.RawDouble(s.by);
      main.RawDouble(s.cx); main.RawDouble(s.cy);
    } else {
      // FreeScs: header 0x0401 + 5 zero bits + 0x000204 + 00 -> 01004000102 + 00
      main.AppendHex("01004000102");
      main.Bits(2, 0);
      main.BD(-1.0); main.BD(-1.0); main.BL(1); main.BD(-1.0);
      main.BL(0);  // FreeScs subtype (no leading B flag)
      main.BL(s.id); main.BL(s.prev); main.BL(s.next);
      main.BL(256);  // Clothoid
      main.BD(s.spiralIn); main.BD(s.radius); main.BD(s.spiralOut);
    }
  }
  main.AppendHex("aa901800000000000");
  main.Bit(0);
  main.AppendHex("0b281480a04812052062f81");  // includes alignmentType=1 (Centerline)
  main.Bits(2, 0);

  if (!strs.TU(u"AeccImpAlignment") || !strs.TU(u"") || !strs.TU(desc16) || !strs.TU(name16))
    return false;
  for (int k = 0; k < 8; ++k) {
    if (!strs.TU(u"")) return false;
  }
  if (!main.FinishWithStrings(strs)) return false;

  hdls.Handle(5, layerHandle);
  hdls.Handle(4, 0);
  hdls.Handle(5, 0);
  hdls.Handle(5, 0);
  hdls.Handle(4, 0);
  hdls.Handle(5, alignStyleH);
  hdls.Handle(5, 0);

  const BITCODE_BL prevNumObjects = dwg->num_objects;
  const BITCODE_BL prevNumOwned = hdr->num_owned;
  const uint64_t alH = AppendCustomEntity(dwg, hdr, "AECC_ALIGNMENT", layerHandle);
  Dwg_Object* alObj = alH != 0 ? dwg_resolve_handle_silent(dwg, alH) : nullptr;
  if (alObj == nullptr || !SetOpaquePayload(alObj, main, hdls, true)) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return false;
  }
  if (outEntityHandle != nullptr) *outEntityHandle = alH;
  return true;
}

bool WriteNativeCivil3dFeatureLine(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                   const FeatureLineRecord& record,
                                   std::string_view name, std::string_view description,
                                   uint64_t layerHandle, uint32_t uniqueIndex,
                                   uint64_t* outEntityHandle,
                                   uint64_t ltypeHandle, uint64_t plotStyleHandle) {
  if (dwg == nullptr || hdr == nullptr || record.vertices.size() < 2 || record.vertices.size() > 0xffffu)
    return false;
  const uint64_t containerH = FindSitelessFeatureContainerHandle(dwg);
  const uint64_t flStyleH = FindLeafStyleHandle(dwg, "AECC_FEATURELINE_STYLE");
  if (containerH == 0 || flStyleH == 0) return false;
  if (layerHandle == 0) layerHandle = FallbackLayerZeroHandle(dwg);

  const std::u16string name16 = Utf8ToU16(name);
  const std::u16string desc16 = Utf8ToU16(description);
  if (name16.size() > 0xffffu || desc16.size() > 0xffffu) return false;

  const bool closed = record.closed;
  const std::size_t count = record.vertices.size();
  const auto topoBits = EncodeFeatureLineTopology(record, /*hasRelativeSurface=*/false);
  if (!topoBits.has_value()) return false;

  // Build both payloads completely before mutating dwg.
  const uint32_t childToken = 0x80000000u | (0x900u + uniqueIndex);
  char guidBuf[40];
  std::snprintf(guidBuf, sizeof(guidBuf), "a1b2c3d4e5f6478990abcdef%08x",
                static_cast<unsigned>(0x1000u + uniqueIndex));
  const std::u16string guid16(guidBuf, guidBuf + 32);

  BitBuf sm, ss;
  sm.BS(1214);
  sm.BL(childToken);
  sm.AppendHex("a481d20320");
  sm.Bit(0);
  sm.AppendBits(topoBits->bytes.data(), 0, topoBits->bitCount);

  if (!closed) {
    sm.BS(2); sm.BS(10); sm.BS(static_cast<uint32_t>(count));
    for (int k = 0; k < 6; ++k) sm.BS(0);
    sm.BS(2); sm.BS(1);
    sm.BS(1); sm.BS(1); sm.BS(7); sm.BS(1); sm.BS(1);
    sm.BS(0); sm.BS(0);
    sm.Bits(4, 4);
  } else {
    for (int k = 0; k < 4; ++k) sm.BS(0);
    sm.BS(3); sm.BS(2);
    sm.BS(1); sm.BS(1); sm.BS(7); sm.BS(1); sm.BS(1); sm.BS(0);
    sm.BS(2); sm.BS(2); sm.BS(7); sm.BS(1); sm.BS(1); sm.BS(1);
    sm.BS(0);
    sm.Bits(4, 4);
  }
  sm.AppendHex("05644056440564405644056440564aaa");
  if (!ss.TU(guid16) || !ss.TU(u"") || !sm.FinishWithStrings(ss)) return false;

  BitBuf em, es;
  em.AppendHex("542541508045f02104800000000000000000000000000000002407417c0");
  em.Bits(3, 4);
  if (!es.TU(u"AeccImpFeatureLine") || !es.TU(u"") || !es.TU(desc16) || !es.TU(name16) ||
      !em.FinishWithStrings(es))
    return false;

  const BITCODE_BL prevNumObjects = dwg->num_objects;
  const BITCODE_BL prevNumOwned = hdr->num_owned;
  const uint64_t fstyleH = AppendCustomObject(dwg, "AECC_FEATURE_STYLE", containerH);
  const uint64_t fentH = fstyleH != 0
                             ? AppendCustomEntity(dwg, hdr, "AECC_FEATURE_LINE", layerHandle, 0,
                                                  ltypeHandle, plotStyleHandle)
                             : 0;
  Dwg_Object* fstyle = fstyleH != 0 ? dwg_resolve_handle_silent(dwg, fstyleH) : nullptr;
  Dwg_Object* fent = fentH != 0 ? dwg_resolve_handle_silent(dwg, fentH) : nullptr;

  BitBuf sh;
  sh.Handle(4, containerH);
  sh.Handle(4, fentH);
  sh.Handle(4, 0);
  sh.Handle(4, 0);
  sh.Handle(4, 0);
  if (closed) {
    sh.Handle(4, 0);
    sh.Handle(4, 0);
  }

  BitBuf eh;
  eh.Handle(5, layerHandle);
  if (ltypeHandle != 0) eh.Handle(5, ltypeHandle);
  if (plotStyleHandle != 0) eh.Handle(5, plotStyleHandle);
  eh.Handle(4, 0);
  eh.Handle(5, fstyleH);
  eh.Handle(5, fstyleH);
  eh.Handle(4, 0);
  eh.Handle(5, flStyleH);

  if (fstyle == nullptr || fent == nullptr ||
      !SetOpaquePayload(fstyle, sm, sh, true) ||
      !SetOpaquePayload(fent, em, eh, true)) {
    RollbackAppendedObjects(dwg, hdr, prevNumObjects, prevNumOwned);
    return false;
  }
  if (outEntityHandle != nullptr) *outEntityHandle = fentH;
  return true;
}

}  // namespace libredwgcivil
