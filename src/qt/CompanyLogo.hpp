#pragma once
// The user's own logo for the pages they send out (#1931). GoSurvey keeps a copy, so the picked file can move.

#include <QImage>
#include <QString>

#include <filesystem>

/// The picked picture (SVG, PNG, JPG, BMP or GIF) as it will look on white paper, at most 1200 pixels long.
/// Null, with \p problem in words for the user, when it cannot be used.
QImage ReadCompanyLogo(const QString& path, QString* problem);

/// What to offer in the file picker.
QString CompanyLogoFilter();

/// The kept copy; null when there is none.
QImage LoadCompanyLogo(const std::filesystem::path& file);

/// Keeps \p logo for next time; a null one removes the copy. False when the file could not be written.
bool KeepCompanyLogo(const std::filesystem::path& file, const QImage& logo);
