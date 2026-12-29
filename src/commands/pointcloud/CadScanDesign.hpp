#pragma once

#include "CadCommands.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/// One object a scan is checked against: a solid, a pipe, a block with solids in it, or a mesh (issue #1953).
struct ScanDesignObject {
  std::uint64_t id = 0;
  std::string name;  ///< "Pipe 4in"
  std::vector<CadSolidPtr> solids;
  std::shared_ptr<const CadMesh> mesh;
  /// Inside its bore counts as inside it, as for a pipe: a scan never shows the bore, and a pipe through a pipe is a clash.
  bool filled = false;
};

/// The objects a scan is checked against, as they were when the check started.
struct ScanDesign {
  std::vector<ScanDesignObject> objects;
  bool everyShown = false;  ///< all that were visible, as none was selected
  double chord = 0.002;     ///< how far the triangles may be off the solids, in drawing units

  /// "3 objects", or the name of the only one.
  [[nodiscard]] std::string text() const;
};

/// The selected solids, pipes, blocks and meshes, or every visible one when none is selected.
[[nodiscard]] ScanDesign ScanDesignShown(AppCommandState& st);
/// The drawing still has every object of \p design in the same place and shape, and shows no other when it was all of them.
[[nodiscard]] bool ScanDesignUnchanged(AppCommandState& st, const ScanDesign& design);
/// Adds the triangles of \p object, in drawing coordinates, ready for a \ref geometry::TriangleTree. False when a part of it
/// could not be made into triangles. Touches nothing but what it is given, so a worker can do it.
[[nodiscard]] bool AddDesignTriangles(const ScanDesignObject& object, double chord, std::vector<double>* vertsXyz,
                                      std::vector<std::uint32_t>* indices);
