#pragma once

#include <cmath>

// ORTHO constraint (REQ-047). When \p ortho is true, snap the point (*x,*y) onto the horizontal or
// vertical line through the anchor ΓÇö whichever axis the cursor is farther along ΓÇö matching AutoCAD's
// ORTHO. When \p ortho is FALSE this is a NO-OP: the point keeps its true position so draw commands
// commit at any angle. That no-op-when-off guarantee is what makes ORTHO disable-able (REQ-047).
// Pure + header-only so the commit and rubber-band paths share one tested implementation.
// Generic over the coordinate type: LINE/POLYLINE drafting runs it in double so a locked axis keeps
// the anchor's exact coordinate (ADR-054); other callers still pass float.
template <class T>
inline void OrthoConstrainPoint(T anchorX, T anchorY, T* x, T* y, bool ortho) {
  if (!ortho || !x || !y)
    return;
  const T dx = *x - anchorX;
  const T dy = *y - anchorY;
  if (std::fabs(dx) >= std::fabs(dy))
    *y = anchorY;  // farther along X ΓåÆ lock to the horizontal through the anchor
  else
    *x = anchorX;  // farther along Y ΓåÆ lock to the vertical through the anchor
}

// Direct-distance entry (REQ-047): the axis unit vector from \p anchor toward \p target, picking the axis
// the target is farther along ΓÇö the same axis choice \ref OrthoConstrainPoint makes. Returns false when the
// target coincides with the anchor (no direction to take a distance along).
//
// BOTH points must be in the SAME coordinate frame. Storage is local (world = local + worldDocumentOrigin),
// so a world-space crosshair must be converted to local before it is passed here: mixing the frames adds the
// document origin to dx only, which pins the result to +X on any drawing with a non-zero origin.
template <class T>
inline bool OrthoUnitTowardPoint(T anchorX, T anchorY, T targetX, T targetY, T* ux, T* uy) {
  if (!ux || !uy)
    return false;
  const T dx = targetX - anchorX;
  const T dy = targetY - anchorY;
  if (std::fabs(dx) < T(1.e-12) && std::fabs(dy) < T(1.e-12))
    return false;
  if (std::fabs(dx) >= std::fabs(dy)) {
    *ux = dx >= T(0) ? T(1) : T(-1);
    *uy = T(0);
  } else {
    *ux = T(0);
    *uy = dy >= T(0) ? T(1) : T(-1);
  }
  return true;
}
