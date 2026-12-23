// Patterned hatch linework (REQ-043), split out of ViewportRenderer.cpp to keep that file inside its
// size budget. The pattern's clipped linework is depth-tested like any other geometry at the hatch's
// elevation. The segments come pre-clipped from the hatch display cache; this pass only colours,
// filters and uploads them, and only when something it reads has changed.
#include <GoSurvey/Renderer/ViewportRenderer.hpp>
#include "ViewportRendererInternal.hpp"
#include <GoSurvey/Document/HatchGeom.hpp>
#include <GoSurvey/Math/ucs.hpp>
#include <GL/glew.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

void MulMat4(const float* a, const float* b, float* out) {
  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 4; ++r) {
      out[c * 4 + r] = a[0 * 4 + r] * b[c * 4 + 0] + a[1 * 4 + r] * b[c * 4 + 1] +
                       a[2 * 4 + r] * b[c * 4 + 2] + a[3 * 4 + r] * b[c * 4 + 3];
    }
  }
}

void TranslateMat(float tx, float ty, float tz, float* m) {
  std::memset(m, 0, sizeof(float) * 16);
  m[0] = m[5] = m[10] = m[15] = 1.f;
  m[12] = tx;
  m[13] = ty;
  m[14] = tz;
}

const CadLayerRow* LookupLayerRowCi(const std::vector<CadLayerRow>* layers, const std::string& layerName) {
  if (!layers)
    return nullptr;
  for (const auto& r : *layers) {
    if (r.name.size() != layerName.size())
      continue;
    bool eq = true;
    for (size_t i = 0; i < r.name.size(); ++i) {
      if (std::tolower(static_cast<unsigned char>(r.name[i])) !=
          std::tolower(static_cast<unsigned char>(layerName[i]))) {
        eq = false;
        break;
      }
    }
    if (eq)
      return &r;
  }
  return nullptr;
}

void ViewportRenderer::ReleaseHatchGpu() {
  if (hatchVbo_) glDeleteBuffers(1, &hatchVbo_);
  if (hatchVao_) glDeleteVertexArrays(1, &hatchVao_);
  hatchVbo_ = hatchVao_ = 0;
  hatchVertCount_ = 0;
  hatchSig_ = 0;
  hatchUpload_.clear();
  hatchUpload_.shrink_to_fit();
}

void ViewportRenderer::DrawSolidFilledRegions(const SolidFillPassInput& in) {
  const CadExtendedGeometryInput* extended = in.extended;
  const std::vector<CadFilledRegion>* filledRegions = in.filledRegions;
  const std::vector<EntityAttributes>* filledRegionAttrs = in.filledRegionAttrs;
  const std::vector<CadLayerRow>* drawingLayers = in.drawingLayers;
  if (!filledRegions || filledRegions->empty())
    return;

  glUseProgram(lineProgram_);
  glUniformMatrix4fv(in.locMvp, 1, GL_FALSE, in.mvp);
  glBindBuffer(GL_ARRAY_BUFFER, vboLines_);
  glBindVertexArray(vaoLines_);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, nullptr);
  glDisable(GL_BLEND);
  glEnable(GL_STENCIL_TEST);
  std::vector<float> fan;
  // Draw order: every opaque fill first, then translucent fills back to front. A blend only mixes with
  // what is already in the frame, so a translucent fill drawn before an opaque one behind it would be
  // painted over; sorting makes the result independent of entity order.
  struct FillOrder { size_t index; bool translucent; double depth; };
  std::vector<FillOrder> fillOrder;
  fillOrder.reserve(filledRegions->size());
  {
    for (size_t fi = 0; fi < filledRegions->size(); ++fi) {
      const CadFilledRegion& fr = (*filledRegions)[fi];
      float alphaRgba[4] = {0.85f, 0.85f, 0.85f, 1.f};
      if (filledRegionAttrs && fi < filledRegionAttrs->size()) {
        const EntityAttributes& attr = (*filledRegionAttrs)[fi];
        const CadLayerRow* lr = LookupLayerRowCi(drawingLayers, attr.layer.empty() ? std::string("0") : attr.layer);
        ResolveEntityRgbaForViewport(attr, lr, 0.85f, 0.85f, 0.85f, alphaRgba);
      }
      double cx = 0., cy = 0., cz = 0.;
      const size_t vertexCount = fr.vertsXyz.size() / 3;
      for (size_t v = 0; v < vertexCount; ++v) {
        cx += fr.vertsXyz[v * 3 + 0];
        cy += fr.vertsXyz[v * 3 + 1];
        cz += fr.vertsXyz[v * 3 + 2];
      }
      if (vertexCount > 0) {
        cx /= static_cast<double>(vertexCount);
        cy /= static_cast<double>(vertexCount);
        cz /= static_cast<double>(vertexCount);
      }
      // Distance along the view direction; larger is farther from the eye.
      const double depth =
          (cx - in.viewAnchorX) * in.camFwdX + (cy - in.viewAnchorY) * in.camFwdY + cz * in.camFwdZ;
      fillOrder.push_back({fi, alphaRgba[3] < 0.999f, depth});
    }
    std::stable_sort(fillOrder.begin(), fillOrder.end(), [](const FillOrder& a, const FillOrder& b) {
      if (a.translucent != b.translucent) return !a.translucent;
      return a.translucent && a.depth > b.depth;
    });
  }
  for (const FillOrder& order : fillOrder) {
    const size_t fi = order.index;
    const CadFilledRegion& fr = (*filledRegions)[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)  // < 3 vertices × 3 floats
      continue;
    if (!fr.isSolid())
      continue;  // line-pattern hatches are drawn as clipped lines in the viewport overlay (REQ-043)
    // REQ-084 (d): a fill isolated out is not drawn.
    if (filledRegionAttrs && fi < filledRegionAttrs->size() &&
        CadEntityIdHidden(extended ? extended->hiddenEntityIds : nullptr, (*filledRegionAttrs)[fi].id))
      continue;
    if (!CadAnnotativeVisibleAtActiveScale(
            fr.annotative, fr.annotativeVisibleScaleNames,
            extended ? extended->annotationScales : nullptr,
            extended ? extended->currentAnnotationScaleIndex : -1,
            extended ? extended->annotativeViewport : nullptr,
            extended ? extended->drawingModelUnitsPerPlottedInch : 0.f))
      continue;
    fan.clear();
    double mnx = 1e300, mxx = -1e300, mny = 1e300, mxy = -1e300;
    // The stencil cover quad spans the region's XY bounds and so needs one elevation; a filled
    // region is planar in practice, so the mean vertex Z is that plane and is exact whenever the
    // loops share an elevation (REQ-058).
    double zSum = 0.;
    int zCount = 0;
    auto vx = [&](int p) { return fr.vertsXyz[static_cast<size_t>(p) * 3 + 0]; };
    auto vy = [&](int p) { return fr.vertsXyz[static_cast<size_t>(p) * 3 + 1]; };
    auto vz = [&](int p) { return fr.vertsXyz[static_cast<size_t>(p) * 3 + 2]; };
    for (size_t li = 0; li < fr.loopStart.size(); ++li) {
      const int begin = fr.loopStart[li];
      const int cnt = fr.loopCount(li);
      if (cnt < 3)
        continue;
      for (int v = 1; v + 1 < cnt; ++v) {
        fan.push_back(static_cast<float>(vx(begin) - in.viewAnchorX));
        fan.push_back(static_cast<float>(vy(begin) - in.viewAnchorY));
        fan.push_back(static_cast<float>(vz(begin)));
        fan.push_back(static_cast<float>(vx(begin + v) - in.viewAnchorX));
        fan.push_back(static_cast<float>(vy(begin + v) - in.viewAnchorY));
        fan.push_back(static_cast<float>(vz(begin + v)));
        fan.push_back(static_cast<float>(vx(begin + v + 1) - in.viewAnchorX));
        fan.push_back(static_cast<float>(vy(begin + v + 1) - in.viewAnchorY));
        fan.push_back(static_cast<float>(vz(begin + v + 1)));
      }
      for (int v = 0; v < cnt; ++v) {
        mnx = std::min(mnx, static_cast<double>(vx(begin + v)));
        mxx = std::max(mxx, static_cast<double>(vx(begin + v)));
        mny = std::min(mny, static_cast<double>(vy(begin + v)));
        mxy = std::max(mxy, static_cast<double>(vy(begin + v)));
        zSum += static_cast<double>(vz(begin + v));
        ++zCount;
      }
    }
    if (fan.empty())
      continue;
    // Pass 1: parity into stencil (no color write).
    //
    // Depth WRITES are off for this pass even when depth testing is on (REQ-064). The fan covers
    // the whole loop including area that even-odd parity will subtract — the holes in a hatch with
    // islands — so letting it write depth would occlude geometry seen through those holes. Only
    // pass 2, which the stencil confines to the region's true area, writes depth.
    const GLboolean wantDepthWrite = in.depthOn ? GL_TRUE : GL_FALSE;
    glDepthMask(GL_FALSE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glStencilFunc(GL_ALWAYS, 0, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fan.size() * sizeof(float)), fan.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fan.size() / 3));
    glDepthMask(wantDepthWrite);
    // Pass 2: fill the odd-parity region, resetting stencil to 0 as the covering quad draws.
    float rgba[4] = {0.85f, 0.85f, 0.85f, 1.f};
    if (filledRegionAttrs && fi < filledRegionAttrs->size()) {
      const EntityAttributes& attr = (*filledRegionAttrs)[fi];
      const CadLayerRow* lr = LookupLayerRowCi(drawingLayers, attr.layer.empty() ? std::string("0") : attr.layer);
      ResolveEntityRgbaForViewport(attr, lr, 0.85f, 0.85f, 0.85f, rgba);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_NOTEQUAL, 0, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_ZERO);
    // Entity / layer transparency: the stencil confines the cover quad to each pixel once, so a plain
    // alpha blend is exact. A see-through fill must not write depth, or it hides what lies behind it.
    const bool translucent = rgba[3] < 0.999f;
    if (translucent) {
      glEnable(GL_BLEND);
      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      glDepthMask(GL_FALSE);
    }
    const float qx0 = static_cast<float>(mnx - in.viewAnchorX), qy0 = static_cast<float>(mny - in.viewAnchorY);
    const float qx1 = static_cast<float>(mxx - in.viewAnchorX), qy1 = static_cast<float>(mxy - in.viewAnchorY);
    const float qz = (zCount > 0) ? static_cast<float>(zSum / static_cast<double>(zCount)) : 0.f;
    // The cover quad, corner by corner (view-relative). A flat hatch covers its plan bounds at its
    // elevation; a tilted one (issue #1700) its bounds in its own plane, lifted back into the plane.
    float cq[4][3] = {{qx0, qy0, qz}, {qx1, qy0, qz}, {qx1, qy1, qz}, {qx0, qy1, qz}};
    float qn[3] = {0.f, 0.f, 1.f};
    ucs::Ucs ocs;
    if (!hatchgeom::IsFlat(fr) && hatchgeom::Ocs(fr, &ocs)) {
      double omnx = 1e300, omxx = -1e300, omny = 1e300, omxy = -1e300;
      for (std::size_t k = 0; k + 2 < fr.vertsXyz.size(); k += 3) {
        const ucs::Point2D q = ucs::WorldToPlane(ocs, {fr.vertsXyz[k], fr.vertsXyz[k + 1], fr.vertsXyz[k + 2]});
        omnx = std::min(omnx, q.x); omxx = std::max(omxx, q.x);
        omny = std::min(omny, q.y); omxy = std::max(omxy, q.y);
      }
      const double ox[4] = {omnx, omxx, omxx, omnx}, oy[4] = {omny, omny, omxy, omxy};
      for (int k = 0; k < 4; ++k) {
        const ray3d::Vec3 w = ucs::PlaneToWorld(ocs, {ox[k], oy[k]});
        cq[k][0] = static_cast<float>(w.x - in.viewAnchorX);
        cq[k][1] = static_cast<float>(w.y - in.viewAnchorY);
        cq[k][2] = static_cast<float>(w.z);
      }
      qn[0] = static_cast<float>(fr.nx); qn[1] = static_cast<float>(fr.ny); qn[2] = static_cast<float>(fr.nz);
    }

    if (in.shadeSurfaces) {
      // Shaded: the same stencil-confined quad, through the lit program. A filled region is
      // planar and parallel to XY (ADR-025), so its normal is +Z — which is why this dims as the
      // view orbits toward edge-on, and is the visible proof that lighting is live before REQ-063
      // brings surfaces with varied normals.
      const int tri[6] = {0, 1, 2, 0, 2, 3};
      float sq[36];
      for (int t = 0; t < 6; ++t) {
        const float* q = cq[tri[t]];
        const float v[6] = {q[0], q[1], q[2], qn[0], qn[1], qn[2]};
        std::copy(v, v + 6, sq + t * 6);
      }
      glUseProgram(shadedProgram_);
      glUniformMatrix4fv(glGetUniformLocation(shadedProgram_, "uMVP"), 1, GL_FALSE, in.mvp);
      glUniform4f(glGetUniformLocation(shadedProgram_, "uColor"), rgba[0], rgba[1], rgba[2], rgba[3]);
      glUniform3f(glGetUniformLocation(shadedProgram_, "uViewDir"), static_cast<float>(in.camFwdX),
                  static_cast<float>(in.camFwdY), static_cast<float>(in.camFwdZ));
      glUniform1f(glGetUniformLocation(shadedProgram_, "uAmbient"), in.shadedAmbient);
      glBindVertexArray(vaoShaded_);
      glBindBuffer(GL_ARRAY_BUFFER, vboShaded_);
      glBufferData(GL_ARRAY_BUFFER, sizeof(sq), sq, GL_STREAM_DRAW);
      glDrawArrays(GL_TRIANGLES, 0, 6);
      // Back to the flat program and its buffer for the next region's parity pass.
      glUseProgram(lineProgram_);
      glUniformMatrix4fv(in.locMvp, 1, GL_FALSE, in.mvp);
      glBindBuffer(GL_ARRAY_BUFFER, vboLines_);
      glBindVertexArray(vaoLines_);
      glEnableVertexAttribArray(0);
      glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(float) * 3, nullptr);
    } else {
      glUniform4f(in.locCol, rgba[0], rgba[1], rgba[2], rgba[3]);
      const int tri[6] = {0, 1, 2, 0, 2, 3};
      float quad[18];
      for (int t = 0; t < 6; ++t)
        std::copy(cq[tri[t]], cq[tri[t]] + 3, quad + t * 3);
      glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
      glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    if (translucent) {
      glDisable(GL_BLEND);
      glDepthMask(wantDepthWrite);
    }
  }
  glDisable(GL_STENCIL_TEST);
  glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glBindVertexArray(0);
}

void ViewportRenderer::RefreshBlockFills(const CadExtendedGeometryInput& extended,
                                         const std::vector<CadLayerRow>* drawingLayers,
                                         const std::vector<std::string>& frozenLayers, std::uint32_t revision) {
  const double scale = AnnotativeDisplayScaleFactor(extended.annotativeViewport, extended.drawingModelUnitsPerPlottedInch,
                                                    extended.annotationScales, extended.currentAnnotationScaleIndex);
  const std::string scaleName = CadActiveAnnotationScaleName(extended.annotationScales, extended.currentAnnotationScaleIndex,
                                                             extended.annotativeViewport,
                                                             extended.drawingModelUnitsPerPlottedInch);
  constexpr std::size_t kMaxSets = 32;
  if (revision != blockFillRevision_ || blockFillSets_.size() > kMaxSets)
    blockFillSets_.clear();
  blockFillRevision_ = revision;
  const auto kept = std::find_if(blockFillSets_.begin(), blockFillSets_.end(), [&](const BlockFills& set) {
    return set.annotationScale == scale && set.scaleName == scaleName && set.frozenLayers == frozenLayers;
  });
  blockFillSet_ = static_cast<std::size_t>(kept - blockFillSets_.begin());
  if (kept != blockFillSets_.end())
    return;
  BlockFills& set = blockFillSets_.emplace_back();
  set.frozenLayers = frozenLayers;
  set.annotationScale = scale;
  set.scaleName = scaleName;
  set.patterns.revision = ++blockFillSerial_;
  if (std::none_of(extended.blockDefs->begin(), extended.blockDefs->end(),
                   [](const CadBlockDefinition& def) { return !def.content.cadFilledRegions.empty(); }))
    return;
  const auto row = [&](const std::string& layer) {
    return LookupLayerRowCi(drawingLayers, layer.empty() ? std::string("0") : layer);
  };
  std::vector<CadFilledRegion> fills;
  std::vector<EntityAttributes> attrs;
  for (std::size_t bi = 0; bi < extended.blockRefs->size(); ++bi) {
    const CadBlockRef& ref = (*extended.blockRefs)[bi];
    const EntityAttributes insert = extended.blockRefAttrs && bi < extended.blockRefAttrs->size()
                                        ? (*extended.blockRefAttrs)[bi] : EntityAttributes{};
    // An insert on a frozen layer hides its whole block, as for its linework.
    if (const CadLayerRow* layer = row(insert.layer); layer != nullptr && layer->frozen)
      continue;
    if (!CadAnnotativeVisibleAtActiveScale(ref.annotative, ref.annotativeVisibleScaleNames, extended.annotationScales,
                                           extended.currentAnnotationScaleIndex, extended.annotativeViewport,
                                           extended.drawingModelUnitsPerPlottedInch))
      continue;
    fills.clear();
    attrs.clear();
    CadBlockCollectWorldFills(*extended.blockDefs,
                              extended.drawingModelUnitsPerPlottedInch > 0.f
                                  ? CadBlockRefForAnnotativeDisplay(ref, extended.annotativeViewport,
                                                                    extended.drawingModelUnitsPerPlottedInch,
                                                                    extended.annotationScales,
                                                                    extended.currentAnnotationScaleIndex)
                                  : ref,
                              insert, &fills, &attrs);
    for (std::size_t i = 0; i < fills.size(); ++i) {
      const CadLayerRow* layer = row(attrs[i].layer);
      if (layer != nullptr && (!layer->on || layer->frozen))
        continue;
      std::vector<double>& lines = set.patterns.segments.emplace_back();
      if (!fills[i].isSolid() && extended.hatchPatternLibrary != nullptr)
        hatchpattern::BuildLines(*extended.hatchPatternLibrary, fills[i], &lines);
      set.regions.push_back(std::move(fills[i]));
      set.attrs.push_back(std::move(attrs[i]));
    }
  }
}

void ViewportRenderer::DrawHatchPatterns(const HatchPassInput& in) {
  const CadExtendedGeometryInput* extended = in.extended;
  const double panX = in.panX, panY = in.panY;
  // The drawing's own hatches, then the ones its block inserts place.
  struct Source {
    const CadHatchDisplayGeometry* display;
    const std::vector<CadFilledRegion>* regions;
    const std::vector<EntityAttributes>* attrs;
  };
  std::vector<Source> sources;
  if (extended && extended->hatchDisplay && in.filledRegions &&
      extended->hatchDisplay->segments.size() == in.filledRegions->size())
    sources.push_back({extended->hatchDisplay, in.filledRegions, in.filledRegionAttrs});
  if (extended && extended->blockRefs && extended->blockDefs) {
    const BlockFills& set = blockFillSets_[blockFillSet_];
    sources.push_back({&set.patterns, &set.regions, &set.attrs});
  }
  if (!sources.empty()) {
    // What the buffer depends on beyond the geometry revision: which hatches show, and in what colour.
    struct HatchDraw { const std::vector<double>* segments; float rgba[4]; };
    std::vector<HatchDraw> draws;
    std::uint64_t sig = 1469598103934665603ull;
    const auto mix = [&sig](const void* data, std::size_t size) {
      const auto* bytes = static_cast<const unsigned char*>(data);
      for (std::size_t b = 0; b < size; ++b) { sig ^= bytes[b]; sig *= 1099511628211ull; }
    };
    for (const Source& source : sources) {
      mix(&source.display->revision, sizeof(source.display->revision));
      for (std::size_t fi = 0; fi < source.regions->size(); ++fi) {
        const std::vector<double>& segments = source.display->segments[fi];
        if (segments.size() < 6)
          continue;
        const CadFilledRegion& fr = (*source.regions)[fi];
        EntityAttributes attr{};
        if (source.attrs && fi < source.attrs->size())
          attr = (*source.attrs)[fi];
        if (CadEntityIdHidden(extended->hiddenEntityIds, attr.id))
          continue;
        const CadLayerRow* lr = LookupLayerRowCi(in.drawingLayers, attr.layer.empty() ? std::string("0") : attr.layer);
        if (lr && (!lr->on || lr->frozen))
          continue;
        if (extended->viewportFrozenLayers != nullptr &&
            std::find(extended->viewportFrozenLayers->begin(), extended->viewportFrozenLayers->end(), attr.layer) !=
                extended->viewportFrozenLayers->end())
          continue;
        if (!CadAnnotativeVisibleAtActiveScale(fr.annotative, fr.annotativeVisibleScaleNames, extended->annotationScales,
                                               extended->currentAnnotationScaleIndex, extended->annotativeViewport,
                                               extended->drawingModelUnitsPerPlottedInch))
          continue;
        HatchDraw draw{&segments, {0.85f, 0.85f, 0.85f, 1.f}};
        ResolveEntityRgbaForViewport(attr, lr, 0.85f, 0.85f, 0.85f, draw.rgba);
        mix(&fi, sizeof(fi));
        mix(draw.rgba, sizeof(draw.rgba));
        draws.push_back(draw);
      }
    }
    const double hatchDriftBudget = std::max(in.halfHd * 0.5, 1.e-12);
    const bool anchorDrifted = std::fabs(panX - hatchAnchorX_) > hatchDriftBudget ||
                               std::fabs(panY - hatchAnchorY_) > hatchDriftBudget;
    if (sig != hatchSig_ || anchorDrifted || !hatchVbo_) {
      if (!hatchVao_) {
        glGenVertexArrays(1, &hatchVao_);
        glGenBuffers(1, &hatchVbo_);
        glBindVertexArray(hatchVao_);
        glBindBuffer(GL_ARRAY_BUFFER, hatchVbo_);
        const GLsizei stride = static_cast<GLsizei>(7 * sizeof(float));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(sizeof(float) * 3));
      }
      hatchUpload_.clear();
      for (const HatchDraw& draw : draws) {
        const std::vector<double>& segs = *draw.segments;
        // x,y,z per point, two points per segment, in the hatch's own plane (issue #1700): every
        // point is one GL_LINES vertex.
        for (std::size_t s = 0; s + 2 < segs.size(); s += 3) {
          float rx = 0.f, ry = 0.f;
          WorldToViewRelativeFloat(segs[s], segs[s + 1], panX, panY, &rx, &ry);
          hatchUpload_.insert(hatchUpload_.end(), {rx, ry, static_cast<float>(segs[s + 2]), draw.rgba[0], draw.rgba[1],
                                                   draw.rgba[2], draw.rgba[3]});
        }
      }
      hatchVertCount_ = static_cast<int>(hatchUpload_.size() / 7);
      glBindVertexArray(hatchVao_);
      glBindBuffer(GL_ARRAY_BUFFER, hatchVbo_);
      glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(hatchUpload_.size() * sizeof(float)),
                   hatchUpload_.empty() ? nullptr : hatchUpload_.data(), GL_STATIC_DRAW);
      hatchSig_ = sig;
      hatchAnchorX_ = panX;
      hatchAnchorY_ = panY;
    }
    if (hatchVertCount_ > 0) {
      in.depthForGeometry();
      glEnable(GL_BLEND);
      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      glUseProgram(vcLineProgram_);
      float hatchModel[16];
      TranslateMat(static_cast<float>(hatchAnchorX_ - panX), static_cast<float>(hatchAnchorY_ - panY), -in.panZf, hatchModel);
      float hatchMvp[16];
      MulMat4(in.projRot, hatchModel, hatchMvp);
      glUniformMatrix4fv(glGetUniformLocation(vcLineProgram_, "uMVP"), 1, GL_FALSE, hatchMvp);
      in.setVcLineClipAnchor(hatchAnchorX_, hatchAnchorY_);
      SetLineWidth(in.lineWidth);
      // Pattern lines lie exactly in their hatch's plane, coplanar with the solid fill, the grid and any
      // linework drawn on it; under a depth style that tie z-fights into flickering dashes. A hair of depth
      // range pulls them toward the eye (lines take no polygon offset), still hidden by anything truly in front.
      if (in.depthOn) glDepthRange(0.0, 0.99995);
      glBindVertexArray(hatchVao_);
      DrawLines(0, hatchVertCount_);
      glBindVertexArray(0);
      if (in.depthOn) glDepthRange(0.0, 1.0);
      in.setVcLineClipAnchor(in.viewAnchorX, in.viewAnchorY);
    }
  } else if (hatchVbo_) {
    ReleaseHatchGpu();
  }
}
