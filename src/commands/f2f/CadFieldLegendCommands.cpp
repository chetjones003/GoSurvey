#include "f2f/CadFieldLegendCommands.hpp"

#include "CadCommandsInternal.hpp"

#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Document/cadblock.hpp>
#include <GoSurvey/Survey/FieldLegend.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

constexpr double kLegendPi = 3.14159265358979323846;
constexpr int kMtextMiddleLeft = 4;
constexpr int kMtextMiddleCenter = 5;

std::string LegendUpper(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (unsigned char c : sv) out.push_back(static_cast<char>(std::toupper(c)));
  return out;
}

bool LegendLayerLooksBoundary(std::string_view layer) {
  const std::string up = LegendUpper(layer);
  return up.find("PROP") != std::string::npos || up.find("BNDY") != std::string::npos ||
         up.find("BNDR") != std::string::npos || up.find("BOUNDARY") != std::string::npos ||
         up.find("ROW") != std::string::npos || up.find("PARCEL") != std::string::npos;
}

bool ParseLegendDouble(const std::string& s, double* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

const SurfaceStyle* ResolveStyleForSurface(const AppCommandState& st, const CadSurface& surf) {
  for (const SurfaceStyle& ss : st.drawing.surfaceStyles) {
    if (!surf.styleName.empty() && f2f::CodeEqualsIgnoreCase(ss.name, surf.styleName)) return &ss;
  }
  return st.drawing.surfaceStyles.empty() ? nullptr : &st.drawing.surfaceStyles.front();
}

void ComputeBlockLocalBounds(const std::vector<CadBlockDefinition>& defs,
                             const CadBlockDefinition& def,
                             bool* haveBounds,
                             double* minX, double* minY, double* maxX, double* maxY,
                             int depth = 0) {
  if (depth > 4) return;
  auto grow = [&](double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    if (!*haveBounds) {
      *minX = *maxX = x;
      *minY = *maxY = y;
      *haveBounds = true;
    } else {
      *minX = std::min(*minX, x);
      *maxX = std::max(*maxX, x);
      *minY = std::min(*minY, y);
      *maxY = std::max(*maxY, y);
    }
  };
  const auto& c = def.content;
  for (std::size_t i = 0; i + 2u < c.userLinesFlat.size(); i += 3u) {
    grow(c.userLinesFlat[i], c.userLinesFlat[i + 1u]);
  }
  for (std::size_t i = 0; i + 2u < c.userPolylineVerts.size(); i += 3u) {
    grow(c.userPolylineVerts[i], c.userPolylineVerts[i + 1u]);
  }
  for (std::size_t i = 0; i + 3u < c.userCirclesCxCyZR.size(); i += 4u) {
    const double cx = c.userCirclesCxCyZR[i];
    const double cy = c.userCirclesCxCyZR[i + 1u];
    const double r = std::fabs(c.userCirclesCxCyZR[i + 3u]);
    grow(cx - r, cy - r);
    grow(cx + r, cy + r);
  }
  for (const CadArc& a : c.userArcs) {
    const double r = std::fabs(a.r);
    grow(a.cx - r, a.cy - r);
    grow(a.cx + r, a.cy + r);
  }
  for (const CadBlockNested& n : c.nested) {
    if (f2f::CodeEqualsIgnoreCase(n.defName, def.name)) continue;
    const int childIdx = CadBlockFindDef(defs, n.defName);
    if (childIdx < 0) continue;
    bool chHave = false;
    double cMinX = 0, cMinY = 0, cMaxX = 0, cMaxY = 0;
    ComputeBlockLocalBounds(defs, defs[static_cast<std::size_t>(childIdx)], &chHave,
                            &cMinX, &cMinY, &cMaxX, &cMaxY, depth + 1);
    if (chHave) {
      const double sx = std::fabs(n.xf.sx);
      const double sy = std::fabs(n.xf.sy);
      grow(n.xf.x + cMinX * sx, n.xf.y + cMinY * sy);
      grow(n.xf.x + cMaxX * sx, n.xf.y + cMaxY * sy);
    }
  }
}

void AddBlockLine(CadBlockDefinition& def, double x0, double y0, double x1, double y1,
                  const EntityAttributes& attr) {
  def.content.userLinesFlat.insert(def.content.userLinesFlat.end(), {x0, y0, 0.0, x1, y1, 0.0});
  def.content.userLineAttrs.push_back(attr);
  def.content.lineVis.emplace_back();
}

void AddBlockCircle(CadBlockDefinition& def, double cx, double cy, double r,
                    const EntityAttributes& attr) {
  def.content.userCirclesCxCyZR.insert(def.content.userCirclesCxCyZR.end(), {cx, cy, 0.0, r});
  def.content.userCircleAttrs.push_back(attr);
  def.content.userCircleNormals.insert(def.content.userCircleNormals.end(), {0.0f, 0.0f, 1.0f});
  def.content.circleVis.emplace_back();
}

void AddBlockMtext(CadBlockDefinition& def, const std::string& text,
                   double insX, double insY, double localHeightIn,
                   double frameWidthIn, double frameHeightIn,
                   int attach, double mup, const std::string& fontFamily,
                   const EntityAttributes& attr) {
  CadAnnotation a;
  a.kind = CadAnnotation::Kind::Mtext;
  a.text = text;
  a.insX = insX;
  a.insY = insY;
  a.insZ = 0.0;
  a.rotationRad = 0.0;
  a.mtextAttach = attach;
  a.plottedHeightInches = localHeightIn / std::max(mup, 1.0e-6);
  a.fontFamily = fontFamily;
  CadMtextPlaceFrame(a, std::max(frameWidthIn, 0.25), std::max(frameHeightIn, localHeightIn * 1.2));
  def.content.cadAnnotations.push_back(std::move(a));
  def.content.cadAnnotationAttrs.push_back(attr);
}

void DrawStyledLineSample(CadBlockDefinition& def, double x0, double x1, double y,
                          const EntityAttributes& attr) {
  const std::string lt = LegendUpper(attr.linetype);
  const double span = x1 - x0;
  if (span <= 1e-6) return;

  if (lt.find("PHANTOM") != std::string::npos) {
    // Long - short - short - long
    AddBlockLine(def, x0, y, x0 + span * 0.34, y, attr);
    AddBlockLine(def, x0 + span * 0.42, y, x0 + span * 0.50, y, attr);
    AddBlockLine(def, x0 + span * 0.56, y, x0 + span * 0.64, y, attr);
    AddBlockLine(def, x0 + span * 0.72, y, x1, y, attr);
  } else if (lt.find("CENTER") != std::string::npos || lt.find("CTR") != std::string::npos) {
    // Long - short - long
    AddBlockLine(def, x0, y, x0 + span * 0.36, y, attr);
    AddBlockLine(def, x0 + span * 0.44, y, x0 + span * 0.56, y, attr);
    AddBlockLine(def, x0 + span * 0.64, y, x1, y, attr);
  } else if (lt.find("DASH") != std::string::npos || lt.find("HID") != std::string::npos) {
    // Three clean dashes
    AddBlockLine(def, x0, y, x0 + span * 0.27, y, attr);
    AddBlockLine(def, x0 + span * 0.365, y, x0 + span * 0.635, y, attr);
    AddBlockLine(def, x0 + span * 0.73, y, x1, y, attr);
  } else if (lt.find("DOT") != std::string::npos) {
    for (int k = 0; k < 5; ++k) {
      const double cx = x0 + span * (0.08 + 0.21 * static_cast<double>(k));
      AddBlockLine(def, cx - 0.015, y, cx + 0.015, y, attr);
    }
  } else if (lt.find("FENCE") != std::string::npos || lt.find("FNC") != std::string::npos) {
    AddBlockLine(def, x0, y, x1, y, attr);
    for (double frac : {0.25, 0.75}) {
      const double cx = x0 + span * frac;
      AddBlockLine(def, cx - 0.03, y - 0.03, cx + 0.03, y + 0.03, attr);
      AddBlockLine(def, cx - 0.03, y + 0.03, cx + 0.03, y - 0.03, attr);
    }
  } else {
    AddBlockLine(def, x0, y, x1, y, attr);
  }
}

void DrawFallbackSymbolGlyph(CadBlockDefinition& def, const f2f::LegendEntry& entry,
                             double cx, double cy, const EntityAttributes& attr) {
  if (entry.category == f2f::LegendCategory::Trees) {
    AddBlockCircle(def, cx, cy, 0.024, attr);
    const bool conifer = (LegendUpper(entry.blockName).find("CONIFER") != std::string::npos);
    const int pts = conifer ? 12 : 16;
    for (int i = 0; i < pts; ++i) {
      const double a0 = (2.0 * kLegendPi * i) / pts;
      const double a1 = (2.0 * kLegendPi * (i + 1)) / pts;
      const double r0 = conifer ? ((i % 2 == 0) ? 0.085 : 0.042) : (0.068 + 0.014 * std::sin(8.0 * a0));
      const double r1 = conifer ? (((i + 1) % 2 == 0) ? 0.085 : 0.042) : (0.068 + 0.014 * std::sin(8.0 * a1));
      AddBlockLine(def, cx + r0 * std::cos(a0), cy + r0 * std::sin(a0),
                   cx + r1 * std::cos(a1), cy + r1 * std::sin(a1), attr);
    }
  } else if (LegendUpper(entry.blockName).find("UTIL_CB") != std::string::npos) {
    const double h = 0.072;
    AddBlockLine(def, cx - h, cy - h, cx + h, cy - h, attr);
    AddBlockLine(def, cx + h, cy - h, cx + h, cy + h, attr);
    AddBlockLine(def, cx + h, cy + h, cx - h, cy + h, attr);
    AddBlockLine(def, cx - h, cy + h, cx - h, cy - h, attr);
    AddBlockLine(def, cx - h * 0.6, cy - h * 0.35, cx + h * 0.6, cy - h * 0.35, attr);
    AddBlockLine(def, cx - h * 0.6, cy + h * 0.35, cx + h * 0.6, cy + h * 0.35, attr);
  } else if (entry.category == f2f::LegendCategory::Utilities) {
    const double r = 0.072;
    AddBlockCircle(def, cx, cy, r, attr);
    AddBlockLine(def, cx - r * 0.7, cy, cx + r * 0.7, cy, attr);
    AddBlockLine(def, cx, cy - r * 0.7, cx, cy + r * 0.7, attr);
  } else {
    // Crisp point/symbol marker: circle + X crosshair.
    const double r = 0.055;
    AddBlockCircle(def, cx, cy, r * 0.72, attr);
    AddBlockLine(def, cx - r, cy - r, cx + r, cy + r, attr);
    AddBlockLine(def, cx - r, cy + r, cx + r, cy - r, attr);
  }
}

CadBlockDefinition BuildAutoLegendBlockDefinition(const AppCommandState& st,
                                                  const f2f::DrawingLegendOptions& options,
                                                  const std::vector<f2f::LegendEntry>& entries,
                                                  double* outWidthIn,
                                                  double* outHeightIn) {
  CadBlockDefinition def;
  def.name = kAutoLegendBlockName;
  def.units = "inches";
  def.description = "Automatic Field-to-Finish drawing legend (issue #1871)";

  const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1.0e-6);
  std::string fontFamily;
  if (const TextStyle* ts = ActiveTextStyle(st)) fontFamily = ts->fontFamily;

  struct VisualRow {
    bool isHeader = false;
    std::string headerText;
    std::size_t entryIdx = 0;
  };
  std::vector<VisualRow> visualRows;
  if (entries.empty()) {
    visualRows.push_back({true, "(No active codes in drawing)", 0});
  } else {
    bool havePrevCat = false;
    f2f::LegendCategory prevCat = f2f::LegendCategory::Symbols;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (options.sortOrder == f2f::LegendSortOrder::ByCategory && options.showCategoryHeaders &&
          (!havePrevCat || entries[i].category != prevCat)) {
        visualRows.push_back({true, LegendUpper(f2f::LegendCategoryLabel(entries[i].category)), 0});
        prevCat = entries[i].category;
        havePrevCat = true;
      }
      visualRows.push_back({false, {}, i});
    }
  }

  const int cols = std::clamp(options.columns, 1, 4);
  std::vector<std::vector<VisualRow>> colBuckets(static_cast<std::size_t>(cols));
  if (cols == 1 || visualRows.size() <= 1u) {
    colBuckets[0] = visualRows;
  } else {
    const std::size_t targetPerCol = (visualRows.size() + static_cast<std::size_t>(cols) - 1u) /
                                     static_cast<std::size_t>(cols);
    std::size_t cursor = 0;
    for (int c = 0; c < cols && cursor < visualRows.size(); ++c) {
      const bool lastCol = (c == cols - 1);
      std::size_t take = lastCol ? (visualRows.size() - cursor)
                                 : std::min(targetPerCol, visualRows.size() - cursor);
      // Avoid stranding a category header alone at the bottom of a column.
      if (!lastCol && take > 1u && visualRows[cursor + take - 1u].isHeader) {
        --take;
      }
      for (std::size_t k = 0; k < take; ++k) {
        colBuckets[static_cast<std::size_t>(c)].push_back(visualRows[cursor++]);
      }
    }
  }

  // Geometry metrics in plotted inches (top-left origin (0,0), Y goes down negative).
  const double padX = 0.14;
  const double padY = 0.12;
  const double titleBandH = 0.34;
  const double titleTextH = 0.14;
  const double rowH = 0.25;
  const double headerH = 0.23;
  const double rowTextH = 0.088;
  const double headerTextH = 0.082;
  const double swatchW = 0.56;
  const double swatchGap = 0.12;
  const double colGap = 0.22;

  std::size_t maxLabelChars = 16;
  for (const auto& e : entries) maxLabelChars = std::max(maxLabelChars, e.label.size());
  const double colW = std::clamp(swatchW + swatchGap + static_cast<double>(maxLabelChars) * rowTextH * 0.62 + 0.22,
                                 2.65, 4.60);

  double maxBodyH = 0.0;
  int activeCols = 0;
  for (const auto& bucket : colBuckets) {
    if (bucket.empty()) continue;
    ++activeCols;
    double h = 0.0;
    for (const auto& vr : bucket) h += vr.isHeader ? headerH : rowH;
    maxBodyH = std::max(maxBodyH, h);
  }
  activeCols = std::max(activeCols, 1);

  const double totalW = padX * 2.0 + static_cast<double>(activeCols) * colW +
                        static_cast<double>(activeCols - 1) * colGap;
  const double totalH = titleBandH + padY + maxBodyH + padY;

  EntityAttributes frameAttr;
  frameAttr.layer = "0";
  frameAttr.color = "ByBlock";
  frameAttr.linetype = "Continuous";

  EntityAttributes mutedAttr;
  mutedAttr.layer = "0";
  mutedAttr.color = "#94a3b8";
  mutedAttr.linetype = "Continuous";

  // Outer border & title divider bar.
  AddBlockLine(def, 0.0, 0.0, totalW, 0.0, frameAttr);
  AddBlockLine(def, totalW, 0.0, totalW, -totalH, frameAttr);
  AddBlockLine(def, totalW, -totalH, 0.0, -totalH, frameAttr);
  AddBlockLine(def, 0.0, -totalH, 0.0, 0.0, frameAttr);
  AddBlockLine(def, 0.0, -titleBandH, totalW, -titleBandH, frameAttr);
  AddBlockLine(def, 0.0, -(titleBandH + 0.025), totalW, -(titleBandH + 0.025), mutedAttr);

  const std::string titleText = options.title.empty() ? "LEGEND" : options.title;
  AddBlockMtext(def, titleText, totalW * 0.5, -titleBandH * 0.5, titleTextH,
                totalW - padX * 2.0, titleBandH * 0.9, kMtextMiddleCenter, mup, fontFamily, frameAttr);

  int placedCol = 0;
  for (const auto& bucket : colBuckets) {
    if (bucket.empty()) continue;
    const double colX = padX + static_cast<double>(placedCol) * (colW + colGap);
    if (placedCol > 0) {
      const double divX = colX - colGap * 0.5;
      AddBlockLine(def, divX, -(titleBandH + padY * 0.6), divX, -(totalH - padY * 0.6), mutedAttr);
    }

    double curY = -(titleBandH + padY);
    for (const auto& vr : bucket) {
      if (vr.isHeader) {
        const double cy = curY - headerH * 0.52;
        AddBlockMtext(def, vr.headerText, colX, cy, headerTextH, colW - 0.06, headerH,
                      kMtextMiddleLeft, mup, fontFamily, mutedAttr);
        AddBlockLine(def, colX, curY - headerH + 0.025, colX + colW - 0.04, curY - headerH + 0.025, mutedAttr);
        curY -= headerH;
        continue;
      }

      const f2f::LegendEntry& entry = entries[vr.entryIdx];
      const double ry = curY - rowH * 0.5;
      const double sx0 = colX;
      const double sx1 = colX + swatchW;
      const double sxCenter = 0.5 * (sx0 + sx1);

      EntityAttributes sampleAttr;
      sampleAttr.layer = entry.layer.empty() ? "0" : entry.layer;
      sampleAttr.color = entry.color.empty() ? "ByLayer" : entry.color;
      sampleAttr.linetype = entry.linetype.empty() ? "ByLayer" : entry.linetype;

      if (entry.sampleKind == f2f::LegendSampleKind::LineSample) {
        DrawStyledLineSample(def, sx0 + 0.04, sx1 - 0.04, ry, sampleAttr);
      } else if (entry.sampleKind == f2f::LegendSampleKind::SymbolBlock) {
        bool placedNested = false;
        if (!entry.blockName.empty() && !f2f::CodeEqualsIgnoreCase(entry.blockName, kAutoLegendBlockName)) {
          const int bIdx = CadBlockFindDef(st.drawing.blockDefs, entry.blockName);
          if (bIdx >= 0) {
            bool haveBounds = false;
            double bMinX = 0, bMinY = 0, bMaxX = 0, bMaxY = 0;
            ComputeBlockLocalBounds(st.drawing.blockDefs, st.drawing.blockDefs[static_cast<std::size_t>(bIdx)],
                                    &haveBounds, &bMinX, &bMinY, &bMaxX, &bMaxY);
            if (haveBounds) {
              const double bw = std::max(bMaxX - bMinX, 1.0e-6);
              const double bh = std::max(bMaxY - bMinY, 1.0e-6);
              const double fitScale = std::min(0.36 / bw, 0.17 / bh);
              const double bCx = 0.5 * (bMinX + bMaxX);
              const double bCy = 0.5 * (bMinY + bMaxY);
              CadBlockNested nested;
              nested.defName = st.drawing.blockDefs[static_cast<std::size_t>(bIdx)].name;
              nested.xf.x = sxCenter - bCx * fitScale;
              nested.xf.y = ry - bCy * fitScale;
              nested.xf.z = 0.0;
              nested.xf.sx = fitScale;
              nested.xf.sy = fitScale;
              nested.xf.sz = fitScale;
              nested.attrs = sampleAttr;
              def.content.nested.push_back(std::move(nested));
              placedNested = true;
            }
          }
        }
        if (!placedNested) {
          DrawFallbackSymbolGlyph(def, entry, sxCenter, ry, sampleAttr);
        }
      } else {
        DrawFallbackSymbolGlyph(def, entry, sxCenter, ry, sampleAttr);
      }

      const double textX = sx1 + swatchGap;
      const double textW = std::max(0.5, colW - swatchW - swatchGap - 0.04);
      AddBlockMtext(def, entry.label, textX, ry, rowTextH, textW, rowH * 0.95,
                    kMtextMiddleLeft, mup, fontFamily, frameAttr);

      curY -= rowH;
    }
    ++placedCol;
  }

  if (outWidthIn) *outWidthIn = totalW;
  if (outHeightIn) *outHeightIn = totalH;
  return def;
}

void UpsertAutoLegendBlockDef(AppCommandState& st, CadBlockDefinition newDef) {
  const int existing = CadBlockFindDef(st.drawing.blockDefs, kAutoLegendBlockName);
  if (existing >= 0) {
    newDef.id = st.drawing.blockDefs[static_cast<std::size_t>(existing)].id;
    st.drawing.blockDefs[static_cast<std::size_t>(existing)] = std::move(newDef);
  } else {
    st.drawing.blockDefs.push_back(std::move(newDef));
  }
}

void DefaultLegendInsertionPoint(const AppCommandState& st, const PaperLayout* paperTarget,
                                 double widthIn, double heightIn,
                                 double* outX, double* outY) {
  if (paperTarget != nullptr) {
    const double sw = paperTarget->sheetWidthIn();
    const double sh = paperTarget->sheetHeightIn();
    *outX = std::max(0.5, sw - widthIn - 0.75);
    *outY = std::min(sh - 0.5, std::max(heightIn + 0.5, 0.75 + heightIn));
    return;
  }

  bool haveBounds = false;
  double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
  auto grow = [&](double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    if (!haveBounds) {
      minX = maxX = x;
      minY = maxY = y;
      haveBounds = true;
    } else {
      minX = std::min(minX, x);
      maxX = std::max(maxX, x);
      minY = std::min(minY, y);
      maxY = std::max(maxY, y);
    }
  };
  for (const SurveyPoint& sp : st.drawing.surveyPoints) {
    double lx = 0.0, ly = 0.0;
    CadCoord::LocalFromWorld(st, sp.easting, sp.northing, &lx, &ly);
    grow(lx, ly);
  }
  for (std::size_t i = 0; i + 2u < st.drawing.userLinesFlat.size(); i += 3u) {
    grow(st.drawing.userLinesFlat[i], st.drawing.userLinesFlat[i + 1u]);
  }
  for (std::size_t i = 0; i + 2u < st.drawing.userPolylineVerts.size(); i += 3u) {
    grow(st.drawing.userPolylineVerts[i], st.drawing.userPolylineVerts[i + 1u]);
  }
  const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1.0);
  if (!haveBounds) {
    *outX = 0.0;
    *outY = heightIn * mup;
    return;
  }
  const double pad = std::max(0.5 * mup, 0.05 * std::max(maxX - minX, maxY - minY));
  *outX = maxX + pad;
  *outY = maxY;
}

}  // namespace

f2f::DrawingLegendExtraContext DetectDrawingLegendExtraContext(const AppCommandState& st) {
  f2f::DrawingLegendExtraContext ctx;

  // 1. Surface contours (major & minor).
  for (std::size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
    const CadSurface& surf = st.drawing.cadSurfaces[si];
    if (!surf.tin || surf.tin->indices.size() < 3u) continue;
    const std::string surfLayer =
        (si < st.drawing.cadSurfaceAttrs.size() && !st.drawing.cadSurfaceAttrs[si].layer.empty())
            ? st.drawing.cadSurfaceAttrs[si].layer
            : std::string("0");
    if (const SurfaceStyle* ss = ResolveStyleForSurface(st, surf)) {
      if (ss->majorContour.visible && !ctx.hasMajorContours) {
        ctx.hasMajorContours = true;
        ctx.majorContourLayer = surfLayer;
        if (!ss->majorContour.color.empty()) ctx.majorContourColor = ss->majorContour.color;
        if (!ss->majorContour.linetype.empty()) ctx.majorContourLinetype = ss->majorContour.linetype;
      }
      if (ss->minorContour.visible && !ctx.hasMinorContours) {
        ctx.hasMinorContours = true;
        ctx.minorContourLayer = surfLayer;
        if (!ss->minorContour.color.empty()) ctx.minorContourColor = ss->minorContour.color;
        if (!ss->minorContour.linetype.empty()) ctx.minorContourLinetype = ss->minorContour.linetype;
      }
    }
  }

  // 2. Utility pipes (F2F generated pipes or explicit pipe runs).
  for (const EntityAttributes& attr : st.drawing.userPolylineAttrs) {
    if (attr.fieldToFinishKey.rfind("UTILPIPE:", 0) == 0) {
      ctx.hasUtilityPipes = true;
      if (!attr.layer.empty()) ctx.utilityPipeLayer = attr.layer;
      if (!attr.color.empty()) ctx.utilityPipeColor = attr.color;
      if (!attr.linetype.empty()) ctx.utilityPipeLinetype = attr.linetype;
      break;
    }
  }
  if (!ctx.hasUtilityPipes && !st.drawing.cadPipeRuns.empty()) {
    ctx.hasUtilityPipes = true;
  }

  // 3. Property / boundary lines on boundary-like layers.
  auto scanBoundaryAttrs = [&](const std::vector<EntityAttributes>& attrs) {
    for (const EntityAttributes& attr : attrs) {
      if (LegendLayerLooksBoundary(attr.layer)) {
        ctx.hasBoundaryLines = true;
        ctx.boundaryLayer = attr.layer;
        if (!attr.color.empty()) ctx.boundaryColor = attr.color;
        if (!attr.linetype.empty()) ctx.boundaryLinetype = attr.linetype;
        return true;
      }
    }
    return false;
  };
  if (!scanBoundaryAttrs(st.drawing.userLineAttrs)) {
    (void)scanBoundaryAttrs(st.drawing.userPolylineAttrs);
  }

  return ctx;
}

std::vector<f2f::LegendEntry> CollectDrawingLegendEntries(
    const AppCommandState& st,
    const f2f::DrawingLegendOptions& options) {
  const f2f::DrawingLegendExtraContext extra = DetectDrawingLegendExtraContext(st);
  return f2f::BuildDrawingLegendEntries(
      st.drawing.surveyPoints,
      st.drawing.fieldToFinish.library,
      st.drawing.fieldToFinish.pointCodeOverrides,
      options,
      extra);
}

bool HasPlacedDrawingLegend(const AppCommandState& st) {
  for (const CadBlockRef& br : st.drawing.cadBlockRefs) {
    if (f2f::CodeEqualsIgnoreCase(br.defName, kAutoLegendBlockName)) return true;
  }
  for (const PaperLayout& layout : st.drawing.paperLayouts) {
    for (const CadBlockRef& br : layout.paperBlockRefs) {
      if (f2f::CodeEqualsIgnoreCase(br.defName, kAutoLegendBlockName)) return true;
    }
  }
  return false;
}

bool RefreshDrawingLegend(AppCommandState& st) {
  if (st.blockEditActive) return false;
  if (!HasPlacedDrawingLegend(st)) return false;

  const f2f::DrawingLegendOptions& opts = st.drawing.fieldToFinish.legendOptions;
  const std::vector<f2f::LegendEntry> entries = CollectDrawingLegendEntries(st, opts);
  CadBlockDefinition def = BuildAutoLegendBlockDefinition(st, opts, entries, nullptr, nullptr);
  UpsertAutoLegendBlockDef(st, std::move(def));
  BumpCadGpuCache(st);
  return true;
}

bool PlaceDrawingLegend(AppCommandState& st,
                        const f2f::DrawingLegendOptions& options,
                        bool hasExplicitPos, double x, double y,
                        std::vector<std::string>& log) {
  if (st.blockEditActive) {
    log.push_back("LEGEND — close the block editor (BCLOSE) before placing a legend.");
    return false;
  }
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("LEGEND — the project is read-only; nothing was placed.");
    return false;
  }

  f2f::DrawingLegendOptions clamped = options;
  clamped.columns = std::clamp(clamped.columns, 1, 4);
  if (clamped.title.empty()) clamped.title = "LEGEND";

  const std::vector<f2f::LegendEntry> entries = CollectDrawingLegendEntries(st, clamped);
  double widthIn = 0.0, heightIn = 0.0;
  CadBlockDefinition def = BuildAutoLegendBlockDefinition(st, clamped, entries, &widthIn, &heightIn);

  PaperLayout* const paperTarget = ActivePaperGeometryTarget(st);
  const bool inPaper = (paperTarget != nullptr);

  double insX = x, insY = y;
  if (hasExplicitPos) {
    if (!inPaper) {
      CadCoord::LocalFromWorld(st, x, y, &insX, &insY);
    }
  } else {
    DefaultLegendInsertionPoint(st, paperTarget, widthIn, heightIn, &insX, &insY);
  }

  PushUndoSnapshot(st, "Place automatic legend");
  st.drawing.fieldToFinish.legendOptions = clamped;
  UpsertAutoLegendBlockDef(st, std::move(def));

  CadBlockRef ref;
  ref.defName = kAutoLegendBlockName;
  ref.xf.x = insX;
  ref.xf.y = insY;
  ref.xf.z = inPaper ? 0.0 : CadCommitElevation(st);
  const double scale = inPaper ? 1.0 : std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1.0);
  ref.xf.sx = scale;
  ref.xf.sy = scale;
  ref.xf.sz = scale;

  EntityAttributes attr;
  attr.layer = "0";
  attr.color = "ByLayer";
  attr.linetype = "ByLayer";

  if (inPaper) {
    paperTarget->paperBlockRefs.push_back(std::move(ref));
    paperTarget->paperBlockRefAttrs.push_back(std::move(attr));
  } else {
    st.drawing.cadBlockRefs.push_back(std::move(ref));
    st.drawing.cadBlockRefAttrs.push_back(std::move(attr));
  }

  EnsureAttrCounts(st);
  EnsureEntityIds(st);
  BumpCadGpuCache(st);

  log.push_back("LEGEND — placed automatic legend (" + std::to_string(entries.size()) + " row(s), " +
                std::to_string(clamped.columns) + " col(s)) in " +
                (inPaper ? ("Paper Space (" + paperTarget->name + ")") : std::string("Model Space")) + ".");
  return true;
}

bool UpdateDrawingLegendOptions(AppCommandState& st,
                                const f2f::DrawingLegendOptions& options,
                                std::vector<std::string>& log) {
  if (st.blockEditActive) {
    log.push_back("LEGEND — close the block editor (BCLOSE) before updating the legend.");
    return false;
  }
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("LEGEND — the project is read-only; nothing was updated.");
    return false;
  }

  f2f::DrawingLegendOptions clamped = options;
  clamped.columns = std::clamp(clamped.columns, 1, 4);
  if (clamped.title.empty()) clamped.title = "LEGEND";

  PushUndoSnapshot(st, "Update automatic legend");
  st.drawing.fieldToFinish.legendOptions = clamped;
  const std::vector<f2f::LegendEntry> entries = CollectDrawingLegendEntries(st, clamped);
  if (HasPlacedDrawingLegend(st)) {
    CadBlockDefinition def = BuildAutoLegendBlockDefinition(st, clamped, entries, nullptr, nullptr);
    UpsertAutoLegendBlockDef(st, std::move(def));
    EnsureEntityIds(st);
    BumpCadGpuCache(st);
    log.push_back("LEGEND — updated automatic legend (" + std::to_string(entries.size()) + " active row(s)).");
    return true;
  }
  log.push_back("LEGEND — saved legend options (no legend block placed yet; run LEGEND PLACE to insert one).");
  return false;
}

void RunDrawingLegendCommand(AppCommandState& st,
                             const std::string& args,
                             std::vector<std::string>& log) {
  const std::vector<std::string> fields = SplitCommaFields(args);
  if (fields.empty() || fields[0].empty()) {
    st.showFieldLegendDialog = true;
    log.push_back("LEGEND — Automatic Legend dialog opened.");
    return;
  }

  const std::string firstLower = StringUtil::toLowerAsciiCopy(fields[0]);
  if (firstLower == "update" || firstLower == "refresh") {
    if (!HasPlacedDrawingLegend(st)) {
      log.push_back("LEGEND — no automatic legend block is placed yet. Run LEGEND or LEGEND PLACE first.");
      return;
    }
    (void)UpdateDrawingLegendOptions(st, st.drawing.fieldToFinish.legendOptions, log);
    return;
  }

  if (firstLower == "place") {
    double wx = 0.0, wy = 0.0;
    const bool hasXY = (fields.size() >= 3 && ParseLegendDouble(fields[1], &wx) && ParseLegendDouble(fields[2], &wy));
    (void)PlaceDrawingLegend(st, st.drawing.fieldToFinish.legendOptions, hasXY, wx, wy, log);
    return;
  }

  // Direct coordinate form: LEGEND x, y
  double wx = 0.0, wy = 0.0;
  if (fields.size() >= 2 && ParseLegendDouble(fields[0], &wx) && ParseLegendDouble(fields[1], &wy)) {
    (void)PlaceDrawingLegend(st, st.drawing.fieldToFinish.legendOptions, true, wx, wy, log);
    return;
  }

  // Quick option setters: LEGEND COLS <1-4> | LEGEND SORT ALPHA|CATEGORY | LEGEND TITLE <text>
  f2f::DrawingLegendOptions opts = st.drawing.fieldToFinish.legendOptions;
  if (firstLower.rfind("cols", 0) == 0) {
    std::string valStr = (fields.size() > 1) ? fields[1] : StringUtil::trimCopy(fields[0].substr(4));
    const int n = std::atoi(valStr.c_str());
    if (n < 1 || n > 4) {
      log.push_back("LEGEND — column count must be between 1 and 4.");
      return;
    }
    opts.columns = n;
    (void)UpdateDrawingLegendOptions(st, opts, log);
    return;
  }
  if (firstLower.rfind("sort", 0) == 0) {
    std::string valStr = StringUtil::toLowerAsciiCopy(
        (fields.size() > 1) ? fields[1] : StringUtil::trimCopy(fields[0].substr(4)));
    if (valStr == "alpha" || valStr == "alphabetical") {
      opts.sortOrder = f2f::LegendSortOrder::Alphabetical;
    } else if (valStr == "category" || valStr == "cat") {
      opts.sortOrder = f2f::LegendSortOrder::ByCategory;
    } else {
      log.push_back("LEGEND — sort must be CATEGORY or ALPHA.");
      return;
    }
    (void)UpdateDrawingLegendOptions(st, opts, log);
    return;
  }
  if (firstLower.rfind("title", 0) == 0) {
    std::string valStr = (fields.size() > 1) ? fields[1] : StringUtil::trimCopy(fields[0].substr(5));
    if (valStr.empty()) {
      log.push_back("LEGEND — usage: LEGEND TITLE <text>.");
      return;
    }
    opts.title = valStr;
    (void)UpdateDrawingLegendOptions(st, opts, log);
    return;
  }

  log.push_back("LEGEND — usage: LEGEND | LEGEND PLACE[, x, y] | LEGEND UPDATE | LEGEND COLS <1-4> | LEGEND SORT CATEGORY|ALPHA | LEGEND TITLE <text>.");
}
