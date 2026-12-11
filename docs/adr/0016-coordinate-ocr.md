# 0016. Coordinate OCR for scanned PDF underlays

Use an in-house recognizer for printed survey coordinates. PDFium supplies the
region raster. The Pdf system recognizes text and supplies page-point runs to
the existing coordinate parser. Selectable text and SHX retain priority.

Generate and cache glyph templates from local fonts. This avoids shipping a
model or adding Tesseract, ONNX, or a Windows OCR API dependency. Reject unclear
coordinate rows and show the scan during review so values can be checked against
the source. Handwriting is outside the supported input.
