#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "GoSurvey/Pdf/PdfDocument.hpp"

#include "PdfShxText.hpp"
#include "PdfOcr.hpp"

#include <fpdf_annot.h>
#include <fpdf_edit.h>
#include <fpdf_progressive.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <chrono>
#include <unordered_map>
#include <unordered_set>

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdio>
#include <optional>
#include <type_traits>

#if defined(_WIN32)
#include <io.h>
#endif

namespace pdfview {

std::recursive_mutex& PdfiumMutex() {
  static std::recursive_mutex m;
  return m;
}

namespace {

// FPDF_InitLibrary is idempotent inside PDFium; this only avoids relying on PdfAttach_Init having run
// (the unit tests do not link PdfAttach.cpp).
void EnsureLibrary() {
  static const bool once = [] {
    FPDF_InitLibrary();
    return true;
  }();
  (void)once;
}

// A seekable file read for FPDF_LoadCustomDocument: PDFium asks for the byte ranges it needs, so a
// 500-page file opens without reading it all, and a non-ASCII path works (FPDF_LoadDocument takes a
// narrow path only).
struct FileSource {
  FILE* f = nullptr;
  FPDF_FILEACCESS access{};
};

int GetBlock(void* param, unsigned long position, unsigned char* buf, unsigned long size) {
  FileSource* s = static_cast<FileSource*>(param);
  if (s->f == nullptr)
    return 0;
#if defined(_WIN32)
  if (_fseeki64(s->f, static_cast<long long>(position), SEEK_SET) != 0)
    return 0;
#else
  if (fseek(s->f, static_cast<long>(position), SEEK_SET) != 0)
    return 0;
#endif
  return std::fread(buf, 1, size, s->f) == size ? 1 : 0;
}

} // namespace

struct PdfDocument::Impl {
  FileSource src;
  FPDF_DOCUMENT doc = nullptr;
};

PdfDocument::OpenResult PdfDocument::Open(const std::filesystem::path& path) {
  EnsureLibrary();
  OpenResult r;
  // `d` is declared before the lock so a half-built document on an error path is destroyed AFTER the
  // lock is released (its destructor takes the same, non-recursive, lock).
  std::unique_ptr<PdfDocument> d(new PdfDocument());
  d->impl_ = std::make_unique<Impl>();
  d->path_ = path;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());

#if defined(_WIN32)
  d->impl_->src.f = _wfopen(path.c_str(), L"rb");
#else
  d->impl_->src.f = std::fopen(path.string().c_str(), "rb");
#endif
  if (d->impl_->src.f == nullptr) {
    r.error = "cannot open the file (missing or in use)";
    return r;
  }
#if defined(_WIN32)
  _fseeki64(d->impl_->src.f, 0, SEEK_END);
  const long long len = _ftelli64(d->impl_->src.f);
#else
  fseek(d->impl_->src.f, 0, SEEK_END);
  const long long len = ftell(d->impl_->src.f);
#endif
  if (len <= 0) {
    std::fclose(d->impl_->src.f);
    d->impl_->src.f = nullptr;
    r.error = "the file is empty";
    return r;
  }
  d->impl_->src.access.m_FileLen = static_cast<unsigned long>(len);
  d->impl_->src.access.m_GetBlock = &GetBlock;
  d->impl_->src.access.m_Param = &d->impl_->src;

  d->impl_->doc = FPDF_LoadCustomDocument(&d->impl_->src.access, nullptr);
  if (d->impl_->doc == nullptr) {
    const unsigned long err = FPDF_GetLastError();
    r.error = err == FPDF_ERR_PASSWORD   ? "the PDF is password-protected"
              : err == FPDF_ERR_FORMAT   ? "not a valid PDF (damaged or the wrong format)"
              : err == FPDF_ERR_SECURITY ? "the PDF uses an unsupported security scheme"
                                         : "the PDF could not be read";
    return r;
  }
  const int n = FPDF_GetPageCount(d->impl_->doc);
  if (n <= 0) {
    r.error = "the PDF has no pages";
    return r;
  }
  d->sizes_.resize(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    FS_SIZEF s{};
    if (FPDF_GetPageSizeByIndexF(d->impl_->doc, i, &s) && s.width > 0.f && s.height > 0.f)
      d->sizes_[static_cast<size_t>(i)] = {s.width, s.height};
  }
  r.doc = std::move(d);
  return r;
}

PdfDocument::~PdfDocument() {
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  if (impl_ != nullptr) {
    if (impl_->doc != nullptr)
      FPDF_CloseDocument(impl_->doc);
    if (impl_->src.f != nullptr)
      std::fclose(impl_->src.f);
  }
}

Bitmap Downscale(const Bitmap& src, int maxSide) {
  Bitmap out;
  if (src.w < 1 || src.h < 1 || maxSide < 1 || src.bgra.size() < static_cast<size_t>(src.w) * src.h * 4u)
    return out;
  const float k = std::min(1.f, static_cast<float>(maxSide) / static_cast<float>(std::max(src.w, src.h)));
  out.w = std::max(1, static_cast<int>(src.w * k));
  out.h = std::max(1, static_cast<int>(src.h * k));
  out.bgra.resize(static_cast<size_t>(out.w) * out.h * 4u);
  for (int y = 0; y < out.h; ++y) {
    const int y0 = static_cast<int>(static_cast<long long>(y) * src.h / out.h);
    const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(y + 1) * src.h / out.h));
    for (int x = 0; x < out.w; ++x) {
      const int x0 = static_cast<int>(static_cast<long long>(x) * src.w / out.w);
      const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<long long>(x + 1) * src.w / out.w));
      unsigned sum[4] = {0, 0, 0, 0};
      for (int yy = y0; yy < y1; ++yy) {
        const uint8_t* row = src.bgra.data() + (static_cast<size_t>(yy) * src.w + x0) * 4u;
        for (int xx = x0; xx < x1; ++xx, row += 4)
          for (int c = 0; c < 4; ++c)
            sum[c] += row[c];
      }
      const unsigned n = static_cast<unsigned>((y1 - y0) * (x1 - x0));
      uint8_t* d = out.bgra.data() + (static_cast<size_t>(y) * out.w + x) * 4u;
      for (int c = 0; c < 4; ++c)
        d[c] = static_cast<uint8_t>(sum[c] / n);
    }
  }
  return out;
}

namespace {

struct Mat {
  float a = 1.f, b = 0.f, c = 0.f, d = 1.f, e = 0.f, f = 0.f; ///< x' = a x + c y + e,  y' = b x + d y + f
};

// The transform that does \p first and then \p then.
Mat Then(const Mat& first, const Mat& then) {
  Mat r;
  r.a = then.a * first.a + then.c * first.b;
  r.c = then.a * first.c + then.c * first.d;
  r.e = then.a * first.e + then.c * first.f + then.e;
  r.b = then.b * first.a + then.d * first.b;
  r.d = then.b * first.c + then.d * first.d;
  r.f = then.b * first.e + then.d * first.f + then.f;
  return r;
}

struct SnapCtx {
  const std::function<bool()>& cancel;
  size_t maxPoints;
  Mat toViewer; ///< page user space -> the viewer's page coordinates
  std::vector<SnapPoint>& out;
  std::unordered_map<int64_t, size_t> seen; ///< quarter-point cell -> index in out (a point seen again keeps the larger weight)
  size_t visited = 0;
  bool stop = false;

  // A page point in the viewer's coordinates; false if it is not a finite number.
  bool ToViewer(const Mat& m, float x, float y, std::pair<float, float>& v) const {
    const float ux = m.a * x + m.c * y + m.e, uy = m.b * x + m.d * y + m.f;
    const float vx = toViewer.a * ux + toViewer.c * uy + toViewer.e, vy = toViewer.b * ux + toViewer.d * uy + toViewer.f;
    if (!std::isfinite(vx) || !std::isfinite(vy))
      return false;
    v = {vx, vy};
    return true;
  }

  void Add(float vx, float vy, float weight) {
    const int64_t key = (static_cast<int64_t>(std::lround(vx * 4.f)) << 32) ^ static_cast<uint32_t>(std::lround(vy * 4.f));
    const auto it = seen.find(key);
    if (it != seen.end()) {
      out[it->second].weight = std::max(out[it->second].weight, weight);
      out[it->second].linework = out[it->second].linework || weight < 3.5f;
      return;
    }
    seen.emplace(key, out.size());
    out.push_back({vx, vy, weight, weight < 3.5f});
    if (out.size() >= maxPoints)
      stop = true;
  }

  // One run of connected line work (viewer coordinates). Keeps the points a person would snap to and drops the noise:
  //  - a run shorter than 1.5 pt is a speck (a dot, the tip of a hatch) and gives nothing;
  //  - the ends of an open run, and every corner of a closed one, are the real thing (weight 3);
  //  - a vertex in the middle is dropped when both its neighbours are under 2.5 pt away and the line barely turns
  //    there (40 degrees): that is a curve drawn as tiny steps, not a corner;
  //  - any other vertex is kept, with weight 3 next to a long segment (6 pt or more) and weight 1 otherwise.
  void Subpath(const std::vector<std::pair<float, float>>& p, bool closed, bool hadCurve) {
    const size_t n = p.size();
    if (n < 2)
      return;
    const auto dist = [&](size_t a, size_t b) { return std::hypot(p[a].first - p[b].first, p[a].second - p[b].second); };
    float total = 0.f;
    for (size_t i = 1; i < n; ++i)
      total += dist(i, i - 1);
    if (closed)
      total += dist(0, n - 1);
    if (total < 1.5f)
      return;
    // A round shape (a circle drawn as four curves, or as a ring of short steps) is one thing with a centre and four
    // quadrant points, not a ring of vertices: the centre is the strongest point (weight 4), the quadrants weight 2.
    const bool ring = closed || dist(0, n - 1) < 0.75f;
    if (ring && n >= (hadCurve ? 4u : 12u)) {
      const size_t m = dist(0, n - 1) < (closed ? 0.05f : 0.75f) ? n - 1 : n; // the duplicate end point is not a vertex
      float cx = 0.f, cy = 0.f;
      for (size_t i = 0; i < m; ++i) {
        cx += p[i].first;
        cy += p[i].second;
      }
      cx /= static_cast<float>(m);
      cy /= static_cast<float>(m);
      float mean = 0.f;
      for (size_t i = 0; i < m; ++i)
        mean += std::hypot(p[i].first - cx, p[i].second - cy);
      mean /= static_cast<float>(m);
      float worst = 0.f;
      for (size_t i = 0; i < m; ++i)
        worst = std::max(worst, std::fabs(std::hypot(p[i].first - cx, p[i].second - cy) - mean));
      if (mean > 0.8f && worst / mean < (hadCurve ? 0.12f : 0.06f)) {
        size_t lo[2] = {0, 0}, hi[2] = {0, 0};
        for (size_t i = 1; i < m; ++i) {
          if (p[i].first < p[lo[0]].first) lo[0] = i;
          if (p[i].first > p[hi[0]].first) hi[0] = i;
          if (p[i].second < p[lo[1]].second) lo[1] = i;
          if (p[i].second > p[hi[1]].second) hi[1] = i;
        }
        Add(cx, cy, 4.f);
        for (size_t i : {lo[0], hi[0], lo[1], hi[1]})
          Add(p[i].first, p[i].second, 2.f);
        return;
      }
    }
    // Text drawn as outlines (every letter its own small shape) and other small, intricate shapes would put a dozen
    // points in a few pixels. Nobody snaps to the edge of a letter: a run no bigger than 14 pt that has 8 or more
    // vertices (6 with curves) and is not round gives nothing.
    {
      float minX = p[0].first, maxX = minX, minY = p[0].second, maxY = minY;
      for (const auto& q : p) {
        minX = std::min(minX, q.first);
        maxX = std::max(maxX, q.first);
        minY = std::min(minY, q.second);
        maxY = std::max(maxY, q.second);
      }
      if (std::max(maxX - minX, maxY - minY) <= 14.f && (n >= 8 || (hadCurve && n >= 6)))
        return;
    }
    for (size_t i = 0; i < n && !stop; ++i) {
      const bool hasPrev = i > 0 || closed, hasNext = i + 1 < n || closed;
      const size_t ip = (i + n - 1) % n, in = (i + 1) % n;
      const float lp = hasPrev ? dist(i, ip) : 0.f, ln = hasNext ? dist(i, in) : 0.f;
      float weight = 3.f;
      if (hasPrev && hasNext) { // a vertex in the middle of the run
        float turn = 0.f;
        if (lp > 1e-4f && ln > 1e-4f) {
          const float ax = p[i].first - p[ip].first, ay = p[i].second - p[ip].second;
          const float bx = p[in].first - p[i].first, by = p[in].second - p[i].second;
          const float c = std::clamp((ax * bx + ay * by) / (lp * ln), -1.f, 1.f);
          turn = std::acos(c) * 180.f / 3.14159265f;
        }
        if (lp < 2.5f && ln < 2.5f && turn < 40.f)
          continue;
        weight = std::max(lp, ln) >= 6.f ? 3.f : 1.f;
      }
      Add(p[i].first, p[i].second, weight);
    }
  }
};

void CollectSnap(FPDF_PAGEOBJECT obj, const Mat& outer, int depth, SnapCtx& ctx) {
  if (ctx.stop || obj == nullptr || depth > 8)
    return;
  if ((++ctx.visited & 255u) == 0 && ctx.cancel && ctx.cancel()) {
    ctx.stop = true;
    return;
  }
  FS_MATRIX fm{1, 0, 0, 1, 0, 0};
  FPDFPageObj_GetMatrix(obj, &fm);
  const Mat own{fm.a, fm.b, fm.c, fm.d, fm.e, fm.f};
  const int type = FPDFPageObj_GetType(obj);
  if (type == FPDF_PAGEOBJ_PATH) {
    const Mat t = Then(own, outer);
    const int n = FPDFPath_CountSegments(obj);
    std::vector<std::pair<float, float>> run;
    bool closed = false, curved = false;
    int bezier = 0;
    const auto flush = [&] {
      ctx.Subpath(run, closed, curved);
      run.clear();
      closed = false;
      curved = false;
    };
    for (int i = 0; i < n && !ctx.stop; ++i) {
      FPDF_PATHSEGMENT seg = FPDFPath_GetPathSegment(obj, i);
      if (seg == nullptr)
        continue;
      const int st = FPDFPathSegment_GetType(seg);
      if (st == FPDF_SEGMENT_MOVETO) {
        flush();
        bezier = 0;
      }
      if (st == FPDF_SEGMENT_BEZIERTO) { // a curve is three points: two controls, then the end that counts
        curved = true;
        if (++bezier % 3 != 0)
          continue;
      } else if (st != FPDF_SEGMENT_MOVETO) {
        bezier = 0;
      }
      float x = 0.f, y = 0.f;
      std::pair<float, float> v;
      if (FPDFPathSegment_GetPoint(seg, &x, &y) && ctx.ToViewer(t, x, y, v))
        run.push_back(v);
      if (FPDFPathSegment_GetClose(seg))
        closed = true;
    }
    flush();
  } else if (type == FPDF_PAGEOBJ_FORM) {
    const Mat inner = Then(own, outer);
    const unsigned long n = static_cast<unsigned long>(FPDFFormObj_CountObjects(obj));
    for (unsigned long i = 0; i < n && !ctx.stop; ++i)
      CollectSnap(FPDFFormObj_GetObject(obj, i), inner, depth + 1, ctx);
  }
}

// The viewer's coordinates: points from the bottom-left of the page as it is displayed. Found by asking PDFium
// where three user-space points land on a page-sized device, so rotation and the page box offset are included.
Mat ViewerMatrix(FPDF_PAGE p) {
  const float W = FPDF_GetPageWidthF(p), H = FPDF_GetPageHeightF(p);
  constexpr int kScale = 8;
  const int dw = std::max(1, static_cast<int>(std::lround(W * kScale))), dh = std::max(1, static_cast<int>(std::lround(H * kScale)));
  const float sx = static_cast<float>(dw) / std::max(1e-3f, W), sy = static_cast<float>(dh) / std::max(1e-3f, H);
  int ox = 0, oy = 0;
  FPDF_PageToDevice(p, 0, 0, dw, dh, 0, 0.0, 0.0, &ox, &oy);
  // The device grid is whole pixels, so the axes are measured over a 100-point baseline.
  int ex2 = 0, ey2 = 0, fx2 = 0, fy2 = 0;
  FPDF_PageToDevice(p, 0, 0, dw, dh, 0, 100.0, 0.0, &ex2, &ey2);
  FPDF_PageToDevice(p, 0, 0, dw, dh, 0, 0.0, 100.0, &fx2, &fy2);
  Mat toViewer; // user (x, y) -> device -> viewer (device / scale, flipped so y is up)
  const float a = static_cast<float>(ex2 - ox) / 100.f / sx, b = static_cast<float>(ey2 - oy) / 100.f / sy;
  const float c = static_cast<float>(fx2 - ox) / 100.f / sx, d = static_cast<float>(fy2 - oy) / 100.f / sy;
  toViewer.a = a;
  toViewer.c = c;
  toViewer.e = static_cast<float>(ox) / sx;
  toViewer.b = -b;
  toViewer.d = -d;
  toViewer.f = H - static_cast<float>(oy) / sy;
  return toViewer;
}

struct TextCtx {
  const std::function<bool()>& cancel;
  Mat toViewer;
  std::vector<ObjBox>& out;
  size_t visited = 0;
  bool stop = false;
};

void CollectText(FPDF_PAGEOBJECT obj, const Mat& outer, int depth, TextCtx& ctx) {
  if (ctx.stop || obj == nullptr || depth > 8)
    return;
  if ((++ctx.visited & 255u) == 0 && ctx.cancel && ctx.cancel()) {
    ctx.stop = true;
    return;
  }
  const int type = FPDFPageObj_GetType(obj);
  if (type == FPDF_PAGEOBJ_TEXT) {
    float l = 0.f, b = 0.f, r = 0.f, t = 0.f;
    if (!FPDFPageObj_GetBounds(obj, &l, &b, &r, &t))
      return;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const std::pair<float, float> c : {std::pair<float, float>{l, b}, {r, b}, {l, t}, {r, t}}) {
      const float ux = outer.a * c.first + outer.c * c.second + outer.e, uy = outer.b * c.first + outer.d * c.second + outer.f;
      const float vx = ctx.toViewer.a * ux + ctx.toViewer.c * uy + ctx.toViewer.e, vy = ctx.toViewer.b * ux + ctx.toViewer.d * uy + ctx.toViewer.f;
      if (!std::isfinite(vx) || !std::isfinite(vy))
        return;
      x0 = std::min(x0, vx);
      x1 = std::max(x1, vx);
      y0 = std::min(y0, vy);
      y1 = std::max(y1, vy);
    }
    if (x1 - x0 >= 0.5f && y1 - y0 >= 0.5f)
      ctx.out.push_back({x0, y0, x1, y1});
  } else if (type == FPDF_PAGEOBJ_FORM) {
    FS_MATRIX fm{1, 0, 0, 1, 0, 0};
    FPDFPageObj_GetMatrix(obj, &fm);
    const Mat inner = Then(Mat{fm.a, fm.b, fm.c, fm.d, fm.e, fm.f}, outer);
    const unsigned long n = static_cast<unsigned long>(FPDFFormObj_CountObjects(obj));
    for (unsigned long i = 0; i < n && !ctx.stop; ++i)
      CollectText(FPDFFormObj_GetObject(obj, i), inner, depth + 1, ctx);
  }
}

} // namespace

bool PdfDocument::SnapPoints(int page, std::vector<SnapPoint>& out, const std::function<bool()>& cancel,
                             size_t maxPoints) {
  out.clear();
  if (page < 0 || page >= PageCount())
    return false;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  FPDF_PAGE p = FPDF_LoadPage(impl_->doc, page);
  if (p == nullptr)
    return false;
  const Mat toViewer = ViewerMatrix(p);
  SnapCtx ctx{cancel, maxPoints, toViewer, out, {}, 0, false};
  const int n = FPDFPage_CountObjects(p);
  for (int i = 0; i < n && !ctx.stop; ++i)
    CollectSnap(FPDFPage_GetObject(p, i), Mat{}, 0, ctx);
  FPDF_ClosePage(p);
  if (cancel && cancel()) {
    out.clear();
    return false;
  }
  return true;
}

namespace {

// REQ-395: text runs (string and box) and straight strokes, in viewer coordinates.
struct AuditCtx {
  const std::function<bool()>& cancel;
  Mat toViewer;
  FPDF_TEXTPAGE textPage;
  std::vector<DimText>& texts;
  std::vector<DimSeg>& segs;
  size_t visited = 0;
  bool stop = false;
  const ObjBox* region = nullptr;
  const ObjBox* strokeArea = nullptr;
  bool vectorInRegion = false;
  bool readPaths = true;
  double scanDpi = 0;
  double scanCoverage = 0;

  bool ToViewer(const Mat& m, float x, float y, float& vx, float& vy) const {
    const float ux = m.a * x + m.c * y + m.e, uy = m.b * x + m.d * y + m.f;
    vx = toViewer.a * ux + toViewer.c * uy + toViewer.e;
    vy = toViewer.b * ux + toViewer.d * uy + toViewer.f;
    return std::isfinite(vx) && std::isfinite(vy);
  }
  void Seg(float ax, float ay, float bx, float by) {
    if (strokeArea && (std::max(ax, bx) < strokeArea->x0 || std::min(ax, bx) > strokeArea->x1 ||
                       std::max(ay, by) < strokeArea->y0 || std::min(ay, by) > strokeArea->y1))
      return;
    if (ax != bx || ay != by)
      segs.push_back({ax, ay, bx, by});
    if (strokeArea && segs.size() > kMaxShxStrokes) {
      vectorInRegion = true;
      stop = true;
    }
  }
};

bool ContainsTextCenter(const ObjBox& region, float x0, float y0, float x1, float y1) {
  const float x = (x0 + x1) * 0.5f, y = (y0 + y1) * 0.5f;
  return x >= region.x0 && x <= region.x1 && y >= region.y0 && y <= region.y1;
}

std::optional<ObjBox> ViewerBox(const AuditCtx& ctx, const Mat& matrix, float l, float b, float r, float t) {
  ObjBox box{1e30f, 1e30f, -1e30f, -1e30f};
  for (float x : {l, r}) {
    for (float y : {b, t}) {
      float vx, vy;
      if (!ctx.ToViewer(matrix, x, y, vx, vy))
        return std::nullopt;
      box.x0 = std::min(box.x0, vx);
      box.y0 = std::min(box.y0, vy);
      box.x1 = std::max(box.x1, vx);
      box.y1 = std::max(box.y1, vy);
    }
  }
  return box;
}

std::string AnnotString(FPDF_ANNOTATION annot, const char* key) {
  const unsigned long bytes = FPDFAnnot_GetStringValue(annot, key, nullptr, 0);
  if (bytes < 4 || bytes > 65536)
    return {};
  std::vector<FPDF_WCHAR> w(bytes / sizeof(FPDF_WCHAR), 0);
  if (FPDFAnnot_GetStringValue(annot, key, w.data(), bytes) != bytes)
    return {};
  std::string text;
  for (size_t i = 0; i < w.size() && w[i]; ++i) {
    unsigned c = w[i];
    if (c >= 0xd800 && c <= 0xdbff && i + 1 < w.size() && w[i + 1] >= 0xdc00 && w[i + 1] <= 0xdfff)
      c = 0x10000 + ((c - 0xd800) << 10) + (w[++i] - 0xdc00);
    if (c >= 0xd800 && c <= 0xdfff)
      c = 0xfffd;
    if (c >= 0x10000) {
      text.push_back(static_cast<char>(0xf0 | (c >> 18)));
      text.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3f)));
    } else if (c >= 0x800) {
      text.push_back(static_cast<char>(0xe0 | (c >> 12)));
    }
    if (c >= 0x800)
      text.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
    else if (c >= 0x80)
      text.push_back(static_cast<char>(0xc0 | (c >> 6)));
    text.push_back(static_cast<char>(c < 0x80 ? c : 0x80 | (c & 0x3f)));
  }
  return text;
}

void CollectShxComments(FPDF_PAGE page, AuditCtx& ctx) {
  const int count = FPDFPage_GetAnnotCount(page);
  for (int i = 0; i < count; ++i) {
    auto* annot = FPDFPage_GetAnnot(page, i);
    if (!annot)
      continue;
    const std::unique_ptr<std::remove_pointer_t<FPDF_ANNOTATION>, decltype(&FPDFPage_CloseAnnot)>
        close(annot, FPDFPage_CloseAnnot);
    // Some AutoCAD releases put the SHX marker in the annotation title.
    constexpr auto marker = "AutoCAD SHX Text";
    if (AnnotString(annot, "Subj") != marker && AnnotString(annot, "T") != marker)
      continue;
    FS_RECTF rect{};
    if (!FPDFAnnot_GetRect(annot, &rect))
      continue;
    const auto box = ViewerBox(ctx, Mat{}, rect.left, rect.bottom, rect.right, rect.top);
    if (!box || !ContainsTextCenter(*ctx.region, box->x0, box->y0, box->x1, box->y1))
      continue;
    ctx.vectorInRegion = true;
    auto text = AnnotString(annot, "Contents");
    if (text.find_first_not_of(" \t\r\n") != std::string::npos)
      ctx.texts.push_back({std::move(text), box->x0, box->y0, box->x1, box->y1});
  }
}

void CollectAudit(FPDF_PAGEOBJECT obj, const Mat& outer, int depth, AuditCtx& ctx) {
  if (ctx.stop || obj == nullptr || depth > 8)
    return;
  if ((++ctx.visited & 255u) == 0 && ctx.cancel && ctx.cancel()) {
    ctx.stop = true;
    return;
  }
  const int type = FPDFPageObj_GetType(obj);
  if (type == FPDF_PAGEOBJ_TEXT && ctx.textPage) {
    float l = 0.f, b = 0.f, r = 0.f, t = 0.f;
    if (!FPDFPageObj_GetBounds(obj, &l, &b, &r, &t))
      return;
    const auto box = ViewerBox(ctx, outer, l, b, r, t);
    if (!box || (ctx.region && !ContainsTextCenter(*ctx.region, box->x0, box->y0, box->x1, box->y1)))
      return;
    const unsigned long bytes = FPDFTextObj_GetText(obj, ctx.textPage, nullptr, 0);
    if (bytes < 4 || bytes > 4096)
      return;
    std::vector<FPDF_WCHAR> w(bytes / sizeof(FPDF_WCHAR) + 1, 0);
    FPDFTextObj_GetText(obj, ctx.textPage, w.data(), bytes);
    std::string utf8; // the drawings' value text is ASCII; anything else is kept as '?' (it cannot be a length anyway)
    for (size_t i = 0; i < w.size() && w[i] != 0; ++i)
      utf8.push_back(w[i] < 0x80 ? static_cast<char>(w[i]) : (w[i] == 0x2019 || w[i] == 0x2032 ? '\'' : w[i] == 0x201D || w[i] == 0x2033 ? '"' : '?'));
    while (!utf8.empty() && static_cast<unsigned char>(utf8.back()) <= ' ') // PDFium may end a run with a space or a break
      utf8.pop_back();
    if (!utf8.empty())
      ctx.texts.push_back({std::move(utf8), box->x0, box->y0, box->x1, box->y1});
  } else if (type == FPDF_PAGEOBJ_IMAGE && ctx.region && !ctx.readPaths) {
    FS_MATRIX matrix{1, 0, 0, 1, 0, 0};
    unsigned int width = 0, height = 0;
    float left, bottom, right, top;
    if (!FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top) ||
        !FPDFPageObj_GetMatrix(obj, &matrix) ||
        !FPDFImageObj_GetImagePixelSize(obj, &width, &height) || width <= 1 || height <= 1)
      return;
    const auto bounds = ViewerBox(ctx, outer, left, bottom, right, top);
    if (!bounds || bounds->x1 <= ctx.region->x0 || bounds->x0 >= ctx.region->x1 ||
        bounds->y1 <= ctx.region->y0 || bounds->y0 >= ctx.region->y1)
      return;
    const Mat image = Then(Mat{matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f}, outer);
    const double xPoints = std::hypot(image.a, image.b);
    const double yPoints = std::hypot(image.c, image.d);
    if (xPoints > 0 && yPoints > 0) {
      const double dpi = std::min((width + 0.5) * 72.0 / xPoints, (height + 0.5) * 72.0 / yPoints);
      const double coverage = (std::min(bounds->x1, ctx.region->x1) - std::max(bounds->x0, ctx.region->x0)) *
                              (std::min(bounds->y1, ctx.region->y1) - std::max(bounds->y0, ctx.region->y0));
      // A small logo on a scanned page does not determine its resolution.
      if (coverage > ctx.scanCoverage || (coverage == ctx.scanCoverage && dpi < ctx.scanDpi)) {
        ctx.scanCoverage = coverage;
        ctx.scanDpi = dpi;
      }
    }
  } else if (type == FPDF_PAGEOBJ_PATH && ctx.readPaths) {
    if (ctx.region) {
      float left, bottom, right, top;
      if (FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top)) {
        const auto box = ViewerBox(ctx, outer, left, bottom, right, top);
        const auto overlaps = [&](const ObjBox& area) {
          return box && box->x1 >= area.x0 && box->x0 <= area.x1 &&
                        box->y1 >= area.y0 && box->y0 <= area.y1;
        };
        if (!overlaps(*ctx.strokeArea))
          return;
        ctx.vectorInRegion |= overlaps(*ctx.region);
      }
    }
    FS_MATRIX fm{1, 0, 0, 1, 0, 0};
    FPDFPageObj_GetMatrix(obj, &fm);
    const Mat t = Then(Mat{fm.a, fm.b, fm.c, fm.d, fm.e, fm.f}, outer);
    const int n = FPDFPath_CountSegments(obj);
    float fx = 0.f, fy = 0.f, px = 0.f, py = 0.f; // the subpath's first point and the previous one
    bool have = false;
    for (int i = 0; i < n && !ctx.stop; ++i) {
      if ((i & 255) == 0 && ctx.cancel && ctx.cancel()) {
        ctx.stop = true;
        break;
      }
      FPDF_PATHSEGMENT seg = FPDFPath_GetPathSegment(obj, i);
      if (seg == nullptr)
        continue;
      const int st = FPDFPathSegment_GetType(seg);
      float x = 0.f, y = 0.f, vx = 0.f, vy = 0.f;
      if (!FPDFPathSegment_GetPoint(seg, &x, &y) || !ctx.ToViewer(t, x, y, vx, vy)) {
        have = false;
        continue;
      }
      if (st == FPDF_SEGMENT_MOVETO) {
        fx = px = vx;
        fy = py = vy;
        have = true;
      } else if (st == FPDF_SEGMENT_LINETO) {
        if (have)
          ctx.Seg(px, py, vx, vy);
        px = vx;
        py = vy;
      } else { // a curve is not a dimension line; its end only moves the pen
        px = vx;
        py = vy;
      }
      if (FPDFPathSegment_GetClose(seg) && have)
        ctx.Seg(px, py, fx, fy);
    }
  } else if (type == FPDF_PAGEOBJ_FORM) {
    FS_MATRIX fm{1, 0, 0, 1, 0, 0};
    FPDFPageObj_GetMatrix(obj, &fm);
    const Mat inner = Then(Mat{fm.a, fm.b, fm.c, fm.d, fm.e, fm.f}, outer);
    const unsigned long n = static_cast<unsigned long>(FPDFFormObj_CountObjects(obj));
    for (unsigned long i = 0; i < n && !ctx.stop; ++i)
      CollectAudit(FPDFFormObj_GetObject(obj, i), inner, depth + 1, ctx);
  }
}

} // namespace

bool PdfDocument::AuditPageData(int page, std::vector<DimText>& texts, std::vector<DimSeg>& segs,
                                const std::function<bool()>& cancel) {
  texts.clear();
  segs.clear();
  if (page < 0 || page >= PageCount())
    return false;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  FPDF_PAGE p = FPDF_LoadPage(impl_->doc, page);
  if (p == nullptr)
    return false;
  FPDF_TEXTPAGE tp = FPDFText_LoadPage(p);
  if (tp == nullptr) {
    FPDF_ClosePage(p);
    return false;
  }
  AuditCtx ctx{cancel, ViewerMatrix(p), tp, texts, segs, 0, false};
  const int n = FPDFPage_CountObjects(p);
  for (int i = 0; i < n && !ctx.stop; ++i)
    CollectAudit(FPDFPage_GetObject(p, i), Mat{}, 0, ctx);
  FPDFText_ClosePage(tp);
  FPDF_ClosePage(p);
  if (cancel && cancel()) {
    texts.clear();
    segs.clear();
    return false;
  }
  return true;
}

ExtractResult PdfDocument::ExtractPageCoordinates(int page, const ObjBox& region,
                                                  const std::filesystem::path& fonts,
                                                  const std::function<bool()>& cancel, OcrFontRaster rasterize) {
  const auto failure = [] {
    ExtractResult result;
    result.status = ExtractStatus::Unparsed;
    result.message = "Could not read this PDF page. Try another page.";
    return result;
  };
  if (cancel && cancel())
    return {};
  if (page < 0 || page >= PageCount() ||
      !std::isfinite(region.x0) || !std::isfinite(region.x1) ||
      !std::isfinite(region.y0) || !std::isfinite(region.y1) ||
      region.x0 >= region.x1 || region.y0 >= region.y1)
    return failure();

  std::vector<DimText> texts;
  std::vector<DimSeg> segments;
  bool vectorInRegion = false;
  double scanDpi = 0;
  {
    std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
    const std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, decltype(&FPDF_ClosePage)>
        handle(FPDF_LoadPage(impl_->doc, page), FPDF_ClosePage);
    if (!handle)
      return failure();
    const std::unique_ptr<std::remove_pointer_t<FPDF_TEXTPAGE>, decltype(&FPDFText_ClosePage)>
        textPage(FPDFText_LoadPage(handle.get()), FPDFText_ClosePage);
    AuditCtx ctx{cancel, ViewerMatrix(handle.get()), textPage.get(), texts, segments};
    ctx.region = &region;
    ctx.readPaths = false;
    const int count = FPDFPage_CountObjects(handle.get());
    for (int i = 0; i < count && !ctx.stop; ++i)
      CollectAudit(FPDFPage_GetObject(handle.get(), i), Mat{}, 0, ctx);
    if (!ctx.stop && texts.empty())
      CollectShxComments(handle.get(), ctx);
    if (!ctx.stop && texts.empty()) {
      // Keep adjacent glyphs so a selection that crosses a label cannot turn a
      // clipped prefix of that label into a different coordinate.
      constexpr float margin = 144.f;
      const ObjBox strokeArea{region.x0 - margin, region.y0 - margin, region.x1 + margin, region.y1 + margin};
      ctx.strokeArea = &strokeArea;
      ctx.textPage = nullptr;
      ctx.readPaths = true;
      for (int i = 0; i < count && !ctx.stop; ++i)
        CollectAudit(FPDFPage_GetObject(handle.get(), i), Mat{}, 0, ctx);
    }
    vectorInRegion = ctx.vectorInRegion;
    scanDpi = ctx.scanDpi;
  }
  const auto cancelled = [&] { return cancel && cancel(); };
  if (cancelled())
    return {};
  const bool fromStrokes = texts.empty() && vectorInRegion;
  auto result = fromStrokes ? ExtractShxStrokes(segments, region, fonts, cancel)
                            : ExtractCoordinates(texts, region.x0, region.y0, region.x1, region.y1);
  if (cancelled())
    return {};
  if (texts.empty() && result.status == ExtractStatus::NoText && scanDpi > 0) {
    ExtractResult unreadable;
    unreadable.message = "This scan region is unreadable. Select clearly printed coordinates on a scan of at least 200 dpi.";
    if (!rasterize || scanDpi < 199.99)
      return unreadable;

    const auto size = Sizes()[static_cast<size_t>(page)];
    const double scale = std::clamp(scanDpi, 300.0, 600.0) / 72.0;
    if (size.wPt <= 0 || size.hPt <= 0 || size.wPt * scale > 1000000 || size.hPt * scale > 1000000)
      return unreadable;
    const PixelSize full{static_cast<int>(std::ceil(size.wPt * scale)),
                         static_cast<int>(std::ceil(size.hPt * scale))};
    const double sx = full.width / static_cast<double>(size.wPt);
    const double sy = full.height / static_cast<double>(size.hPt);
    const auto pixelX = [&](float x) { return sx * std::clamp(x, 0.f, size.wPt); };
    const auto pixelY = [&](float y) { return sy * (size.hPt - std::clamp(y, 0.f, size.hPt)); };
    // Include adjacent printed characters so a clipped field cannot look complete.
    constexpr float margin = 24.f;
    const int x = static_cast<int>(std::floor(pixelX(region.x0 - margin)));
    const int y = static_cast<int>(std::floor(pixelY(region.y1 + margin)));
    const PixelRect crop{x, y, static_cast<int>(std::ceil(pixelX(region.x1 + margin))) - x,
                         static_cast<int>(std::ceil(pixelY(region.y0 - margin))) - y};
    if (crop.width <= 0 || crop.height <= 0 ||
        static_cast<long long>(crop.width) * crop.height > 40000000)
      return unreadable;

    Bitmap bitmap;
    if (!RenderRegion(page, full, crop, bitmap, cancelled, 0) || cancelled())
      return unreadable;
    const ObjBox rasterRegion{static_cast<float>(x / sx),
                              static_cast<float>(size.hPt - (y + crop.height) / sy),
                              static_cast<float>((x + crop.width) / sx),
                              static_cast<float>(size.hPt - y / sy)};
    auto reading = RecognizePdfOcr(bitmap, rasterRegion, region, fonts, cancelled, rasterize);
    texts = std::move(reading.texts);
    if (cancelled())
      return {};
    for (auto& run : texts)
      run.fromScannedImage = true;
    // Recognition already checked the original selection. Deskewed run
    // centers can lie beyond the bounds of the unrotated raster.
    constexpr float unlimited = std::numeric_limits<float>::infinity();
    result = ExtractCoordinates(texts, -unlimited, -unlimited, unlimited, unlimited);
    if (result.status != ExtractStatus::Ok)
      return unreadable;

    for (auto& candidate : result.candidates) {
      if (cancelled())
        return {};
      const auto& b = candidate.sourceBounds;
      // The parser sees deskewed rows. Map the bounds back to the original
      // raster for review, including whitespace immediately around the glyphs.
      constexpr float padding = 2.f;
      const double cosine = 1. / std::sqrt(1. + reading.slope * reading.slope);
      const double sine = reading.slope * cosine;
      const double cx = crop.width / 2., cy = crop.height / 2.;
      double l = crop.width, r = 0, t = crop.height, bottomEdge = 0;
      for (float bx : {b[0] - padding, b[2] + padding}) {
        for (float by : {b[1] - padding, b[3] + padding}) {
          // Deskewed bounds can lie outside the page even when all source ink is visible.
          const double dx = sx * bx - x - cx;
          const double dy = sy * (size.hPt - by) - y - cy;
          const double xx = cx + cosine * dx - sine * dy;
          const double yy = cy + sine * dx + cosine * dy;
          l = std::min(l, xx);
          r = std::max(r, xx);
          t = std::min(t, yy);
          bottomEdge = std::max(bottomEdge, yy);
        }
      }
      const int left = std::clamp(static_cast<int>(std::floor(l)), 0, crop.width - 1);
      const int top = std::clamp(static_cast<int>(std::floor(t)), 0, crop.height - 1);
      const int right = std::clamp(static_cast<int>(std::ceil(r)), left + 1, crop.width);
      const int bottom = std::clamp(static_cast<int>(std::ceil(bottomEdge)), top + 1, crop.height);
      auto image = std::make_shared<CoordSourceImage>();
      image->width = right - left;
      image->height = bottom - top;
      const size_t rowBytes = static_cast<size_t>(image->width) * 4;
      image->bgra.resize(rowBytes * image->height);
      for (int row = 0; row < image->height; ++row) {
        const size_t source = (static_cast<size_t>(top + row) * crop.width + left) * 4;
        std::copy_n(bitmap.bgra.data() + source, rowBytes, image->bgra.data() + row * rowBytes);
      }
      candidate.sourceImage = std::move(image);
    }
    return result;
  }

  if ((fromStrokes && result.status != ExtractStatus::Ok) ||
      (vectorInRegion && result.status == ExtractStatus::NoText))
    result.message = "Vector (SHX) text could not be read in this region.";
  return result;
}

bool PdfDocument::TextBoxes(int page, std::vector<ObjBox>& out, const std::function<bool()>& cancel) {
  out.clear();
  if (page < 0 || page >= PageCount())
    return false;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  FPDF_PAGE p = FPDF_LoadPage(impl_->doc, page);
  if (p == nullptr)
    return false;
  TextCtx ctx{cancel, ViewerMatrix(p), out, 0, false};
  const int n = FPDFPage_CountObjects(p);
  for (int i = 0; i < n && !ctx.stop; ++i)
    CollectText(FPDFPage_GetObject(p, i), Mat{}, 0, ctx);
  FPDF_ClosePage(p);
  if (cancel && cancel()) {
    out.clear();
    return false;
  }
  return true;
}

bool PdfDocument::SearchText(const std::u16string& query, bool matchCase, TextSearch& out,
                           const std::function<bool()>& cancel) {
  out = {};
  if (query.empty())
    return true;
  const auto cancelled = [&] { return cancel && cancel(); };
  for (int page = 0; page < PageCount() && !out.truncated; ++page) {
    if (cancelled()) {
      out = {};
      return false;
    }
    std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
    FPDF_PAGE p = FPDF_LoadPage(impl_->doc, page);
    if (p == nullptr)
      continue; // an unreadable page has no text to find; the others are still searched
    FPDF_TEXTPAGE tp = FPDFText_LoadPage(p);
    if (tp == nullptr) {
      FPDF_ClosePage(p);
      continue;
    }
    if (FPDFText_CountChars(tp) > 0)
      out.anyText = true;
    const Mat toViewer = ViewerMatrix(p);
    FPDF_SCHHANDLE find = FPDFText_FindStart(tp, reinterpret_cast<FPDF_WIDESTRING>(query.c_str()),
                                             matchCase ? FPDF_MATCHCASE : 0, 0);
    while (find != nullptr && FPDFText_FindNext(find)) {
      if (out.hits.size() >= TextSearch::kMaxHits) {
        out.truncated = true;
        break;
      }
      TextHit hit;
      hit.page = page;
      const int start = FPDFText_GetSchResultIndex(find), count = FPDFText_GetSchCount(find);
      const int rects = FPDFText_CountRects(tp, start, count);
      for (int r = 0; r < rects; ++r) {
        double l = 0, t = 0, rt = 0, b = 0;
        if (!FPDFText_GetRect(tp, r, &l, &t, &rt, &b))
          continue;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (const std::pair<double, double> c : {std::pair<double, double>{l, b}, {rt, b}, {l, t}, {rt, t}}) {
          const float vx = toViewer.a * static_cast<float>(c.first) + toViewer.c * static_cast<float>(c.second) + toViewer.e;
          const float vy = toViewer.b * static_cast<float>(c.first) + toViewer.d * static_cast<float>(c.second) + toViewer.f;
          x0 = std::min(x0, vx);
          x1 = std::max(x1, vx);
          y0 = std::min(y0, vy);
          y1 = std::max(y1, vy);
        }
        if (std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1))
          hit.boxes.push_back({x0, y0, x1, y1});
      }
      out.hits.push_back(std::move(hit));
      if (cancelled())
        break;
    }
    if (find != nullptr)
      FPDFText_FindClose(find);
    FPDFText_ClosePage(tp);
    FPDF_ClosePage(p);
  }
  if (cancelled()) {
    out = {};
    return false;
  }
  return true;
}

bool PdfDocument::RenderPage(int page, int w, int h, Bitmap& out, const std::function<bool()>& cancel, int flags,
                             int budgetMs, int sliceMs, const std::function<void()>& between) {
  return RenderWindow(page, {w, h}, {0, 0, w, h}, out, cancel, flags, budgetMs, sliceMs, between);
}

bool PdfDocument::RenderRegion(int page, PixelSize fullSize, PixelRect region, Bitmap& out,
                               const std::function<bool()>& cancel, int flags) {
  return RenderWindow(page, fullSize, region, out, cancel, flags, 0, 0, {});
}

bool PdfDocument::RenderWindow(int page, PixelSize fullSize, PixelRect region, Bitmap& out,
                               const std::function<bool()>& cancel, int flags, int budgetMs, int sliceMs,
                               const std::function<void()>& between) {
  out = {};
  if (page < 0 || page >= PageCount() || region.width < 1 || region.height < 1 || fullSize.width < 1 || fullSize.height < 1)
    return false;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  FPDF_PAGE p = FPDF_LoadPage(impl_->doc, page);
  if (p == nullptr)
    return false;

  out.w = region.width;
  out.h = region.height;
  out.bgra.assign(static_cast<size_t>(region.width) * static_cast<size_t>(region.height) * 4u, 0xFF);
  FPDF_BITMAP bm = FPDFBitmap_CreateEx(region.width, region.height, FPDFBitmap_BGRA, out.bgra.data(), region.width * 4);
  if (bm == nullptr) {
    FPDF_ClosePage(p);
    out = {};
    return false;
  }
  FPDFBitmap_FillRect(bm, 0, 0, region.width, region.height, 0xFFFFFFFFu);

  struct Pause {
    const std::function<bool()>* cancel;
    std::chrono::steady_clock::time_point deadline;
    bool budgeted;
    std::chrono::steady_clock::time_point sliceEnd;
    bool sliced;
  } ctx{&cancel,
        std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs),
        budgetMs > 0,
        std::chrono::steady_clock::now() + std::chrono::milliseconds(sliceMs),
        sliceMs > 0 && static_cast<bool>(between)};
  auto overBudget = [&ctx] { return ctx.budgeted && std::chrono::steady_clock::now() >= ctx.deadline; };
  IFSDK_PAUSE pause{};
  pause.version = 1;
  pause.user = &ctx;
  pause.NeedToPauseNow = [](IFSDK_PAUSE* ip) -> FPDF_BOOL {
    const Pause* c = static_cast<Pause*>(ip->user);
    const auto now = std::chrono::steady_clock::now();
    return ((*c->cancel)() || (c->budgeted && now >= c->deadline) || (c->sliced && now >= c->sliceEnd)) ? TRUE : FALSE;
  };

  int status = FPDF_RenderPageBitmap_Start(bm, p, -region.x, -region.y, fullSize.width, fullSize.height, 0, flags, &pause);
  while (status == FPDF_RENDER_TOBECONTINUED) {
    if (cancel()) {
      FPDF_RenderPage_Close(p);
      FPDFBitmap_Destroy(bm);
      FPDF_ClosePage(p);
      out = {};
      return false;
    }
    if (overBudget()) {  // keep what is drawn: a draft
      FPDF_RenderPage_Close(p);
      FPDFBitmap_Destroy(bm);
      FPDF_ClosePage(p);
      out.partial = true;
      return true;
    }
    if (ctx.sliced) {  // let other pages (the thumbnail strip) draw, then carry on
      between();
      ctx.sliceEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(sliceMs);
    }
    status = FPDF_RenderPage_Continue(p, &pause);
  }
  FPDF_RenderPage_Close(p);
  FPDFBitmap_Destroy(bm);
  FPDF_ClosePage(p);
  if (status != FPDF_RENDER_DONE) {
    out = {};
    return false;
  }
  return true;
}

} // namespace pdfview
