#include "DxfIo.hpp"
#include "DxfColors.hpp"
#include "DwgIo.hpp"
#include "LibreDwgCivil.hpp"
#include "GsIo.hpp"
#include "LibreDwg.hpp"
#include "LibreDwgCad.hpp"
#include "font/ShxFont.hpp"
#include "LibreDwgAnnotContext.hpp"
#include "LibreDwgMaterial.hpp"
#include "LibreDwgLights.hpp"
#include "TextStyle.hpp"

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "ConvertDrawing.hpp"
#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Document/HatchGeom.hpp>
#include <GoSurvey/Document/EntityKindEdit.hpp>
#include "CadField.hpp"
#include "CadDimStroke.hpp"
#include "CadRubberPreview.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "io/src/SurveyCsv.hpp"
#include <GoSurvey/Math/ucs.hpp>
#include "io/src/AcisSatParser.hpp"
#include <GoSurvey/Geometry/brep.hpp>
#include "GoSurvey/Document/cadpiperun.hpp"
#include <GoSurvey/Geometry/spline.hpp>
#include "io/src/RasterImage.hpp"

#include "SolidMeasure.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>

void dwg_free_eed(Dwg_Object* obj);
extern "C" void dwg_resolve_objectrefs_silent(Dwg_Data* dwg);
}

namespace {

struct ScratchDir {
  std::filesystem::path path;
  explicit ScratchDir(const char* tag) {
    static int counter = 0;
    path = std::filesystem::temp_directory_path() /
           ("gosurvey-cadio-" + std::string(tag) + "-" + std::to_string(++counter));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }
  ~ScratchDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

void OneLine(AppCommandState& st) {
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};
  st.drawing.userLineAttrs = {EntityAttributes{}};
}

bool LogContains(const std::vector<std::string>& log, std::string_view needle) {
  for (const std::string& line : log) {
    if (line.find(needle) != std::string::npos)
      return true;
  }
  return false;
}

bool EedCode0Equals(const Dwg_Eed_Data* data, const char* literal) {
  if (data == nullptr || data->code != 0 || literal == nullptr)
    return false;
  std::string s;
  if (data->u.eed_0.is_tu != 0)
    s = libredwgcad_detail::DecodeDwgString(data->u.eed_0.string, true);
  else {
    const unsigned short len = data->u.eed_0.length;
    if (len == 0)
      return false;
    s.assign(reinterpret_cast<const char*>(data->u.eed_0.string), len);
  }
  return s == literal;
}

void StripGosurveyAnnotativeEed(Dwg_Data& dwg) {
  const BITCODE_H app = dwg_find_tablehandle(&dwg, "GOSURVEY", "APPID");
  if (app == nullptr)
    return;
  const BITCODE_RLL gosRef = app->absolute_ref;
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    Dwg_Object& obj = dwg.object[oi];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr)
      continue;
    Dwg_Object_Entity* ent = obj.tio.entity;
    if (ent->eed == nullptr || ent->num_eed == 0)
      continue;
    if (ent->eed[0].handle.value != gosRef)
      continue;
    if (!EedCode0Equals(ent->eed[0].data, "annotative"))
      continue;
    free(ent->eed[0].data);
    ent->eed[0].data = nullptr;
    if (ent->num_eed == 1) {
      free(ent->eed);
      ent->eed = nullptr;
      ent->num_eed = 0;
      continue;
    }
    for (BITCODE_BL i = 1; i < ent->num_eed; ++i)
      ent->eed[i - 1] = ent->eed[i];
    ent->num_eed -= 1;
  }
}

void StripEntityEed(Dwg_Object* obj) {
  if (obj == nullptr || obj->supertype != DWG_SUPERTYPE_ENTITY || obj->tio.entity == nullptr ||
      obj->tio.entity->eed == nullptr)
    return;
  dwg_free_eed(obj);
}

bool DwgHasAcadAnnotativeDataEed(const Dwg_Data& dwg) {
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    const Dwg_Object& obj = dwg.object[oi];
    if (obj.supertype != DWG_SUPERTYPE_ENTITY || obj.tio.entity == nullptr)
      continue;
    const Dwg_Object_Entity* ent = obj.tio.entity;
    if (ent->eed == nullptr)
      continue;
    for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
      if (EedCode0Equals(ent->eed[i].data, "AnnotativeData"))
        return true;
    }
  }
  return false;
}


}  // namespace

namespace {

int CountDwg3DSolids(const char* pathUtf8) {
  Dwg_Data dwg{};
  if (dwg_read_file(pathUtf8, &dwg) != 0) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].type == DWG_TYPE__3DSOLID)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgFixedType(const char* pathUtf8, enum DWG_OBJECT_TYPE ty) {
  Dwg_Data dwg{};
  if (dwg_read_file(pathUtf8, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == ty)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgMultileaders(const char* pathUtf8) {
  return CountDwgFixedType(pathUtf8, DWG_TYPE_MULTILEADER);
}

}  // namespace

namespace {

std::shared_ptr<const CadMesh> MakeUnitSquareMesh() {
  auto m = std::make_shared<CadMesh>();
  m->sourceName = "test";
  m->vertsXyz = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f, 0.f};
  m->indices = {0, 1, 2, 0, 2, 3};
  CadMeshPart part;
  part.indexBegin = 0;
  part.indexCount = 6;
  m->parts.push_back(part);
  return m;
}

CadSurface MakeUnitSquareSurface() {
  CadSurface s;
  s.name = "T1";
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 10.0, 10.0, 0.0, 0.0, 10.0, 0.0};
  tin->indices = {0, 1, 2, 0, 2, 3};
  s.tin = std::move(tin);
  return s;
}

int CountDwgPolylinePface(const char* path) {
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  if (dwg_read_file(path, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].type == DWG_TYPE_POLYLINE_PFACE)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

int CountDwgEntities(Dwg_Object_Type ty, const char* path) {
  Dwg_Data dwg;
  std::memset(&dwg, 0, sizeof(dwg));
  if (dwg_read_file(path, &dwg) >= DWG_ERR_CRITICAL) {
    dwg_free(&dwg);
    return -1;
  }
  int n = 0;
  for (unsigned i = 0; i < dwg.num_objects; ++i) {
    if (dwg.object[i].fixedtype == ty)
      ++n;
  }
  dwg_free(&dwg);
  return n;
}

}  // namespace

static void ClearHatchPathAnnotativeFlags(Dwg_Data& dwg) {
  for (unsigned oi = 0; oi < dwg.num_objects; ++oi) {
    if (dwg.object[oi].fixedtype != DWG_TYPE_HATCH || dwg.object[oi].tio.entity == nullptr ||
        dwg.object[oi].tio.entity->tio.HATCH == nullptr)
      continue;
    Dwg_Entity_HATCH* h = dwg.object[oi].tio.entity->tio.HATCH;
    if (h->paths == nullptr)
      continue;
    for (BITCODE_BL pi = 0; pi < h->num_paths; ++pi)
      h->paths[pi].flag = static_cast<BITCODE_BL>(h->paths[pi].flag & ~0x200);
  }
}

namespace {
std::string SamplePath(const char* name) {
  return std::string(GOSURVEY_SAMPLES_DIR) + "/" + name;
}
}  // namespace

static void StripGosurveyDwgTrailer(const std::string& pathUtf8) {
  std::ifstream rf(std::filesystem::u8path(pathUtf8), std::ios::binary);
  REQUIRE(rf.good());
  std::vector<char> bytes((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
  rf.close();
  constexpr size_t kMagicLen = 16, kLenLen = 8;
  REQUIRE(bytes.size() > kMagicLen + kLenLen);
  uint64_t jsonLen = 0;
  for (int i = 0; i < 8; ++i)
    jsonLen |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[bytes.size() - kMagicLen - kLenLen + i]))
               << (8 * i);
  const size_t dwgOnlyLen = bytes.size() - kMagicLen - kLenLen - static_cast<size_t>(jsonLen);
  REQUIRE(dwgOnlyLen > 0);
  REQUIRE(dwgOnlyLen < bytes.size());
  std::filesystem::resize_file(std::filesystem::u8path(pathUtf8), dwgOnlyLen);
}

static CadFilledRegion SquareHatchRegion(float x0, float y0, float size) {
  CadFilledRegion fr;
  fr.loopStart = {0};
  fr.vertsXyz = {x0, y0, 0.0, x0 + size, y0, 0.0, x0 + size, y0 + size, 0.0, x0, y0 + size, 0.0};
  return fr;
}
