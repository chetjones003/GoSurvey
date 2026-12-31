// REQ-170 increment 1: LibreDWG is compiled into the test binary and can write/read R2004.

#include "DwgIo.hpp"
#include "LibreDwg.hpp"

#if defined(__cplusplus) && !defined(restrict)
#define restrict
#endif
extern "C" {
#include <dwg.h>
#include <dwg_api.h>
#include "../third_party/libredwg/src/bits.h"
#include "../third_party/libredwg/src/decode.h"
void dwg_set_next_objhandle(Dwg_Object* obj);
}

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" unsigned int loglevel;
extern "C" uint32_t dwg_section_page_checksum(uint32_t seed, Bit_Chain* dat, int32_t size, bool skip_checksum);
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

struct ScratchDir {
  std::filesystem::path path;
  explicit ScratchDir(const char* tag) {
    static int counter = 0;
    path = std::filesystem::temp_directory_path() /
           ("gosurvey-libredwg-" + std::string(tag) + "-" + std::to_string(++counter));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }
  ~ScratchDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
  ScratchDir(const ScratchDir&) = delete;
  ScratchDir& operator=(const ScratchDir&) = delete;
};

}  // namespace

TEST_CASE("LibreDwgPackageVersion is the pinned 0.14 release", "[dwg][libredwg]") {
  const std::string v = LibreDwgPackageVersion();
  REQUIRE_FALSE(v.empty());
  REQUIRE(v.find("0.14") != std::string::npos);
}

TEST_CASE("LibreDwgWriteMinimalR2000 refuses an empty path", "[dwg][libredwg]") {
  REQUIRE_FALSE(LibreDwgWriteMinimalR2000(nullptr));
  REQUIRE_FALSE(LibreDwgWriteMinimalR2000(""));
}

TEST_CASE("LibreDwgReadVersionName refuses a missing file", "[dwg][libredwg]") {
  REQUIRE(LibreDwgReadVersionName("Z:/gosurvey-no-such-file.dwg").empty());
}

TEST_CASE("LibreDWG preserves the handle stream of a newly authored opaque entity",
          "[dwg][libredwg][bits]") {
  ScratchDir dir("new-opaque-entity");
  const std::string path = (dir.path / "opaque.dwg").string();
  const bool loaded = GENERATE(false, true);
  const auto freeDocument = [](Dwg_Data* dwg) { dwg_free(dwg); std::free(dwg); };
  std::unique_ptr<Dwg_Data, decltype(freeDocument)> dwg(dwg_new_Document(R_2018, 0, 0), freeDocument);
  REQUIRE(dwg);
  if (loaded) {
    const std::string basePath = (dir.path / "base.dwg").string();
    REQUIRE(dwg_write_file(basePath.c_str(), dwg.get()) == 0);
    dwg.reset(static_cast<Dwg_Data*>(std::calloc(1, sizeof(Dwg_Data))));
    REQUIRE(dwg);
    REQUIRE(dwg_read_file(basePath.c_str(), dwg.get()) < DWG_ERR_CRITICAL);
  }
  const int classNumber = dwg_add_class(dwg.get(), "GS_TEST_OPAQUE", "", "", true);
  REQUIRE(classNumber >= 500);
  const auto objectIndex = dwg->num_objects;
  REQUIRE(dwg_add_object(dwg.get()) <= 0);
  auto& object = dwg->object[objectIndex];
  REQUIRE(dwg_setup_UNKNOWN_ENT(&object) == 0);
  object.type = static_cast<BITCODE_BS>(classNumber);
  dwg_set_next_objhandle(&object);
  auto* entity = object.tio.entity;
  dwg_add_entity_defaults(dwg.get(), entity);
  entity->is_xdic_missing = 1;
  auto* model = dwg_model_space_object(dwg.get());
  REQUIRE(model);
  REQUIRE(dwg_insert_entity(model->tio.object->tio.BLOCK_HEADER, &object) == 0);
  REQUIRE(entity->layer);
  const BITCODE_HV layer = entity->layer->absolute_ref;
  REQUIRE(layer > 0);
  REQUIRE(layer <= 255);
  // Seven payload bits ending in the no-string flag, followed by a one-byte layer handle.
  const std::array<unsigned char, 3> record{
      0x00, static_cast<unsigned char>(0xa2 | (layer >> 7)),
      static_cast<unsigned char>((layer & 0x7fu) << 1),
  };
  object.unknown_bits = static_cast<BITCODE_TF>(std::malloc(record.size()));
  REQUIRE(object.unknown_bits);
  std::memcpy(object.unknown_bits, record.data(), record.size());
  object.num_unknown_bits = 23;
  object.handlestream_size = 16;
  REQUIRE(object.size == 0);
  const auto handle = object.handle.value;
  REQUIRE(dwg_write_file(path.c_str(), dwg.get()) == 0);
  CHECK(object.handlestream_size >= 16);

  std::unique_ptr<Dwg_Data, decltype(freeDocument)> reread(
      static_cast<Dwg_Data*>(std::calloc(1, sizeof(Dwg_Data))), freeDocument);
  REQUIRE(reread);
  REQUIRE(dwg_read_file(path.c_str(), reread.get()) < DWG_ERR_CRITICAL);
  const auto* decoded = dwg_resolve_handle(reread.get(), handle);
  REQUIRE(decoded);
  CHECK(decoded->handlestream_size >= 16);
  CHECK(decoded->handlestream_size < 24);
  REQUIRE(decoded->tio.entity->layer);
  CHECK(decoded->tio.entity->layer->absolute_ref == layer);
}

TEST_CASE("LibreDWG UMC encoding uses canonical unsigned continuation bytes",
          "[dwg][libredwg][bits]") {
  const struct Row {
    BITCODE_UMC value;
    std::array<unsigned char, 10> bytes;
    std::size_t length;
  } rows[] = {
      {0x3f, {0x3f}, 1},
      {0x40, {0x40}, 1},
      {0x41, {0x41}, 1},
      {0x7f, {0x7f}, 1},
      {0x80, {0x80, 0x01}, 2},
      {0x4000, {0x80, 0x80, 0x01}, 3},
      {0xffffffffffffffffULL, {0xff, 0xff, 0xff, 0xff, 0xff,
                    0xff, 0xff, 0xff, 0xff, 0x01}, 10},
  };
  for (const Row& row : rows) {
    std::array<unsigned char, 10> storage{};
    Bit_Chain chain{};
    chain.chain = storage.data();
    chain.size = storage.size();
    bit_write_UMC(&chain, row.value);
    REQUIRE(chain.byte == row.length);
    REQUIRE(std::equal(row.bytes.begin(), row.bytes.begin() + row.length,
                       storage.begin()));
    chain.byte = 0;
    REQUIRE(bit_read_UMC(&chain) == row.value);
    REQUIRE(chain.byte == row.length);
  }
}

TEST_CASE("LibreDWG BOT encoding preserves type IDs across compact and 16-bit ranges",
          "[dwg][libredwg][bits]") {
  const std::array<BITCODE_BS, 9> types = {0, 255, 496, 751, 752, 999, 32767, 32768, 65535};
  for (const BITCODE_BS type : types) {
    std::array<unsigned char, 8> storage{};
    Bit_Chain chain{};
    chain.chain = storage.data();
    chain.size = storage.size();
    bit_write_BOT(&chain, type);
    chain.byte = 0;
    chain.bit = 0;
    REQUIRE(bit_read_BOT(&chain) == type);
  }
}

TEST_CASE("LibreDWG opaque bit buffers preserve partial final bytes at every alignment",
          "[dwg][libredwg][bits][civil3d]") {
  std::array<unsigned char, 4> original{0x53, 0x01, 0xeb, 0xda};
  for (unsigned start = 0; start < 8; ++start) {
    for (unsigned count = 1; count <= 32; ++count) {
      INFO("alignment " << start << ", bits " << count);
      std::array<unsigned char, 16> storage{};
      Bit_Chain writer{};
      writer.chain = storage.data(); writer.size = storage.size(); writer.bit = start;
      bit_write_bits(&writer, original.data(), count);
      Bit_Chain reader{};
      reader.chain = storage.data(); reader.size = storage.size(); reader.bit = start;
      auto* decoded = bit_read_bits(&reader, count);
      REQUIRE(decoded != nullptr);
      for (unsigned bit = 0; bit < count; ++bit)
        CHECK(((decoded[bit / 8] >> (7 - bit % 8)) & 1u) ==
              ((original[bit / 8] >> (7 - bit % 8)) & 1u));
      std::free(decoded);
    }
  }
}

TEST_CASE("LibreDWG attribute helpers preserve INSERT ownership through object-array growth",
          "[dwg][libredwg][attributes]") {
  auto* drawing = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(drawing != nullptr);
  auto* model = dwg_model_space_object(drawing)->tio.object->tio.BLOCK_HEADER;
  auto* definition = dwg_add_BLOCK_HEADER(drawing, "POINT_ATTRIBUTES");
  REQUIRE(definition != nullptr);
  dwg_add_BLOCK(definition, "POINT_ATTRIBUTES");
  dwg_point_3d origin{0, 0, 0};
  for (const auto* tag : {"NUMBER", "DESCRIPTION", "ELEVATION"})
    REQUIRE(dwg_add_ATTDEF(definition, 1, 0, tag, &origin, tag, "") != nullptr);
  dwg_add_ENDBLK(definition);
  for (unsigned i = 0; i < 40; ++i) {
    origin.x = i * 10;
    auto* insert = dwg_add_INSERT(model, &origin, "POINT_ATTRIBUTES", 1, 1, 1, 0);
    REQUIRE(insert != nullptr);
    const auto index = insert->parent->objid;
    const auto block = insert->block_header->absolute_ref;
    for (const auto* tag : {"NUMBER", "DESCRIPTION", "ELEVATION"}) {
      insert = drawing->object[index].tio.entity->tio.INSERT;
      auto* attribute = dwg_add_ATTRIB(insert, 1, 1, &origin, tag, "VALUE");
      REQUIRE(attribute != nullptr);
      CHECK(attribute->parent->entmode == 0);
      REQUIRE(attribute->parent->ownerhandle != nullptr);
      CHECK(attribute->parent->ownerhandle->absolute_ref == drawing->object[index].handle.value);
      CHECK(attribute->width_factor == 1);
      CHECK(attribute->flags == 1);
      CHECK(attribute->mtext_type == 1);
      CHECK(drawing->object[index].tio.entity->tio.INSERT->block_header->absolute_ref == block);
    }
    insert = drawing->object[index].tio.entity->tio.INSERT;
    CHECK(insert->num_owned == 3);
    for (BITCODE_BL j = 0; j < insert->num_owned; ++j)
      CHECK(insert->attribs[j]->handleref.code == 3);
    REQUIRE(insert->seqend != nullptr);
    const auto* end = dwg_resolve_handle_silent(drawing, insert->seqend->absolute_ref);
    REQUIRE(end != nullptr);
    CHECK(end->fixedtype == DWG_TYPE_SEQEND);
    REQUIRE(end->tio.entity->ownerhandle != nullptr);
    CHECK(end->tio.entity->ownerhandle->absolute_ref == drawing->object[index].handle.value);
  }
  dwg_free(drawing);
  std::free(drawing);
}

TEST_CASE("LibreDWG TU encoders preserve section and object string conventions",
          "[dwg][libredwg][bits]") {
  std::array<BITCODE_RS, 3> text = {'1', ':', '1'};
  std::array<unsigned char, 16> storage{};
  Bit_Chain chain{};
  chain.chain = storage.data();
  chain.size = storage.size();
  bit_write_TU(&chain, text.data());
  REQUIRE(bit_position(&chain) == 74);
  chain.byte = 0;
  chain.bit = 0;
  REQUIRE(bit_read_BS(&chain) == 4);

  storage.fill(0);
  chain.byte = 0;
  chain.bit = 0;
  bit_write_TU_no_null(&chain, text.data());
  REQUIRE(bit_position(&chain) == 58);

  chain.byte = 0;
  chain.bit = 0;
  BITCODE_TU decoded = bit_read_TU(&chain);
  REQUIRE(decoded);
  REQUIRE(decoded[0] == '1');
  REQUIRE(decoded[1] == ':');
  REQUIRE(decoded[2] == '1');
  REQUIRE(decoded[3] == 0);
  free(decoded);
}

TEST_CASE("LibreDwg writes R2000 that the in-process reader and DwgProbe both see",
          "[dwg][libredwg]") {
  ScratchDir dir("r2000");
  const auto dwgPath = dir.path / "line.dwg";
  const std::string pathUtf8 = dwgPath.string();

  REQUIRE(LibreDwgWriteMinimalR2000(pathUtf8.c_str()));
  REQUIRE(std::filesystem::file_size(dwgPath) > 6);

  std::ifstream in(dwgPath, std::ios::binary);
  char magic[7] = {};
  in.read(magic, 6);
  REQUIRE(in.gcount() == 6);
  const std::string tag(magic, 6);
  REQUIRE(tag == "AC1015");
  REQUIRE(DwgVersionName(pathUtf8.c_str()) == "AutoCAD 2000");

  REQUIRE(LibreDwgReadVersionName(pathUtf8.c_str()) == "r2000");
}

// Issue #600: LibreDWG 0.14+ must encode a from-scratch R2004 document (one LINE) and read it back.
TEST_CASE("LibreDwg writes R2004 that the in-process reader sees (issue #600)",
          "[dwg][libredwg][issue600]") {
  ScratchDir dir("r2004");
  const auto dwgPath = dir.path / "line-r2004.dwg";
  const std::string pathUtf8 = dwgPath.string();

  REQUIRE(LibreDwgWriteMinimalR2004(pathUtf8.c_str()));
  REQUIRE(std::filesystem::file_size(dwgPath) > 6);
  std::ifstream in(dwgPath, std::ios::binary);
  char magic[7] = {};
  in.read(magic, 6);
  REQUIRE(in.gcount() == 6);
  REQUIRE(std::string(magic, 6) == "AC1018");
  REQUIRE(LibreDwgReadVersionName(pathUtf8.c_str()) == "r2004");
}

TEST_CASE("LibreDwg writes R2010/R2013/R2018 minimal LINE files (R2018 export path)",
          "[dwg][libredwg][issue600]") {
  const struct Row {
    int libVer;
    const char* acTag;
    const char* readName;
  } rows[] = {
      {R_2010, "AC1024", "r2010"},
      {R_2013, "AC1027", "r2013"},
      {R_2018, "AC1032", "r2018"},
  };
  for (const Row& row : rows) {
    ScratchDir dir(row.acTag);
    const std::string pathUtf8 = (dir.path / "line.dwg").string();
    REQUIRE(LibreDwgWriteMinimalAtVersion(row.libVer, pathUtf8.c_str()));
    std::ifstream in(pathUtf8, std::ios::binary);
    char magic[7] = {};
    in.read(magic, 6);
    REQUIRE(std::string(magic, 6) == row.acTag);
    REQUIRE(LibreDwgReadVersionName(pathUtf8.c_str()) == row.readName);
  }
}

// Issues #993, #1996: LibreDWG's reader skips the CLASSES trailer, so an ordinary round trip cannot catch
// the file AutoCAD rejects with status 53. AutoCAD's own files end the section with eight zero bytes.
TEST_CASE("DWG class sections end with eight zero bytes, as AutoCAD writes them",
          "[dwg][libredwg][issue993][issue1996]") {
  for (const auto version : {R_2004, R_2010, R_2013, R_2018}) {
    CAPTURE(version);
    const std::string scratchTag = "class-trailer-" + std::to_string(version);
    ScratchDir dir(scratchTag.c_str());
    const auto path = dir.path / "line.dwg";
    REQUIRE(LibreDwgWriteMinimalAtVersion(version, path.string().c_str()));
    const auto freeDrawing = [](Dwg_Data* drawing) {
      dwg_free(drawing);
      delete drawing;
    };
    std::unique_ptr<Dwg_Data, decltype(freeDrawing)> drawing(
        new Dwg_Data{}, freeDrawing);
    REQUIRE(dwg_read_file(path.string().c_str(), drawing.get()) < DWG_ERR_CRITICAL);
    const Dwg_Section_Info* classes = nullptr;
    for (unsigned i = 0; i < drawing->header.section_infohdr.num_desc; ++i) {
      const auto& info = drawing->header.section_info[i];
      if (info.fixedtype == SECTION_CLASSES) classes = &info;
    }
    REQUIRE(classes != nullptr);
    REQUIRE(classes->num_sections == 1);
    REQUIRE(classes->sections != nullptr);
    REQUIRE(classes->sections[0] != nullptr);
    REQUIRE(classes->compressed == 2);
    REQUIRE(classes->size > 24);
    REQUIRE(classes->size <= classes->max_decomp_size);
    std::ifstream in(path, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), {});
    const auto address = classes->sections[0]->address;
    REQUIRE(address + 32 <= bytes.size());
    uint32_t header[8];
    std::memcpy(header, bytes.data() + address, sizeof(header));
    for (auto& word : header) word ^= 0x4164536b ^ static_cast<uint32_t>(address);
    REQUIRE(address + 32 + header[2] <= bytes.size());
    std::vector<unsigned char> decoded(classes->max_decomp_size);
    Bit_Chain src{}, dst{};
    src.chain = bytes.data();
    src.byte = address + 32;
    src.size = src.byte + header[2];
    dst.chain = decoded.data();
    dst.size = decoded.size();
    REQUIRE(decompress_R2004_section(&src, &dst) == 0);
    decoded.resize(static_cast<size_t>(classes->size));
    // Locate the fixed end sentinel independently of the size/CRC fields.
    const std::array<unsigned char, 16> endSentinel = {
        0x72, 0x5e, 0x3b, 0x47, 0x3b, 0x56, 0x07, 0x3a,
        0x3f, 0x23, 0x0b, 0xa0, 0x18, 0x30, 0x49, 0x75};
    const auto end = std::search(decoded.begin(), decoded.end(),
                                 endSentinel.begin(), endSentinel.end());
    REQUIRE(end != decoded.end());
    constexpr size_t trailerSize = 8;
    REQUIRE(static_cast<size_t>(decoded.end() - end) == endSentinel.size() + trailerSize);
    CHECK(std::all_of(end + endSentinel.size(), decoded.end(), [](unsigned char b) { return b == 0; }));
  }
}

TEST_CASE("R2018 objects with string streams exceeding 32767 bits widen the footer to 32 bits",
          "[dwg][libredwg][civil3d]") {
  ScratchDir dir("r2018-long-stringstream");
  const auto path = (dir.path / "long-dict.dwg").string();
  Dwg_Data* dwg = dwg_new_Document(R_2018, 0, 0);
  REQUIRE(dwg != nullptr);
  Dwg_Object_DICTIONARY* dict = dwg_add_DICTIONARY(dwg, "LONG_STRINGSTREAM_DICT", nullptr, 0);
  REQUIRE(dict != nullptr);
  // 160 entries * ~36 chars * 16 bits/char > 92,000 bits (> 0x7fff and > 0xffff).
  constexpr int kEntries = 160;
  for (int i = 0; i < kEntries; ++i) {
    char key[64];
    std::snprintf(key, sizeof(key), "ENTRY_%04d_CIVIL_DISP_REP_KEY_PADDING", i);
    REQUIRE(dwg_add_DICTIONARY_item(dict, key, 0) != nullptr);
  }
  REQUIRE(dwg_write_file(path.c_str(), dwg) < DWG_ERR_CRITICAL);
  dwg_free(dwg);
  std::free(dwg);

  Dwg_Data reread{};
  const int err = dwg_read_file(path.c_str(), &reread);
  REQUIRE(err < DWG_ERR_CRITICAL);
  CHECK(err == 0);
  BITCODE_H ref = dwg_find_dictionary(&reread, "LONG_STRINGSTREAM_DICT");
  REQUIRE(ref != nullptr);
  const Dwg_Object* dictObj = dwg_resolve_handle_silent(&reread, ref->absolute_ref);
  REQUIRE(dictObj != nullptr);
  REQUIRE(dictObj->fixedtype == DWG_TYPE_DICTIONARY);
  CHECK(dictObj->stringstream_size > 0x10000u);
  CHECK(dictObj->tio.object->tio.DICTIONARY->numitems == kEntries);
  dwg_free(&reread);
}
