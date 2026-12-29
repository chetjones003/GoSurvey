#include "ProjectTurnover.hpp"

#include "ProjectFiles.hpp"
#include "ProjectPack.hpp"

#include <miniz.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>

namespace projturn {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

bool Fail(std::string* err, const std::string& msg) {
  if (err)
    *err = msg;
  return false;
}

std::string Trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
    ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
    --b;
  return s.substr(a, b - a);
}

std::string HexText(std::uint32_t crc) {
  char hex[16];
  std::snprintf(hex, sizeof(hex), "%08lx", static_cast<unsigned long>(crc));
  return hex;
}

/// A recipient made safe for a file name: letters, digits, '-' and '_' kept, spaces become '-', the rest
/// dropped (non-ASCII bytes too, so the name is portable); at most 40 characters.
std::string FileStem(const std::string& recipient) {
  std::string s;
  for (unsigned char c : recipient) {
    if (std::isalnum(c) && c < 128)
      s += static_cast<char>(c);
    else if (c == '-' || c == '_')
      s += static_cast<char>(c);
    else if (c == ' ' && !s.empty() && s.back() != '-')
      s += '-';
    if (s.size() >= 40)
      break;
  }
  return s.empty() ? std::string("recipient") : s;
}

/// CRC-32 and size of a file, streamed. False when it cannot be read.
bool ReadChecksum(const fs::path& file, std::uintmax_t* size, std::string* crcHex,
                 const std::atomic<bool>* cancel = nullptr) {
  std::ifstream in(file, std::ios::binary);
  if (!in)
    return false;
  mz_ulong crc = mz_crc32(0, nullptr, 0);
  std::uintmax_t total = 0;
  std::vector<char> buf(1 << 20);
  while (in) {
    if (cancel && cancel->load())
      return false;
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = in.gcount();
    if (n > 0) {
      crc = mz_crc32(crc, reinterpret_cast<const unsigned char*>(buf.data()), static_cast<size_t>(n));
      total += static_cast<std::uintmax_t>(n);
    }
  }
  if (in.bad())
    return false;
  *size = total;
  *crcHex = HexText(static_cast<std::uint32_t>(crc));
  return true;
}

json ToJson(const Record& r) {
  json items = json::array();
  for (const Entry& e : r.items) {
    json j = {{"path", e.path}, {"kind", e.kind}, {"sizeBytes", e.sizeBytes}, {"crc32", e.crcHex}};
    if (e.missing)
      j["missing"] = true;
    items.push_back(std::move(j));
  }
  json j = {{"formatVersion", r.formatVersion}, {"projectId", r.projectId},   {"projectName", r.projectName},
            {"recipient", r.recipient},         {"createdUnix", r.createdUnix}, {"date", r.date},
            {"items", std::move(items)}};
  // Added in #1931. An older GoSurvey reads the record without them.
  if (!r.package.empty()) {
    json contents = json::array();
    for (const Content& c : r.contents) {
      json jc = {{"name", c.name}, {"kind", c.kind}, {"sizeBytes", c.sizeBytes}, {"crc32", c.crcHex}};
      if (!c.from.empty())
        jc["from"] = c.from;
      if (!c.sheets.empty())
        jc["sheets"] = c.sheets;
      if (c.kind == "points")
        jc["pointLayout"] = c.pointLayout;
      contents.push_back(std::move(jc));
    }
    j["package"] = r.package;
    j["preset"] = r.preset;
    j["contents"] = std::move(contents);
  }
  return j;
}

}  // namespace

std::string DateText(std::int64_t unix) {
  // Days since 1970-01-01 -> civil date (Howard Hinnant's algorithm), UTC.
  std::int64_t days = unix >= 0 ? unix / 86400 : -((-unix + 86399) / 86400);
  days += 719468;
  const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const std::int64_t doe = days - era * 146097;
  const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t y = yoe + era * 400;
  const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::int64_t mp = (5 * doy + 2) / 153;
  const std::int64_t d = doy - (153 * mp + 2) / 5 + 1;
  const std::int64_t m = mp < 10 ? mp + 3 : mp - 9;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04lld-%02lld-%02lld", static_cast<long long>(m <= 2 ? y + 1 : y),
                static_cast<long long>(m), static_cast<long long>(d));
  return buf;
}

bool IsRecordPath(const gsproj::Project& p, const std::string& path) {
  const std::string prefix = FolderName(p) + "/";
  const std::string ext = kExtension;
  return path.size() > prefix.size() + ext.size() && path.compare(0, prefix.size(), prefix) == 0 &&
         path.compare(path.size() - ext.size(), ext.size(), ext) == 0;
}

std::vector<std::string> Candidates(const gsproj::Project& p) {
  std::vector<std::string> out;
  for (const gsproj::TrackedItem& it : p.items)
    if (!IsRecordPath(p, it.path))
      out.push_back(it.path);
  return out;
}

std::string FolderName(const gsproj::Project& p) {
  const auto it = p.layout.find("turnovers");
  if (it != p.layout.end() && !it->second.empty())
    return it->second;
  return gsproj::StandardLayout().at("turnovers");
}

std::string FileNameProblem(const std::string& name) {
  if (Trim(name).empty())
    return "The file needs a name.";
  if (name.find_first_of("<>:\"/\\|?*") != std::string::npos ||
      std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }))
    return "A file name cannot contain < > : \" / \\ | ? *";
  if (name.size() > 150)
    return "This name is too long.";
  std::string stem;  // Windows keeps these for devices, whatever comes after the dot
  for (const char c : name.substr(0, name.find('.')))
    stem += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  while (!stem.empty() && stem.back() == ' ')
    stem.pop_back();
  static const std::set<std::string> kDevices = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                                 "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                                 "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
  if (kDevices.count(stem) != 0)
    return "Windows does not allow this name.";
  return {};
}

std::string PackageNameProblem(const gsproj::Project& p, const std::string& name) {
  if (std::string problem = FileNameProblem(name); !problem.empty())
    return problem;
  std::error_code ec;
  if (fs::exists(p.Folder() / fs::u8path(FolderName(p)) / fs::u8path(name + ".zip"), ec))
    return "There is already a turnover with this name.";
  return {};
}

Entry Fingerprint(const gsproj::Project& p, const std::string& path, const std::string& kind) {
  Entry e;
  e.path = path;
  e.kind = kind;
  gsproj::TrackedItem item;
  item.path = path;
  item.kind = kind;
  const std::string abs = projfiles::ResolveItem(p, item);
  if (abs.empty() || !ReadChecksum(fs::u8path(abs), &e.sizeBytes, &e.crcHex)) {
    e.missing = true;
    e.sizeBytes = 0;
    e.crcHex.clear();
  }
  return e;
}

bool Deliver(gsproj::Project* p, const Delivery& delivery, const std::function<void(std::size_t)>& progress,
             Record* out, std::string* err) {
  Record rec;
  rec.projectId = p->id;
  rec.projectName = p->name;
  rec.recipient = Trim(delivery.recipient);
  rec.createdUnix = delivery.nowUnix;
  rec.date = DateText(delivery.nowUnix);
  rec.preset = delivery.preset;
  if (rec.recipient.empty())
    return Fail(err, "A turnover needs a recipient.");
  if (std::all_of(delivery.files.begin(), delivery.files.end(),
                  [](const DeliveryFile& f) { return f.content.kind == "contents"; }))
    return Fail(err, "Choose at least one file to hand over.");
  if (const std::string problem = PackageNameProblem(*p, delivery.packageName); !problem.empty())
    return Fail(err, problem);

  const std::vector<std::string> candidates = Candidates(*p);
  std::vector<gspack::ZipSource> entries;
  std::set<std::string> names, sources;
  for (const DeliveryFile& f : delivery.files) {
    if (!f.source.path.empty()) {
      // The shared points are the project's own file, but it does not list them.
      const bool ours = f.content.kind == "points"
                            ? gsproj::IsSafeRelativePath(f.source.path)
                            : std::find(candidates.begin(), candidates.end(), f.source.path) != candidates.end();
      if (!ours)
        return Fail(err, "'" + f.source.path + "' is not a file of this project.");
      if (f.source.missing)
        return Fail(err, "'" + f.source.path + "' could not be read.");
      if (sources.insert(f.source.path).second)
        rec.items.push_back(f.source);
    }
    for (const Entry& shown : f.shows) {
      if (shown.kind != gsproj::kKindInProject || !gsproj::IsSafeRelativePath(shown.path) || shown.missing)
        return Fail(err, "'" + shown.path + "' could not be read.");
      if (sources.insert(shown.path).second)
        rec.items.push_back(shown);
    }
    std::string lower = f.content.name;
    for (char& c : lower)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!gsproj::IsSafeRelativePath(f.content.name) || !names.insert(lower).second)
      return Fail(err, "Two files in the package would be called '" + f.content.name + "'.");
    std::error_code ec;
    gspack::ZipSource entry;
    entry.file = f.file;
    entry.name = f.content.name;
    entry.sizeBytes = fs::file_size(f.file, ec);
    if (ec)
      return Fail(err, "'" + f.file.filename().u8string() + "' could not be read.");
    entry.dense = f.content.kind == "sheets" || projfiles::RoleForFile(f.file) != projfiles::Role::PointFile;
    entries.push_back(std::move(entry));
    rec.contents.push_back(f.content);
  }

  const std::string folder = FolderName(*p);
  std::error_code ec;
  fs::create_directories(p->Folder() / fs::u8path(folder), ec);
  if (ec)
    return Fail(err, "The Turnovers folder could not be created: " + ec.message());
  // A free name for the record: <date>_<recipient>.gsturnover, then -2, -3 ...
  const std::string stem = rec.date + "_" + FileStem(rec.recipient);
  for (int n = 1;; ++n) {
    rec.file = folder + "/" + stem + (n == 1 ? std::string() : "-" + std::to_string(n)) + kExtension;
    if (!fs::exists(p->Folder() / fs::u8path(rec.file), ec))
      break;
    if (n > 999)
      return Fail(err, "Too many turnovers with the same date and recipient.");
  }

  rec.package = folder + "/" + delivery.packageName + ".zip";
  const fs::path package = p->Folder() / fs::u8path(rec.package);
  if (!gspack::WriteZip(entries, "package", rec.createdUnix, package, progress, err))
    return false;
  const fs::path target = p->Folder() / fs::u8path(rec.file);
  fs::path tmp = target;
  tmp += ".tmp";
  const auto undo = [&](const std::string& why) {
    std::error_code ignored;
    for (const fs::path& file : {package, tmp, target})
      fs::remove(file, ignored);
    return Fail(err, why);
  };

  // What was delivered is what the package says it holds.
  std::vector<gspack::ZipEntryInfo> written;
  if (!gspack::ReadZipEntries(package, &written) || written.size() != rec.contents.size())
    return undo("The package could not be read back, so it was not kept.");
  for (std::size_t i = 0; i < written.size(); ++i) {
    Content& c = rec.contents[i];
    c.sizeBytes = written[i].sizeBytes;
    c.crcHex = HexText(written[i].crc);
    const Entry& source = delivery.files[i].source;
    if ((c.kind == "drawing" || c.kind == "file") && !source.path.empty() && source.crcHex != c.crcHex)
      return undo("'" + source.path + "' changed while the package was made. Try again.");
  }

  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << ToJson(rec).dump(2, ' ', false, json::error_handler_t::replace);
    f.close();
    if (!f)
      return undo("The turnover record could not be written.");
  }
  fs::rename(tmp, target, ec);
  if (ec)
    return undo("The turnover record could not be saved: " + ec.message());

  // Track the record so Project Files lists it, then save the project. A failed save undoes everything.
  gsproj::TrackedItem t;
  t.path = rec.file;
  p->items.push_back(t);
  std::string saveErr;
  if (!gsproj::Save(*p, &saveErr)) {
    p->items.pop_back();
    return undo("The project file could not be saved: " + saveErr);
  }
  if (out)
    *out = std::move(rec);
  return true;
}

fs::path DeliveredFile(const gsproj::Project& p, const Entry& e) {
  if (e.kind == gsproj::kKindInProject) {
    if (!gsproj::IsSafeRelativePath(e.path))
      return {};
    gsproj::TrackedItem item;
    item.path = e.path;
    item.kind = e.kind;
    return fs::u8path(projfiles::ResolveItem(p, item));
  }
  if (e.kind != gsproj::kKindLocalLink)
    return {};
  for (const gsproj::TrackedItem& t : p.items)
    if (t.kind == gsproj::kKindLocalLink && t.path == e.path)
      return fs::u8path(projfiles::ResolveItem(p, t));
  // "Copy links into the project" keeps the file name, so a former link is looked for by name.
  const fs::path name = fs::u8path(e.path).filename();
  for (const gsproj::TrackedItem& t : p.items)
    if (t.kind == gsproj::kKindInProject && fs::u8path(t.path).filename() == name)
      return fs::u8path(projfiles::ResolveItem(p, t));
  return {};
}

std::string ComparisonKey(const gsproj::Project& p, const std::vector<Record>& records) {
  std::string key = p.id + '\n' + p.file.u8string();
  std::map<std::string, std::string> states;  // records mostly name the same files: look at each once
  for (const Record& r : records) {
    key += "\n#" + r.file;
    for (const Entry& e : r.items) {
      const std::string id = e.kind + '\n' + e.path;
      if (e.missing) {  // never compared
        key += '\n' + id + "\nnot delivered";
        continue;
      }
      const auto [state, added] = states.try_emplace(id);
      if (added) {
        const fs::path file = DeliveredFile(p, e);
        std::error_code ec;
        const std::uintmax_t size = file.empty() ? 0 : fs::file_size(file, ec);
        state->second = file.u8string();
        if (!file.empty() && !ec) {
          state->second += '\n' + std::to_string(size);
          const auto time = fs::last_write_time(file, ec);
          if (!ec)
            state->second += '@' + std::to_string(time.time_since_epoch().count());
        }
      }
      key += '\n' + id + '\n' + std::to_string(e.sizeBytes) + '\n' + e.crcHex + '\n' + state->second;
    }
  }
  return key;
}

Changes CompareWithDisk(const gsproj::Project& p, const Record& r, const std::atomic<bool>* cancel,
                        Checksums* checksums) {
  Checksums own;
  if (checksums == nullptr)
    checksums = &own;
  Changes out;
  for (const Entry& e : r.items) {
    if (cancel && cancel->load()) {
      out.cancelled = true;
      return out;
    }
    if (e.missing)
      continue;
    const fs::path file = DeliveredFile(p, e);
    std::error_code ec;
    const std::uintmax_t size = file.empty() ? 0 : fs::file_size(file, ec);
    if (file.empty() || ec) {
      out.missing.push_back(e.path);
      continue;
    }
    if (size != e.sizeBytes) {
      out.changed.push_back(e.path);
      continue;
    }
    auto known = checksums->find(file);
    if (known == checksums->end()) {
      std::uintmax_t readSize = 0;
      std::string crc;
      if (!ReadChecksum(file, &readSize, &crc, cancel)) {
        if (cancel && cancel->load()) {
          out.cancelled = true;
          return out;
        }
        crc.clear();
      }
      known = checksums->emplace(file, crc).first;
    }
    if (known->second.empty())
      out.missing.push_back(e.path);
    else if (known->second != e.crcHex)
      out.changed.push_back(e.path);
  }
  return out;
}

bool Read(const fs::path& file, Record* out, std::string* err) {
  std::ifstream f(file, std::ios::binary);
  if (!f)
    return Fail(err, "cannot be read");
  json j = json::parse(f, nullptr, false);
  if (!j.is_object() || !j.contains("items") || !j["items"].is_array() || !j.contains("recipient") ||
      !j["recipient"].is_string())
    return Fail(err, "not a turnover record");
  Record r;
  try {
    r.formatVersion = j.value("formatVersion", 0);
    if (r.formatVersion > kFormatVersion)
      return Fail(err, "was made by a newer GoSurvey");
    r.projectId = j.value("projectId", std::string());
    r.projectName = j.value("projectName", std::string());
    r.recipient = j["recipient"].get<std::string>();
    r.createdUnix = j.value("createdUnix", static_cast<std::int64_t>(0));
    r.date = j.value("date", std::string());
    for (const json& ji : j["items"]) {
      if (!ji.is_object() || !ji.contains("path") || !ji["path"].is_string())
        return Fail(err, "an item has no path");
      Entry e;
      e.path = ji["path"].get<std::string>();
      e.kind = ji.value("kind", std::string(gsproj::kKindInProject));
      e.sizeBytes = ji.value("sizeBytes", static_cast<std::uintmax_t>(0));
      e.crcHex = ji.value("crc32", std::string());
      e.missing = ji.value("missing", false);
      r.items.push_back(std::move(e));
    }
    if (j.contains("package")) {
      r.package = j["package"].get<std::string>();
      if (!gsproj::IsSafeRelativePath(r.package))
        return Fail(err, "its package is outside the project");
      r.preset = j.value("preset", std::string());
      for (const json& jc : j.value("contents", json::array())) {
        Content c;
        c.name = jc.at("name").get<std::string>();
        c.kind = jc.value("kind", std::string());
        c.from = jc.value("from", std::string());
        c.sheets = jc.value("sheets", std::vector<std::string>());
        c.pointLayout = jc.value("pointLayout", 0);
        c.sizeBytes = jc.value("sizeBytes", static_cast<std::uintmax_t>(0));
        c.crcHex = jc.value("crc32", std::string());
        r.contents.push_back(std::move(c));
      }
    }
  } catch (const json::exception&) {  // a field of the wrong type
    return Fail(err, "not a turnover record");
  }
  if (out)
    *out = std::move(r);
  return true;
}

std::vector<Record> List(const gsproj::Project& p, std::vector<std::string>* problems) {
  std::vector<Record> out;
  std::error_code ec;
  const fs::path dir = p.Folder() / fs::u8path(FolderName(p));
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec) || it->path().extension() != kExtension)
      continue;
    Record r;
    std::string why;
    if (Read(it->path(), &r, &why)) {
      r.file = FolderName(p) + "/" + it->path().filename().u8string();
      out.push_back(std::move(r));
    } else if (problems) {
      problems->push_back(it->path().filename().u8string() + ": " + why);
    }
  }
  std::sort(out.begin(), out.end(), [](const Record& a, const Record& b) {
    return a.createdUnix != b.createdUnix ? a.createdUnix > b.createdUnix : a.file < b.file;
  });
  return out;
}

}  // namespace projturn
