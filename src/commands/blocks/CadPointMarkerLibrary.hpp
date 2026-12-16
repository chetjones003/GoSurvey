#pragma once

// Block symbols a survey point style can use as its marker (Civil 3D's "Use AutoCAD BLOCK symbol
// for marker"): GoSurvey's bundled symbol library, the user's own symbol files, and copying a chosen
// symbol into the drawing.

#include "GoSurvey/Document/cadblock.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

/// One symbol-library file.
struct CadPointMarkerLibraryFile {
  /// The group it lists under: its bundled category folder, or "User Symbols".
  std::string category;
  /// The file stem. For a bundled file this is also the name of the one block it holds.
  std::string label;
  std::string pathUtf8;
  /// Bundled files hold one symbol each; user files may hold any number of blocks.
  bool singleSymbol = false;
};

/// The category name user symbol files list under.
inline constexpr const char* kCadUserSymbolsCategory = "User Symbols";

/// `resources/blocks/point-markers` in the installed app: GoSurvey's bundled symbol library.
[[nodiscard]] std::filesystem::path CadBundledPointMarkerDir();

/// `<UserDataDirectory>/blocks/point-markers`, where users drop their own symbol files; empty when
/// there is no user data directory.
[[nodiscard]] std::filesystem::path CadUserPointMarkerDir();

/// Lists `<bundledRoot>/<Category>/*.{dwg,dxf}` (one symbol per file) by category then name, then
/// `<userRoot>/*.{dwg,dxf}` by name. Missing folders list nothing.
[[nodiscard]] std::vector<CadPointMarkerLibraryFile> CadPointMarkerLibraryFilesIn(
    const std::filesystem::path& bundledRoot, const std::filesystem::path& userRoot);

/// Reads every block definition in a DWG or DXF file without changing any drawing. A file with
/// model-space geometry also yields a block named for its file stem. Anonymous blocks are kept,
/// because listed blocks may nest them. Returns false, with the reason in \p log, when the file
/// cannot be read. Text heights are scaled for a drawing at \p destModelUnitsPerPlottedInch, the
/// scale of the drawing the blocks will be copied into.
bool CadReadBlockLibraryFile(const std::string& pathUtf8, float destModelUnitsPerPlottedInch,
                             std::vector<CadBlockDefinition>* out, std::vector<std::string>& log);

/// Whether a block is offered as a marker symbol: named, not anonymous, and not a matchline block.
[[nodiscard]] bool CadBlockListedAsSymbol(const CadBlockDefinition& definition);

/// Prepares copies of block \p name and its nested blocks from \p library. A named
/// block the drawing already has is left as it is; a clashing anonymous block (`*U3`) is copied
/// under a fresh anonymous name and the references to it are renamed. Returns nullopt when
/// \p name is missing from \p library. The caller can append the result after taking an undo snapshot.
[[nodiscard]] std::optional<std::vector<CadBlockDefinition>> CadBlocksForMarkerImport(
    const std::vector<CadBlockDefinition>& drawingBlocks, const std::vector<CadBlockDefinition>& library,
    const std::string& name);
