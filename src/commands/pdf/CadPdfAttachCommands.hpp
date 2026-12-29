void StartPdfAttachCommand(AppCommandState& st, std::vector<std::string>& log);
/// Start PDF page rasterization on a worker while the dialog remains responsive.
void StartPdfAttachBuild(AppCommandState& st, std::vector<std::string>& log);
/// A viewport click while PDFATTACH places the sheet: the insertion point, then the scale and rotation points
/// when the dialog asked for them on screen.
void SubmitPdfAttachInsertPoint(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
/// Accepts the current placement step and asks for the next one, or adds the underlay.
void ContinuePdfAttach(AppCommandState& st, std::vector<std::string>& log);
/// Gives \p att (which has its page size) the placement a click at the cursor would, for the preview and the commit.
void PdfAttachPlaceAtCursor(const AppCommandState& st, double wx, double wy, PdfAttachment& att);

/// Release draft cache and preview texture; resets command state to idle.
void CancelPdfAttachCommand(AppCommandState& st, std::vector<std::string>& log);
/// Convert snap-line geometry of the PDF underlay at \p pdfIndex into drawing entities on the current layer.
void VectorizePdfAttachmentLines(AppCommandState& st, int pdfIndex, std::vector<std::string>& log);
