#pragma once

#include "DxfColors.hpp"  // the stored forms and their index and true-color values

#include <cstdint>
#include <string>
#include <string_view>

/// AutoCAD-style colour storage helpers. Canonical index colours are stored as
/// `"ACI:N"` (N = 1..255). True colour stays `"#RRGGBB"`. `"ByLayer"` /
/// `"ByBlock"` are unchanged. Legacy palette names (`Red`, `White`, …) still
/// parse for older drawings.

/// Index color 7 (or "White"), which shows black on paper; a true-color white stays white.
[[nodiscard]] bool CadColorIsPaperBlack(const std::string& storage);
/// A colour as a user types it at a prompt (CHPROP, REQ-356): `ByLayer` / `ByBlock` (any case), an
/// index `1`..`255`, a colour name (`red`, `Blue`, ...) or `#RRGGBB`. Writes the storage string and
/// returns true; false (and \p out untouched) for anything else, an index out of range included.
[[nodiscard]] bool CadColorStorageFromTyped(std::string_view typed, std::string* out);

/// User-facing label: `"Color 7"`, `"By Layer"`, `"By Block"`.
[[nodiscard]] std::string CadColorDisplayLabel(const std::string& storage);

/// Resolve storage to linear RGB in 0..1 (ignores transparency).
void CadColorResolveRgb(const std::string& storage, float defaultR, float defaultG, float defaultB,
                        float* outRgb3);

/// Effective colour for an entity attribute, resolving ByLayer through \p layerColor.
[[nodiscard]] std::string CadColorEffectiveStorage(const std::string& entityColor,
                                                   const std::string& layerColor);

/// Quick Select / filter equality: same canonical storage or same ACI index.
[[nodiscard]] bool CadColorStorageMatches(const std::string& a, const std::string& b);
