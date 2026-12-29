#pragma once
#include <QString>
#include <QTextBrowser>
#include <vector>

/// One entry of the What's New version list.
struct ReleaseNotesPage {
  QString version;   ///< "0.8.104"; empty for the page about the program as a whole.
  bool beta = false;
  QString markdown;  ///< The page's body, without the heading that names the version.
};

/// Splits `whats-new.md` at its `## New in [beta] <version>` headings, in file order. Everything that belongs to no
/// version becomes one last page with an empty version.
std::vector<ReleaseNotesPage> SplitReleaseNotes(const QString& markdown);

/// Shows release notes laid out for scanning: amber area headings, bright bold leads and spaced items. Follows a change
/// of appearance while it is open, and loads the notes' bundled `whats-new:` pictures.
class ReleaseNotesBrowser final : public QTextBrowser {
public:
  explicit ReleaseNotesBrowser(QWidget* parent = nullptr);
  void SetNotes(const QString& markdown);

protected:
  void changeEvent(QEvent* event) override;
  QVariant loadResource(int type, const QUrl& name) override;

private:
  void ApplyFormats();
};
