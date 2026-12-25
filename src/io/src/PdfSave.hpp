#pragma once

#include <fpdf_save.h>
#include <fpdfview.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace pdfsave {

struct Writer {
  FPDF_FILEWRITE fw{};  // first, so PDFium's pointer is also ours
  std::ofstream* os = nullptr;
};

inline int WriteBlock(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
  auto* w = reinterpret_cast<Writer*>(self);
  w->os->write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  return w->os->good() ? 1 : 0;
}

/// Writes \p doc to the file and closes it, whatever happens.
inline bool SaveAndClose(FPDF_DOCUMENT doc, const std::string& pathUtf8, std::string& err) {
  std::ofstream os(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!os) {
    FPDF_CloseDocument(doc);
    err = "could not open file for writing";
    return false;
  }
  Writer writer;
  writer.fw.version = 1;
  writer.fw.WriteBlock = &WriteBlock;
  writer.os = &os;
  const FPDF_BOOL ok = FPDF_SaveAsCopy(doc, &writer.fw, 0);
  FPDF_CloseDocument(doc);
  os.close();
  if (!ok || !os) {
    err = "failed to write the PDF";
    return false;
  }
  return true;
}

}  // namespace pdfsave
