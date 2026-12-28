#pragma once

// REQ-392 — lining two revisions of a sheet up, and telling what is on one, the other, or both. Pure: no
// PDFium or OpenGL dependencies, so every rule is unit-testable. Points are PDF points from a page's
// bottom-left corner, as the viewer reports them.

#include "GoSurvey/Pdf/PdfDimAudit.hpp" // DimText only
#include "GoSurvey/Pdf/PdfDocument.hpp" // Bitmap and ObjBox only

#include <functional>
#include <string>
#include <vector>

namespace pdfalign {

struct Pt {
  double x = 0, y = 0;
};

/// A shift, a uniform scale and a rotation, carrying a revision page's point onto the base page:
///   x' = a x - b y + tx,   y' = b x + a y + ty     (a = s cos t, b = s sin t)
struct Transform {
  double a = 1, b = 0, tx = 0, ty = 0;
  Pt Apply(Pt p) const { return {a * p.x - b * p.y + tx, b * p.x + a * p.y + ty}; }
  double Scale() const;
  double RotationDeg() const;
  /// The transform that undoes this one (the scale must not be zero).
  Transform Inverse() const;
};

/// REQ-392 clause 4, one matching point: shift only, so \p rev lands exactly on \p base.
Transform FromOnePoint(Pt rev, Pt base);

/// REQ-392 clause 4, two matching points: shift, scale and rotation, so rev1 lands on base1 and rev2 on
/// base2. Returns false with a stated reason when the two points on a sheet are the same point.
bool FromTwoPoints(Pt rev1, Pt rev2, Pt base1, Pt base2, Transform& out, std::string& why);

/// A pixel counts as drawn ink when it is clearly darker than the white page.
bool IsInk(const uint8_t* bgra);

/// REQ-392 clause 2 (Tint): what a pixel is, given whether each sheet has ink there.
enum class Ink { None, BaseOnly, RevOnly, Both };
Ink Classify(bool baseInk, bool revInk);

/// The Tint colour of a class as BGRA: base only blue, revision only red, both dark grey, neither white (the same blue and
/// red as the Base and Revision views).
void TintBgra(Ink k, uint8_t out[4]);

/// Draw the revision into the base's pixel grid: \p out is outW x outH at \p basePxPerPt for a base page
/// \p baseHPt tall, each pixel taken from \p rev (rendered at \p revPxPerPt, page \p revHPt tall) through
/// \p revToBase. Where the revision has no page the pixel is white.
void ResampleAligned(const pdfview::Bitmap& rev, float revHPt, float revPxPerPt, const Transform& revToBase, int outW, int outH,
                     float basePxPerPt, float baseHPt, pdfview::Bitmap& out);

/// A pixel rectangle, x0 / y0 inclusive, x1 / y1 exclusive.
struct PixRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool changed = false; ///< known to differ already (its text reads differently), whatever its ink says
};

/// Text runs of the two sheets that sit in the same place but read differently (101.90 against 101.09): their
/// boxes, each in its own page's points. Drawn digits can sit within the ink tolerance of one another, so the
/// picture alone misses these. \p revToBase carries a revision box onto the base page.
struct TextChanges {
  std::vector<pdfview::ObjBox> base, revision;
};
TextChanges FindTextChanges(const std::vector<pdfview::DimText>& base, const std::vector<pdfview::DimText>& revision, const Transform& revToBase);

/// \p boxes (a sheet's text-run boxes, in its own page points) as pixel rectangles on the base's grid: carried through \p toBase,
/// then to pixels at \p pxPerPt for a base page \p baseHPt tall, padded a pixel, clipped to w x h.
std::vector<PixRect> BoxesToPixels(const std::vector<pdfview::ObjBox>& boxes, const Transform& toBase, double baseHPt, double pxPerPt, int w, int h);

/// The Base / Revision views (REQ-392 clause 2): an overlay the size of \p sheet that is \p bgr (blue, green, red) where
/// \p sheet has ink with nothing darker than a faint grey on \p other within two pixels, and transparent elsewhere. Cleaned up by whole objects: a small mark (a letter, a dash, a dot) is changed when a sixth or more of it is new; small marks within about 2 pt of each other (a word, a dot pattern) form a group, and a group with a changed member is coloured whole; in a big connected mark only the new pixels are coloured and clusters under about 6 square points are dropped. \p pxPerPt is the images' pixels per point. \p units are the sheet's text-run boxes (see BoxesToPixels): inside one, the text is changed or not as a whole - coloured whole when about 6 % or more of its ink is new, not coloured at all otherwise - so a changed number is never half coloured.
void MarkOnlyIn(const pdfview::Bitmap& sheet, const pdfview::Bitmap& other, const uint8_t bgr[3], pdfview::Bitmap& out, double pxPerPt = 1.0,
                const std::vector<PixRect>& units = {}, double tolPt = 0.5);

/// The Tint view from the cleaned marks (see MarkOnlyIn): blue where \p baseOnly marks, red where \p revOnly marks, grey for
/// the rest of either sheet's ink, white elsewhere. All four bitmaps are the same size.
void TintFromMarks(const pdfview::Bitmap& base, const pdfview::Bitmap& rev, const pdfview::Bitmap& baseOnly, const pdfview::Bitmap& revOnly,
                   pdfview::Bitmap& out);

/// Per-pixel Tint of two same-sized bitmaps (REQ-392 clause 2).
void TintImage(const pdfview::Bitmap& base, const pdfview::Bitmap& rev, pdfview::Bitmap& out);

/// REQ-393 (and REQ-392 clause 3): find the shift, uniform scale and small rotation (up to 5 degrees) that lay the
/// revision's line work onto the base's. Both bitmaps are drawn at \p pxPerPt (they may differ in size: sheets of
/// different paper size are allowed); \p baseHPt / \p revHPt are the pages' heights in points. `confidence` is the
/// share of the revision's ink that lies within about 2 pt of base ink after alignment; under kLowConfidence the
/// result is not claimed (`matched` false) and the transform is the identity.
constexpr double kLowConfidence = 0.6;
struct AutoResult {
  Transform xf;
  double confidence = 0.0;
  bool matched = false;
};
AutoResult AutoAlign(const pdfview::Bitmap& base, double baseHPt, const pdfview::Bitmap& rev, double revHPt, double pxPerPt,
                     const std::function<bool()>& cancel = {});

/// AutoResult::confidence for an alignment that was chosen by hand: \p revToBase is scored as it is, not refined.
double AlignmentConfidence(const pdfview::Bitmap& base, double baseHPt, const pdfview::Bitmap& rev, double revHPt, double pxPerPt,
                           const Transform& revToBase);

} // namespace pdfalign
