#include <GoSurvey/IO/ContentsPagePdf.hpp>
#include <GoSurvey/Pdf/PdfDocument.hpp>
#include "io/src/PdfSave.hpp"
#include "io/src/PlotFont.hpp"

#include <fpdf_edit.h>
#include <fpdfview.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace contentspdf {
namespace {

struct Ink {
  unsigned r, g, b;
};
constexpr Ink kText{31, 41, 51}, kQuiet{98, 110, 122}, kAccent{38, 70, 96}, kLine{214, 220, 226}, kPanel{243, 245, 247};

// Points, from the bottom left of a letter page.
constexpr float kWide = 612.f, kTall = 792.f, kMargin = 54.f, kRight = kWide - kMargin, kFoot = 78.f;
constexpr float kAboutX = kMargin + 214.f, kSizeWide = 60.f;

using Lines = std::vector<std::string>;

/// The PDF standard faces cover Western European text only.
bool NeedsUnicodeFont(const Contents& c) {
  const auto beyond = [](const std::string& text) {
    const auto u16 = plotfont::Utf8ToUtf16(text);
    return std::any_of(u16.begin(), u16.end(), [](unsigned short u) { return u > 0xFF; });
  };
  bool any = beyond(c.title) || beyond(c.subtitle) || beyond(c.kind) || beyond(c.date);
  for (const auto& [label, value] : c.facts) any = any || beyond(label) || beyond(value);
  for (const auto& group : c.groups) {
    any = any || beyond(group.title);
    for (const auto& f : group.files) any = any || beyond(f.name) || beyond(f.about) || beyond(f.size);
  }
  for (const auto& note : c.notes) any = any || beyond(note);
  return any;
}

FPDF_FONT LoadFace(FPDF_DOCUMENT doc, bool unicode, const char* file, const char* standard) {
  if (const char* windows = unicode ? std::getenv("WINDIR") : nullptr) {
    std::ifstream in(std::filesystem::path(windows) / "Fonts" / file, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (!bytes.empty())
      if (FPDF_FONT font = FPDFText_LoadFont(doc, reinterpret_cast<const std::uint8_t*>(bytes.data()),
                                             static_cast<std::uint32_t>(bytes.size()), FPDF_FONT_TRUETYPE, 1))
        return font;
  }
  return FPDFText_LoadStandardFont(doc, standard);
}

class Sheet {
 public:
  Sheet(FPDF_DOCUMENT doc, FPDF_FONT regular, FPDF_FONT bold) : m_Doc(doc), m_Regular(regular), m_Bold(bold) { NewPage(); }

  void Draw(const Contents& c) {
    Header(c);
    Facts(c.facts);
    for (const auto& group : c.groups) Files(group);
    Notes(c.notes);
    Footers(c);
  }

 private:
  FPDF_FONT Face(bool bold) const { return bold ? m_Bold : m_Regular; }

  void NewPage() {
    m_Pages.push_back(FPDFPage_New(m_Doc, static_cast<int>(m_Pages.size()), kWide, kTall));
    m_Y = kTall - kMargin;
  }
  bool Fits(float height) const { return m_Y - height >= kFoot; }

  FPDF_PAGEOBJECT Make(const std::string& text, bool bold, float size) const {
    FPDF_PAGEOBJECT object = FPDFPageObj_CreateTextObj(m_Doc, Face(bold), size);
    if (object) FPDFText_SetText(object, plotfont::Utf8ToUtf16(text).data());
    return object;
  }

  float Width(const std::string& text, bool bold, float size) const {
    FPDF_PAGEOBJECT object = text.empty() ? nullptr : Make(text, bold, size);
    if (!object) return 0.f;
    float left = 0.f, bottom = 0.f, right = 0.f, top = 0.f;
    FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top);
    FPDFPageObj_Destroy(object);
    return right;
  }

  Lines Wrap(const std::string& text, bool bold, float size, float width) const {
    Lines out;
    if (text.empty()) return out;
    std::string rest = text;
    while (Width(rest, bold, size) > width) {
      // Whole characters only, back to the last space that fits.
      std::size_t fits = 0, space = 0;
      for (std::size_t at = 1; at <= rest.size(); ++at) {
        if (at < rest.size() && (static_cast<unsigned char>(rest[at]) & 0xC0u) == 0x80u) continue;
        if (Width(rest.substr(0, at), bold, size) > width) break;
        fits = at;
        if (at < rest.size() && rest[at] == ' ') space = at;
      }
      if (fits == 0) break;
      const std::size_t cut = space ? space : fits;
      out.push_back(rest.substr(0, cut));
      rest = rest.substr(cut + (space ? 1 : 0));
    }
    out.push_back(rest);
    return out;
  }

  void PutOn(FPDF_PAGE page, const std::string& text, bool bold, float size, float x, float y, Ink ink) const {
    FPDF_PAGEOBJECT object = text.empty() ? nullptr : Make(text, bold, size);
    if (!object) return;
    FPDFPageObj_SetFillColor(object, ink.r, ink.g, ink.b, 255);
    const FS_MATRIX at{1.f, 0.f, 0.f, 1.f, x, y};
    FPDFPageObj_SetMatrix(object, &at);
    FPDFPage_InsertObject(page, object);
  }
  void Put(const std::string& text, bool bold, float size, float x, float y, Ink ink) const {
    PutOn(m_Pages.back(), text, bold, size, x, y, ink);
  }
  void PutRight(const std::string& text, bool bold, float size, float y, Ink ink) const {
    Put(text, bold, size, kRight - Width(text, bold, size), y, ink);
  }

  static void Fill(FPDF_PAGE page, float x, float y, float wide, float tall, Ink ink) {
    FPDF_PAGEOBJECT box = FPDFPageObj_CreateNewRect(x, y, wide, tall);
    if (!box) return;
    FPDFPageObj_SetFillColor(box, ink.r, ink.g, ink.b, 255);
    FPDFPath_SetDrawMode(box, FPDF_FILLMODE_WINDING, 0);
    FPDFPage_InsertObject(page, box);
  }
  void Rule(float y, float tall, Ink ink) const { Fill(m_Pages.back(), kMargin, y, kRight - kMargin, tall, ink); }

  /// Fitted in a box at the head of the page, never blown up out of proportion.
  void Logo(const Image& logo) {
    const std::size_t pixels = logo.width > 0 && logo.height > 0
                                   ? static_cast<std::size_t>(logo.width) * static_cast<std::size_t>(logo.height) : 0;
    if (pixels == 0 || logo.rgb.size() != pixels * 3) return;
    FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(logo.width, logo.height, FPDFBitmap_BGR, nullptr, 0);
    if (!bitmap) return;
    auto* out = static_cast<std::uint8_t*>(FPDFBitmap_GetBuffer(bitmap));
    const auto stride = static_cast<std::size_t>(FPDFBitmap_GetStride(bitmap)), wide = static_cast<std::size_t>(logo.width);
    for (std::size_t y = 0; y < static_cast<std::size_t>(logo.height); ++y)
      for (std::size_t x = 0; x < wide; ++x)
        for (std::size_t c = 0; c < 3; ++c) out[y * stride + 3 * x + c] = logo.rgb[(y * wide + x) * 3 + 2 - c];
    const float scale = std::min(180.f / static_cast<float>(logo.width), 54.f / static_cast<float>(logo.height));
    const float across = scale * static_cast<float>(logo.width), tall = scale * static_cast<float>(logo.height);
    if (FPDF_PAGEOBJECT object = FPDFPageObj_NewImageObj(m_Doc)) {
      const FS_MATRIX at{across, 0.f, 0.f, tall, kMargin, m_Y - tall};
      if (FPDFImageObj_SetBitmap(nullptr, 0, object, bitmap)) {
        FPDFPageObj_SetMatrix(object, &at);
        FPDFPage_InsertObject(m_Pages.back(), object);
        m_Y -= tall + 14.f;
      } else {
        FPDFPageObj_Destroy(object);
      }
    }
    FPDFBitmap_Destroy(bitmap);
  }

  void Header(const Contents& c) {
    Logo(c.logo);
    Rule(m_Y, 3.f, kAccent);
    m_Y -= 20.f;
    Put(c.kind, true, 10.f, kMargin, m_Y, kAccent);
    PutRight(c.date, false, 10.f, m_Y, kQuiet);
    m_Y -= 14.f;
    for (const auto& line : Wrap(c.title, true, 26.f, kRight - kMargin)) {
      m_Y -= 30.f;
      Put(line, true, 26.f, kMargin, m_Y, kText);
    }
    m_Y -= 4.f;
    for (const auto& line : Wrap(c.subtitle, false, 12.f, kRight - kMargin)) {
      m_Y -= 16.f;
      Put(line, false, 12.f, kMargin, m_Y, kQuiet);
    }
    m_Y -= 20.f;
  }

  /// Two to a row, label over value, on a light panel.
  void Facts(const std::vector<std::pair<std::string, std::string>>& facts) {
    if (facts.empty()) return;
    constexpr float kPad = 14.f, kGap = 18.f, kLead = 13.f;
    constexpr float kColumn = (kRight - kMargin - 2.f * kPad - kGap) / 2.f;
    std::vector<Lines> values;
    for (const auto& fact : facts) values.push_back(Wrap(fact.second, false, 10.5f, kColumn));
    const auto rowTall = [&](std::size_t i) {
      const std::size_t lines = std::max(values[i].size(), i + 1 < values.size() ? values[i + 1].size() : 0);
      return 12.f + kLead * static_cast<float>(lines);
    };
    float tall = 2.f * kPad - 10.f;
    for (std::size_t i = 0; i < facts.size(); i += 2) tall += rowTall(i) + 10.f;
    Fill(m_Pages.back(), kMargin, m_Y - tall, kRight - kMargin, tall, kPanel);
    float top = m_Y - kPad;
    for (std::size_t i = 0; i < facts.size(); i += 2) {
      for (std::size_t at = i; at < std::min(i + 2, facts.size()); ++at) {
        const float x = kMargin + kPad + (at == i ? 0.f : kColumn + kGap);
        Put(facts[at].first, false, 8.5f, x, top - 8.f, kQuiet);
        float y = top - 9.f;
        for (const auto& line : values[at]) Put(line, false, 10.5f, x, y -= kLead, kText);
      }
      top -= rowTall(i) + 10.f;
    }
    m_Y -= tall;
  }

  void GroupTitle(const std::string& title) {
    Put(title, true, 12.f, kMargin, m_Y -= 14.f, kAccent);
    m_Y -= 8.f;
    Rule(m_Y, 1.f, kAccent);
  }

  void Files(const Contents::Group& group) {
    constexpr float kLead = 13.f, kPad = 6.f;
    const auto tallOf = [](std::size_t lines) { return kLead * static_cast<float>(lines) + 2.f * kPad; };
    bool titled = false;
    for (const auto& f : group.files) {
      const Lines names = Wrap(f.name, true, 10.f, kAboutX - kMargin - 14.f);
      const Lines about = Wrap(f.about, false, 10.f, kRight - kSizeWide - kAboutX);
      const std::size_t lines = std::max({names.size(), about.size(), std::size_t{1}});
      const float title = titled ? 0.f : 46.f;
      // A row stays in one piece, unless it is taller than a page.
      const float whole = std::min(tallOf(lines), kTall - kMargin - kFoot - 60.f);
      if (!Fits(title + whole)) {
        NewPage();
        GroupTitle(titled ? group.title + ", continued" : group.title);
      } else if (!titled) {
        m_Y -= 24.f;
        GroupTitle(group.title);
      }
      titled = true;
      m_Y -= kPad;
      for (std::size_t i = 0; i < lines; ++i) {
        if (!Fits(kLead + kPad)) {
          NewPage();
          GroupTitle(group.title + ", continued");
          m_Y -= kPad;
        }
        m_Y -= kLead;
        const float y = m_Y + 3.f;
        if (i < names.size()) Put(names[i], true, 10.f, kMargin, y, kText);
        if (i < about.size()) Put(about[i], false, 10.f, kAboutX, y, kText);
        if (i == 0) PutRight(f.size, false, 10.f, y, kQuiet);
      }
      m_Y -= kPad;
      Rule(m_Y, 0.5f, kLine);
    }
  }

  void Notes(const std::vector<std::string>& notes) {
    m_Y -= 16.f;
    for (const auto& note : notes)
      for (const auto& line : Wrap(note, false, 9.5f, kRight - kMargin)) {
        if (!Fits(13.f)) NewPage();
        Put(line, false, 9.5f, kMargin, m_Y -= 13.f, kQuiet);
      }
  }

  /// Last, when the number of pages is known.
  void Footers(const Contents& c) {
    for (std::size_t i = 0; i < m_Pages.size(); ++i) {
      FPDF_PAGE page = m_Pages[i];
      Fill(page, kMargin, 54.f, kRight - kMargin, 0.5f, kLine);
      const std::string number = "Page " + std::to_string(i + 1) + " of " + std::to_string(m_Pages.size());
      const float wide = Width(number, false, 8.5f);
      const Lines name = Wrap(c.title, false, 8.5f, kRight - kMargin - wide - 20.f);
      if (!name.empty()) PutOn(page, name.front(), false, 8.5f, kMargin, 41.f, kQuiet);
      PutOn(page, number, false, 8.5f, kRight - wide, 41.f, kQuiet);
      FPDFPage_GenerateContent(page);
      FPDF_ClosePage(page);
    }
    m_Pages.clear();
  }

  FPDF_DOCUMENT          m_Doc;
  FPDF_FONT              m_Regular, m_Bold;
  std::vector<FPDF_PAGE> m_Pages;
  float                  m_Y = 0.f;
};

}  // namespace

bool Write(const std::string& pathUtf8, const Contents& contents, std::string& err) {
  std::lock_guard<std::recursive_mutex> lock(pdfview::PdfiumMutex());
  FPDF_InitLibrary();  // idempotent; the app's own PDFium init may not have run in this process.
  FPDF_DOCUMENT doc = FPDF_CreateNewDocument();
  if (!doc) {
    err = "could not create PDF document";
    return false;
  }
  const bool unicode = NeedsUnicodeFont(contents);
  FPDF_FONT regular = LoadFace(doc, unicode, "arial.ttf", "Helvetica");
  FPDF_FONT bold = LoadFace(doc, unicode, "arialbd.ttf", "Helvetica-Bold");
  const bool ready = regular && bold;
  if (ready) Sheet(doc, regular, bold).Draw(contents);
  if (regular) FPDFFont_Close(regular);
  if (bold) FPDFFont_Close(bold);
  if (!ready) {
    FPDF_CloseDocument(doc);
    err = "could not load the page's fonts";
    return false;
  }
  return pdfsave::SaveAndClose(doc, pathUtf8, err);
}

}  // namespace contentspdf
