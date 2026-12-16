#include "blocks/CadPointMarkerLibrary.hpp"

#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <map>
#include <cmath>
#include <cctype>
#include <system_error>

namespace {

namespace fs = std::filesystem;

bool IsSymbolFile(const fs::path& path) {
  const std::string ext = StringUtil::toLowerAsciiCopy(path.extension().u8string());
  return ext == ".dwg" || ext == ".dxf";
}

std::vector<fs::path> SymbolFilesIn(const fs::path& dir) {
  std::vector<fs::path> files;
  std::error_code ec;
  if (dir.empty() || !fs::is_directory(dir, ec)) return files;
  // increment(ec), not ++: a folder on a dropped network share must not throw out of the dialog.
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file(ec) && IsSymbolFile(it->path())) files.push_back(it->path());
  std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
    return StringUtil::toLowerAsciiCopy(a.filename().u8string()) < StringUtil::toLowerAsciiCopy(b.filename().u8string());
  });
  return files;
}

}  // namespace

std::vector<CadPointMarkerLibraryFile> CadPointMarkerLibraryFilesIn(const fs::path& bundledRoot,
                                                                    const fs::path& userRoot) {
  std::vector<CadPointMarkerLibraryFile> out;
  std::error_code ec;
  if (!bundledRoot.empty() && fs::is_directory(bundledRoot, ec)) {
    std::vector<fs::path> categories;
    for (fs::directory_iterator it(bundledRoot, ec), end; !ec && it != end; it.increment(ec))
      if (it->is_directory(ec)) categories.push_back(it->path());
    std::sort(categories.begin(), categories.end(), [](const fs::path& a, const fs::path& b) {
      return StringUtil::toLowerAsciiCopy(a.filename().u8string()) < StringUtil::toLowerAsciiCopy(b.filename().u8string());
    });
    for (const fs::path& category : categories)
      for (const fs::path& file : SymbolFilesIn(category))
        out.push_back({category.filename().u8string(), file.stem().u8string(), file.u8string(), true});
  }
  for (const fs::path& file : SymbolFilesIn(userRoot))
    out.push_back({kCadUserSymbolsCategory, file.stem().u8string(), file.u8string(), false});
  return out;
}

bool CadReadBlockLibraryFile(const std::string& pathUtf8, float destModelUnitsPerPlottedInch,
                             std::vector<CadBlockDefinition>* out, std::vector<std::string>& log) {
  if (out == nullptr) return false;
  out->clear();
  AppCommandState scratch;
  scratch.drawing.blockDefs.clear();
  // The import rescales text heights to the destination's drawing scale (issue #1732). The scratch
  // drawing stands in for the destination, so give it the destination's scale.
  if (std::isfinite(destModelUnitsPerPlottedInch) && destModelUnitsPerPlottedInch > 0.f)
    scratch.drawing.modelUnitsPerPlottedInch = destModelUnitsPerPlottedInch;
  if (!ImportCadBlocksFromPath(scratch, pathUtf8.c_str(), log)) return false;
  for (CadBlockDefinition& definition : scratch.drawing.blockDefs)
    if (!definition.name.empty()) out->push_back(std::move(definition));
  return true;
}

bool CadBlockListedAsSymbol(const CadBlockDefinition& definition) {
  return !definition.name.empty() && definition.name[0] != '*' && !definition.dynamicAnonymous &&
         !CadBlockNameIsMatchline(definition.name);
}

std::optional<std::vector<CadBlockDefinition>> CadBlocksForMarkerImport(
    const std::vector<CadBlockDefinition>& drawingBlocks, const std::vector<CadBlockDefinition>& library,
    const std::string& name) {
  if (CadBlockFindDef(library, name) < 0) return std::nullopt;
  // Collect the blocks to copy: the symbol and what it nests. A named block the drawing already
  // has keeps the drawing's definition, as INSERT does, so it is neither copied nor descended into.
  // Each library block is visited once, so cycles end.
  auto isAnonymous = [](const std::string& blockName) { return !blockName.empty() && blockName[0] == '*'; };
  std::vector<std::size_t> closure;
  std::vector<std::string> pending{name};
  std::vector<bool> visited(library.size(), false);
  while (!pending.empty()) {
    const std::string next = pending.back();
    pending.pop_back();
    const int index = CadBlockFindDef(library, next);
    if (index < 0 || visited[static_cast<std::size_t>(index)]) continue;
    visited[static_cast<std::size_t>(index)] = true;
    const std::string& blockName = library[static_cast<std::size_t>(index)].name;
    if (!isAnonymous(blockName) && CadBlockFindDef(drawingBlocks, blockName) >= 0) continue;
    closure.push_back(static_cast<std::size_t>(index));
    for (const CadBlockNested& child : library[static_cast<std::size_t>(index)].content.nested)
      pending.push_back(child.defName);
  }
  // Anonymous names (*U3) are only unique within one file, so a clashing one gets a fresh name.
  std::map<std::string, std::string> renamed;
  int counter = 1;
  for (std::size_t index : closure) {
    const std::string& original = library[index].name;
    if (!isAnonymous(original) || CadBlockFindDef(drawingBlocks, original) < 0) continue;
    std::size_t digits = 1;
    while (digits < original.size() && !std::isdigit(static_cast<unsigned char>(original[digits]))) ++digits;
    const std::string prefix = original.substr(0, digits);
    std::string fresh;
    do {
      fresh = prefix + std::to_string(counter++);
    } while (CadBlockFindDef(drawingBlocks, fresh) >= 0 || CadBlockFindDef(library, fresh) >= 0);
    renamed[original] = fresh;
  }
  std::vector<CadBlockDefinition> copies;
  copies.reserve(closure.size());
  for (std::size_t index : closure) {
    CadBlockDefinition definition = library[index];
    if (auto it = renamed.find(definition.name); it != renamed.end()) definition.name = it->second;
    // Names match case-insensitively, so map a reference through the library's own spelling.
    for (CadBlockNested& child : definition.content.nested) {
      const int childIndex = CadBlockFindDef(library, child.defName);
      if (childIndex < 0) continue;
      if (auto it = renamed.find(library[static_cast<std::size_t>(childIndex)].name); it != renamed.end())
        child.defName = it->second;
    }
    copies.push_back(std::move(definition));
  }
  return copies;
}
