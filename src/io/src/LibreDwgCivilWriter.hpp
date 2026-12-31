#pragma once

#include "LibreDwgCivil.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace alignment {
class Alignment;
}

struct _dwg_struct;
typedef struct _dwg_struct Dwg_Data;
struct _dwg_object_BLOCK_HEADER;
typedef struct _dwg_object_BLOCK_HEADER Dwg_Object_BLOCK_HEADER;

namespace libredwgcivil {

struct NativeCogoPointInput {
  int number = 0;
  double worldX = 0.0;
  double worldY = 0.0;
  double worldZ = 0.0;
  std::string rawDescription;
  std::string styleName;
  std::string labelStyleName;
  bool labelVisible = true;
  uint64_t layerHandle = 0;
  uint64_t ltypeHandle = 0;
  uint64_t plotStyleHandle = 0;
};

struct NativeTinSurfaceInput {
  std::string_view name;
  const double* vertsXyz = nullptr;
  std::size_t vertCount = 0;
  const uint32_t* indices = nullptr;
  std::size_t indexCount = 0;
  double originX = 0.0;
  double originY = 0.0;
  uint64_t layerHandle = 0;
  uint64_t ltypeHandle = 0;
  uint64_t plotStyleHandle = 0;
};

/// Decodes the embedded primed Civil 3D R2018 seed DWG directly from memory.
/// Caller owns the returned Dwg_Data* (free with dwg_free + std::free).
[[nodiscard]] Dwg_Data* LoadNativeCivil3dSeedDwg();

/// Returns true if \p dwg carries the primed Civil 3D object classes/managers needed for native export.
[[nodiscard]] bool HasNativeCivil3dSeed(const Dwg_Data* dwg);

/// Writes COGO points as native Civil 3D AECC_COGO_POINT entities registered in
/// AECC_POINT_NODE and the _All Points AECC_POINT_PG. Returns count written (0 on failure).
/// When non-null, \p outPointHandles receives (inputIndex, entityHandle) for every emitted entity.
std::size_t WriteNativeCivil3dCogoPoints(
    Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
    const std::vector<NativeCogoPointInput>& inputPoints,
    std::vector<std::string>& log,
    std::vector<std::pair<std::size_t, uint64_t>>* outPointHandles = nullptr);

/// Writes one triangulated TIN surface as a native Civil 3D AECC_TIN_SURFACE entity.
[[nodiscard]] bool WriteNativeCivil3dTinSurface(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                                const NativeTinSurfaceInput& surface,
                                                uint32_t uniqueIndex,
                                                uint64_t* outEntityHandle = nullptr);

/// Writes one alignment as a native Civil 3D AECC_ALIGNMENT entity.
[[nodiscard]] bool WriteNativeCivil3dAlignment(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                               const alignment::Alignment& al,
                                               double originX, double originY,
                                               uint64_t layerHandle, uint32_t uniqueIndex,
                                               uint64_t* outEntityHandle = nullptr);

/// Writes one feature line as a native siteless Civil 3D AECC_FEATURE_LINE +
/// AECC_FEATURE_STYLE pair.
[[nodiscard]] bool WriteNativeCivil3dFeatureLine(Dwg_Data* dwg, Dwg_Object_BLOCK_HEADER* hdr,
                                                 const FeatureLineRecord& record,
                                                 std::string_view name,
                                                 std::string_view description,
                                                 uint64_t layerHandle, uint32_t uniqueIndex,
                                                 uint64_t* outEntityHandle = nullptr,
                                                 uint64_t ltypeHandle = 0,
                                                 uint64_t plotStyleHandle = 0);

}  // namespace libredwgcivil
