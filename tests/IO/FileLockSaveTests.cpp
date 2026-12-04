#include "DwgIo.hpp"
#include "FileLockInfo.hpp"
#include "CadCommands.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

struct TempDir {
  std::filesystem::path path;
  explicit TempDir(const char* prefix) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() / (std::string(prefix) + "-" + std::to_string(stamp));
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

void WriteFileBytes(const std::filesystem::path& p, const std::string& content) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  REQUIRE(out.good());
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  REQUIRE(out.good());
}

}  // namespace

TEST_CASE("AutoCAD .dwl2 and .dwl sidecar lock parsers extract user and machine",
          "[io][file-lock][dwg]") {
  const auto dwl2 = gosurvey::io::ParseAutoCadDwl2(
      "<?xml version=\"1.0\" encoding=\"UTF-8\">\n"
      "<whprops>\n"
      "<username>  chetj  </username>\n"
      "<machinename>SURVEY-WS01</machinename>\n"
      "<fullname></fullname>\n"
      "<datetime>Wednesday, December 2, 2026  2:00:00 PM</datetime>\n"
      "</whprops>\n");
  REQUIRE(dwl2.has_value());
  CHECK(dwl2->userName == "chetj");
  CHECK(dwl2->machineName == "SURVEY-WS01");

  CHECK_FALSE(gosurvey::io::ParseAutoCadDwl2("<whprops></whprops>").has_value());

  const auto dwl = gosurvey::io::ParseAutoCadDwl("chetj\r\nSURVEY-WS01\r\nWednesday\r\n");
  REQUIRE(dwl.has_value());
  CHECK(dwl->userName == "chetj");
  CHECK(dwl->machineName == "SURVEY-WS01");

  CHECK_FALSE(gosurvey::io::ParseAutoCadDwl("   \r\n  ").has_value());
}

TEST_CASE("ReadAutoCadSidecarLock prefers .dwl2 and falls back to .dwl",
          "[io][file-lock][dwg]") {
  TempDir dir("gosurvey-dwl-test");
  const auto dwg = dir.path / "site.dwg";
  const auto dwl = dir.path / "site.dwl";
  const auto dwl2 = dir.path / "site.dwl2";
  WriteFileBytes(dwg, "dummy");

  CHECK_FALSE(gosurvey::io::ReadAutoCadSidecarLock(dwg).has_value());

  WriteFileBytes(dwl, "alice\nBOX-A\n");
  const auto fromDwl = gosurvey::io::ReadAutoCadSidecarLock(dwg);
  REQUIRE(fromDwl.has_value());
  CHECK(fromDwl->userName == "alice");
  CHECK(fromDwl->machineName == "BOX-A");

  WriteFileBytes(dwl2, "<whprops><username>bob</username><machinename>BOX-B</machinename></whprops>");
  const auto fromDwl2 = gosurvey::io::ReadAutoCadSidecarLock(dwg);
  REQUIRE(fromDwl2.has_value());
  CHECK(fromDwl2->userName == "bob");
  CHECK(fromDwl2->machineName == "BOX-B");
}

#ifdef _WIN32
TEST_CASE("Saving to a locked DWG or DXF reports why and names the locking program",
          "[io][file-lock][dwg][dxf]") {
  TempDir dir("gosurvey-lock-save");
  AppCommandState st;
  st.drawing.userLinesFlat = {0.f, 0.f, 0.f, 10.f, 0.f, 0.f};

  for (const char* ext : {".dwg", ".dxf"}) {
    const auto target = dir.path / (std::string("locked") + ext);
    std::vector<std::string> log;
    REQUIRE(SaveDrawingDocument(st, target.u8string().c_str(), log));
    REQUIRE(std::filesystem::exists(target));

    // Hold the file open with FILE_SHARE_READ only (denying write/delete), matching AutoCAD's DWG lock.
    HANDLE lockHandle = CreateFileW(target.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(lockHandle != INVALID_HANDLE_VALUE);

    const auto holders = gosurvey::io::FindFileLockHolders(target);
    REQUIRE_FALSE(holders.empty());
    const DWORD selfPid = GetCurrentProcessId();
    bool sawSelf = false;
    for (const auto& holder : holders) {
      if (holder.pid == selfPid) {
        sawSelf = true;
        CHECK_FALSE(holder.exeName.empty());
      }
    }
    CHECK(sawSelf);

    log.clear();
    CHECK_FALSE(SaveDrawingDocument(st, target.u8string().c_str(), log));
    REQUIRE_FALSE(log.empty());
    const std::string& msg = log.back();
    INFO("Lock message: " << msg);
    CHECK(msg.find("currently open in") != std::string::npos);
    CHECK(msg.find(std::to_string(selfPid)) != std::string::npos);
    CHECK(msg.find("Save As") != std::string::npos);

    // Ensure pre-save lock detection did not leave staging clutter behind.
    CHECK_FALSE(std::filesystem::exists(target.u8string() + ".gosurvey-save.tmp"));
    CHECK_FALSE(std::filesystem::exists(target.u8string() + ".gosurvey-save"));

    CloseHandle(lockHandle);

    // Once released, saving succeeds.
    log.clear();
    CHECK(SaveDrawingDocument(st, target.u8string().c_str(), log));
  }
}

TEST_CASE("Saving to a read-only DWG reports the read-only attribute clearly",
          "[io][file-lock][dwg]") {
  TempDir dir("gosurvey-ro-save");
  const auto target = dir.path / "readonly.dwg";
  AppCommandState st;
  std::vector<std::string> log;
  REQUIRE(SaveDrawingDocument(st, target.u8string().c_str(), log));

  REQUIRE(SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_READONLY) != 0);
  log.clear();
  CHECK_FALSE(SaveDrawingDocument(st, target.u8string().c_str(), log));
  REQUIRE_FALSE(log.empty());
  CHECK(log.back().find("read-only") != std::string::npos);

  REQUIRE(SetFileAttributesW(target.c_str(), FILE_ATTRIBUTE_NORMAL) != 0);
  log.clear();
  CHECK(SaveDrawingDocument(st, target.u8string().c_str(), log));
}

TEST_CASE("FormatFileWriteFailureMessage uses AutoCAD .dwl2 sidecar when sharing violation has no local handle",
          "[io][file-lock][dwg]") {
  TempDir dir("gosurvey-dwl2-fallback");
  const auto target = dir.path / "network-locked.dwg";
  const auto dwl2 = dir.path / "network-locked.dwl2";
  WriteFileBytes(target, "dummy");
  WriteFileBytes(dwl2, "<whprops><username>surveyor</username><machinename>CAD-PC</machinename></whprops>");

  const std::string msg = gosurvey::io::FormatFileWriteFailureMessage(target, ERROR_SHARING_VIOLATION);
  INFO("Fallback message: " << msg);
  CHECK(msg.find("AutoCAD / Civil 3D") != std::string::npos);
  CHECK(msg.find("surveyor on CAD-PC") != std::string::npos);
}
#endif
