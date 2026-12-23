#include "PdfPlot.hpp"

#include "GoSurvey/Pdf/PdfDocument.hpp"       // pdfview::PdfiumMutex — the viewer renders on a worker thread (REQ-387)

#include "CadCommands.hpp"
#include "PaperSpace.hpp"
#include <GoSurvey/Core/ShxFont.hpp>  // shared lower-layer SHX stroke geometry (ADR-022)
#include "GoSurvey/Document/MtextRichFormat.hpp"   // MtextRichFlattenToPlain (already used by DxfIo)
#include "ColorContrast.hpp"     // background-adaptive white/black (REQ-048 refinement)
#include "PlotFont.hpp"          // pure font-name/encoding helpers for TTF plot text (REQ-049)
#include "PlotStroke.hpp"        // pure lineweight/dash-unit helpers for the plot strokes (REQ-446)
#include "PlotSheetTransform.hpp"  // pure sheet placement: fit, centre, offset and plot ratio (REQ-445)
#include <GoSurvey/Core/CadFontName.hpp>
#include "CadColor.hpp"
#include "PlotStyleTable.hpp"
#include "CadLinetype.hpp"       // dash tessellation shared with the on-screen viewport (REQ-446)
#include "CadDimStroke.hpp"
#include <GoSurvey/Renderer/ViewportProjection.hpp>  // REQ-061: per-viewport camera projection
#include "GoSurvey/Document/cadtable.hpp"
#include <GoSurvey/Survey/AlignmentStylePublic.hpp>  // REQ-495.1: alignments plot in their style

#include <cctype>

#include <fpdfview.h>
#include <fpdf_edit.h>
#include <fpdf_save.h>
#include <fpdf_ppo.h>
#include <fpdf_transformpage.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr double kPtPerIn = 72.0;  // PDF user space is points (1/72 inch), origin bottom-left, Y up.

bool LayerFrozen(const AppCommandState& st, const std::string& name) {
  const CadLayerRow* row = FindDrawingLayerRowCi(st, name.empty() ? std::string("0") : name);
  return row != nullptr && row->frozen;
}

// The sheet content that the placement rules (REQ-445) fit, centre and measure: viewport frames, lines, circles, arcs,
// ellipses, filled regions, block references, polylines (with their bulge arcs), splines, points, multileaders, text
// and tables. Only entities the draw loop plots count, so an entity on a non-plottable layer is skipped as it is when
// drawn.
template <class Plottable>
plotsheet::Extent SheetContentExtent(const AppCommandState& st, const PaperLayout& L, Plottable plottable) {
  // Same rule as the draw loop's sheetAttr checks: an index with no attributes is plotted.
  auto onPlottableLayer = [&](const std::vector<EntityAttributes>& attrs, size_t i) {
    return i >= attrs.size() || plottable(attrs[i].layer);
  };
  plotsheet::Extent e;
  for (const Viewport& vp : L.viewports) {
    if (!vp.on || vp.hidePlot) continue;
    e.Add(vp.paperXIn, vp.paperYIn);
    e.Add(vp.paperXIn + vp.paperWIn, vp.paperYIn + vp.paperHIn);
  }
  for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
    if (!onPlottableLayer(L.paperLineAttrs, i / 6))
      continue;
    e.Add(L.paperLines[i], L.paperLines[i + 1]);
    e.Add(L.paperLines[i + 3], L.paperLines[i + 4]);
  }
  for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
    if (!onPlottableLayer(L.paperCircleAttrs, i / 3))
      continue;
    const double cx = L.paperCircles[i], cy = L.paperCircles[i + 1], r = L.paperCircles[i + 2];
    e.Add(cx - r, cy - r);
    e.Add(cx + r, cy + r);
  }
  const int nPoly = static_cast<int>(L.paperPolyOffsets.size()) - 1;
  for (int pi = 0; pi < nPoly; ++pi) {
    if (!onPlottableLayer(L.paperPolyAttrs, static_cast<size_t>(pi)))
      continue;
    const int v0 = L.paperPolyOffsets[static_cast<size_t>(pi)];
    const int v1 = L.paperPolyOffsets[static_cast<size_t>(pi + 1)];
    for (int v = v0; v < v1; ++v)
      e.Add(L.paperPolyVerts[static_cast<size_t>(v) * 3], L.paperPolyVerts[static_cast<size_t>(v) * 3 + 1]);
    // A bulged segment bows past its end points, so measure the same bulge chords the draw loop strokes.
    const int nVert = v1 - v0;
    const bool closed = static_cast<size_t>(pi) < L.paperPolyClosed.size() && L.paperPolyClosed[static_cast<size_t>(pi)] != 0;
    const int nSeg = closed ? nVert : nVert - 1;
    for (int s = 0; s < nSeg; ++s) {
      const int ia = v0 + s;
      const int ib = v0 + ((s + 1) % nVert);
      const size_t a = static_cast<size_t>(ia) * 3;
      const size_t b = static_cast<size_t>(ib) * 3;
      const double bulge = static_cast<size_t>(ia) < L.paperPolyVertsBulge.size() ? L.paperPolyVertsBulge[static_cast<size_t>(ia)]
                                                                                : 0.0;
      ForEachBulgeChord(L.paperPolyVerts[a], L.paperPolyVerts[a + 1], L.paperPolyVerts[b], L.paperPolyVerts[b + 1], bulge,
                        16, [&](double ax, double ay, double bx, double by) {
                          e.Add(ax, ay);
                          e.Add(bx, by);
                        });
    }
  }
  // Arcs and ellipses measure the same samples the draw loop strokes.
  for (size_t ai = 0; ai < L.paperArcs.size(); ++ai) {
    if (!onPlottableLayer(L.paperArcAttrs, ai))
      continue;
    const CadArc& arc = L.paperArcs[ai];
    const int kSeg = std::clamp(static_cast<int>(std::fabs(arc.sweepRad) / 0.1) + 2, 2, 256);
    for (int k = 0; k <= kSeg; ++k) {
      const double t = arc.startRad + arc.sweepRad * (static_cast<double>(k) / static_cast<double>(kSeg));
      e.Add(arc.cx + arc.r * std::cos(t), arc.cy + arc.r * std::sin(t));
    }
  }
  for (size_t ei = 0; ei < L.paperEllipses.size(); ++ei) {
    if (!onPlottableLayer(L.paperEllAttrs, ei))
      continue;
    const CadEllipse& el = L.paperEllipses[ei];
    const double mnx = -el.majVy * el.ratio, mny = el.majVx * el.ratio;  // minor axis = perp(major) x ratio
    constexpr int kSeg = 64;
    for (int k = 0; k <= kSeg; ++k) {
      const double t = 6.28318530717958647692 * (static_cast<double>(k) / static_cast<double>(kSeg));
      const double ct = std::cos(t), stt = std::sin(t);
      e.Add(el.cx + el.majVx * ct + mnx * stt, el.cy + el.majVy * ct + mny * stt);
    }
  }
  // Filled regions measure their loop vertices, as the fill path does.
  for (size_t fi = 0; fi < L.paperFilledRegions.size(); ++fi) {
    if (!onPlottableLayer(L.paperFilledRegionAttrs, fi))
      continue;
    const CadFilledRegion& fr = L.paperFilledRegions[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)
      continue;
    for (size_t lp = 0; lp < fr.loopStart.size(); ++lp) {
      const int cnt = fr.loopCount(lp);
      if (cnt < 3)
        continue;
      const int begin = fr.loopStart[lp];
      for (int k = 0; k < cnt; ++k) {
        const size_t vi = static_cast<size_t>(begin + k);
        e.Add(fr.vertsXyz[vi * 3], fr.vertsXyz[vi * 3 + 1]);
      }
    }
  }
  // Block references measure the world segments the draw loop strokes for them.
  for (size_t bi = 0; bi < L.paperBlockRefs.size(); ++bi) {
    const EntityAttributes attr = bi < L.paperBlockRefAttrs.size() ? L.paperBlockRefAttrs[bi] : EntityAttributes{};
    if (LayerFrozen(st, attr.layer))
      continue;
    std::vector<CadBlockWorldSeg> segs;
    CadBlockCollectWorldLines(st.drawing.blockDefs, L.paperBlockRefs[bi], attr, &segs);
    for (const CadBlockWorldSeg& s : segs) {
      if (!plottable(s.attr.layer.empty() ? std::string("0") : s.attr.layer))
        continue;
      e.Add(s.x0, s.y0);
      e.Add(s.x1, s.y1);
    }
  }
  for (size_t si = 0; si < L.paperSplines.size(); ++si) {
    if (!onPlottableLayer(L.paperSplineAttrs, si))
      continue;
    std::vector<ray3d::Vec3> pts;
    spline::Tessellate(L.paperSplines[si], kSplineSampleTolerance, &pts);
    for (const ray3d::Vec3& p : pts)
      e.Add(p.x, p.y);
  }
  // Point markers are sized from the sheet height, as the draw loop sizes them.
  const double pointHalfSize = CadPointMarkerSize(st.drawing.pdSize, std::max(1.0, static_cast<double>(L.sheetHeightIn())));
  for (size_t pi = 0; pi < L.paperPoints.size(); ++pi) {
    if (!onPlottableLayer(L.paperPointAttrs, pi))
      continue;
    std::vector<CadPointStroke> strokes;
    CadPointDisplayStrokes(L.paperPoints[pi], st.drawing.pdMode, pointHalfSize, &strokes);
    for (const CadPointStroke& s : strokes) {
      e.Add(s.x0, s.y0);
      e.Add(s.x1, s.y1);
    }
  }
  // Multileader leader paths and arrowheads, then their labels (labels plot with the sheet text).
  const double arrowSize = std::max(st.drawing.activeMultileaderStyle.arrowSizeInches, 0.01);
  for (size_t mi = 0; mi < L.paperMultileaders.size(); ++mi) {
    if (!onPlottableLayer(L.paperMultileaderAttrs, mi))
      continue;
    const CadMultileader& ml = L.paperMultileaders[mi];
    auto addPath = [&](const std::vector<double>& pts) {
      for (size_t k = 0; k + 2 < pts.size(); k += 3)
        e.Add(pts[k], pts[k + 1]);
      const CadLeaderArrowHead a = CadMultileaderArrow(ml, pts, arrowSize);
      if (a.valid) {
        e.Add(a.tipX, a.tipY);
        e.Add(a.b1x, a.b1y);
        e.Add(a.b2x, a.b2y);
      }
    };
    addPath(ml.pathXyz);
    for (const std::vector<double>& branch : ml.extraLeaderPaths)
      addPath(branch);
    if (!ml.label.text.empty()) {
      double x0, y0, x1, y1;
      PaperTextBoundsIn(ml.label, &x0, &y0, &x1, &y1);
      e.Add(x0, y0);
      e.Add(x1, y1);
    }
  }
  // Text and tables count their drawn extent, not just the insertion point, so a text-only or table-only sheet
  // is fitted to what it prints.
  for (size_t ti = 0; ti < L.paperTexts.size(); ++ti) {
    if (L.paperTexts[ti].text.empty() || !onPlottableLayer(L.paperTextAttrs, ti))
      continue;
    double x0, y0, x1, y1;
    PaperTextBoundsIn(L.paperTexts[ti], &x0, &y0, &x1, &y1);
    e.Add(x0, y0);
    e.Add(x1, y1);
  }
  for (const CadBlockShownText& t : CadBlockSheetTexts(st.drawing.blockDefs, L, st.drawing.modelUnitsPerPlottedInch)) {
    if (!plottable(t.attr.layer) || LayerFrozen(st, t.insertLayer))
      continue;
    double x0, y0, x1, y1;
    PaperTextBoundsIn(t.text, &x0, &y0, &x1, &y1);
    e.Add(x0, y0);
    e.Add(x1, y1);
  }
  for (size_t tbi = 0; tbi < L.paperTables.size(); ++tbi) {
    if (!onPlottableLayer(L.paperTableAttrs, tbi))
      continue;
    double x0, y0, x1, y1;
    CadTableWorldAabb(L.paperTables[tbi], &x0, &y0, &x1, &y1);
    e.Add(x0, y0);
    e.Add(x1, y1);
  }
  return e;
}

// Paper-inch rectangle a model-space stroke is clipped to (a viewport's paper rect).
struct PlotRect {
  double x0, y0, x1, y1;
  std::vector<std::array<double, 2>> polygon;
};

static bool PlotPointInPolygon(const std::vector<std::array<double, 2>>& polygon, double x, double y) {
  bool inside = false;
  for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
    const auto& a = polygon[i];
    const auto& b = polygon[j];
    if (((a[1] > y) != (b[1] > y)) &&
        x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0])
      inside = !inside;
  }
  return inside;
}

static void ClipSegmentToPolygon(const std::vector<std::array<double, 2>>& polygon, double x0, double y0,
                                double x1, double y1,
                                const std::function<void(double, double, double, double)>& emit) {
  if (polygon.size() < 3) {
    emit(x0, y0, x1, y1);
    return;
  }
  const double dx = x1 - x0, dy = y1 - y0;
  std::vector<double> cuts{0.0, 1.0};
  for (size_t i = 0; i < polygon.size(); ++i) {
    const auto& a = polygon[i];
    const auto& b = polygon[(i + 1) % polygon.size()];
    const double ex = b[0] - a[0], ey = b[1] - a[1];
    const double denominator = dx * ey - dy * ex;
    if (std::fabs(denominator) < 1.0e-8)
      continue;
    const double qx = a[0] - x0, qy = a[1] - y0;
    const double t = (qx * ey - qy * ex) / denominator;
    const double u = (qx * dy - qy * dx) / denominator;
    if (t > 1.0e-6 && t < 1.0 - 1.0e-6 && u >= -1.0e-6 && u <= 1.0 + 1.0e-6)
      cuts.push_back(t);
  }
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::fabs(a - b) < 1.0e-6; }),
             cuts.end());
  for (size_t i = 0; i + 1 < cuts.size(); ++i) {
    const double t0 = cuts[i], t1 = cuts[i + 1], tm = (t0 + t1) * .5;
    if (!PlotPointInPolygon(polygon, x0 + tm * dx, y0 + tm * dy))
      continue;
    emit(x0 + t0 * dx, y0 + t0 * dy, x0 + t1 * dx, y0 + t1 * dy);
  }
}

// PDFium exposes rectangular clip creation only. Parse a small PDF content stream to
// obtain the polygon clip, then apply it to a form containing the text.
std::string PlotClipPdf(double left, double bottom, double right, double top,
                        const std::vector<std::array<double, 2>>& polygon) {
  std::ostringstream commands;
  commands.imbue(std::locale::classic());
  commands << std::fixed << std::setprecision(6)
           << left << ' ' << bottom << ' ' << right - left << ' ' << top - bottom << " re W n\n";
  if (!polygon.empty()) {
    for (size_t i = 0; i < polygon.size(); ++i)
      commands << polygon[i][0] << ' ' << polygon[i][1] << (i == 0 ? " m\n" : " l\n");
    commands << "h W* n\n";
  }
  commands << "0 0 m 1 1 l S\n";
  const std::string stream = commands.str();
  const std::array<std::string, 4> objects{
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 1 1] /Resources << >> /Contents 4 0 R >>",
      "<< /Length " + std::to_string(stream.size()) + " >>\nstream\n" + stream + "endstream"};
  std::ostringstream pdf;
  pdf.imbue(std::locale::classic());
  pdf << "%PDF-1.4\n";
  std::array<std::streamoff, 4> offsets{};
  for (size_t i = 0; i < objects.size(); ++i) {
    offsets[i] = pdf.tellp();
    pdf << i + 1 << " 0 obj\n" << objects[i] << "\nendobj\n";
  }
  const std::streamoff xref = pdf.tellp();
  pdf << "xref\n0 5\n0000000000 65535 f \n";
  for (const auto offset : offsets)
    pdf << std::setw(10) << std::setfill('0') << offset << " 00000 n \n";
  pdf << "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
  return pdf.str();
}

bool InsertClippedPlotObjects(FPDF_DOCUMENT doc, FPDF_PAGE page,
                           const std::vector<FPDF_PAGEOBJECT>& objects, double width, double height, const std::string& clipPdf) {
  const int index = FPDF_GetPageCount(doc);
  FPDF_PAGE scratch = FPDFPage_New(doc, index, width, height);
  if (!scratch) {
    for (FPDF_PAGEOBJECT object : objects)
      FPDFPageObj_Destroy(object);
    return false;
  }
  for (FPDF_PAGEOBJECT object : objects)
    FPDFPage_InsertObject(scratch, object);
  FPDF_PAGEOBJECT form = nullptr;
  if (FPDFPage_GenerateContent(scratch)) {
    FPDF_DOCUMENT clipDoc = FPDF_LoadMemDocument64(clipPdf.data(), clipPdf.size(), nullptr);
    if (clipDoc) {
      FPDF_PAGE clipPage = FPDF_LoadPage(clipDoc, 0);
      if (clipPage) {
        FPDF_PAGEOBJECT path = FPDFPage_GetObject(clipPage, 0);
        FPDF_CLIPPATH clip = path ? FPDFPageObj_GetClipPath(path) : nullptr;
        if (clip && FPDFClipPath_CountPaths(clip) > 0) {
          FPDFPage_InsertClipPath(scratch, clip);
          if (FPDF_XOBJECT xobject = FPDF_NewXObjectFromPage(doc, doc, index)) {
            form = FPDF_NewFormObjectFromXObject(xobject);
            FPDF_CloseXObject(xobject);
          }
        }
        FPDF_ClosePage(clipPage);
      }
      FPDF_CloseDocument(clipDoc);
    }
  }
  FPDF_ClosePage(scratch);
  FPDFPage_Delete(doc, index);
  if (!form)
    return false;
  FPDFPage_InsertObject(page, form);
  return true;
}

// FPDF_FILEWRITE that streams into an ofstream. fw MUST be the first member (PDFium passes &fw back).
struct PdfWriter {
  FPDF_FILEWRITE fw{};
  std::ofstream* os = nullptr;
};
int WriteBlockCb(FPDF_FILEWRITE* pThis, const void* data, unsigned long size) {
  auto* w = reinterpret_cast<PdfWriter*>(pThis);
  w->os->write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  return w->os->good() ? 1 : 0;
}

// Liang–Barsky clip of segment (x0,y0)-(x1,y1) to the rect [xmin,xmax]x[ymin,ymax]. Updates endpoints;
// returns false if the segment is entirely outside.
bool ClipSeg(double xmin, double ymin, double xmax, double ymax, double& x0, double& y0, double& x1, double& y1) {
  double t0 = 0.0, t1 = 1.0;
  const double dx = x1 - x0, dy = y1 - y0;
  auto clip = [&](double p, double q) {
    if (p == 0.0)
      return q >= 0.0;
    const double r = q / p;
    if (p < 0.0) {
      if (r > t1) return false;
      if (r > t0) t0 = r;
    } else {
      if (r < t0) return false;
      if (r < t1) t1 = r;
    }
    return true;
  };
  if (clip(-dx, x0 - xmin) && clip(dx, xmax - x0) && clip(-dy, y0 - ymin) && clip(dy, ymax - y0)) {
    const double nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy;
    const double nx1 = x0 + t1 * dx, ny1 = y0 + t1 * dy;
    x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
    return true;
  }
  return false;
}

void SplitPlainTextLines(const std::string& plain, std::vector<std::string>* lines) {
  if (!lines)
    return;
  lines->clear();
  std::string ln;
  for (const char ch : plain) {
    if (ch == '\n') {
      lines->push_back(ln);
      ln.clear();
    } else {
      ln += ch;
    }
  }
  lines->push_back(ln);
}

// Resolve a TrueType family name (REQ-049) to its .ttf file under the Windows Fonts directory, probing the
// pure candidate list (alias, then de-spaced) from PlotFont.hpp. Returns "" if none exists (caller then
// substitutes a base-14 font). The Fonts path matches the FontRegistry / CadCommands convention.
std::string ResolveTtfPath(const std::string& family) {
  const fs::path fonts = "C:/Windows/Fonts";
  for (const std::string& fn : plotfont::TtfCandidates(family)) {
    const fs::path p = fonts / fn;
    if (fs::exists(p))
      return p.u8string();
  }
  return {};
}

}  // namespace

bool PlotLayoutsToPdf(AppCommandState& st, const std::vector<int>& layoutIndices, const char* pathUtf8,
                      std::vector<std::string>& log) {
  if (!pathUtf8 || !pathUtf8[0]) {
    log.push_back("PLOT — no output path.");
    return false;
  }
  if (layoutIndices.empty()) {
    log.push_back("PLOT — no layouts selected.");
    return false;
  }

  std::unordered_map<std::string, plotstyle::Table> plotStyleTables;
  for (int li : layoutIndices) {
    if (li < 0 || static_cast<size_t>(li) >= st.drawing.paperLayouts.size()) continue;
    const std::string& tablePath = st.drawing.paperLayouts[static_cast<size_t>(li)].plotStyleTablePath;
    if (tablePath.empty() || plotStyleTables.count(tablePath) != 0) continue;
    plotstyle::Table table;
    std::string error;
    if (!plotstyle::Load(fs::u8path(tablePath), &table, &error)) {
      log.push_back("PLOT — " + error + ". No PDF was written.");
      return false;
    }
    plotStyleTables.emplace(tablePath, std::move(table));
  }

  // Plotting and the PDF viewer's render worker must not be inside PDFium at the same time (REQ-387).
  std::lock_guard<std::recursive_mutex> pdfiumLock(pdfview::PdfiumMutex());
  RefreshSurfaceDisplayGeometry(st);

  // Layer → plottable lookup (excludes off / frozen / non-plottable layers). Unknown layer → plottable.
  std::unordered_map<std::string, bool> layerPlot;
  for (const CadLayerRow& r : st.drawing.drawingLayerTable)
    layerPlot[r.name] = r.on && !r.frozen && r.plottable;
  auto plottable = [&](const std::string& layer) {
    auto it = layerPlot.find(layer);
    return it == layerPlot.end() ? true : it->second;
  };

  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  if (!doc) {
    log.push_back("PLOT — could not create the PDF document.");
    return false;
  }

  const double oX = st.drawing.worldDocumentOriginX;
  const double oY = st.drawing.worldDocumentOriginY;
  int pages = 0;

  // TrueType fonts embedded for native sheet text (REQ-049). Loaded once per document, keyed by family, and
  // closed after the save. A family that cannot be embedded from its .ttf degrades to the closest base-14
  // font and is logged once (REQ-201 — never silently dropped).
  std::unordered_map<std::string, FPDF_FONT> fontCache;
  std::unordered_map<std::string, bool> ttfWarned;
  auto plotFont = [&](const std::string& family) -> FPDF_FONT {
    const std::string key = plotfont::LowerAscii(family);
    if (auto it = fontCache.find(key); it != fontCache.end())
      return it->second;
    FPDF_FONT font = nullptr;
    const std::string path = ResolveTtfPath(family);
    if (!path.empty()) {
      std::ifstream f(fs::u8path(path), std::ios::binary | std::ios::ate);
      if (f) {
        const std::streamsize sz = f.tellg();
        f.seekg(0);
        std::vector<uint8_t> bytes(static_cast<size_t>(sz));
        if (sz > 0 && f.read(reinterpret_cast<char*>(bytes.data()), sz))
          font = FPDFText_LoadFont(doc, bytes.data(), static_cast<uint32_t>(bytes.size()), FPDF_FONT_TRUETYPE,
                                   /*cid=*/0);
      }
    }
    if (!font) {  // best-effort base-14 substitute — text still appears, and we note the family once
      font = FPDFText_LoadStandardFont(doc, plotfont::StandardSubstitute(family));
      if (!ttfWarned[key]) {
        log.push_back("PLOT — note: could not embed TrueType font '" + family + "'; substituted " +
                      plotfont::StandardSubstitute(family) + " (REQ-049 debt).");
        ttfWarned[key] = true;
      }
    }
    fontCache[key] = font;
    return font;
  };
  auto closeFonts = [&]() {
    for (auto& [k, f] : fontCache)
      if (f)
        FPDFFont_Close(f);
    fontCache.clear();
  };

  for (int li : layoutIndices) {
    if (li < 0 || static_cast<size_t>(li) >= st.drawing.paperLayouts.size())
      continue;
    const PaperLayout& L = st.drawing.paperLayouts[static_cast<size_t>(li)];
    const plotstyle::Table* pagePlotStyles = nullptr;
    if (!L.plotStyleTablePath.empty()) {
      const auto it = plotStyleTables.find(L.plotStyleTablePath);
      if (it != plotStyleTables.end()) pagePlotStyles = &it->second;
    }
    const double wPts = static_cast<double>(L.sheetWidthIn()) * kPtPerIn;
    const double hPts = static_cast<double>(L.sheetHeightIn()) * kPtPerIn;
    // REQ-445: the layout's Page Setup offset, centre, fit and plot ratio place every sheet point and text size.
    // Only fit and centre read the content extent, so the other options skip walking the sheet for it.
    const plotsheet::Extent content =
        L.fitToPaper || L.centerPlot ? SheetContentExtent(st, L, plottable) : plotsheet::Extent{};
    const plotsheet::Transform tr = plotsheet::Compute(
        {L.fitToPaper, L.scaleModelPerPaperIn, L.offsetXIn, L.offsetYIn, L.centerPlot}, L.sheetWidthIn(),
        L.sheetHeightIn(), content);
    FPDF_PAGE page = FPDFPage_New(doc, pages, wPts, hPts);
    if (!page)
      continue;

    // Accumulate stroked segments (paper inches) for this page, grouped by stroke style: colour (so a per-viewport
    // layer color override (REQ-046) prints in its color) and width (REQ-446 lineweight). std::map keeps a
    // deterministic emit order for build reproducibility (REQ-200). Key = {0xRRGGBB, WidthKey}.
    std::map<std::pair<uint32_t, uint32_t>, std::vector<std::array<double, 4>>> segsByStyle;
    uint32_t curColor = 0x000000u;  // set per entity before emitting
    uint32_t curWidthKey = plotstroke::WidthKey(plotstroke::kDefaultWidthPt);
    std::string curLinetype;  // REQ-446: linetype of the entity being emitted; empty = Continuous
    float curDashUnit = 0.1f;  // paper inches per linetype pattern unit for the current sheet or viewport
    auto addSeg = [&](double ax, double ay, double bx, double by) {
      segsByStyle[{curColor, curWidthKey}].push_back({ax, ay, bx, by});
    };
    // REQ-446: lineweight and linetype of an entity, resolved ByLayer through its layer (an unset lineweight
    // plots at the default width, as before).
    auto setLineStyle = [&](const EntityAttributes* a, const std::string& layer) {
      const CadLayerRow* lr = FindDrawingLayerRowCi(st, layer);
      float mm = a ? a->lineweightMm : -1.f;
      if (mm < 0.f && lr)
        mm = lr->lineweightMm;
      if (pagePlotStyles != nullptr) {
        const std::string entityStyle = a ? a->plotStyleName : "ByLayer";
        const std::string styleName = (entityStyle.empty() || entityStyle == "ByLayer")
                                          ? (lr ? lr->plotStyleName : std::string("Normal")) : entityStyle;
        const std::string effectiveColor = CadColorEffectiveStorage(a ? a->color : "ByLayer", lr ? lr->color : "White");
        int aci = 7;
        (void)CadColorTryGetAci(effectiveColor, &aci);
        const plotstyle::Style* style = plotstyle::Find(*pagePlotStyles, aci, styleName);
        curColor = plotstyle::ApplyColor(*pagePlotStyles, style, curColor);
        mm = static_cast<float>(plotstyle::LineweightMm(*pagePlotStyles, style, mm));
      }
      curWidthKey = plotstroke::WidthKey(plotstroke::WidthPt(mm));
      curLinetype = EffectiveEntityLinetypeNameForViewport(a ? *a : EntityAttributes{}, lr);
    };
    auto setDefaultStyle = [&]() {
      curWidthKey = plotstroke::WidthKey(plotstroke::kDefaultWidthPt);
      curLinetype.clear();
    };
    // Stroke one chain of paper-inch points with the current style (REQ-446). A solid linetype strokes each chord
    // exactly as before. A dashed linetype lays its dashes along the whole chain, so the pattern carries across the
    // joints of a circle, arc or polyline. With \p clip, each piece is clipped to the viewport and a chain entirely
    // outside it is skipped (it would clip away anyway, and its dashes would be wasted work).
    auto addChain = [&](const std::vector<std::array<double, 2>>& pts, bool closed, const PlotRect* clip) {
      if (pts.size() < 2)
        return;
      if (clip) {
        double mnx = pts[0][0], mxx = pts[0][0], mny = pts[0][1], mxy = pts[0][1];
        for (const auto& p : pts) {
          mnx = (std::min)(mnx, p[0]);
          mxx = (std::max)(mxx, p[0]);
          mny = (std::min)(mny, p[1]);
          mxy = (std::max)(mxy, p[1]);
        }
        if (mxx < clip->x0 || mnx > clip->x1 || mxy < clip->y0 || mny > clip->y1)
          return;
      }
      auto emitPiece = [&](double ax, double ay, double bx, double by) {
        if (clip && !ClipSeg(clip->x0, clip->y0, clip->x1, clip->y1, ax, ay, bx, by))
          return;
        if (clip && clip->polygon.size() >= 3) {
          ClipSegmentToPolygon(clip->polygon, ax, ay, bx, by,
                               [&](double x0, double y0, double x1, double y1) {
                                 addSeg(x0, y0, x1, y1);
                               });
        } else {
          addSeg(ax, ay, bx, by);
        }
      };
      if (CadLinetypeIsSolidCi(curLinetype)) {
        const size_t nSeg = closed ? pts.size() : pts.size() - 1;
        for (size_t i = 0; i < nSeg; ++i) {
          const auto& a = pts[i];
          const auto& b = pts[(i + 1) % pts.size()];
          emitPiece(a[0], a[1], b[0], b[1]);
        }
        return;
      }
      std::vector<float> xy;
      xy.reserve(pts.size() * 2);
      for (const auto& p : pts) {
        xy.push_back(static_cast<float>(p[0]));
        xy.push_back(static_cast<float>(p[1]));
      }
      // The shared tessellator returns 14 floats per dash: two vertices of xyz + rgba.
      std::vector<float> dashes;
      const float rgba[4] = {0.f, 0.f, 0.f, 1.f};
      CadTessellateLinetypeChainVc(xy.data(), static_cast<int>(pts.size()), 0.f, closed, curLinetype, curDashUnit,
                                   rgba, &dashes);
      for (size_t k = 0; k + 13 < dashes.size(); k += 14)
        emitPiece(dashes[k], dashes[k + 1], dashes[k + 7], dashes[k + 8]);
    };

    struct VpDimLabel {
      double px = 0.0, py = 0.0, rot = 0.0, Hin = 0.1;
      std::string text;
      std::string fontFamily;
      uint32_t rgb = 0;
      const PlotRect* clip = nullptr;
      bool baseline = false;  ///< (px, py) is the baseline start, not the text's top-left.
      bool behind = false;    ///< Seen from behind: its glyphs run up instead of down (issue #1732).
      double align = 0.0;      ///< How much of its width the text lies back of (px, py): 0, 0.5 or 1.
    };
    std::vector<VpDimLabel> vpDimLabels;
    std::vector<PlotRect> viewportClips;
    viewportClips.reserve(L.viewports.size());
    // A filled convex polygon (an arrowhead, a table cell), cut to the viewport's rectangle. One that a
    // non-rectangular viewport cuts is left out.
    const auto fillPolygon = [&](std::vector<std::array<double, 2>> pts, const PlotRect* clip, uint32_t color) {
      const auto cut = [&](int axis, double limit, double sign) {
        std::vector<std::array<double, 2>> kept;
        for (size_t i = 0; i < pts.size(); ++i) {
          const std::array<double, 2> p = pts[i], q = pts[(i + 1) % pts.size()];
          const double dp = sign * (p[axis] - limit), dq = sign * (q[axis] - limit);
          if (dp >= 0.0)
            kept.push_back(p);
          if ((dp >= 0.0) != (dq >= 0.0))
            kept.push_back({p[0] + (q[0] - p[0]) * dp / (dp - dq), p[1] + (q[1] - p[1]) * dp / (dp - dq)});
        }
        pts = std::move(kept);
      };
      if (clip) {
        for (const auto& q : pts)
          if (clip->polygon.size() >= 3 && !PlotPointInPolygon(clip->polygon, q[0], q[1]))
            return;
        cut(0, clip->x0, 1.0);
        cut(0, clip->x1, -1.0);
        cut(1, clip->y0, 1.0);
        cut(1, clip->y1, -1.0);
      }
      if (pts.size() < 3)
        return;
      FPDF_PAGEOBJECT fill = FPDFPageObj_CreateNewPath(static_cast<float>(tr.X(pts[0][0]) * kPtPerIn),
                                                    static_cast<float>(tr.Y(pts[0][1]) * kPtPerIn));
      for (size_t i = 1; i < pts.size(); ++i)
        FPDFPath_LineTo(fill, static_cast<float>(tr.X(pts[i][0]) * kPtPerIn), static_cast<float>(tr.Y(pts[i][1]) * kPtPerIn));
      FPDFPath_Close(fill);
      FPDFPageObj_SetFillColor(fill, (color >> 16) & 0xffu, (color >> 8) & 0xffu, color & 0xffu, 255u);
      FPDFPath_SetDrawMode(fill, FPDF_FILLMODE_ALTERNATE, /*stroke=*/0);
      FPDFPage_InsertObject(page, fill);
    };
    const auto fillArrow = [&](const std::array<std::array<double, 2>, 3>& tri, const PlotRect* clip) {
      fillPolygon({tri[0], tri[1], tri[2]}, clip, curColor);
    };

    for (const Viewport& vp : L.viewports) {
      if (!vp.on || vp.hidePlot) continue;  // REQ-482: off/hidden viewports contribute no model output.
      // Per-viewport layer color override → packed 0xRRGGBB (0 = no override → black).
      // REQ-046/048: plot stroke color as packed 0xRRGGBB. A per-viewport VP Color override wins;
      // otherwise the entity's TRUE color (entity color, else layer color) — full-color plot (ADR-007
      // amended). \p entityColor is "ByLayer" for entities with none (e.g. survey points).
      auto resolveRgb = [&](const std::string& layer, const std::string& entityColor,
                            const std::string& entityPlotStyle = "Normal", bool applyTable = false,
                            bool ownColor = false) -> uint32_t {  // ownColor: a style's explicit colour, which VP Color leaves
        float rgba[4] = {0.f, 0.f, 0.f, 1.f};
        if (const std::string* ov = ownColor ? nullptr : ViewportLayerColorOverride(vp, layer)) {
          ResolveStoredColorForViewport(*ov, 0.f, 0.f, 0.f, 0.f, rgba);
        } else {
          std::string col = entityColor;
          if (col.empty() || col == "ByLayer") {
            const CadLayerRow* lr = FindDrawingLayerRowCi(st, layer);
            col = (lr && !lr->color.empty() && lr->color != "ByLayer") ? lr->color : "White";
          }
          ResolveStoredColorForViewport(col, 0.f, 0.f, 0.f, 0.f, rgba);
        }
        uint32_t rgb = (static_cast<uint32_t>(rgba[0] * 255.f) << 16) | (static_cast<uint32_t>(rgba[1] * 255.f) << 8) |
                       static_cast<uint32_t>(rgba[2] * 255.f);
        if (pagePlotStyles != nullptr && applyTable) {
          const CadLayerRow* lr = FindDrawingLayerRowCi(st, layer);
          const std::string styleName = (entityPlotStyle.empty() || entityPlotStyle == "ByLayer")
                                            ? (lr ? lr->plotStyleName : std::string("Normal")) : entityPlotStyle;
          int aci = 7;
          const std::string effective = CadColorEffectiveStorage(entityColor, lr ? lr->color : "White");
          (void)CadColorTryGetAci(effective, &aci);
          rgb = plotstyle::ApplyColor(*pagePlotStyles, plotstyle::Find(*pagePlotStyles, aci, styleName), rgb);
        } else if (pagePlotStyles == nullptr) {
          AdaptWhiteBlackToBackground(&rgba[0], &rgba[1], &rgba[2], true);  // REQ-048 legacy no-table behavior
          rgb = (static_cast<uint32_t>(rgba[0] * 255.f) << 16) | (static_cast<uint32_t>(rgba[1] * 255.f) << 8) |
                static_cast<uint32_t>(rgba[2] * 255.f);
        }
        return rgb;
      };
      const double vx0 = vp.paperXIn, vy0 = vp.paperYIn;
      const double vx1 = vp.paperXIn + vp.paperWIn, vy1 = vp.paperYIn + vp.paperHIn;
      // REQ-061: project model geometry through this viewport's camera. In plan view this is the
      // historical `cxp + (wx - modelCenterX)/s` centre+scale mapping to the bit; a rotated camera
      // gives the axonometric/perspective view onto the sheet.
      auto m2pz = [&](double wx, double wy, double wz, double* px, double* py) {
        ModelToPaperInThroughCamera(vp, wx, wy, wz, px, py);
      };
      auto m2p = [&](double wx, double wy, double* px, double* py) { m2pz(wx, wy, 0.0, px, py); };
      // The sheet angle of plan direction \p rot at a model point: a twisted view turns text with it.
      const auto sheetAngle = [&](double wx, double wy, double rot) {
        double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
        const double inch = vp.safeScale();
        m2p(wx, wy, &x0, &y0);
        m2p(wx + inch * std::cos(rot), wy + inch * std::sin(rot), &x1, &y1);
        return std::hypot(x1 - x0, y1 - y0) > 1.0e-4 ? std::atan2(y1 - y0, x1 - x0) : rot;
      };
      // Projects a model-space chain through this viewport's camera and strokes it, clipped to the viewport.
      PlotRect& vpRect = viewportClips.emplace_back(PlotRect{vx0, vy0, vx1, vy1});
      if (vp.clipBoundary.size() >= 2) {
        bool boundaryFinite = true;
        for (size_t i = 0; i < vp.clipBoundary.size(); ++i) {
          const auto& a = vp.clipBoundary[i];
          const auto& b = vp.clipBoundary[(i + 1) % vp.clipBoundary.size()];
          if (!std::isfinite(a.xIn) || !std::isfinite(a.yIn) || !std::isfinite(a.bulge) ||
              !std::isfinite(b.xIn) || !std::isfinite(b.yIn)) {
            boundaryFinite = false;
            break;
          }
          ForEachBulgeChord(a.xIn, a.yIn, b.xIn, b.yIn, a.bulge, 16,
                            [&](double x0, double y0, double x1, double y1) {
                              if (vpRect.polygon.empty()) vpRect.polygon.push_back({x0, y0});
                              vpRect.polygon.push_back({x1, y1});
                            });
        }
        if (vpRect.polygon.size() > 1 && vpRect.polygon.front() == vpRect.polygon.back())
          vpRect.polygon.pop_back();
        double twiceArea = 0.0;
        if (boundaryFinite) {
          for (size_t i = 0; i < vpRect.polygon.size(); ++i) {
            const auto& a = vpRect.polygon[i];
            const auto& b = vpRect.polygon[(i + 1) % vpRect.polygon.size()];
            if (!std::isfinite(a[0]) || !std::isfinite(a[1])) {
              boundaryFinite = false;
              break;
            }
            twiceArea += static_cast<double>(a[0]) * b[1] - static_cast<double>(a[1]) * b[0];
          }
        }
        if (!boundaryFinite || vpRect.polygon.size() < 3 || std::fabs(twiceArea) < 1.e-8)
          vpRect.polygon.clear();
      }
      curDashUnit = static_cast<float>(plotstroke::DashUnitIn(vp.safeScale()));
      auto emitModelChain = [&](const std::vector<std::array<double, 3>>& w, bool closed) {
        std::vector<std::array<double, 2>> pp(w.size());
        for (size_t i = 0; i < w.size(); ++i)
          m2pz(w[i][0], w[i][1], w[i][2], &pp[i][0], &pp[i][1]);
        addChain(pp, closed, &vpRect);
      };
      auto emitModelSeg = [&](double w0x, double w0y, double w1x, double w1y, double w0z = 0.0,
                              double w1z = 0.0) {
        emitModelChain({{w0x, w0y, w0z}, {w1x, w1y, w1z}}, false);
      };

      // Lines (REQ-028: also skip layers frozen in THIS viewport, matching the on-screen viewport render).
      for (size_t idx = 0; idx < st.drawing.lineCount(); ++idx) {
        const CadLineRecord ln = st.drawing.line(idx);
        if (idx < st.drawing.userLineAttrs.size() &&
            (!plottable(st.drawing.userLineAttrs[idx].layer) || IsLayerFrozenInViewport(vp, st.drawing.userLineAttrs[idx].layer)))
          continue;
        curColor = (idx < st.drawing.userLineAttrs.size())
                       ? resolveRgb(st.drawing.userLineAttrs[idx].layer, st.drawing.userLineAttrs[idx].color)
                       : 0x000000u;
        setLineStyle(idx < st.drawing.userLineAttrs.size() ? &st.drawing.userLineAttrs[idx] : nullptr,
                     idx < st.drawing.userLineAttrs.size() ? st.drawing.userLineAttrs[idx].layer : std::string("0"));
        emitModelSeg(ln.x0 + oX, ln.y0 + oY, ln.x1 + oX, ln.y1 + oY, ln.z0, ln.z1);
      }
      // Polylines.
      for (size_t pi = 0; pi < st.drawing.userPolylineOffsets.size(); ++pi) {
        if (pi < st.drawing.userPolylineAttrs.size() &&
            (!plottable(st.drawing.userPolylineAttrs[pi].layer) || IsLayerFrozenInViewport(vp, st.drawing.userPolylineAttrs[pi].layer)))
          continue;
        curColor = (pi < st.drawing.userPolylineAttrs.size())
                       ? resolveRgb(st.drawing.userPolylineAttrs[pi].layer, st.drawing.userPolylineAttrs[pi].color)
                       : 0x000000u;
        setLineStyle(pi < st.drawing.userPolylineAttrs.size() ? &st.drawing.userPolylineAttrs[pi] : nullptr,
                     pi < st.drawing.userPolylineAttrs.size() ? st.drawing.userPolylineAttrs[pi].layer : std::string("0"));
        const int start = st.drawing.userPolylineOffsets[pi];
        const int end = (pi + 1 < st.drawing.userPolylineOffsets.size())
                            ? st.drawing.userPolylineOffsets[pi + 1]
                            : static_cast<int>(st.drawing.vertexCount());
        std::vector<std::array<double, 3>> w;
        for (int k = start; k < end; ++k) {
          const size_t b = static_cast<size_t>(k);
          w.push_back({st.drawing.vertex(b).x + oX, st.drawing.vertex(b).y + oY, st.drawing.vertex(b).z});
        }
        emitModelChain(w, false);
      }
      const auto blockLayerFrozen = [&](const std::string& name) {
        const std::string layer = name.empty() ? std::string("0") : name;
        const CadLayerRow* row = FindDrawingLayerRowCi(st, layer);
        return (row != nullptr && row->frozen) || IsLayerFrozenInViewport(vp, layer);
      };
      // Block inserts (issue #1732): the segments the screen draws, at this viewport's annotation scale.
      for (size_t bi = 0; bi < st.drawing.cadBlockRefs.size(); ++bi) {
        const CadBlockRef& ref = st.drawing.cadBlockRefs[bi];
        const EntityAttributes insert = bi < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[bi] : EntityAttributes{};
        // An insert on a frozen layer hides its whole block, as in AutoCAD; one switched off only its own layer's.
        if (CadEntityIdHidden(&st.hiddenEntityIds, insert.id) || blockLayerFrozen(insert.layer) ||
            !CadAnnotativeVisibleAtActiveScale(ref.annotative, ref.annotativeVisibleScaleNames, &st.drawing.annotationScales,
                                               st.currentAnnotationScaleIndex, &vp, st.drawing.modelUnitsPerPlottedInch))
          continue;
        std::vector<CadBlockWorldSeg> segs;
        CadBlockCollectWorldLines(st.drawing.blockDefs,
                                  CadBlockRefForAnnotativeDisplay(ref, &vp, st.drawing.modelUnitsPerPlottedInch,
                                                                  &st.drawing.annotationScales, st.currentAnnotationScaleIndex),
                                  insert, &segs);
        for (const CadBlockWorldSeg& s : segs) {
          const std::string layer = s.attr.layer.empty() ? std::string("0") : s.attr.layer;
          if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
            continue;
          curColor = resolveRgb(layer, s.attr.color);
          setLineStyle(&s.attr, layer);
          emitModelSeg(s.x0 + oX, s.y0 + oY, s.x1 + oX, s.y1 + oY, s.z0, s.z1);
        }
      }
      // Circles (sampled to a polygon).
      for (size_t idx = 0; idx < st.drawing.circleCount(); ++idx) {  // cx,cy,z,r
        const CadCircleRecord c = st.drawing.circle(idx);
        if (idx < st.drawing.userCircleAttrs.size() &&
            (!plottable(st.drawing.userCircleAttrs[idx].layer) || IsLayerFrozenInViewport(vp, st.drawing.userCircleAttrs[idx].layer)))
          continue;
        curColor = (idx < st.drawing.userCircleAttrs.size())
                       ? resolveRgb(st.drawing.userCircleAttrs[idx].layer, st.drawing.userCircleAttrs[idx].color)
                       : 0x000000u;
        setLineStyle(idx < st.drawing.userCircleAttrs.size() ? &st.drawing.userCircleAttrs[idx] : nullptr,
                     idx < st.drawing.userCircleAttrs.size() ? st.drawing.userCircleAttrs[idx].layer : std::string("0"));
        const double cx = c.cx + oX, cy = c.cy + oY;
        const double cz = c.cz;  // REQ-061: carried through the viewport camera
        const double r = c.r;
        constexpr int kSeg = 72;
        std::vector<std::array<double, 3>> w;
        for (int k = 0; k <= kSeg; ++k) {  // the last point repeats the first, closing the polygon
          const double t = 2.0 * 3.14159265358979 * k / kSeg;
          w.push_back({cx + r * std::cos(t), cy + r * std::sin(t), cz});
        }
        emitModelChain(w, false);
      }
      // Arcs (sampled). REQ-028: skip layers frozen in this viewport (matches the on-screen viewport render).
      for (size_t ai = 0; ai < st.drawing.userArcs.size(); ++ai) {
        const std::string layer = ai < st.drawing.userArcAttrs.size() ? st.drawing.userArcAttrs[ai].layer : "0";
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        curColor = (ai < st.drawing.userArcAttrs.size())
                       ? resolveRgb(st.drawing.userArcAttrs[ai].layer, st.drawing.userArcAttrs[ai].color)
                       : 0x000000u;
        setLineStyle(ai < st.drawing.userArcAttrs.size() ? &st.drawing.userArcAttrs[ai] : nullptr,
                     ai < st.drawing.userArcAttrs.size() ? st.drawing.userArcAttrs[ai].layer : std::string("0"));
        const CadArc& a = st.drawing.userArcs[ai];
        const int kSeg = std::clamp(static_cast<int>(std::fabs(a.sweepRad) / 0.1) + 2, 2, 256);
        std::vector<std::array<double, 3>> w;
        for (int k = 0; k <= kSeg; ++k) {
          const double t = a.startRad + a.sweepRad * (static_cast<double>(k) / static_cast<double>(kSeg));
          w.push_back({static_cast<double>(a.cx + a.r * std::cos(t)) + oX,
                       static_cast<double>(a.cy + a.r * std::sin(t)) + oY, a.z});
        }
        emitModelChain(w, false);
      }
      // SPLINEs use adaptive tessellation, then each chord is projected through this viewport's
      // camera and clipped to its paper rectangle.
      for (size_t si = 0; si < st.drawing.cadSplines.size(); ++si) {
        const EntityAttributes* attr = si < st.drawing.cadSplineAttrs.size() ? &st.drawing.cadSplineAttrs[si] : nullptr;
        const std::string layer = attr && !attr->layer.empty() ? attr->layer : "0";
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        curColor = attr ? resolveRgb(layer, attr->color) : resolveRgb(layer, "ByLayer");
        setLineStyle(attr, layer);
        std::vector<spline::Vec3> points;
        spline::Tessellate(st.drawing.cadSplines[si], kSplineSampleTolerance, &points);
        std::vector<std::array<double, 3>> w;
        for (const auto& p : points)
          w.push_back({p.x + oX, p.y + oY, p.z});
        emitModelChain(w, false);
      }
      // REQ-495.1: alignments plot in each viewport from the same exact geometry, sampled for display only, in the
      // style's tangent, curve and spiral colours.
      for (const alignment::Alignment& al : st.drawing.alignments) {
        const std::string layer = al.layer.empty() ? std::string("0") : al.layer;
        if (al.Empty() || CadEntityIdHidden(&st.hiddenEntityIds, al.id) || !plottable(layer) ||
            IsLayerFrozenInViewport(vp, layer))
          continue;
        const AlignmentStyle* sty = AlignmentStyles::Resolve(st.drawing.alignmentStyles, al.style);
        setLineStyle(nullptr, layer);
        for (int ei = 0; ei < static_cast<int>(al.Entities().size()); ++ei) {
          const SurfaceComponentStyle* comp =
              sty != nullptr ? AlignmentStyles::ComponentForEntity(*sty, al.Entities()[static_cast<size_t>(ei)].kind) : nullptr;
          if (comp != nullptr && !comp->visible)
            continue;
          curColor = resolveRgb(layer, comp != nullptr ? comp->color : std::string("ByLayer"), "ByLayer", true);
          std::vector<std::array<double, 3>> w;
          for (const alignment::Point2& p : al.SampleEntityForDisplay(ei, kSplineSampleTolerance))
            w.push_back({p.x + oX, p.y + oY, 0.0});
          emitModelChain(w, false);
        }
      }
      {
        const bool paperSized = st.drawing.pdSize <= 0.0;
        const double halfSize = CadPointMarkerSize(st.drawing.pdSize, vp.paperHIn);
        std::vector<CadPointStroke> strokes;
        for (size_t pi = 0; pi < st.drawing.cadPoints.size(); ++pi) {
          const EntityAttributes* attr = pi < st.drawing.cadPointAttrs.size() ? &st.drawing.cadPointAttrs[pi] : nullptr;
          const std::string layer = attr && !attr->layer.empty() ? attr->layer : "0";
          if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
            continue;
          curColor = attr ? resolveRgb(layer, attr->color) : resolveRgb(layer, "ByLayer");
          setLineStyle(attr, layer);
          CadPoint point = st.drawing.cadPoints[pi];
          if (paperSized) {
            double x = 0.0, y = 0.0;
            m2pz(point.x + oX, point.y + oY, point.z, &x, &y);
            point = {x, y, 0.0};
          }
          CadPointDisplayStrokes(point, st.drawing.pdMode, halfSize, &strokes);
          for (const CadPointStroke& s : strokes) {
            if (paperSized)
              addChain({{s.x0, s.y0},
                        {s.x1, s.y1}}, false, &vpRect);
            else
              emitModelSeg(s.x0 + oX, s.y0 + oY, s.x1 + oX, s.y1 + oY, s.z0, s.z1);
          }
        }
      }
      // Survey-point crosses (fixed 0.05-inch size on the sheet).
      for (const SurveyPoint& sp : st.drawing.surveyPoints) {
        if (!plottable(sp.layer) || IsLayerFrozenInViewport(vp, sp.layer))
          continue;
        curColor = resolveRgb(sp.layer, "ByLayer");
        setLineStyle(nullptr, sp.layer);
        double pcx, pcy;
        m2p(static_cast<double>(sp.easting) + oX, static_cast<double>(sp.northing) + oY, &pcx, &pcy);
        constexpr double hc = 0.05;
        addChain({{pcx - hc, pcy}, {pcx + hc, pcy}}, false, &vpRect);
        addChain({{pcx, pcy - hc}, {pcx, pcy + hc}}, false, &vpRect);
      }
      // Surfaces (REQ-135): stroke the same display-geometry batches as the viewport.
      for (size_t si = 0; si < st.drawing.cadSurfaces.size(); ++si) {
        if (!SurfaceVisible(st, si) || si >= st.drawing.cadSurfaceAttrs.size())
          continue;
        const EntityAttributes& attr = st.drawing.cadSurfaceAttrs[si];
        if (!plottable(attr.layer) || IsLayerFrozenInViewport(vp, attr.layer))
          continue;
        const std::uint64_t id = attr.id;
        auto it = std::find_if(st.surfaceDisplayCache.begin(), st.surfaceDisplayCache.end(),
                               [&](const AppCommandState::SurfaceDisplayCacheEntry& e) { return e.surfaceId == id; });
        if (it == st.surfaceDisplayCache.end())
          continue;
        curColor = resolveRgb(attr.layer, attr.color);
        setLineStyle(&attr, attr.layer);
        // Edges arrive as independent segments. Consecutive edges that share an end point (a contour's run of
        // edges) are stroked as one chain, so a dashed edge keeps its pattern across the joints. Unconnected
        // edges (e.g. triangle edges) start their own chain, as before.
        auto emitSurf = [&](const std::vector<float>& verts) {
          std::vector<std::array<double, 3>> run;
          auto flushRun = [&]() {
            if (run.size() >= 2)
              emitModelChain(run, false);
            run.clear();
          };
          for (size_t i = 0; i + 5 < verts.size(); i += 6) {
            const std::array<double, 3> a{static_cast<double>(verts[i]) + oX, static_cast<double>(verts[i + 1]) + oY,
                                          static_cast<double>(verts[i + 2])};
            const std::array<double, 3> b{static_cast<double>(verts[i + 3]) + oX, static_cast<double>(verts[i + 4]) + oY,
                                          static_cast<double>(verts[i + 5])};
            if (run.empty() || run.back() != a) {  // exact match: the same vertex, so the same float values
              flushRun();
              run.push_back(a);
            }
            run.push_back(b);
          }
          flushRun();
        };
        const CadSurface& surface = st.drawing.cadSurfaces[si];
        if (surface.reducedDisplayLod && surface.tin && it->style.triangles.visible) {
          // LOD is a viewport choice only (REQ-508). Plot from every authoritative TIN face instead
          // of the reduced viewport cache so reduced and high LOD drawings produce the same sheet.
          const auto& vertices = surface.tin->vertsXyz;
          const auto& indices = surface.tin->indices;
          std::vector<float> fullDetailEdges;
          fullDetailEdges.reserve(indices.size() * 6);
          const auto appendEdge = [&](std::uint32_t a, std::uint32_t b) {
            fullDetailEdges.insert(fullDetailEdges.end(), {
                static_cast<float>(vertices[a * 3]), static_cast<float>(vertices[a * 3 + 1]),
                static_cast<float>(vertices[a * 3 + 2]), static_cast<float>(vertices[b * 3]),
                static_cast<float>(vertices[b * 3 + 1]), static_cast<float>(vertices[b * 3 + 2])});
          };
          for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const std::uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
            appendEdge(a, b);
            appendEdge(b, c);
            appendEdge(c, a);
          }
          emitSurf(fullDetailEdges);
        } else {
          emitSurf(it->triangleEdges);
        }
        emitSurf(it->minorContours);
        emitSurf(it->majorContours);
        emitSurf(it->borderEdges);
        for (const auto& ab : it->arrowLineBuffers)
          emitSurf(ab);
        auto wit = std::find_if(st.surfaceWatershedCache.begin(), st.surfaceWatershedCache.end(),
                                [&](const AppCommandState::SurfaceWatershedCacheEntry& e) {
                                  return e.surfaceId == id;
                                });
        if (wit != st.surfaceWatershedCache.end()) {
          emitSurf(wit->basinOutlines);
        }
      }
      {
        setDefaultStyle();
        auto emitPreview = [&](const std::vector<float>& verts) {
          for (size_t i = 0; i + 5 < verts.size(); i += 6)
            emitModelSeg(static_cast<double>(verts[i]) + oX, static_cast<double>(verts[i + 1]) + oY,
                         static_cast<double>(verts[i + 3]) + oX, static_cast<double>(verts[i + 4]) + oY,
                         static_cast<double>(verts[i + 2]), static_cast<double>(verts[i + 5]));
        };
        curColor = 0xf259bfu;
        emitPreview(st.catchmentPreviewLines);
        curColor = 0xffeb1fu;
        emitPreview(st.waterDropPreviewLines);
      }
      CadDimStrokeParams dsp;
      dsp.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;
      dsp.arrowSizeInches = st.drawing.activeDimensionStyle.arrowSizeInches;
      dsp.arrowScale = st.viewportDimArrowScale;  // issue #1676: the plot matches the screen
      dsp.arrowType = st.drawing.activeDimensionStyle.arrowType;
      for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
        const CadAnnotation& ann = st.drawing.cadAnnotations[ai];
        if (!CadAnnotationIsDimension(ann) ||
            !CadAnnotativeVisibleAtActiveScale(ann.annotative, ann.annotativeVisibleScaleNames,
                &st.drawing.annotationScales, st.currentAnnotationScaleIndex, &vp,
                st.drawing.modelUnitsPerPlottedInch))
          continue;
        const EntityAttributes* aa =
            (ai < st.drawing.cadAnnotationAttrs.size()) ? &st.drawing.cadAnnotationAttrs[ai] : nullptr;
        const std::string layer = aa ? (aa->layer.empty() ? std::string("0") : aa->layer) : std::string("0");
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        curColor = (aa) ? resolveRgb(layer, aa->color) : resolveRgb(layer, "ByLayer");
        setLineStyle(aa, layer);
        const auto& dimensionStyle = CadDimensionStyleForAnnotation(st, ann);
        dsp.style = &dimensionStyle;
        dsp.arrowType = dimensionStyle.arrowType;
        dsp.arrowSizeInches = dimensionStyle.arrowSizeInches;
        // Issue #1676: this viewport's annotation scale sizes the arrows, lines AND label together.
        dsp.modelUnitsPerPlottedInch = CadDimModelUnitsPerPlottedInch(
            ann, &dimensionStyle, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
            st.currentAnnotationScaleIndex, &vp, false);
        CadDimWorldStrokes strokes;
        if (!CadDimBuildWorldStrokes(ann, dsp, &strokes))
          continue;
        // A viewport plots the plan: a tilted dimension's strokes (issue #1700) where they show from above.
        const auto plan = [&](double x, double y, double* px, double* py) {
          const ray3d::Vec3 q = CadAnnotationPlaneToLocal(ann, x, y);
          m2p(q.x + oX, q.y + oY, px, py);
        };
        for (const CadDimWorldSeg& seg : strokes.segs) {
          double p0x = 0.0, p0y = 0.0, p1x = 0.0, p1y = 0.0;
          plan(seg.x0, seg.y0, &p0x, &p0y);
          plan(seg.x1, seg.y1, &p1x, &p1y);
          addChain({{p0x, p0y}, {p1x, p1y}}, false, &vpRect);
        }
        for (const auto& arrow : strokes.arrows) {
          std::array<std::array<double, 2>, 3> tri{};
          plan(arrow.x0, arrow.y0, &tri[0][0], &tri[0][1]);
          plan(arrow.x1, arrow.y1, &tri[1][0], &tri[1][1]);
          plan(arrow.x2, arrow.y2, &tri[2][0], &tri[2][1]);
          fillArrow(tri, &vpRect);  // its outline is among the segments
        }
        double lpx = 0.0, lpy = 0.0;
        plan(strokes.labelX, strokes.labelY, &lpx, &lpy);
        if (!ann.text.empty()) {
          VpDimLabel lab;
          lab.px = lpx;
          lab.py = lpy;
          lab.rot = strokes.labelRotRad;
          if (CadAnnotationTilted(ann)) {  // the direction the label shows from above (issue #1700)
            const ray3d::Vec3 l0 = CadAnnotationPlaneToLocal(ann, strokes.labelX, strokes.labelY);
            const ray3d::Vec3 l1 = CadAnnotationPlaneToLocal(ann, strokes.labelX + std::cos(strokes.labelRotRad),
                                                             strokes.labelY + std::sin(strokes.labelRotRad));
            if (std::hypot(l1.x - l0.x, l1.y - l0.y) > 1e-9)
              lab.rot = std::atan2(l1.y - l0.y, l1.x - l0.x);
          }
          const ray3d::Vec3 labelAt = CadAnnotationPlaneToLocal(ann, strokes.labelX, strokes.labelY);
          lab.rot = sheetAngle(labelAt.x + oX, labelAt.y + oY, lab.rot);
          const double vpScale = vp.safeScale();  // model units per paper inch
          const double dimTextWorld = CadDimTextHeightWorld(ann, &dimensionStyle, dsp.modelUnitsPerPlottedInch);
          lab.Hin = (std::max)(0.01, vpScale > 0.0 ? dimTextWorld / vpScale : ann.plottedHeightInches);
          lab.baseline = true;  // centred on its point, as on screen
          lab.align = 0.5;
          lab.px += 0.5 * lab.Hin * std::sin(lab.rot);
          lab.py -= 0.5 * lab.Hin * std::cos(lab.rot);
          lab.text = ann.text;
          lab.fontFamily = ann.fontFamily;
          lab.rgb = curColor;
          lab.clip = &vpRect;
          vpDimLabels.push_back(std::move(lab));
        }
      }
      // An MTEXT frame's lines, aligned in it by its attachment, along its own axes: \p Hm the text height in
      // model units, \p Hin in sheet inches.
      const auto plotViewportMtext = [&](const CadAnnotation& ann, double Hm, double Hin, uint32_t rgb, bool behind = false) {
        std::vector<std::string> lines;
        SplitPlainTextLines(MtextRichFlattenToPlain(ann.text), &lines);
        const int attach = std::clamp(ann.mtextAttach, 1, 9) - 1, column = attach % 3, row = attach / 3;
        const double pitch = Hm * ann.mtextBaselineSpacing, frameW = CadMtextFrameWidth(ann), frameH = CadMtextFrameHeight(ann);
        const double left = (std::min)(ann.boxMinX, ann.boxMaxX), top = (std::max)(ann.boxMinY, ann.boxMaxY);
        const double cr = std::cos(ann.rotationRad), sr = std::sin(ann.rotationRad);
        const double lx = 0.5 * static_cast<double>(column) * frameW;
        double down = Hm + 0.5 * static_cast<double>(row) * (frameH - Hm - pitch * static_cast<double>(lines.size() - 1));  // a bottom line's baseline is on the frame's bottom
        for (const std::string& ln : lines) {
          double lpx = 0.0, lpy = 0.0;
          const double drop = behind ? -down : down;
          m2p(static_cast<double>(left + lx * cr + drop * sr) + oX, static_cast<double>(top + lx * sr - drop * cr) + oY, &lpx, &lpy);
          down += pitch;
          if (ln.empty())
            continue;
          VpDimLabel lab;
          lab.px = lpx;
          lab.py = lpy;
          lab.rot = sheetAngle(left + oX, top + oY, ann.rotationRad);
          lab.behind = behind;
          lab.baseline = true;
          lab.align = 0.5 * static_cast<double>(column);
          lab.Hin = Hin;
          lab.text = ln;
          lab.fontFamily = ann.fontFamily;
          lab.rgb = rgb;
          lab.clip = &vpRect;
          vpDimLabels.push_back(std::move(lab));
        }
      };
      // Multileaders: their leaders, arrowheads and labels, where they show from above.
      for (size_t mi = 0; mi < st.drawing.cadMultileaders.size(); ++mi) {
        CadMultileader ml = st.drawing.cadMultileaders[mi];
        const EntityAttributes* ma = mi < st.drawing.cadMultileaderAttrs.size() ? &st.drawing.cadMultileaderAttrs[mi] : nullptr;
        const std::string layer = ma && !ma->layer.empty() ? ma->layer : std::string("0");
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        const auto* namedStyle = MultileaderStyles::Find(st.drawing.multileaderStyles, ml.styleName);
        const MultileaderStyle& style = namedStyle ? *namedStyle : st.drawing.activeMultileaderStyle;
        const double mup = ml.annotative ? ViewportAnnotationScaleModelUnitsPerPaperInch(vp, &st.drawing.annotationScales)
                                        : st.drawing.modelUnitsPerPlottedInch;
        if (StyleProperty(style.props, "arrowSymbol") == "None")
          ml.showArrow = false;
        if (style.props.count("leaderType"))
          ml.splinePath = StyleProperty(style.props, "leaderType") == "Spline";
        const std::string own = ma ? ma->color : std::string("ByLayer");
        const std::string leaderColor = StyleProperty(style.props, "leaderColor");
        const auto styleRgb = [&](const std::string& color, const std::string& plotStyle, bool table) {
          const bool explicitColor = !color.empty() && color != "ByBlock" && color != "ByLayer";
          return resolveRgb(layer, color.empty() || color == "ByBlock" ? own : color, plotStyle, table, explicitColor);
        };
        curColor = styleRgb(leaderColor, "Normal", false);
        setLineStyle(ma, layer);
        const auto at = [&](double x, double y) {
          std::array<double, 2> q{};
          m2p(x + oX, y + oY, &q[0], &q[1]);
          return q;
        };
        const double arrow = ml.arrowSizeWorld > 0.0 && !ml.annotative ? ml.arrowSizeWorld : (std::max)(style.arrowSizeInches, .001) * mup;
        const auto plotPath = [&](const std::vector<double>& path) {
          std::vector<std::array<double, 2>> chain;
          if (ml.splinePath && path.size() >= 9) {  // the curve the screen draws (DrawQtLeaderPath)
            std::array<double, 2> from = at(path[0], path[1]);
            chain.push_back(from);
            for (size_t i = 3; i + 5 < path.size(); i += 3) {
              const auto control = at(path[i], path[i + 1]);
              std::array<double, 2> to = at(path[i + 3], path[i + 4]);
              if (i + 6 != path.size())
                to = {0.5 * (control[0] + to[0]), 0.5 * (control[1] + to[1])};
              for (int k = 1; k <= 12; ++k) {
                const double u = static_cast<double>(k) / 12.0, v = 1.0 - u;
                chain.push_back({v * v * from[0] + 2.0 * u * v * control[0] + u * u * to[0],
                                 v * v * from[1] + 2.0 * u * v * control[1] + u * u * to[1]});
              }
              from = to;
            }
          } else {
            for (size_t i = 0; i + 2 < path.size(); i += 3)
              chain.push_back(at(path[i], path[i + 1]));
          }
          addChain(chain, false, &vpRect);
          const CadLeaderArrowHead head = CadMultileaderArrow(ml, path, arrow);
          if (head.valid) {
            const std::array<std::array<double, 2>, 3> tri{{at(head.tipX, head.tipY), at(head.b1x, head.b1y), at(head.b2x, head.b2y)}};
            addChain({tri[0], tri[1], tri[2]}, true, &vpRect);
            fillArrow(tri, &vpRect);
          }
        };
        if (StyleProperty(style.props, "leaderType") != "None")
          plotPath(ml.pathXyz);
        for (const std::vector<double>& branch : ml.extraLeaderPaths)
          plotPath(branch);
        if (ml.label.text.empty() || StyleProperty(style.props, "contentType", "Mtext") != "Mtext")
          continue;
        CadAnnotation label = ml.label;
        if (!label.ovFont) {
          const auto* textStyle = TextStyles::Find(st.drawing.textStyles, style.textFont);
          label.fontFamily = textStyle ? textStyle->fontFamily : style.textFont;
        }
        label.kind = CadAnnotation::Kind::Mtext;
        CadAnnotationFlattenToPlan(label);
        if (!label.ovHeight)
          label.plottedHeightInches = style.textSizeInches;
        const double Hm = (std::max)(label.plottedHeightInches * mup, 1.0e-6);
        const std::string textColor = StyleProperty(style.props, "textColor");
        plotViewportMtext(label, Hm, std::max<double>(0.01, Hm / vp.safeScale()),
                          styleRgb(textColor, ma ? ma->plotStyleName : std::string("Normal"), true));
      }
      // The drawing's texts, then those its block inserts show (issue #1732).
      const std::vector<CadBlockShownText> blockTexts =
          CadBlockShownTexts(st.drawing.blockDefs, st.drawing.cadBlockRefs, st.drawing.cadBlockRefAttrs, &vp,
                             st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales, st.currentAnnotationScaleIndex);
      const size_t ownTexts = st.drawing.cadAnnotations.size();
      for (size_t ai = 0; ai < ownTexts + blockTexts.size(); ++ai) {
        const CadBlockShownText* blockText = ai >= ownTexts ? &blockTexts[ai - ownTexts] : nullptr;
        if (blockText && (CadEntityIdHidden(&st.hiddenEntityIds, blockText->attr.id) || blockLayerFrozen(blockText->insertLayer)))
          continue;
        CadAnnotation styled;
        if (blockText) {  // its text style's font, as on screen
          styled = blockText->text;
          if (const TextStyle* style = TextStyles::Find(st.drawing.textStyles, styled.styleName))
            styled.fontFamily = style->fontFamily;
        }
        const CadAnnotation& source = blockText ? styled : st.drawing.cadAnnotations[ai];
        // A viewport plots the plan: a tilted TEXT or MTEXT (issue #1700) plots where it shows from
        // above, along the direction its baseline shows there (its glyphs are not foreshortened).
        CadAnnotation planText;
        const bool tiltedText = CadAnnotationTilted(source);
        bool behind = false;
        if (tiltedText) {
          planText = source;
          if (CadAnnotationIsDimension(planText))
            continue;  // drawn above
          behind = CadAnnotationFlattenShown(planText);
        }
        const CadAnnotation& ann = tiltedText ? planText : source;
        if (CadAnnotationIsDimension(ann) ||
            (ann.kind != CadAnnotation::Kind::Text && ann.kind != CadAnnotation::Kind::Mtext &&
             ann.kind != CadAnnotation::Kind::Table) ||
            (ann.kind != CadAnnotation::Kind::Table && ann.text.empty()))
          continue;
        const EntityAttributes* aa = blockText ? &blockText->attr
                                     : ai < st.drawing.cadAnnotationAttrs.size() ? &st.drawing.cadAnnotationAttrs[ai] : nullptr;
        const std::string layer = aa ? (aa->layer.empty() ? std::string("0") : aa->layer) : std::string("0");
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        if (ann.kind == CadAnnotation::Kind::Table && ann.tableCols > 0) {
          std::vector<CadTableCellRect> cells;
          CadTableLayoutCells(ann.boxMinX, ann.boxMinY, ann.boxMaxX, ann.boxMaxY, ann.tableCols, ann.tableCells,
                              &cells);
          curColor = aa ? resolveRgb(layer, aa->color, aa->plotStyleName, true)
                        : resolveRgb(layer, "ByLayer", "ByLayer", true);
          setLineStyle(aa, layer);
          if (!cells.empty()) {
            const double left = cells.front().x0 + oX, right = cells.back().x1 + oX;
            const double bottom = cells.back().y0 + oY, top = cells.front().y1 + oY;
            emitModelChain({{left, bottom, 0.0}, {right, bottom, 0.0}, {right, top, 0.0}, {left, top, 0.0}}, true);
            const size_t cols = static_cast<size_t>(ann.tableCols);
            for (size_t ci = 1; ci < cols; ++ci) {
              const double x = cells[ci].x0 + oX;
              emitModelSeg(x, bottom, x, top);
            }
            for (size_t ci = cols; ci < cells.size(); ci += cols) {
              const double y = cells[ci].y1 + oY;
              emitModelSeg(left, y, right, y);
            }
          }
          for (size_t ci = 0; ci < cells.size() && ci < ann.tableCells.size(); ++ci) {
            double cpx = 0.0, cpy = 0.0;
            m2p(static_cast<double>(cells[ci].x0) + oX, static_cast<double>(cells[ci].y0) + oY, &cpx, &cpy);
            VpDimLabel tlab;
            tlab.px = cpx;
            tlab.py = cpy;
            tlab.rot = 0.0;
            tlab.Hin =
                std::max<double>(0.01, AnnotationPlottedHeightThroughViewport(ann, vp, st.drawing.modelUnitsPerPlottedInch));
            tlab.text = ann.tableCells[ci];
            tlab.fontFamily = ann.fontFamily;
            tlab.rgb = (aa) ? resolveRgb(layer, aa->color, aa->plotStyleName, true) : resolveRgb(layer, "ByLayer", "Normal", true);
            tlab.clip = &vpRect;
            vpDimLabels.push_back(std::move(tlab));
          }
          continue;
        }
        if (ann.kind == CadAnnotation::Kind::Mtext) {
          const double Hm = CadAnnotationHeightWorld(
              ann, AnnotativeModelUnitsPerPlottedInch(ann, &vp, st.drawing.modelUnitsPerPlottedInch,
                                                      &st.drawing.annotationScales, st.currentAnnotationScaleIndex));
          plotViewportMtext(CadAnnotationAsDrawn(ann, &vp, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                                                 st.currentAnnotationScaleIndex),
                            Hm, std::max<double>(0.01, Hm / vp.safeScale()),
                            (aa) ? resolveRgb(layer, aa->color, aa->plotStyleName, true) : resolveRgb(layer, "ByLayer", "Normal", true), behind);
          continue;
        }
        double lpx = 0.0, lpy = 0.0;
        m2p(static_cast<double>(ann.insX) + oX, static_cast<double>(ann.insY) + oY, &lpx, &lpy);
        VpDimLabel lab;
        lab.px = lpx;
        lab.py = lpy;
        lab.rot = sheetAngle(ann.insX + oX, ann.insY + oY, ann.rotationRad);
        lab.behind = behind;
        lab.baseline = ann.kind == CadAnnotation::Kind::Text;  // a model TEXT's insertion is its baseline
        lab.Hin = std::max<double>(0.01, AnnotationPlottedHeightThroughViewport(ann, vp, st.drawing.modelUnitsPerPlottedInch));
        lab.text = ann.text;
        lab.fontFamily = ann.fontFamily;
        lab.rgb = (aa) ? resolveRgb(layer, aa->color, aa->plotStyleName, true) : resolveRgb(layer, "ByLayer", "Normal", true);
        lab.clip = &vpRect;
        vpDimLabels.push_back(std::move(lab));
      }
      for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
        const CadTable& tbl = st.drawing.cadTables[ti];
        const EntityAttributes* ta =
            (ti < st.drawing.cadTableAttrs.size()) ? &st.drawing.cadTableAttrs[ti] : nullptr;
        const std::string layer = ta ? (ta->layer.empty() ? std::string("0") : ta->layer) : std::string("0");
        if (!plottable(layer) || IsLayerFrozenInViewport(vp, layer))
          continue;
        const int rows = CadTableRowCount(tbl);
        const CadTableStyle* tableStyle = CadTableFindStyle(st.drawing.tableStyles, tbl.styleName);
        const std::map<std::string, std::string> noProperties;
        const auto& properties = tableStyle ? tableStyle->props : noProperties;
        curColor = (ta) ? resolveRgb(layer, ta->color) : resolveRgb(layer, "ByLayer");
        setLineStyle(ta, layer);
        const auto at = [&](double lx, double ly) {
          const ray3d::Vec3 q = CadTableLocalToPoint3(tbl, lx, ly);
          std::array<double, 2> out{};
          m2pz(q.x + oX, q.y + oY, q.z, &out[0], &out[1]);
          return out;
        };
        const std::string own = ta ? ta->color : std::string("ByLayer");
        const auto styled = [&](const std::string& color) { return color.empty() || color == "ByBlock" ? own : color; };
        const auto styleRgb = [&](const std::string& color, const std::string& plotStyle, bool table) {
          return resolveRgb(layer, styled(color), plotStyle, table, !color.empty() && color != "ByBlock" && color != "ByLayer");
        };
        const auto cellKind = [&](size_t ci) -> std::string {
          const size_t row = ci / static_cast<size_t>(tbl.cols);
          return row == 0 && tbl.mergeTitleRow ? "Title" : row == (tbl.mergeTitleRow ? 1u : 0u) ? "Header" : "Data";
        };
        // Each cell's fill and border as its style gives them, as the screen draws them.
        for (size_t ci = 0; ci < static_cast<size_t>(rows * tbl.cols); ++ci) {
          const CadTableCellRect cell = CadTableLocalCellRect(tbl, static_cast<int>(ci));
          if (cell.x1 <= cell.x0 || cell.y1 <= cell.y0)
            continue;
          const std::vector<std::array<double, 2>> box{at(cell.x0, cell.y0), at(cell.x1, cell.y0), at(cell.x1, cell.y1), at(cell.x0, cell.y1)};
          const std::string kind = cellKind(ci);
          const std::string fill = StyleProperty(properties, kind + ".fillColor", "None");
          if (fill != "None") {
            float rgba[4] = {0.f, 0.f, 0.f, 1.f};  // a fill keeps its colour; only ink turns dark on the sheet
            const CadLayerRow* lr = FindDrawingLayerRowCi(st, layer);
            ResolveStoredColorForViewport(CadColorEffectiveStorage(styled(fill), lr ? lr->color : "White"), 0.f, 0.f, 0.f, 0.f, rgba);
            fillPolygon(box, &vpRect, (static_cast<uint32_t>(rgba[0] * 255.f) << 16) | (static_cast<uint32_t>(rgba[1] * 255.f) << 8) |
                                          static_cast<uint32_t>(rgba[2] * 255.f));
          }
          if (!StyleFlag(properties, kind + ".bordersVisible", true))
            continue;
          curColor = styleRgb(StyleProperty(properties, kind + ".borderColor"), "Normal", false);
          addChain(box, true, &vpRect);
        }
        if (tableStyle != nullptr && !tableStyle->borderColor.empty()) {
          curColor = styleRgb(tableStyle->borderColor, "Normal", false);
          addChain({at(0.0, 0.0), at(tbl.width, 0.0), at(tbl.width, tbl.height), at(0.0, tbl.height)}, true, &vpRect);
        }
        const double tableMup = (std::max)(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
        for (size_t ci = 0; ci < tbl.cells.size() && ci < static_cast<size_t>(rows * tbl.cols); ++ci) {
          const CadTableCellRect local = CadTableLocalCellRect(tbl, static_cast<int>(ci));
          if (local.x1 <= local.x0 || local.y1 <= local.y0 || tbl.cells[ci].empty())
            continue;
          const size_t row = ci / static_cast<size_t>(tbl.cols);
          const std::string kind = cellKind(ci);
          const double rowHeight = ci < tbl.cellTextHeightsInches.size() && tbl.cellTextHeightsInches[ci] > 0.0
              ? tbl.cellTextHeightsInches[ci]
              : row < tbl.rowTextHeightsInches.size() ? tbl.rowTextHeightsInches[row] : tbl.plottedHeightInches;
          const double Hm = (std::max)(static_cast<double>(StyleNumber(properties, kind + ".textHeight", rowHeight)) * tableMup, 1.0e-5);
          const std::string alignment = StyleProperty(properties, kind + ".alignment", CadTableDefaultTextAlignment(tbl, row));
          const double marginX = static_cast<double>(StyleNumber(properties, kind + ".horizontalMargin", 0)) * tableMup;
          const double marginY = static_cast<double>(StyleNumber(properties, kind + ".verticalMargin", 0)) * tableMup;
          const double cellW = local.x1 - local.x0, cellH = local.y1 - local.y0;
          const bool center = alignment.find("Center") != std::string::npos, right = alignment.find("Right") != std::string::npos;
          const double along = center ? 0.5 * cellW : right ? cellW - marginX : marginX;
          const double down = alignment.find("Middle") != std::string::npos   ? 0.5 * (cellH + Hm)
                             : alignment.find("Bottom") != std::string::npos ? cellH - marginY
                                                                             : marginY + Hm;
          // The baseline's start in the table's own plane, seen as the grid is.
          VpDimLabel tlab;
          const double textTop = CadTableCellTextTop(tbl, local), textBottom = CadTableCellTextBottom(tbl, local);
          const double base = textTop + (textBottom - textTop) * down / cellH;
          const auto start = at(local.x0 + along, base), cellLeft = at(local.x0, base), cellRight = at(local.x1, base);
          const double cpx = start[0], cpy = start[1];
          tlab.rot = std::atan2(cellRight[1] - cellLeft[1], cellRight[0] - cellLeft[0]);
          tlab.px = cpx;
          tlab.py = cpy;
          tlab.baseline = true;
          tlab.align = center ? 0.5 : right ? 1.0 : 0.0;
          tlab.Hin = std::max<double>(0.01, Hm / vp.safeScale());
          tlab.text = MtextRichFlattenToPlain(tbl.cells[ci]);
          const auto* cellStyle = TextStyles::Find(st.drawing.textStyles, StyleProperty(properties, kind + ".textStyle"));
          tlab.fontFamily = cellStyle ? cellStyle->fontFamily : tbl.fontFamily;
          const std::string textColor = !tableStyle ? std::string() : kind == "Title" ? tableStyle->titleTextColor
                                        : kind == "Header" ? tableStyle->headerTextColor : tableStyle->dataTextColor;
          tlab.rgb = styleRgb(textColor, ta ? ta->plotStyleName : std::string("Normal"), true);
          tlab.clip = &vpRect;
          vpDimLabels.push_back(std::move(tlab));
        }
      }
      // Viewport border — only if the viewport's layer is plottable. Always black.
      if (plottable(vp.layer)) {
        curColor = 0x000000u;
        setDefaultStyle();
        if (vpRect.polygon.empty())
          addChain({{vx0, vy0}, {vx1, vy0}, {vx1, vy1}, {vx0, vy1}}, true, nullptr);
        else
          addChain(vpRect.polygon, true, nullptr);
      }
    }

    // Native paper-space sheet geometry (REQ-049): lines/circles/arcs/ellipses/polylines drawn directly
    // on the sheet — already in paper inches, so emitted straight (no viewport transform). Colored per
    // REQ-048 (entity color, else layer color; per-viewport overrides do not apply to the sheet); layers
    // that are off/frozen/non-plottable are excluded. Native sheet TEXT is pending (see task log C2).
    {
      auto sheetRgb = [&](const std::string& layer, const std::string& entityColor) -> uint32_t {
        std::string col = entityColor;
        if (col.empty() || col == "ByLayer") {
          const CadLayerRow* lr = FindDrawingLayerRowCi(st, layer);
          col = (lr && !lr->color.empty() && lr->color != "ByLayer") ? lr->color : "White";
        }
        float rgba[4] = {0.f, 0.f, 0.f, 1.f};
        ResolveStoredColorForViewport(col, 0.f, 0.f, 0.f, 0.f, rgba);
        if (pagePlotStyles == nullptr)
          AdaptWhiteBlackToBackground(&rgba[0], &rgba[1], &rgba[2], true);  // REQ-048 legacy no-table behavior
        return (static_cast<uint32_t>(rgba[0] * 255.f) << 16) | (static_cast<uint32_t>(rgba[1] * 255.f) << 8) |
               static_cast<uint32_t>(rgba[2] * 255.f);
      };
      auto sheetAttr = [&](const std::vector<EntityAttributes>& v, size_t i) -> const EntityAttributes* {
        return i < v.size() ? &v[i] : nullptr;
      };
      curDashUnit = static_cast<float>(plotstroke::kSheetDashUnitIn);
      // Sheet geometry is already in paper inches and is not clipped, so it strokes with a null clip rectangle.
      const PlotRect* noClip = nullptr;
      // REQ-446 style for a sheet entity: its own lineweight/linetype, ByLayer through its layer.
      auto sheetStyle = [&](const EntityAttributes* a) {
        setLineStyle(a, a ? a->layer : std::string("0"));
      };

      // Solid sheet fills (REQ-049 — closes the ADR-011 plot gap). Every native filled region plots as a
      // solid fill in its resolved entity/layer color and opacity, matching the on-screen paper overlay (which
      // scanline-fills every region regardless of pattern). One PDF path per region, all loops closed and
      // filled even-odd so concave outlines and island holes render correctly. Inserted first so fills sit
      // under the linework, as on screen. No REQ-048 white/black adaptation here — fills carry their true
      // color (the overlay does not adapt them either).
      struct FillColor {
        uint32_t rgb = 0xd8d8d8u;
        unsigned int alpha = 255u;
      };
      auto fillColor = [&](size_t fi) -> FillColor {
        float rgba[4] = {0.85f, 0.85f, 0.85f, 1.f};  // on-screen default when a region has no attrs
        if (fi < L.paperFilledRegionAttrs.size()) {
          const EntityAttributes& fa = L.paperFilledRegionAttrs[fi];
          const CadLayerRow* layer = FindDrawingLayerRowCi(st, fa.layer.empty() ? "0" : fa.layer);
          std::string col = fa.color;
          if (col.empty() || col == "ByLayer") {
            col = (layer && !layer->color.empty() && layer->color != "ByLayer") ? layer->color : "White";
          }
          ResolveStoredColorForViewport(col, EffectiveEntityTransparency01(fa, layer), 0.f, 0.f, 0.f, rgba);
          const unsigned int alpha =
              std::isfinite(rgba[3])
                  ? static_cast<unsigned int>(std::clamp(static_cast<int>(std::lround(rgba[3] * 255.f)), 0, 255))
                  : 255u;
          uint32_t rgb = (static_cast<uint32_t>(rgba[0] * 255.f) << 16) | (static_cast<uint32_t>(rgba[1] * 255.f) << 8) |
                         static_cast<uint32_t>(rgba[2] * 255.f);
          if (pagePlotStyles != nullptr) {
            const std::string styleName = (fa.plotStyleName.empty() || fa.plotStyleName == "ByLayer")
                                              ? (layer ? layer->plotStyleName : std::string("Normal")) : fa.plotStyleName;
            int aci = 7;
            (void)CadColorTryGetAci(CadColorEffectiveStorage(fa.color, layer ? layer->color : "White"), &aci);
            rgb = plotstyle::ApplyColor(*pagePlotStyles, plotstyle::Find(*pagePlotStyles, aci, styleName), rgb);
          }
          return {rgb, alpha};
        }
        const uint32_t rgb = (static_cast<uint32_t>(rgba[0] * 255.f) << 16) |
                             (static_cast<uint32_t>(rgba[1] * 255.f) << 8) | static_cast<uint32_t>(rgba[2] * 255.f);
        return {rgb, 255u};
      };
      for (size_t fi = 0; fi < L.paperFilledRegions.size(); ++fi) {
        const CadFilledRegion& fr = L.paperFilledRegions[fi];
        if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)  // < 3 vertices × 3 floats
          continue;
        if (fi < L.paperFilledRegionAttrs.size() && !plottable(L.paperFilledRegionAttrs[fi].layer))
          continue;
        FPDF_PAGEOBJECT fillObj = nullptr;
        for (size_t lp = 0; lp < fr.loopStart.size(); ++lp) {
          const int begin = fr.loopStart[lp];
          const int cnt = fr.loopCount(lp);
          if (cnt < 3)
            continue;
          for (int k = 0; k < cnt; ++k) {
            const size_t vi = static_cast<size_t>(begin + k);
            // Paper fills are 2D (ADR-025 (g)) — Z is ignored here, the sheet has no depth.
            const double vx = tr.X(fr.vertsXyz[vi * 3]) * kPtPerIn, vy = tr.Y(fr.vertsXyz[vi * 3 + 1]) * kPtPerIn;
            if (!fillObj) {
              fillObj = FPDFPageObj_CreateNewPath(static_cast<float>(vx), static_cast<float>(vy));  // first subpath starts here (implicit MoveTo)
              if (!fillObj) break;
            } else if (k == 0) {
              FPDFPath_MoveTo(fillObj, static_cast<float>(vx), static_cast<float>(vy));             // start of a subsequent loop
            } else {
              FPDFPath_LineTo(fillObj, static_cast<float>(vx), static_cast<float>(vy));
            }
          }
          if (fillObj)
            FPDFPath_Close(fillObj);
        }
        if (!fillObj)
          continue;
        const FillColor fc = fillColor(fi);
        FPDFPageObj_SetFillColor(fillObj, (fc.rgb >> 16) & 0xffu, (fc.rgb >> 8) & 0xffu, fc.rgb & 0xffu, fc.alpha);
        FPDFPath_SetDrawMode(fillObj, FPDF_FILLMODE_ALTERNATE, /*stroke=*/0);
        FPDFPage_InsertObject(page, fillObj);
      }

      // Lines.
      for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
        const EntityAttributes* a = sheetAttr(L.paperLineAttrs, i / 6);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        addChain({{L.paperLines[i], L.paperLines[i + 1]}, {L.paperLines[i + 3], L.paperLines[i + 4]}}, false, noClip);
      }
      for (size_t bi = 0; bi < L.paperBlockRefs.size(); ++bi) {
        const EntityAttributes* a = sheetAttr(L.paperBlockRefAttrs, bi);
        if (a && LayerFrozen(st, a->layer))  // a frozen insert hides its whole block, as in AutoCAD
          continue;
        std::vector<CadBlockWorldSeg> segs;
        CadBlockCollectWorldLines(st.drawing.blockDefs, L.paperBlockRefs[bi], a ? *a : EntityAttributes{}, &segs);
        for (const CadBlockWorldSeg& s : segs) {
          if (!plottable(s.attr.layer.empty() ? std::string("0") : s.attr.layer))
            continue;
          curColor = sheetRgb(s.attr.layer, s.attr.color);
          sheetStyle(&s.attr);
          addChain({{s.x0, s.y0},
                    {s.x1, s.y1}},
                   false, noClip);
        }
      }
      // Circles (sampled to a polygon).
      for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
        const EntityAttributes* a = sheetAttr(L.paperCircleAttrs, i / 3);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        const double cx = L.paperCircles[i], cy = L.paperCircles[i + 1], r = L.paperCircles[i + 2];
        constexpr int kSeg = 72;
        std::vector<std::array<double, 2>> pts;  // the last point repeats the first, closing the polygon
        for (int k = 0; k <= kSeg; ++k) {
          const double t = 6.28318530717958647692 * static_cast<double>(k) / kSeg;
          pts.push_back({cx + r * std::cos(t), cy + r * std::sin(t)});
        }
        addChain(pts, false, noClip);
      }
      // Arcs (sampled).
      for (size_t ai = 0; ai < L.paperArcs.size(); ++ai) {
        const EntityAttributes* a = sheetAttr(L.paperArcAttrs, ai);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        const CadArc& arc = L.paperArcs[ai];
        const int kSeg = std::clamp(static_cast<int>(std::fabs(arc.sweepRad) / 0.1) + 2, 2, 256);
        std::vector<std::array<double, 2>> pts;
        for (int k = 0; k <= kSeg; ++k) {
          const double t = arc.startRad + arc.sweepRad * (static_cast<double>(k) / static_cast<double>(kSeg));
          pts.push_back({arc.cx + arc.r * std::cos(t),
                         static_cast<double>(arc.cy + arc.r * std::sin(t))});
        }
        addChain(pts, false, noClip);
      }
      // Ellipses (sampled).
      for (size_t ei = 0; ei < L.paperEllipses.size(); ++ei) {
        const EntityAttributes* a = sheetAttr(L.paperEllAttrs, ei);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        const CadEllipse& e = L.paperEllipses[ei];
        const double mnx = -e.majVy * e.ratio, mny = e.majVx * e.ratio;  // minor axis = perp(major) × ratio
        constexpr int kSeg = 64;
        std::vector<std::array<double, 2>> pts;
        for (int k = 0; k <= kSeg; ++k) {
          const double t = 6.28318530717958647692 * (static_cast<double>(k) / static_cast<double>(kSeg));
          const double ct = std::cos(t), stt = std::sin(t);
          pts.push_back({e.cx + e.majVx * ct + mnx * stt,
                         static_cast<double>(e.cy + e.majVy * ct + mny * stt)});
        }
        addChain(pts, false, noClip);
      }
      for (size_t si = 0; si < L.paperSplines.size(); ++si) {
        const EntityAttributes* a = sheetAttr(L.paperSplineAttrs, si);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        std::vector<ray3d::Vec3> pts;
        spline::Tessellate(L.paperSplines[si], kSplineSampleTolerance, &pts);
        std::vector<std::array<double, 2>> chain;
        for (const ray3d::Vec3& p : pts)
          chain.push_back({p.x, p.y});
        addChain(chain, false, noClip);
      }
      {
        const double viewH = std::max(1.0, static_cast<double>(L.sheetHeightIn()));
        const double halfSize = CadPointMarkerSize(st.drawing.pdSize, viewH);
        std::vector<CadPointStroke> strokes;
        for (size_t pi = 0; pi < L.paperPoints.size(); ++pi) {
          const EntityAttributes* a = sheetAttr(L.paperPointAttrs, pi);
          if (a && !plottable(a->layer)) continue;
          curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
          sheetStyle(a);
          CadPointDisplayStrokes(L.paperPoints[pi], st.drawing.pdMode, halfSize, &strokes);
          for (const CadPointStroke& s : strokes)
            addChain({{s.x0, s.y0},
                      {s.x1, s.y1}},
                     false, noClip);
        }
      }
      // Polylines.
      const int nPoly = static_cast<int>(L.paperPolyOffsets.size()) - 1;
      for (int pi = 0; pi < nPoly; ++pi) {
        const EntityAttributes* a = sheetAttr(L.paperPolyAttrs, static_cast<size_t>(pi));
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        const int v0 = L.paperPolyOffsets[static_cast<size_t>(pi)];
        const int v1 = L.paperPolyOffsets[static_cast<size_t>(pi + 1)];
        const bool closed = static_cast<size_t>(pi) < L.paperPolyClosed.size() &&
                            L.paperPolyClosed[static_cast<size_t>(pi)] != 0;
        const int nVert = v1 - v0;
        const int nSeg = closed ? nVert : nVert - 1;
        // The bulge chords of consecutive edges join end to end, so the whole polyline is one dashed chain.
        std::vector<std::array<double, 2>> chain;
        for (int s = 0; s < nSeg; ++s) {
          const int ia = v0 + s;
          const int ib = v0 + ((s + 1) % nVert);
          const size_t a = static_cast<size_t>(ia) * 3;
          const size_t b = static_cast<size_t>(ib) * 3;
          const double bulge = static_cast<size_t>(ia) < L.paperPolyVertsBulge.size() ? L.paperPolyVertsBulge[static_cast<size_t>(ia)]
                                                                                    : 0.0;
          ForEachBulgeChord(L.paperPolyVerts[a], L.paperPolyVerts[a + 1], L.paperPolyVerts[b], L.paperPolyVerts[b + 1],
                            bulge, 16, [&](double ax, double ay, double bx, double by) {
                              if (chain.empty())
                                chain.push_back({ax, ay});
                              chain.push_back({bx, by});
                            });
        }
        addChain(chain, false, noClip);
      }

      // Multileader leader paths (issue #768): arrow tip to landing, plus extra branches. The label plots
      // with the sheet text below.
      for (size_t mi = 0; mi < L.paperMultileaders.size(); ++mi) {
        const EntityAttributes* a = sheetAttr(L.paperMultileaderAttrs, mi);
        if (a && !plottable(a->layer)) continue;
        curColor = a ? sheetRgb(a->layer, a->color) : 0x000000u;
        sheetStyle(a);
        auto path = [&](const std::vector<double>& pts) {
          std::vector<std::array<double, 2>> chain;
          for (size_t k = 0; k + 5 < pts.size(); k += 3) {
            if (chain.empty())
              chain.push_back({pts[k], pts[k + 1]});
            chain.push_back({pts[k + 3], pts[k + 4]});
          }
          addChain(chain, false, noClip);
        };
        auto arrow = [&](const CadMultileader& ml, const std::vector<double>& pts) {
          const double sz = std::max(st.drawing.activeMultileaderStyle.arrowSizeInches, 0.01);
          const CadLeaderArrowHead a = CadMultileaderArrow(ml, pts, sz);
          if (!a.valid)
            return;
          addChain({{a.tipX, a.tipY}, {a.b1x, a.b1y}, {a.b2x, a.b2y}}, /*closed=*/true, noClip);
          fillArrow({{{a.tipX, a.tipY}, {a.b1x, a.b1y}, {a.b2x, a.b2y}}}, noClip);
        };
        path(L.paperMultileaders[mi].pathXyz);
        arrow(L.paperMultileaders[mi], L.paperMultileaders[mi].pathXyz);
        for (const std::vector<double>& branch : L.paperMultileaders[mi].extraLeaderPaths) {
          path(branch);
          arrow(L.paperMultileaders[mi], branch);
        }
      }

      // Table outlines and grid lines (issue #768). The cell texts plot with the sheet text below.
      for (size_t tbi = 0; tbi < L.paperTables.size(); ++tbi) {
        const CadTable& tb = L.paperTables[tbi];
        const EntityAttributes* ta = sheetAttr(L.paperTableAttrs, tbi);
        if (ta && !plottable(ta->layer)) continue;
        curColor = ta ? sheetRgb(ta->layer, ta->color) : 0x000000u;
        sheetStyle(ta);
        double cx[4], cy[4];
        for (int c = 0; c < 4; ++c) CadTableWorldCorner(tb, c, &cx[c], &cy[c]);
        addChain({{cx[0], cy[0]}, {cx[1], cy[1]}, {cx[2], cy[2]}, {cx[3], cy[3]}}, /*closed=*/true, noClip);
        const double tw = std::max(tb.width, 1.0e-3), th = std::max(tb.height, 1.0e-3);
        for (int c = 1; c < tb.cols; ++c) {
          double ax, ay, bx, by;
          const double lx = tw * static_cast<double>(c) / static_cast<double>(tb.cols);
          CadTableLocalToWorld(tb, lx, 0.0, &ax, &ay);
          CadTableLocalToWorld(tb, lx, th, &bx, &by);
          addChain({{ax, ay}, {bx, by}}, false, noClip);
        }
        const int rows = CadTableRowCount(tb);
        for (int r = 1; r < rows; ++r) {
          double ax, ay, bx, by;
          const double ly = th * static_cast<double>(r) / static_cast<double>(rows);
          CadTableLocalToWorld(tb, 0.0, ly, &ax, &ay);
          CadTableLocalToWorld(tb, tw, ly, &bx, &by);
          addChain({{ax, ay}, {bx, by}}, false, noClip);
        }
      }

      struct ClippedObjects {
        std::string clipPdf;
        std::vector<FPDF_PAGEOBJECT> objects;
      };
      ClippedObjects batch;
      const PlotRect* batchClip = nullptr;
      bool textClipFailed = false;
      const auto flushClippedObjects = [&] {
        if (batch.objects.empty())
          return;
        if (!InsertClippedPlotObjects(doc, page, batch.objects, wPts, hPts, batch.clipPdf))
          textClipFailed = true;
        batch.objects.clear();
      };
      const auto queueClippedObject = [&](const PlotRect& clip, FPDF_PAGEOBJECT object) {
        if (batchClip != &clip)
          flushClippedObjects();
        if (batch.objects.empty()) {
          batchClip = &clip;
          std::vector<std::array<double, 2>> polygon;
          for (const auto& point : clip.polygon)
            polygon.push_back({tr.X(point[0]) * kPtPerIn, tr.Y(point[1]) * kPtPerIn});
          batch.clipPdf = PlotClipPdf(tr.X(clip.x0) * kPtPerIn, tr.Y(clip.y0) * kPtPerIn,
                                     tr.X(clip.x1) * kPtPerIn, tr.Y(clip.y1) * kPtPerIn, polygon);
        }
        batch.objects.push_back(object);
      };

      // Native sheet TEXT (REQ-049): SHX (stroke) fonts plot faithfully as their strokes via the shared
      // font module (ADR-022); TrueType families embed as real PDF text objects (or a logged base-14
      // substitute). Paper inches, +y up; single-line insertion = top-left (baseline one cap-height below);
      // MTEXT honors its attachment point (see below).
      auto emitShxLine = [&](Shx::Font& font, const std::string& s, double baseX, double baseY, double H, double rot,
                             bool behind, const PlotRect* clip = nullptr) {
        const double sc = H / font.capHeight();
        const double cr = std::cos(rot), sr = std::sin(rot);
        double penX = 0.0;
        FPDF_PAGEOBJECT path = nullptr;
        plotsheet::Extent ink;
        for (unsigned char ch : s) {
          if (ch == '\n') continue;
          const Shx::Glyph* g = font.glyph(ch);
          if (!g) continue;
          for (const auto& stroke : g->strokes) {
            for (size_t k = 0; k + 1 < stroke.size(); ++k) {
              auto mp = [&](const Shx::Vec2& p, double* ox, double* oy) {
                const double gx = (penX + p.x) * sc, gy = behind ? -p.y * sc : p.y * sc;
                *ox = baseX + gx * cr - gy * sr;
                *oy = baseY + gx * sr + gy * cr;
              };
              double x0, y0, x1, y1;
              mp(stroke[k], &x0, &y0);
              mp(stroke[k + 1], &x1, &y1);
              if (!clip) {
                addSeg(x0, y0, x1, y1);
              } else {
                ink.Add(x0, y0);
                ink.Add(x1, y1);
                const double px0 = tr.X(x0) * kPtPerIn, py0 = tr.Y(y0) * kPtPerIn;
                if (!path)
                  path = FPDFPageObj_CreateNewPath(static_cast<float>(px0), static_cast<float>(py0));
                else
                  FPDFPath_MoveTo(path, static_cast<float>(px0), static_cast<float>(py0));
                if (path)
                  FPDFPath_LineTo(path, static_cast<float>(tr.X(x1) * kPtPerIn), static_cast<float>(tr.Y(y1) * kPtPerIn));
              }
            }
          }
          penX += g->advance;
        }
        if (path) {
          FPDFPageObj_SetStrokeColor(path, (curColor >> 16) & 0xffu, (curColor >> 8) & 0xffu, curColor & 0xffu, 255u);
          FPDFPageObj_SetStrokeWidth(path, static_cast<float>(curWidthKey) / 100.f);
          FPDFPath_SetDrawMode(path, 0, 1);
          const double radius = static_cast<double>(curWidthKey) / (200.0 * kPtPerIn * tr.k);
          if (ink.x1 + radius >= clip->x0 && ink.x0 - radius <= clip->x1 &&
              ink.y1 + radius >= clip->y0 && ink.y0 - radius <= clip->y1)
            queueClippedObject(*clip, path);
          else
            FPDFPageObj_Destroy(path);
        }
      };
      // TrueType text (REQ-049): each line becomes a real PDF text object in the embedded font (or a base-14
      // substitute), sized so the cap height ≈ the plotted text height, positioned/rotated by matrix and
      // colored per REQ-048. Baseline origin matches the SHX path (one cap-height below the top-left).
      constexpr double kCapEmRatio = 0.7;  // nominal cap-height / em — see decision log (2026-07-15)
      auto emitTtfLine = [&](FPDF_FONT font, const std::string& s, double baseXin, double baseYin, double Hin,
                             double rot, uint32_t rgb, bool behind, const PlotRect* clip = nullptr) {
        if (!font || s.empty())
          return;
        FPDF_PAGEOBJECT to = FPDFPageObj_CreateTextObj(doc, font, static_cast<float>(tr.k * Hin * kPtPerIn / kCapEmRatio));
        if (!to)
          return;
        std::vector<unsigned short> u16 = plotfont::Utf8ToUtf16(s);
        FPDFText_SetText(to, u16.data());
        FPDFPageObj_SetFillColor(to, (rgb >> 16) & 0xffu, (rgb >> 8) & 0xffu, rgb & 0xffu, 255u);
        const double cr = std::cos(rot), sr = std::sin(rot);
        const double up = behind ? -1.0 : 1.0;
        FS_MATRIX m{static_cast<float>(cr), static_cast<float>(sr), static_cast<float>(-sr * up), static_cast<float>(cr * up),
                      static_cast<float>(tr.X(baseXin) * kPtPerIn), static_cast<float>(tr.Y(baseYin) * kPtPerIn)};
        FPDFPageObj_SetMatrix(to, &m);
        if (!clip) {
          FPDFPage_InsertObject(page, to);
          return;
        }
        const double left = tr.X(clip->x0) * kPtPerIn, right = tr.X(clip->x1) * kPtPerIn;
        const double bottom = tr.Y(clip->y0) * kPtPerIn, top = tr.Y(clip->y1) * kPtPerIn;
        float x0, y0, x1, y1;
        if (!FPDFPageObj_GetBounds(to, &x0, &y0, &x1, &y1) ||
            x1 <= left || x0 >= right || y1 <= bottom || y0 >= top) {
          FPDFPageObj_Destroy(to);
          return;
        }
        bool inside = x0 >= left && x1 <= right && y0 >= bottom && y1 <= top;
        std::vector<std::array<double, 2>> polygon;
        for (const auto& point : clip->polygon)
          polygon.push_back({tr.X(point[0]) * kPtPerIn, tr.Y(point[1]) * kPtPerIn});
        if (!polygon.empty()) {
          bool crossesBoundary = false;
          for (size_t i = 0; !crossesBoundary && i < polygon.size(); ++i) {
            auto [ax, ay] = polygon[i];
            auto [bx, by] = polygon[(i + 1) % polygon.size()];
            crossesBoundary = ClipSeg(x0, y0, x1, y1, ax, ay, bx, by);
          }
          const bool cornerInside = PlotPointInPolygon(polygon, x0, y0);
          if (!crossesBoundary && !cornerInside) {
            FPDFPageObj_Destroy(to);
            return;
          }
          inside = inside && !crossesBoundary;
        }
        if (inside) {
          flushClippedObjects();
          FPDFPage_InsertObject(page, to);
        } else {
          queueClippedObject(*clip, to);
        }
      };
      // Width (paper inches) of a single TTF line — needed for MTEXT center/right attachment. Builds a
      // throwaway text object, reads its ink bounds, and discards it (side-bearing vs advance is negligible
      // for alignment). Matches the SHX width path (Shx::MeasureWidthPx) so mixed sheets align the same way.
      auto measureTtfWidthIn = [&](FPDF_FONT font, const std::string& s, double Hin) -> double {
        if (!font || s.empty())
          return 0.0;
        FPDF_PAGEOBJECT to = FPDFPageObj_CreateTextObj(doc, font, static_cast<float>(Hin * kPtPerIn / kCapEmRatio));
        if (!to)
          return 0.0;
        std::vector<unsigned short> u16 = plotfont::Utf8ToUtf16(s);
        FPDFText_SetText(to, u16.data());
        float l = 0.f, b = 0.f, r = 0.f, t = 0.f;
        double w = 0.0;
        if (FPDFPageObj_GetBounds(to, &l, &b, &r, &t))
          w = (r - l) / kPtPerIn;
        FPDFPageObj_Destroy(to);
        return w;
      };
      // Sheet texts first, then each sheet multileader's label, then each sheet table's cell texts
      // (issue #768): all take the same plotting path.
      std::vector<CadAnnotation> tableCellTexts;
      std::vector<const EntityAttributes*> tableCellAttrs;
      std::vector<bool> tableCellBehind;  // a mirrored block's text (issue #1732)
      for (size_t tbi = 0; tbi < L.paperTables.size(); ++tbi) {
        const CadTable& tb = L.paperTables[tbi];
        const EntityAttributes* ta = sheetAttr(L.paperTableAttrs, tbi);
        std::vector<CadTableCellRect> cells;
        CadTableLayoutWorldCells(tb, &cells);
        for (size_t ci = 0; ci < cells.size() && ci < tb.cells.size(); ++ci) {
          CadAnnotation cell;
          cell.kind = CadAnnotation::Kind::Text;
          cell.text = tb.cells[ci];
          cell.fontFamily = tb.fontFamily;
          cell.plottedHeightInches = tb.plottedHeightInches;
          const CadTableCellRect local = CadTableLocalCellRect(tb, static_cast<int>(ci));
          if (local.x1 <= local.x0 || local.y1 <= local.y0)
            continue;
          // A small inset keeps the glyphs off the cell border.
          CadTableCellPlanTextTop(tb, local, 0.02, &cell.insX, &cell.insY, &cell.rotationRad);
          tableCellTexts.push_back(std::move(cell));
          tableCellAttrs.push_back(ta);
        }
      }
      const size_t nPaperTexts = L.paperTexts.size();
      const size_t nLeaderLabels = L.paperMultileaders.size();
      std::vector<CadBlockShownText> sheetBlockTexts =  // issue #1732; each text style sets its font, as on screen
          CadBlockSheetTexts(st.drawing.blockDefs, L, st.drawing.modelUnitsPerPlottedInch);
      for (CadBlockShownText& t : sheetBlockTexts) {
        if (const TextStyle* style = TextStyles::Find(st.drawing.textStyles, t.text.styleName))
          t.text.fontFamily = style->fontFamily;
        if (LayerFrozen(st, t.insertLayer))
          continue;
        tableCellTexts.push_back(std::move(t.text));
        tableCellAttrs.push_back(&t.attr);
        tableCellBehind.resize(tableCellTexts.size(), false);
        tableCellBehind.back() = t.behind;
      }
      for (size_t ti = 0; ti < nPaperTexts + nLeaderLabels + tableCellTexts.size(); ++ti) {
        const bool isLeaderLabel = ti >= nPaperTexts && ti < nPaperTexts + nLeaderLabels;
        const bool isCellText = ti >= nPaperTexts + nLeaderLabels;
        const CadAnnotation& a = isCellText ? tableCellTexts[ti - nPaperTexts - nLeaderLabels]
                                 : isLeaderLabel ? L.paperMultileaders[ti - nPaperTexts].label
                                                 : L.paperTexts[ti];
        if (a.text.empty())
          continue;
        const size_t cellIndex = isCellText ? ti - nPaperTexts - nLeaderLabels : 0;
        const bool behind = isCellText && cellIndex < tableCellBehind.size() && tableCellBehind[cellIndex];
        const EntityAttributes* at =
            isCellText ? tableCellAttrs[ti - nPaperTexts - nLeaderLabels]
            : isLeaderLabel ? sheetAttr(L.paperMultileaderAttrs, ti - nPaperTexts)
                            : sheetAttr(L.paperTextAttrs, ti);
        if (at && !plottable(at->layer))
          continue;
        uint32_t rgb = at ? sheetRgb(at->layer, at->color) : 0x000000u;
        const double H = a.plottedHeightInches < 0.01 ? 0.01 : a.plottedHeightInches;  // avoid win max macro
        const bool wantShx = cadfont::PreferShxStrokes(a.fontFamily, a.text);
        Shx::Font* sfont = wantShx ? Shx::Resolve(a.fontFamily) : nullptr;
        const bool shx = wantShx && sfont && sfont->valid();
        FPDF_FONT tfont = shx ? nullptr : plotFont(a.fontFamily);  // embedded TTF (or base-14 substitute)
        if (!shx && !tfont)
          continue;
        curColor = rgb;  // stroke color for the SHX branch
        setLineStyle(at, at ? at->layer : std::string("0"));  // SHX strokes take the lineweight, never a dash
        rgb = curColor;
        curLinetype.clear();
        auto emitLine = [&](const std::string& s, double bx, double by, double rot) {
          if (shx)
            emitShxLine(*sfont, s, bx, by, H, rot, behind);
          else
            emitTtfLine(tfont, s, bx, by, H, rot, rgb, behind);
        };
        if (a.kind == CadAnnotation::Kind::Mtext) {
          const std::string plain = MtextRichFlattenToPlain(a.text);
          const double lineH = H * a.mtextBaselineSpacing;
          std::vector<std::string> lines;
          SplitPlainTextLines(plain, &lines);
          // Honor MTEXT attachment (group 71) exactly like the on-screen paper overlay: col 0/1/2 =
          // left/center/right, row 0/1/2 = top/middle/bottom. Without this, center/middle title-block values
          // (e.g. "DRY COOLER") plot at the box's top-left and collide with their labels.
          const int attach = std::clamp(a.mtextAttach, 1, 9) - 1, acol = attach % 3, arow = attach / 3;
          const double boxW = CadMtextFrameWidth(a), boxH = CadMtextFrameHeight(a);
          const double left = (std::min)(a.boxMinX, a.boxMaxX), top = (std::max)(a.boxMinY, a.boxMaxY);
          const double cr = std::cos(a.rotationRad), sr = std::sin(a.rotationRad);  // the frame's own axes
          auto lineWidthIn = [&](const std::string& s) -> double {
            if (s.empty()) return 0.0;
            return shx ? Shx::MeasureWidthPx(*sfont, s, static_cast<float>(H)) : measureTtfWidthIn(tfont, s, H);
          };
          // The baseline of the top line, one cap-height below the top of the block of lines.
          double down = H + 0.5 * static_cast<double>(arow) * (boxH - H - static_cast<double>(lines.size() - 1) * lineH);  // as AutoCAD: the last baseline on the bottom
          for (const std::string& ln : lines) {
            if (!ln.empty()) {
              const double lx = 0.5f * static_cast<double>(acol) * (boxW - lineWidthIn(ln));
              const double drop = behind ? -down : down;
              emitLine(ln, left + lx * cr + drop * sr, top + lx * sr - drop * cr, a.rotationRad);
            }
            down += lineH;
          }
        } else {
          // A sheet TEXT's insertion is its top-left: its baseline is one height down its own Y axis.
          const double drop = behind ? -H : H;
          emitLine(a.text, a.insX + drop * std::sin(a.rotationRad), a.insY - drop * std::cos(a.rotationRad), a.rotationRad);
        }
      }
      setDefaultStyle();  // viewport dimension and table labels carry no lineweight of their own
      for (const VpDimLabel& lab : vpDimLabels) {
        if (lab.text.empty())
          continue;
        curColor = lab.rgb;
        const double H = lab.Hin < 0.01 ? 0.01 : lab.Hin;
        const bool wantShx = cadfont::PreferShxStrokes(lab.fontFamily, lab.text);
        Shx::Font* sfont = wantShx ? Shx::Resolve(lab.fontFamily) : nullptr;
        const bool shx = wantShx && sfont && sfont->valid();
        FPDF_FONT tfont = shx ? nullptr : plotFont(lab.fontFamily);
        if (!shx && !tfont)
          continue;
        double baseX = lab.px, baseY = lab.baseline ? lab.py : lab.py - H;
        if (lab.align > 0.0) {
          const double back = lab.align * (shx ? Shx::MeasureWidthPx(*sfont, lab.text, static_cast<float>(H)) : measureTtfWidthIn(tfont, lab.text, H));
          baseX -= back * std::cos(lab.rot);
          baseY -= back * std::sin(lab.rot);
        }
        if (shx)
          emitShxLine(*sfont, lab.text, baseX, baseY, H, lab.rot, lab.behind, lab.clip);
        else
          emitTtfLine(tfont, lab.text, baseX, baseY, H, lab.rot, lab.rgb, lab.behind, lab.clip);
      }
      flushClippedObjects();
      if (textClipFailed) {
        FPDF_ClosePage(page);
        closeFonts();
        FPDF_CloseDocument(doc);
        log.push_back("PLOT — failed to clip viewport text.");
        return false;
      }
    }

    // One stroked path object per style group: colour (REQ-046: overridden layers print in their color) and width
    // (REQ-446: lineweight). Dashes are already laid into the segments, so every path is solid.
    for (const auto& [style, segs] : segsByStyle) {
      if (segs.empty())
        continue;
      const uint32_t color = style.first;
      auto ptX = [&](double x) { return static_cast<float>(tr.X(x) * kPtPerIn); };
      auto ptY = [&](double y) { return static_cast<float>(tr.Y(y) * kPtPerIn); };
      FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(ptX(segs[0][0]), ptY(segs[0][1]));
      FPDFPath_LineTo(path, ptX(segs[0][2]), ptY(segs[0][3]));
      for (size_t i = 1; i < segs.size(); ++i) {
        FPDFPath_MoveTo(path, ptX(segs[i][0]), ptY(segs[i][1]));
        FPDFPath_LineTo(path, ptX(segs[i][2]), ptY(segs[i][3]));
      }
      FPDFPageObj_SetStrokeColor(path, static_cast<int>((color >> 16) & 0xff), static_cast<int>((color >> 8) & 0xff),
                                 static_cast<int>(color & 0xff), 255);
      FPDFPageObj_SetStrokeWidth(path, static_cast<float>(style.second) / 100.f);
      FPDFPath_SetDrawMode(path, 0 /*no fill*/, 1 /*stroke*/);
      FPDFPage_InsertObject(page, path);
    }
    FPDFPage_GenerateContent(page);
    FPDF_ClosePage(page);
    ++pages;
  }

  if (pages == 0) {
    closeFonts();
    FPDF_CloseDocument(doc);
    log.push_back("PLOT — no plottable layouts.");
    return false;
  }

  std::ofstream os(fs::u8path(std::string(pathUtf8)), std::ios::binary);
  if (!os) {
    closeFonts();
    FPDF_CloseDocument(doc);
    log.push_back(std::string("PLOT — could not open output file: ") + pathUtf8);
    return false;
  }
  PdfWriter writer;
  writer.fw.version = 1;
  writer.fw.WriteBlock = &WriteBlockCb;
  writer.os = &os;
  const FPDF_BOOL ok = FPDF_SaveAsCopy(doc, &writer.fw, 0);
  closeFonts();  // font handles were needed through the save; release before closing the document
  FPDF_CloseDocument(doc);
  os.close();
  if (!ok || !os) {
    log.push_back("PLOT — failed to write the PDF.");
    return false;
  }
  log.push_back("PLOT — wrote " + std::to_string(pages) + " page(s) to " + pathUtf8);
  return true;
}
