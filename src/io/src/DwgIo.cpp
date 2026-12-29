#include "DwgIo.hpp"
#include "DxfIo.hpp"
#include "FileLockInfo.hpp"
#include <GoSurvey/Core/StringUtil.hpp>

#include "CadCommands.hpp"
#include "GsIo.hpp"
#include "LibreDwgCad.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

// REQ-175 / ADR-044: after a valid LibreDWG file, JSON document + uint64 LE length + 16-byte magic.
constexpr char kMagic[16] = {'G', 'O', 'S', 'U', 'R', 'V', 'E', 'Y', '_', 'D', 'O', 'C', 'v', '1', '\n', '\0'};
constexpr size_t kMagicLen = 16;
constexpr size_t kLenLen = 8;
constexpr size_t kFooter = kMagicLen + kLenLen;

bool WriteU64LeFile(std::FILE* fp, std::uint64_t n) {
  if (fp == nullptr)
    return false;
  unsigned char b[8];
  for (int i = 0; i < 8; ++i)
    b[static_cast<size_t>(i)] = static_cast<unsigned char>((n >> (8 * i)) & 0xFFu);
  return std::fwrite(b, 1, 8, fp) == 8;
}

bool OpenBinaryAppendUtf8(const char* pathUtf8, std::FILE** fpOut) {
  if (fpOut == nullptr)
    return false;
  *fpOut = nullptr;
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0')
    return false;
#if defined(_MSC_VER)
  return _wfopen_s(fpOut, std::filesystem::u8path(pathUtf8).wstring().c_str(), L"ab") == 0 &&
         *fpOut != nullptr;
#else
  *fpOut = std::fopen(pathUtf8, "ab");
  return *fpOut != nullptr;
#endif
}

bool ReadU64Le(std::string_view bytes, std::uint64_t* nOut) {
  if (bytes.size() < 8 || nOut == nullptr)
    return false;
  std::uint64_t n = 0;
  for (int i = 0; i < 8; ++i)
    n |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[static_cast<size_t>(i)])) << (8 * i);
  *nOut = n;
  return true;
}

}  // namespace

bool AppendGoSurveyPayloadToDwgFile(const char* pathUtf8, const AppCommandState& st,
                                      std::vector<std::string>& log) {
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back("DWG save — no path for GoSurvey document append.");
    return false;
  }
  const std::string json = SerializeGoSurveyJson(st);
  // The file was just written by LibreDWG; a sync client / antivirus can still hold it open
  // briefly (issue #167). Retry the append open with a short bounded backoff before giving up.
  //
  // Use stdio (_wfopen on Windows) rather than std::ofstream: after the native Save-As dialog
  // returns, MSVC's iostream locale can be left in a bad state and crash on the first write
  // (access violation reading [null+0xC4] inside the standard library).
  for (int attempt = 0; attempt < 10; ++attempt) {
    if (attempt > 0)
      std::this_thread::sleep_for(std::chrono::milliseconds(50 * attempt));
    std::FILE* fp = nullptr;
    if (!OpenBinaryAppendUtf8(pathUtf8, &fp))
      continue;
    const bool payloadOk =
        std::fwrite(json.data(), 1, json.size(), fp) == json.size() &&
        WriteU64LeFile(fp, static_cast<std::uint64_t>(json.size())) &&
        std::fwrite(kMagic, 1, kMagicLen, fp) == kMagicLen && !std::ferror(fp);
    const int closeErr = std::fclose(fp);
    if (payloadOk && closeErr == 0) {
      log.push_back("DWG save — GoSurvey document preserved in file.");
      return true;
    }
  }
  log.push_back(std::string("DWG save — could not append GoSurvey document to ") + pathUtf8);
  return false;
}

bool CopyDwgWithGoSurveyPayload(const char* srcUtf8, const char* dstUtf8, const AppCommandState& st,
                                std::vector<std::string>& log) {
  std::ifstream in(std::filesystem::u8path(srcUtf8), std::ios::binary);
  if (!in) {
    log.push_back(std::string("Copy drawing - could not read ") + srcUtf8);
    return false;
  }
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  std::string oldJson;
  if (TryGoSurveyDwgPayloadFromBytes(bytes, oldJson))
    bytes.resize(bytes.size() - kFooter - oldJson.size());  // the body only: the old trailer is replaced
  const std::string json = SerializeGoSurveyJson(st, /*preserveNativeDwgObjects=*/true);
  bytes += json;
  std::uint64_t n = static_cast<std::uint64_t>(json.size());
  for (int i = 0; i < 8; ++i)
    bytes.push_back(static_cast<char>((n >> (8 * i)) & 0xFFu));
  bytes.append(kMagic, kMagicLen);

  // Stage beside the target and rename, so a failed write never leaves half a drawing in the project.
  const std::filesystem::path dst = std::filesystem::u8path(dstUtf8);
  if (const std::string lockError = gosurvey::io::CheckFileWritableForSave(dst); !lockError.empty()) {
    log.push_back("Copy drawing — " + lockError);
    return false;
  }
  const std::filesystem::path staged = std::filesystem::path(dst.u8string() + ".gosurvey-copy.tmp");
  std::error_code ec;
  std::filesystem::create_directories(dst.parent_path(), ec);
  {
    std::ofstream out(staged, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
      out.close();
      std::filesystem::remove(staged, ec);
      log.push_back(std::string("Copy drawing - could not write ") + dstUtf8);
      return false;
    }
  }
  std::filesystem::rename(staged, dst, ec);
  if (ec) {
    const unsigned long osErr = static_cast<unsigned long>(ec.value());
    std::error_code rmEc;
    std::filesystem::remove(staged, rmEc);
    log.push_back("Copy drawing — " + gosurvey::io::FormatFileWriteFailureMessage(dst, osErr));
    return false;
  }
  return true;
}

bool DwgFileHasGoSurveyPayload(const char* pathUtf8) {
  if (pathUtf8 == nullptr) return false;
  std::ifstream in(std::filesystem::u8path(pathUtf8), std::ios::binary | std::ios::ate);
  if (!in || in.tellg() < static_cast<std::streamoff>(kFooter)) return false;
  char magic[kMagicLen];
  in.seekg(-static_cast<std::streamoff>(kMagicLen), std::ios::end);
  return in.read(magic, kMagicLen) && std::memcmp(magic, kMagic, kMagicLen) == 0;
}

bool TryGoSurveyDwgPayloadFromBytes(std::string_view fileBytes, std::string& jsonOut) {
  jsonOut.clear();
  if (fileBytes.size() < kFooter)
    return false;
  const std::string_view magic = fileBytes.substr(fileBytes.size() - kMagicLen, kMagicLen);
  if (std::memcmp(magic.data(), kMagic, kMagicLen) != 0)
    return false;
  std::uint64_t n = 0;
  if (!ReadU64Le(fileBytes.substr(fileBytes.size() - kFooter, kLenLen), &n))
    return false;
  if (n > fileBytes.size() - kFooter)
    return false;
  jsonOut.assign(fileBytes.substr(fileBytes.size() - kFooter - static_cast<size_t>(n), static_cast<size_t>(n)));
  return true;
}

bool ImportDwgFile(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                   bool* hasPdfPlacements) {
  if (hasPdfPlacements) *hasPdfPlacements = false;
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back("DWG import — no path.");
    return false;
  }
  std::ifstream in(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!in) {
    log.push_back(std::string("DWG import — could not open ") + pathUtf8);
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::string json;
  if (TryGoSurveyDwgPayloadFromBytes(bytes, json)) {
    log.push_back(std::string("DWG open — GoSurvey document in ") + pathUtf8);
    if (!LoadGoSurveyFromJsonUtf8(st, json, log, hasPdfPlacements))
      return false;
    return true;
  }
  if (!ImportLibreCadFile(st, pathUtf8, log, /*asDxf=*/false))
    return false;
  return true;
}

bool ExportDwgFile(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  // Build the complete file (LibreDWG bytes + GoSurvey trailer) beside the target, then replace the
  // target in one step. The final path may be a OneDrive placeholder that briefly locks after a
  // write (issue #167); staging avoids an export-then-reopen race on it.
  std::error_code ec;
  const std::filesystem::path dst = std::filesystem::u8path(pathUtf8);
  if (const std::string lockError = gosurvey::io::CheckFileWritableForSave(dst); !lockError.empty()) {
    log.push_back("DWG save — " + lockError);
    return false;
  }
  const std::filesystem::path staged = std::filesystem::path(dst.u8string() + ".gosurvey-save.tmp");
  std::filesystem::remove(staged, ec);
  const std::string stagedUtf8 = staged.u8string();

  if (!ExportLibreCadFile(st, stagedUtf8.c_str(), log, /*asDxf=*/false)) {
    std::filesystem::remove(staged, ec);
    return false;
  }
  if (!AppendGoSurveyPayloadToDwgFile(stagedUtf8.c_str(), st, log)) {
    std::filesystem::remove(staged, ec);
    log.push_back("DWG save — file was NOT written; the GoSurvey document could not be embedded.");
    return false;
  }

  std::filesystem::rename(staged, dst, ec);
  if (ec) {
    ec.clear();
    std::filesystem::copy_file(staged, dst, std::filesystem::copy_options::overwrite_existing, ec);
    std::error_code rmEc;
    std::filesystem::remove(staged, rmEc);
  }
  if (ec) {
    const unsigned long osErr = static_cast<unsigned long>(ec.value());
    std::error_code rmEc;
    std::filesystem::remove(staged, rmEc);
    log.push_back("DWG save — " + gosurvey::io::FormatFileWriteFailureMessage(dst, osErr));
    return false;
  }
  return true;
}

bool OpenDrawingDocument(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                         bool* hasPdfPlacements) {
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back("Open drawing — no path.");
    return false;
  }
  if (StringUtil::toLowerAsciiCopy(std::filesystem::u8path(pathUtf8).extension().u8string()) == ".dxf") {
    if (hasPdfPlacements) *hasPdfPlacements = false;
    return ImportDxfFile(st, pathUtf8, log);
  }
  return ImportDwgFile(st, pathUtf8, log, hasPdfPlacements);
}

const char* DrawingSaveRefusal(const AppCommandState& st) {
  if (st.blockTest)
    return "Test Block is active. Its temporary model replaced the drawing model. "
           "Run BCLOSE to end the test, then BCLOSE again to return to the drawing before saving.";
  if (st.blockEditActive)
    return kBeditDrawingSaveRefusal;
  return nullptr;
}

std::shared_ptr<const AppCommandState> CaptureDwgSaveInput(const AppCommandState& state, DwgSaveVersion version) {
  auto copy = std::make_shared<AppCommandState>();
  copy->drawing = state.drawing;
  copy->dwgExportVersion = version;
  // A project drawing leaves its shared points out of the DWG; the writer reads that from the active tab.
  copy->drawingTabs = state.drawingTabs;
  copy->activeDrawingIdx = state.activeDrawingIdx;
  copy->activeSpaceIndex = state.activeSpaceIndex;
  copy->nextEntityId = state.nextEntityId;
  copy->currentViewportZoomScaleIndex = state.currentViewportZoomScaleIndex;
  copy->currentAnnotationScaleIndex = state.currentAnnotationScaleIndex;
  copy->viewportPanX = state.viewportPanX;
  copy->viewportPanY = state.viewportPanY;
  copy->viewportPanZ = state.viewportPanZ;
  copy->viewportZoom = state.viewportZoom;
  copy->viewportAzimuthDeg = state.viewportAzimuthDeg;
  copy->viewportElevationDeg = state.viewportElevationDeg;
  copy->viewportRollDeg = state.viewportRollDeg;
  copy->viewportProjection = state.viewportProjection;
  copy->viewportFovDeg = state.viewportFovDeg;
  copy->viewportDimArrowScale = state.viewportDimArrowScale;
  copy->viewportSectionClip = state.viewportSectionClip;
  copy->viewportSectionClipOffset = state.viewportSectionClipOffset;
  copy->viewportSectionClipFlip = state.viewportSectionClipFlip;
  copy->viewportSectionClipFrameValid = state.viewportSectionClipFrameValid;
  copy->viewportSectionClipFrame = state.viewportSectionClipFrame;
  copy->viewportSectionClipExtent = state.viewportSectionClipExtent;
  copy->floatingUcsSwapActive = state.floatingUcsSwapActive;
  copy->floatingViewportIndex = state.floatingViewportIndex;
  copy->floatingViewportLayout = state.floatingViewportLayout;
  copy->drawingActiveUcsStash = state.drawingActiveUcsStash;
  copy->activeUcs = state.activeUcs;
  copy->pointCloudDisplay.slice = state.pointCloudDisplay.slice;  // CadUcsToSave asks
  copy->pointCloudUcsBeforeSlice = state.pointCloudUcsBeforeSlice;
  copy->activeViewName = state.activeViewName;
  copy->ucsFollow = state.ucsFollow;
  copy->dwgImportedLightList = state.dwgImportedLightList;
  copy->dwgImportedLightListDictKey = state.dwgImportedLightListDictKey;
  copy->dwgImportedLightListPresent = state.dwgImportedLightListPresent;
  copy->dwgImportedLights = state.dwgImportedLights;
  copy->dwgImportedSun = state.dwgImportedSun;
  copy->dwgImportedSunPresent = state.dwgImportedSunPresent;
  copy->blockFavorites = state.blockFavorites;
  copy->blockRecent = state.blockRecent;
  return copy;
}

bool SaveDrawingDocument(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                         bool confirmedDwgLoss) {
  if (const char* refusal = DrawingSaveRefusal(st)) {
    log.push_back(refusal);
    return false;
  }
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    log.push_back("Save drawing — no path.");
    return false;
  }
  const auto dst = std::filesystem::u8path(pathUtf8);
  if (StringUtil::toLowerAsciiCopy(dst.extension().u8string()) == ".dxf") {
    if (const std::string lockError = gosurvey::io::CheckFileWritableForSave(dst); !lockError.empty()) {
      log.push_back("DXF save — " + lockError);
      return false;
    }
    // Write beside the destination so a failed export cannot truncate the current drawing.
    const auto staging = std::filesystem::u8path(dst.u8string() + ".gosurvey-save");
    std::error_code ec;
    if (!std::filesystem::create_directory(staging, ec)) {
      log.push_back("DXF save — could not create a staging directory beside the destination.");
      return false;
    }
    const auto stagedFile = staging / "drawing.dxf";
    bool saved = ExportDxfFile(st, stagedFile.u8string().c_str(), log);
    if (saved) {
      unsigned long replaceErr = 0;
#ifdef _WIN32
      saved = MoveFileExW(stagedFile.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
      if (!saved) replaceErr = GetLastError();
#else
      std::filesystem::rename(stagedFile, dst, ec);
      saved = !ec;
      if (!saved) replaceErr = static_cast<unsigned long>(ec.value());
#endif
      if (!saved) log.push_back("DXF save — " + gosurvey::io::FormatFileWriteFailureMessage(dst, replaceErr));
    }
    std::filesystem::remove(stagedFile, ec);
    std::filesystem::remove(staging, ec);
    return saved;
  }
  if (!confirmedDwgLoss && !ComputeDwgSourceExportLosses(st, st.dwgExportVersion).empty()) {
    std::error_code ec;
    if (std::filesystem::exists(dst, ec) || ec) {
      log.push_back("DWG save — choose a new path or confirm overwriting with object loss.");
      return false;
    }
  }
  return ExportDwgFile(st, pathUtf8, log);
}
