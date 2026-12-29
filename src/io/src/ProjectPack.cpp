#include "ProjectPack.hpp"

#include "ProjectFiles.hpp"
#include "ProjectTurnover.hpp"

#include <miniz.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace gspack {

namespace {

bool Fail(std::string* err, const std::string& msg) {
  if (err)
    *err = msg;
  return false;
}

FILE* OpenFile(const fs::path& p, const wchar_t* mode) {
#ifdef _WIN32
  return _wfopen(p.c_str(), mode);
#else
  std::string m;
  for (const wchar_t* c = mode; *c; ++c)
    m += static_cast<char>(*c);
  return std::fopen(p.c_str(), m.c_str());
#endif
}

struct FileCloser {
  FILE* f = nullptr;
  ~FileCloser() {
    if (f)
      std::fclose(f);
  }
  FileCloser() = default;
  explicit FileCloser(FILE* file) : f(file) {}
  FileCloser(const FileCloser&) = delete;
  FileCloser& operator=(const FileCloser&) = delete;
  int Close() {
    const int r = f ? std::fclose(f) : 0;
    f = nullptr;
    return r;
  }
};

std::string Lower(std::string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() && Lower(s.substr(s.size() - suffix.size())) == suffix;
}

/// Where a pack says a linked point cloud would be. No project has this folder, so a different file of the same name
/// in the project does not make the link look delivered.
const std::string kLeftOutLinks = "Linked files left out/";

/// REQ-380 clause 1: never packed — the lock file (REQ-382) and temporary files.
bool NeverPacked(const std::string& name) {
  return EndsWith(name, ".gsproj.lock") || EndsWith(name, ".tmp") || EndsWith(name, kExtension);
}

bool IsPointCloudFile(const gsproj::Project& p, const std::string& rel) {
  (void)p;  // by what the file is, not by the folder it sits in: a README in PointClouds/ is not a cloud
  return projfiles::RoleForFile(fs::u8path(rel)) == projfiles::Role::PointCloud;
}

/// Windows opens a device, not a file, for these names (with or without an extension).
bool IsReservedDeviceName(std::string seg) {
  const size_t dot = seg.find('.');
  if (dot != std::string::npos)
    seg.resize(dot);
  seg = Lower(seg);
  if (seg == "con" || seg == "prn" || seg == "aux" || seg == "nul")
    return true;
  return seg.size() == 4 && (seg.compare(0, 3, "com") == 0 || seg.compare(0, 3, "lpt") == 0) && seg[3] >= '1' &&
         seg[3] <= '9';
}

/// A name that may be extracted: relative, inside the folder, forward slashes, no empty / "." / ".."
/// segment and no segment Windows would quietly rewrite (trailing dot or space).
bool SafeEntryName(const std::string& name) {
  try {
    (void)json(name).dump();
  } catch (const json::exception&) {
    return false;  // not UTF-8: no file can be made of it
  }
  if (!gsproj::IsSafeRelativePath(name) || name.find('\\') != std::string::npos)
    return false;
  std::string seg;
  for (size_t i = 0; i <= name.size(); ++i) {
    if (i == name.size() || name[i] == '/') {
      if (seg.empty() || seg == "." || seg == ".." || seg.back() == '.' || seg.back() == ' ' ||
          IsReservedDeviceName(seg))
        return false;
      seg.clear();
    } else {
      seg += name[i];
    }
  }
  return true;
}

std::int64_t TicksOf(const fs::path& p) {
  std::error_code ec;
  const auto t = fs::last_write_time(p, ec);
  return ec ? 0 : static_cast<std::int64_t>(t.time_since_epoch().count());
}

}  // namespace

bool PlanPack(const gsproj::Project& p, const fs::path& skip, PackPlan* out, std::string* err) {
  PackPlan plan;
  std::error_code ec;
  const fs::path root = p.Folder();
  if (!fs::is_regular_file(p.file, ec))
    return Fail(err, "The project file is missing, so there is nothing to send. Save the project first.");
  const std::string turnovers = projturn::FolderName(p) + "/";
  const fs::path skipAbs = skip.empty() ? fs::path() : fs::weakly_canonical(skip, ec);
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code fe;
    if (!it->is_regular_file(fe))
      continue;
    const fs::path file = it->path();
    if (NeverPacked(file.filename().u8string()))
      continue;
    if (!skipAbs.empty() && fs::weakly_canonical(file, fe) == skipAbs)
      continue;
    PackFile f;
    f.abs = file;
    f.rel = file.lexically_relative(root).generic_u8string();
    f.sizeBytes = it->file_size(fe);
    if (fe)
      return Fail(err, "A project file could not be read: " + f.rel);
    f.mtimeTicks = TicksOf(file);
    f.pointCloud = IsPointCloudFile(p, f.rel);
    f.turnover = f.rel.compare(0, turnovers.size(), turnovers) == 0 && EndsWith(f.rel, ".zip");
    plan.totalBytes += f.sizeBytes;
    if (f.turnover)
      plan.turnoverBytes += f.sizeBytes;
    if (f.pointCloud)
      plan.pointCloudBytes += f.sizeBytes;
    plan.files.push_back(std::move(f));
  }
  if (ec)
    return Fail(err, "The project folder could not be listed: " + ec.message());
  size_t markers = 0;
  for (const PackFile& f : plan.files)
    if (f.rel.find('/') == std::string::npos && EndsWith(f.rel, gsproj::kExtension))
      ++markers;
  if (markers != 1)
    return Fail(err, "The project folder must hold exactly one project file (.gsproj) to be packed; it holds " +
                         std::to_string(markers) + ".");
  std::sort(plan.files.begin(), plan.files.end(), [](const PackFile& a, const PackFile& b) { return a.rel < b.rel; });
  if (out)
    *out = std::move(plan);
  return true;
}

bool WriteZip(const std::vector<ZipSource>& entries, const std::string& what, std::int64_t timeUnix, const fs::path& out,
              const std::function<void(std::size_t)>& progress, std::string* err) {
  const fs::path tmp = out.parent_path() / fs::u8path(out.filename().u8string() + ".tmp");
  std::error_code ec;
  FileCloser fc(OpenFile(tmp, L"wb"));
  auto fail = [&](const std::string& msg) {
    fc.Close();  // Windows will not delete a file that is still open
    std::error_code e2;
    fs::remove(tmp, e2);
    return Fail(err, msg);
  };

  if (!fc.f)
    return Fail(err, "The " + what + " file could not be created: " + out.u8string());
  mz_zip_archive zip{};
  if (!mz_zip_writer_init_cfile(&zip, fc.f, 0))
    return fail("The " + what + " file could not be started.");
  MZ_TIME_T when = static_cast<MZ_TIME_T>(timeUnix);
  MZ_TIME_T* const date = timeUnix != 0 ? &when : nullptr;
  bool ok = true;
  std::string failedName;
  for (std::size_t i = 0; ok && i < entries.size(); ++i) {
    const ZipSource& e = entries[i];
    if (progress)
      progress(i);
    failedName = e.name;
    const mz_uint level = e.dense ? MZ_BEST_SPEED : MZ_DEFAULT_LEVEL;
    if (e.file.empty()) {
      ok = mz_zip_writer_add_mem_ex_v2(&zip, e.name.c_str(), e.text.data(), e.text.size(), nullptr, 0, level, 0, 0,
                                       date, nullptr, 0, nullptr, 0) != 0;
      continue;
    }
    FileCloser src(OpenFile(e.file, L"rb"));
    if (!src.f) {
      ok = false;
      failedName += " (cannot be read)";
      break;
    }
    ok = mz_zip_writer_add_cfile(&zip, e.name.c_str(), src.f, e.sizeBytes, date, nullptr, 0, level, nullptr, 0,
                                 nullptr, 0) != 0;
  }
  if (ok)
    ok = mz_zip_writer_finalize_archive(&zip) != 0;
  mz_zip_writer_end(&zip);
  if (!ok)
    return fail("The " + what + " could not be written (" + failedName + "). Is the disk full?");
  if (fc.Close() != 0)
    return fail("The " + what + " could not be written. Is the disk full?");
  fs::rename(tmp, out, ec);
  if (ec)
    return fail("The " + what + " file could not be moved into place: " + ec.message());
  return true;
}

bool WritePack(const gsproj::Project& p, const PackPlan& plan, const PackOptions& opt, const fs::path& out,
               std::string* err, const std::function<void(const std::string&)>& progress) {
  Manifest m;
  m.projectId = p.id;
  m.projectName = p.name;
  m.packedUnix = opt.nowUnix;
  std::vector<const PackFile*> keep;
  for (const PackFile& f : plan.files) {
    if ((opt.excludePointClouds && f.pointCloud) || (opt.excludeTurnovers && f.turnover))
      m.excluded.push_back(f.rel);
    else
      keep.push_back(&f);
  }
  // Point clouds that are not in the folder are named too, so the receiver is told they were left out: one already
  // left out of the pack this project came from, and a link that was not copied in.
  const auto alsoLeftOut = [&](const std::string& rel) {
    if (std::find(m.excluded.begin(), m.excluded.end(), rel) == m.excluded.end())
      m.excluded.push_back(rel);
  };
  for (const std::string& rel : projfiles::PackOmitted(p)) {
    std::error_code ec;
    if (rel.compare(0, kLeftOutLinks.size(), kLeftOutLinks) != 0 && !fs::exists(p.Folder() / fs::u8path(rel), ec))
      alsoLeftOut(rel);
  }
  for (const gsproj::TrackedItem& item : p.items)
    if (item.kind == gsproj::kKindLocalLink && IsPointCloudFile(p, item.path))
      alsoLeftOut(kLeftOutLinks + fs::u8path(item.path).filename().u8string());

  json mj;
  mj["formatVersion"] = m.formatVersion;
  mj["projectId"] = m.projectId;
  mj["projectName"] = m.projectName;
  mj["packedUnix"] = m.packedUnix;
  mj["excluded"] = m.excluded;
  json files = json::array();
  for (const PackFile* f : keep)
    files.push_back({{"path", f->rel}, {"size", f->sizeBytes}, {"mtimeTicks", f->mtimeTicks}});
  mj["files"] = std::move(files);
  const std::string manifestText = mj.dump(2, ' ', false, json::error_handler_t::replace);

  std::vector<ZipSource> entries;
  entries.push_back({{}, kManifestName, manifestText});
  // A point cloud, PDF, or photo is already compressed; the fast level keeps packing quick.
  for (const PackFile* f : keep) {
    const bool dense = f->pointCloud || f->turnover || EndsWith(f->rel, ".pdf") || EndsWith(f->rel, ".jpg") ||
                       EndsWith(f->rel, ".jpeg") || EndsWith(f->rel, ".png") || EndsWith(f->rel, ".webp");
    entries.push_back({f->abs, f->rel, {}, f->sizeBytes, dense});
  }
  return WriteZip(entries, "pack", 0, out,
                  [&](std::size_t i) {
                    if (progress && i > 0)  // the first is the manifest
                      progress(entries[i].name);
                  },
                  err);
}

namespace {

struct ZipReader {
  mz_zip_archive zip{};
  FileCloser     file;
  bool           open = false;
  ~ZipReader() {
    if (open)
      mz_zip_reader_end(&zip);
  }
  bool Open(const fs::path& path) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec)
      return false;
    file.f = OpenFile(path, L"rb");
    if (!file.f)
      return false;
    open = mz_zip_reader_init_cfile(&zip, file.f, size, 0) != 0;
    return open;
  }
};

struct EntryInfo {
  mz_uint       index = 0;
  std::string   name;
  bool          isDir = false;
  std::uint64_t size = 0;
};

bool ReadText(ZipReader& z, mz_uint index, std::string* text) {
  mz_zip_archive_file_stat st{};
  if (!mz_zip_reader_file_stat(&z.zip, index, &st) || st.m_uncomp_size > 16ull * 1024 * 1024)
    return false;  // the manifest and the project file are small; never load a huge "text" entry
  size_t n = 0;
  void* p = mz_zip_reader_extract_to_heap(&z.zip, index, &n, 0);
  if (!p)
    return false;
  text->assign(static_cast<const char*>(p), n);
  mz_free(p);
  return true;
}

/// Removes what a failed extraction wrote. \p dest was empty (or new) when we started, so everything
/// in it is ours.
void CleanDest(const fs::path& dest, bool created) {
  std::error_code ec;
  if (created) {
    fs::remove_all(dest, ec);
    return;
  }
  for (fs::directory_iterator it(dest, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    fs::remove_all(it->path(), e2);
  }
}

/// A pack that passed every check (clause 4), ready to extract.
struct CheckedPack {
  ZipReader                           z;
  std::vector<EntryInfo>              entries;
  std::size_t                         manifestIdx = 0, markerIdx = 0;  ///< into entries
  Manifest                            manifest;
  std::map<std::string, std::int64_t> mtimes;
};

/// Checks every entry; nothing is written.
bool CheckPack(const fs::path& pack, CheckedPack* out, std::string* err) {
  const std::string packName = pack.filename().u8string();
  ZipReader& z = out->z;
  if (!z.Open(pack))
    return Fail(err, "'" + packName + "' is damaged, or is not a project shared from GoSurvey.");
  std::set<std::string> seen;
  int manifestIdx = -1;
  std::vector<size_t> markers;  // indices into entries
  const mz_uint count = mz_zip_reader_get_num_files(&z.zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat st{};
    if (!mz_zip_reader_file_stat(&z.zip, i, &st))
      return Fail(err, "'" + packName + "' is damaged (an entry cannot be read).");
    EntryInfo e;
    e.index = i;
    e.name = st.m_filename;
    e.isDir = mz_zip_reader_is_file_a_directory(&z.zip, i) != 0;
    e.size = st.m_uncomp_size;
    std::string checkName = e.name;
    if (e.isDir && !checkName.empty() && checkName.back() == '/')
      checkName.pop_back();
    if (!SafeEntryName(checkName))
      return Fail(err, "'" + packName + "' was rejected: it holds an unsafe path ('" + e.name + "'). Nothing was extracted.");
    if (!seen.insert(Lower(checkName)).second)
      return Fail(err, "'" + packName + "' was rejected: '" + e.name + "' appears twice. Nothing was extracted.");
    if (!e.isDir && e.name == kManifestName)
      manifestIdx = static_cast<int>(out->entries.size());
    else if (!e.isDir && e.name.find('/') == std::string::npos && EndsWith(e.name, gsproj::kExtension))
      markers.push_back(out->entries.size());
    out->entries.push_back(std::move(e));
  }
  if (manifestIdx < 0)
    return Fail(err, "'" + packName + "' is not a project shared from GoSurvey. Nothing was extracted.");
  if (markers.size() != 1)
    return Fail(err, "'" + packName + "' must hold exactly one project file (.gsproj). Nothing was extracted.");

  std::string text;
  if (!ReadText(z, out->entries[static_cast<size_t>(manifestIdx)].index, &text))
    return Fail(err, "'" + packName + "' is damaged (the manifest failed its checksum). Nothing was extracted.");
  const json mj = json::parse(text, nullptr, false);
  auto str = [](const json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
  };
  if (!mj.is_object() || str(mj, "projectId").empty() || !mj.contains("formatVersion") ||
      !mj["formatVersion"].is_number_integer())
    return Fail(err, "'" + packName + "' has an unreadable manifest. Nothing was extracted.");
  Manifest& m = out->manifest;
  m.formatVersion = mj["formatVersion"].get<int>();
  if (m.formatVersion > kFormatVersion)
    return Fail(err, "'" + packName + "' was made by a newer GoSurvey (pack format " + std::to_string(m.formatVersion) +
                         "). Update GoSurvey to open it.");
  m.projectId = str(mj, "projectId");
  m.projectName = str(mj, "projectName");
  m.packedUnix = mj.contains("packedUnix") && mj["packedUnix"].is_number_integer() ? mj["packedUnix"].get<std::int64_t>() : 0;
  if (mj.contains("excluded") && mj["excluded"].is_array())
    for (const auto& x : mj["excluded"])
      if (x.is_string() && SafeEntryName(x.get<std::string>()))
        m.excluded.push_back(x.get<std::string>());

  const EntryInfo& marker = out->entries[markers[0]];
  if (!ReadText(z, marker.index, &text))
    return Fail(err, "'" + packName + "' is damaged (the project file failed its checksum). Nothing was extracted.");
  const json pj = json::parse(text, nullptr, false);
  if (!pj.is_object() || str(pj, "id") != m.projectId)
    return Fail(err, "'" + packName + "' was rejected: its project file does not match its manifest. Nothing was extracted.");

  if (mj.contains("files") && mj["files"].is_array())
    for (const auto& f : mj["files"])
      if (f.is_object() && f.contains("path") && f["path"].is_string() && f.contains("mtimeTicks") &&
          f["mtimeTicks"].is_number_integer())
        out->mtimes[f["path"].get<std::string>()] = f["mtimeTicks"].get<std::int64_t>();
  out->manifestIdx = static_cast<std::size_t>(manifestIdx);
  out->markerIdx = markers[0];
  return true;
}

}  // namespace

bool ReadZipEntries(const fs::path& file, std::vector<ZipEntryInfo>* out) {
  ZipReader z;
  if (!z.Open(file))
    return false;
  out->clear();
  const mz_uint count = mz_zip_reader_get_num_files(&z.zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat st{};
    if (!mz_zip_reader_file_stat(&z.zip, i, &st))
      return false;
    out->push_back({st.m_filename, st.m_uncomp_size, st.m_crc32});
  }
  return true;
}

bool ReadPackInfo(const fs::path& pack, PackInfo* out, std::string* err) {
  CheckedPack checked;
  if (!CheckPack(pack, &checked, err))
    return false;
  PackInfo info;
  for (std::size_t i = 0; i < checked.entries.size(); ++i) {
    if (i == checked.manifestIdx || checked.entries[i].isDir)
      continue;
    ++info.fileCount;
    info.totalBytes += checked.entries[i].size;
  }
  info.manifest = std::move(checked.manifest);
  *out = std::move(info);
  return true;
}

std::string UnpackProblem(const fs::path& parentDir, const std::string& name) {
  if (std::string problem = gsproj::CreateProblem(parentDir, name); !problem.empty())
    return problem;
  std::error_code ec;
  const fs::path folder = parentDir / fs::u8path(name);
  if (fs::exists(folder, ec) && fs::directory_iterator(folder, ec) != fs::directory_iterator())
    return "A folder with that name already holds files. Use another name.";
  return {};
}

bool ExtractPack(const fs::path& pack, const fs::path& destDir, fs::path* gsprojOut, Manifest* manifestOut,
                 std::string* err, const std::function<void(const std::string&)>& progress) {
  const std::string packName = pack.filename().u8string();
  // --- 1. Check every entry before anything is written (clause 4) ---------------------------------
  CheckedPack checked;
  if (!CheckPack(pack, &checked, err))
    return false;
  ZipReader& z = checked.z;
  const std::vector<EntryInfo>& entries = checked.entries;
  const EntryInfo& marker = entries[checked.markerIdx];
  Manifest& m = checked.manifest;

  // --- 2. The destination: empty or new, with room for everything -----------------------------------
  std::error_code ec;
  bool created = false;
  if (fs::exists(destDir, ec)) {
    if (!fs::is_directory(destDir, ec))
      return Fail(err, "'" + destDir.u8string() + "' is not a folder.");
    fs::directory_iterator first(destDir, ec);
    if (ec)
      return Fail(err, "The folder '" + destDir.u8string() + "' could not be read: " + ec.message());
    if (first != fs::directory_iterator())
      return Fail(err, "The folder '" + destDir.u8string() + "' already holds files. Pick an empty folder; nothing was extracted.");
  }
  std::uintmax_t need = 0;
  for (const EntryInfo& e : entries)
    need += e.size;
  fs::path probe = fs::absolute(destDir, ec);
  while (!probe.empty() && !fs::exists(probe, ec) && probe.has_parent_path() && probe.parent_path() != probe)
    probe = probe.parent_path();
  const fs::space_info sp = fs::space(probe, ec);
  if (!ec && sp.available < need)
    return Fail(err, "There is not enough free space to open '" + packName + "' (it needs " +
                         std::to_string(need / (1024 * 1024)) + " MB). Nothing was extracted.");
  if (!fs::exists(destDir, ec)) {
    fs::create_directories(destDir, ec);
    if (ec)
      return Fail(err, "The folder '" + destDir.u8string() + "' could not be created: " + ec.message());
    created = true;
  }

  // --- 3. Extract (checksums are verified as each file is read) -------------------------------------
  for (const EntryInfo& e : entries) {
    if (&e == &entries[checked.manifestIdx])
      continue;
    std::string rel = e.name;
    if (e.isDir && !rel.empty() && rel.back() == '/')
      rel.pop_back();
    const fs::path target = destDir / fs::u8path(rel);
    std::error_code te;
    if (e.isDir) {
      fs::create_directories(target, te);
      if (te) {
        CleanDest(destDir, created);
        return Fail(err, "A folder from the pack could not be created ('" + rel + "'). Nothing was kept.");
      }
      continue;
    }
    if (progress)
      progress(rel);
    fs::create_directories(target.parent_path(), te);
    bool ok = !te;
    if (ok) {
      FileCloser out(OpenFile(target, L"wb"));
      ok = out.f != nullptr && mz_zip_reader_extract_to_cfile(&z.zip, e.index, out.f, 0) != 0;
      ok = ok && out.Close() == 0;
    }
    if (!ok) {
      CleanDest(destDir, created);
      return Fail(err, "'" + packName + "' is damaged or could not be written ('" + rel + "'). Nothing was kept.");
    }
    const auto mt = checked.mtimes.find(rel);
    if (mt != checked.mtimes.end())
      fs::last_write_time(target, fs::file_time_type(fs::file_time_type::duration(mt->second)), te);
  }

  // --- 4. Open as a project; record what was left out ----------------------------------------------
  gsproj::Project proj;
  std::string perr;
  const fs::path markerPath = destDir / fs::u8path(marker.name);
  if (!gsproj::Load(markerPath, &proj, &perr) || proj.id != m.projectId) {
    CleanDest(destDir, created);
    return Fail(err, "'" + packName + "' holds a project file GoSurvey cannot read" +
                         (perr.empty() ? std::string(".") : ": " + perr) + " Nothing was kept.");
  }
  std::vector<std::string> omitted;
  for (const std::string& x : m.excluded)
    if (IsPointCloudFile(proj, x) && !projfiles::IsScanSidecar(fs::u8path(x)))  // those go with it; the cloud itself is what the user sees
      omitted.push_back(x);
  // The manifest is the truth: a list carried in the pack's own .gsproj (re-packed from an opened pack) is
  // replaced, and cleared when this pack left nothing out.
  if (!omitted.empty() || !projfiles::PackOmitted(proj).empty()) {
    projfiles::SetPackOmitted(&proj, omitted);
    if (!gsproj::Save(proj, &perr)) {
      CleanDest(destDir, created);
      return Fail(err, "The opened project could not be saved: " + perr + " Nothing was kept.");
    }
  }
  if (gsprojOut)
    *gsprojOut = markerPath;
  if (manifestOut)
    *manifestOut = std::move(m);
  return true;
}

}  // namespace gspack
