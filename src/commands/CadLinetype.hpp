#pragma once

#include <GoSurvey/Document/Linetype.hpp>

#include <string>
#include <vector>

/// Draw with \p defs, the active drawing's own linetypes. Returns whether they changed, in which case whatever
/// was tessellated with the old ones is out of date.
bool CadLinetypeUseDrawing(const std::vector<CadLinetypeDef>& defs);
/// The bundled library, used for names the drawing does not define.
void CadLinetypeUseLibrary(const std::vector<CadLinetypeDef>& defs);
/// The definitions in the text of a .lin file.
std::vector<CadLinetypeDef> CadLinetypeParseLin(const std::string& text);
/// Every linetype that can be chosen, Continuous first: the drawing's, the library's and the built-in ones.
std::vector<std::string> CadLinetypeNames();
/// One repeat of \p name, in pattern units; 0 when it is drawn solid.
double CadLinetypeCycle(const std::string& name);

/// Canonical AutoCAD linetype names used in DXF group 6 (mixed case is accepted by most readers).
bool CadLinetypeNameEqCi(const std::string& a, const std::string& b);

/// Normalize user input to a DXF table name (e.g. "dash" → "DASHED"). Unknown names pass through trimmed.
std::string CadCanonicalLinetypeNameForDxf(const std::string& raw);

/// True for Continuous / ByLayer / ByBlock (no dash tessellation in the viewport).
bool CadLinetypeIsSolidCi(const std::string& name);

/// Tessellate a straight segment into GL_LINES vertex format (7 floats per vertex: xyz + rgba) using a dash
/// pattern in **world units** (already scaled by LTSCALE and viewport heuristics).
void CadTessellateLinetypeSegmentVc(float x0, float y0, float z0, float x1, float y1, float z1,
                                    const std::string& linetypeName, float patternScaleWorld, const float rgba[4],
                                    std::vector<float>* outVerts7);

/// Walk a polyline of points (xy pairs, same z) and emit dashed segments between consecutive vertices.
void CadTessellateLinetypePolylineVc(const float* xy, int nPts, float z, const std::string& linetypeName,
                                    float patternScaleWorld, const float rgba[4], std::vector<float>* outVerts7);

/// The viewport's linetype pattern scale: one pattern unit is this fraction of the view's larger half-extent, so
/// dashes keep their size on screen at every zoom. \p viewHalfExtent in world units gives world units, in pixels
/// gives pixels; the GL scene and the QPainter overlay both use it, so their dashes match.
inline float CadLinetypeViewPatternScale(float viewHalfExtent) {
  constexpr float kPatternUnitsPerHalfView = 0.045f;
  return viewHalfExtent * kPatternUnitsPerHalfView;
}

/// Multi-segment path; when \p closed, includes edge from last point back to first (for circles).
///
/// \param z         elevation for the whole chain — correct for the planar producers (circle, arc,
///                  ellipse), whose geometry carries exactly one Z.
/// \param zPerPt    optional per-point elevations, \p nPts entries, overriding \p z when non-null.
///                  A POLYLINE stores a Z per vertex (REQ-057), so tessellating it against a single
///                  z drew a sloped chain as if it were level; dash endpoints interpolate between
///                  the two vertex elevations so a dashed sloped line rises with its segment
///                  (REQ-058). Null reproduces the flat behaviour exactly.
/// \param clipHalfExtent when > 0, clips non-solid (dashed) chords against the view-relative square
///                  [-clipHalfExtent, +clipHalfExtent]^2 before emitting dashes, advancing the dash
///                  phase analytically across off-screen spans so zooming in on a large dashed curve
///                  never tessellates off-screen dashes.
void CadTessellateLinetypeChainVc(const float* xyPairs, int nPts, float z, bool closed, const std::string& linetypeName,
                                 float patternScaleWorld, const float rgba[4], std::vector<float>* outVerts7,
                                 const float* zPerPt = nullptr, float clipHalfExtent = 0.f);
