#pragma once

#include <cmath>

#include "GoSurvey/Pdf/PdfSnap.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/// A committed PDF underlay attachment in the drawing (local coordinate space).
struct PdfAttachment {
  std::string filePath;
  int pageIndex = 0;

  /// Insertion point in local (drawing) coordinates.
  float insertX = 0.f;
  float insertY = 0.f;

  /// Uniform scale: 1 PDF point maps to this many drawing units.
  float scale = 1.f;

  /// Counter-clockwise rotation in degrees from +X axis (math convention).
  float rotationDeg = 0.f;

  /// True for a mirrored underlay: AutoCAD stores it as a negative X scale (PDFUNDERLAY group 41),
  /// so the page runs to the left of its insertion point before the rotation (issue #1700). MIRROR
  /// sets it; the page itself is never flipped on disk.
  bool mirrored = false;

  /// Page dimensions in PDF points (1 pt = 1/72 inch).
  float pageWidthPts = 0.f;
  float pageHeightPts = 0.f;

  /// OpenGL texture (owned); 0 = not loaded.
  unsigned int glTexId = 0;
  int texW = 0;
  int texH = 0;
  float rasterDpi = 150.f;
  bool needsReload = false; ///< Placement was loaded from disk and is awaiting viewport resources.

  bool snapEnabled = true; ///< Master underlay snap toggle (ribbon Enable Snap).
  bool snapLines   = true;
  bool snapCircles = true;
  bool snapText    = true;

  bool        showBackground = false; ///< Render the raster image; snap still active when false.
  float       fade           = 1.0f;  ///< Opacity multiplier (0 = transparent, 1 = opaque).
  std::string layer;                  ///< Drawing layer assignment.

  /// Spatial grid for fast endpoint snap in PDF-page space.
  /// Built by PdfAttach_BuildSnapGrid after snap geometry is extracted.
  /// Stores interleaved (x, y) endpoint pairs bucketed into cells.
  struct SnapGrid {
    int   cols = 0, rows = 0;           ///< Grid dimensions (cells)
    float originX = 0.f, originY = 0.f; ///< Lower-left page corner (PDF pts)
    float cellW = 1.f, cellH = 1.f;     ///< Cell dimensions (PDF pts)
    /// CSR layout: cell [row*cols+col] owns pts[offsets[…]*2 .. offsets[…+1]*2)
    std::vector<uint32_t> offsets;      ///< Size cols*rows+1
    std::vector<float>    pts;          ///< Interleaved (x,y) endpoint pairs
  };

  /// Downsampled visibility mask dimensions.
  static constexpr int kVisMaskW = 256;
  static constexpr int kVisMaskH = 256;

  /// Immutable snap geometry and spatial indices for this attachment.
  /// Held through shared_ptr<const SnapData> (matching CadPointCloud, CadMesh, and CadTin) so
  /// DrawingGeometrySnapshot undo frames share the payload instead of deep-copying megabytes of
  /// vectors and hash-map buckets on every unrelated edit.
  struct SnapData {
    /// Snap geometry in PDF page space (pt units, Y-up, origin at page BL).
    /// Lines: interleaved (x1,y1, x2,y2) pairs.
    std::vector<float> snapLinesFlat;
    /// Circles: (cx,cy,r) triplets.
    std::vector<float> snapCirclesCxCyR;
    /// Text insertion points: (x,y) pairs.
    std::vector<float> snapTextPos;
    SnapGrid snapEndptGrid; ///< Populated at attach-commit time; used by CadSnap.
    std::vector<uint8_t> snapVisMask; ///< kVisMaskW × kVisMaskH
    /// REQ-391 calm snap (same extraction as the PDF viewer's SnapPoints + SnapIndex).
    pdfview::SnapIndex snapCalmIndex;
  };
  std::shared_ptr<const SnapData> snapData;
  bool snapVisDark = false;         ///< true when foreground = bright (dark-bg PDF)
};

/// An underlay rotation in [0, 360) degrees, AutoCAD's range for group 50.
inline float PdfNormalizedRotationDeg(double deg) {
  if (!std::isfinite(deg))
    return 0.f;
  const float r = static_cast<float>(std::fmod(std::fmod(deg, 360.0) + 360.0, 360.0));
  return r >= 360.f ? 0.f : r;  // a value an ulp under 360 rounds to 360 as a float
}

/// Page point (\p pageX, \p pageY) in PDF points, from the page's lower-left corner, to drawing
/// coordinates: scaled, mirrored across the page's own Y axis when \ref PdfAttachment::mirrored,
/// rotated by \ref PdfAttachment::rotationDeg and moved to the insertion point. The one placement
/// every draw, pick, snap and box test uses, so they cannot disagree.
inline void PdfPageToWorld(const PdfAttachment& a, double pageX, double pageY, double* wx, double* wy) {
  const double r = static_cast<double>(a.rotationDeg) * 3.14159265358979323846 / 180.0;
  const double cs = std::cos(r), sn = std::sin(r);
  const double lx = pageX * a.scale * (a.mirrored ? -1.0 : 1.0);
  const double ly = pageY * a.scale;
  *wx = static_cast<double>(a.insertX) + lx * cs - ly * sn;
  *wy = static_cast<double>(a.insertY) + lx * sn + ly * cs;
}

/// The inverse of \ref PdfPageToWorld: a drawing point to PDF points on the page.
inline void PdfWorldToPage(const PdfAttachment& a, double wx, double wy, double* pageX, double* pageY) {
  const double r = static_cast<double>(a.rotationDeg) * 3.14159265358979323846 / 180.0;
  const double cs = std::cos(r), sn = std::sin(r);
  const double dx = wx - static_cast<double>(a.insertX), dy = wy - static_cast<double>(a.insertY);
  const double sc = a.scale > 1e-12f ? static_cast<double>(a.scale) : 1e-12;
  *pageX = (dx * cs + dy * sn) / sc * (a.mirrored ? -1.0 : 1.0);
  *pageY = (-dx * sn + dy * cs) / sc;
}

/// Opaque per-document draft cache used by the PDFATTACH dialog.
struct PdfDraftCache;

/// Initialize the PDFium library.  Call once at application startup.
bool PdfAttach_Init();

/// Shut down the PDFium library.  Call once at application exit.
void PdfAttach_Shutdown();

/// Load a document and rasterize thumbnails at 72 DPI.
/// Returns nullptr on failure (bad path, corrupt PDF, etc.).
PdfDraftCache* PdfDraftCache_Create(const char* filePath);

/// Destroy cache and release GPU textures.
void PdfDraftCache_Free(PdfDraftCache* cache);

/// True while the background load thread is still running (doc not yet usable).
bool PdfDraftCache_IsLoading(const PdfDraftCache* cache);

/// True if the background load thread finished but FPDF_LoadDocument failed.
bool PdfDraftCache_IsFailed(const PdfDraftCache* cache);

/// Number of pages in the loaded document (returns 0 while still loading).
int PdfDraftCache_PageCount(const PdfDraftCache* cache);

/// GL thumbnail texture for page \p idx (0-based).
/// Returns 0 (placeholder) if the thumbnail has not been rasterized yet.
/// Call PdfDraftCache_TickThumb once per UI frame to load one thumbnail at a time.
unsigned int PdfDraftCache_ThumbnailTex(const PdfDraftCache* cache, int pageIndex);
int          PdfDraftCache_ThumbW(const PdfDraftCache* cache, int pageIndex);
int          PdfDraftCache_ThumbH(const PdfDraftCache* cache, int pageIndex);

/// Rasterize ONE pending thumbnail (the lowest-index not yet done) and return true.
/// Returns false when all thumbnails are up to date.  Call once per UI frame from
/// the thumbnail-strip draw function to avoid blocking the main thread.
bool PdfDraftCache_TickThumb(PdfDraftCache* cache);

/// Rasterize a single page at \p dpi, upload to a new GL texture, and return
/// the page dimensions in PDF points.  Returns false on failure.
bool PdfDraftCache_RasterizePage(const PdfDraftCache* cache, int pageIndex, float dpi,
                                  unsigned int* outTexId, int* outTexW, int* outTexH,
                                  float* outWidthPts, float* outHeightPts);

/// Extract snap geometry from a page into the output vectors (existing content
/// is replaced).  PDF-space coordinates (pts, Y-up).
void PdfDraftCache_ExtractSnap(const PdfDraftCache* cache, int pageIndex,
                                bool extractLines, bool extractCircles, bool extractText,
                                std::vector<float>& outLines,
                                std::vector<float>& outCircles,
                                std::vector<float>& outTextPos);

/// Build a PdfAttachment by rasterizing the chosen page and extracting snap geometry.
/// Returns false on failure; caller still owns \p out.glTexId (0 on failure).
/// NOTE: runs synchronously on the calling thread and may block for many seconds on
/// complex PDFs.  Prefer PdfAttach_BuildToBuffer + PdfAttach_FinishBuild for async use.
bool PdfAttach_Build(const char* filePath, int pageIndex, float dpi,
                     bool snapLines, bool snapCircles, bool snapText,
                     PdfAttachment& out);

/// Intermediate result from a background build — contains pixel data but NO GL texture.
/// Produced by PdfAttach_BuildToBuffer (background-thread safe).
struct PdfAttachPixelResult {
  bool success = false;

  std::vector<uint8_t> pixelBuf; ///< Top-down BGRA rows
  int   texW = 0, texH = 0;
  float pageWidthPts  = 0.f;
  float pageHeightPts = 0.f;

  std::vector<float> snapLinesFlat;
  std::vector<float> snapCirclesCxCyR;
  std::vector<float> snapTextPos;
  pdfview::SnapIndex snapCalmIndex;
};

/// Background-thread safe: rasterizes the page and extracts snap geometry into CPU
/// buffers; no OpenGL calls.  Try Windows.Data.Pdf first, fall back to pdfium.
/// On return call PdfAttach_FinishBuild on the MAIN THREAD to upload the GL texture.
bool PdfAttach_BuildToBuffer(const char* filePath, int pageIndex, float dpi,
                              bool snapLines, bool snapCircles, bool snapText,
                              PdfAttachPixelResult& out);

/// MAIN THREAD ONLY.  Uploads the pixel buffer to a new GL texture and fills \p att.
/// After this call \p att owns the GL texture (free with PdfAttach_ReleaseTexture).
bool PdfAttach_FinishBuild(const PdfAttachPixelResult& res, const char* filePath,
                            int pageIndex, PdfAttachment& att);

/// Release the GL texture held by an attachment (safe to call on default-init).
void PdfAttach_ReleaseTexture(PdfAttachment& att);

/// Rebuild a saved placement's runtime resources with the viewport GL context current.
bool PdfAttach_Reload(PdfAttachment& att);

/// Page dimensions in PDF points from the draft cache (0 on bad index or null cache).
float PdfDraftCache_PageWidthPts (const PdfDraftCache* cache, int pageIndex);
float PdfDraftCache_PageHeightPts(const PdfDraftCache* cache, int pageIndex);
