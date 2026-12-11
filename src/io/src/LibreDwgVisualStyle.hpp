#pragma once

#include "CadEntities.hpp"

struct _dwg_struct;

/// Caches VISUALSTYLE handles during R2007+ DWG export (issue #624 / REQ-371). The first style
/// request writes AutoCAD's full stock set (issue #1788); the handles of the three styles GoSurvey
/// uses are kept here, indexed by \ref VisualStyle.
struct DwgExportVisualStyleContext {
  bool enabled = false;
  bool stockStylesWritten = false;
  unsigned long long styleHandles[3] = {};
};

void DwgExportVisualStyleContextInit(DwgExportVisualStyleContext* ctx, bool r2007OrNewer);

/// Read paper-space VIEWPORT visual style (opaque `Dwg_Entity_VIEWPORT*`).
[[nodiscard]] VisualStyle DwgImportVisualStyleFromViewport(_dwg_struct* dwg, const void* viewportEntity);

/// Attach VISUALSTYLE handle to exported paper VIEWPORT (`Dwg_Entity_VIEWPORT*`).
void DwgExportSetPaperViewportVisualStyle(_dwg_struct* dwg, DwgExportVisualStyleContext* ctx,
                                          void* viewportEntity, VisualStyle style);

/// Model-space VPORT table `*Active` visual style (R2007+).
[[nodiscard]] VisualStyle DwgImportModelVisualStyle(_dwg_struct* dwg);
void DwgExportSetModelVisualStyle(_dwg_struct* dwg, DwgExportVisualStyleContext* ctx, VisualStyle style);
