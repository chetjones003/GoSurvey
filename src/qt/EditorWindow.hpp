#pragma once
#include <QHash>
#include <QMainWindow>
#include <QColor>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include "CadCommands.hpp"
#include "CadDynInput.hpp"
#include "WikiContent.hpp"
#include "GoSurvey/Pdf/PdfCoordExtract.hpp"

namespace update { struct UpdateState; }
namespace telemetry { struct TelemetryTask; }
namespace toolspace { struct SelectionSummary; }
namespace autosave { struct RecoveryEntry; }
namespace recent { struct Entry; }
struct EditorAutosaveState;

class EditorViewport;
class EditorCustomToolbars;
class ProjectHomePage;
struct ProjectHomeModel;
struct TurnoverCheck;
class PdfWindow;
class QTabBar;
class QImage;
class QLineEdit;
class QListView;
class QStandardItemModel;
class QResizeEvent;
class QEvent;
class QPlainTextEdit;
class QTextEdit;
class QGridLayout;
class QToolButton;
class QDoubleSpinBox;
class QComboBox;
class QFontComboBox;
class QTreeWidget;
class QTreeWidgetItem;
class QPushButton;
class QScrollArea;
class QComboBox;
class QLabel;
class QStackedWidget;
class QAction;
class QMenu;
class QSettings;
class QVBoxLayout;
class QPoint;
class QGridLayout;
class QWidget;
class QDialog;
class FloatingCommandBar;
class QFrame;
class QTimer;
class QDockWidget;
class QToolBar;

/// One running object snap a user can switch on or off, as Settings and the Snap button's menu list it.
struct ObjectSnapMode {
  const char* label;
  bool AppCommandState::*on;
};

inline const std::vector<ObjectSnapMode> kObjectSnapModes = {
    {"Endpoint", &AppCommandState::objectSnapEndpoint},
    {"Midpoint", &AppCommandState::objectSnapMidpoint},
    {"Center", &AppCommandState::objectSnapCenter},
    {"Geometric center", &AppCommandState::objectSnapGeometricCenter},
    {"Quadrant", &AppCommandState::objectSnapQuadrant},
    {"Intersection", &AppCommandState::objectSnapIntersection},
    {"Apparent intersection", &AppCommandState::objectSnapApparentIntersection},
    {"Perpendicular", &AppCommandState::objectSnapPerpendicular},
    {"Station", &AppCommandState::objectSnapStation},
    {"Node", &AppCommandState::objectSnapNode},
    {"Survey point", &AppCommandState::objectSnapSurveyPoint},
    {"Surface", &AppCommandState::objectSnapSurface},
    {"Point cloud", &AppCommandState::objectSnapPointCloud}};

inline const std::vector<ObjectSnapMode> kObjectSnap3dModes = {
    {"Vertex", &AppCommandState::objectSnap3dVertex},
    {"Edge midpoint", &AppCommandState::objectSnap3dMidpointEdge},
    {"Nearest point on face", &AppCommandState::objectSnap3dNearestFace},
    {"Face center", &AppCommandState::objectSnap3dCenterFace},
    {"Knot", &AppCommandState::objectSnap3dKnot},
    {"Perpendicular to face", &AppCommandState::objectSnap3dPerpendicular}};

class EditorWindow final : public QMainWindow {
  friend class PdfWindow;
public:
  explicit EditorWindow(QString developmentBranchLabel = {});
  ~EditorWindow() override;
  void Submit(const QString& command, bool fromCommandLine = false);
  void BeginInteractiveResize();
  void EndInteractiveResize();
  /// REQ-077: begins the unattended startup check. Called by the application entry
  /// point (not the constructor) so test windows never touch the network.
  void StartUpdateCheck();
  /// True while the startup check is still waiting on the network, so the entry point can hold
  /// the splash screen until the answer is known (REQ-077: the check gates the session).
  bool UpdateCheckRunning() const;
  /// REQ-080: lets this window send the usage ping once the launch gate resolves. Called by the
  /// application entry point only, so test windows never send one.
  void EnableTelemetry();
  void InitializeStartup();
  /// #1202: starts the one-second wait before a startup update offer may appear. Called once, by
  /// the entry point, immediately after the main window is first shown.
  void ScheduleInitialUpdateOffer();
  void OpenDrawing(const QString& path);
  /// Opens what Windows handed over: a drawing, a project, or a project someone sent.
  void OpenFile(const QString& path);
  AppCommandState& State() { return m_State; }
  bool CommitPdfCoordinate(const pdfview::CoordCandidate& candidate);
  std::size_t CommitPdfCoordinates(const std::vector<pdfview::CoordCandidate>& candidates); ///< one redraw for the lot; returns how many were created
  bool RunSmokeChecks(QString& error);
  bool RunSettingsLayoutChecks(QString& error);
  bool RunTransparentTourCapture(const QString& outDir);
  void ToggleQuickCalc();
  void PickRibbonAnnotStyle(const QString& galleryObjectName, const QString& styleName);
  void OpenRibbonStyleManager(const QString& galleryObjectName);
  void ShowTableStyles();
  bool BatchPlotLayoutsToFile(const std::vector<int>& layoutIndices, const QString& outputPath, QString* outError);
  /// Select Color (EditorColorDialog) for a CadColor storage string, defined in EditorLayerManager.cpp.
  static bool PickCadColor(QWidget* parent, const QString& title, std::string* storage, bool byLayerAndBlock);
  /// The colour a CadColor storage string names; false for ByLayer and ByBlock, which name none of their own.
  static bool CadColorOf(const std::string& storage, QColor* color);
protected:
  void closeEvent(QCloseEvent* event) override;
  void changeEvent(QEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
private:
  bool CreatePdfCoordinate(const pdfview::CoordCandidate& candidate); ///< creates the geometry; no redraw
  void FinishPdfCoordinates();                                         ///< frame the view, redraw, focus
  /// Shows \p text in the status bar for a moment, beside its controls rather than over them.
  void ShowStatusNotice(const QString& text, int milliseconds);
  QAction* CommandAction(const QString& label, const QString& icon, const QString& command,
                        const QKeySequence& shortcut = {});
  void BuildRibbon();
  void BuildCustomToolbars(const QSettings& settings);
  void BuildRibbonPages();
  void RefreshRibbon();
  void ApplyRibbonAppearance();
  void RefreshToolspace();
  void RunRibbonAction(const QString& id);
  void ShowGradingTools();
  void ShowFeatureLineElevations();
  bool ConfirmDwgExport(const QString& path);
  void EditRibbonHatch(const QString& field, const QString& value);
  void EditRibbonPdf(const QString& field, const QString& value);
  void BuildTitleBar(QMenu* applicationMenu);
  void UpdateChromeIcons();
  void SetEditorAppearance(bool light);
  void BuildDocks();
  void UpdateAdaptiveDocks();
  void BuildDraftingInput();
  void RefreshDraftingInput(const std::optional<QString>& hint = std::nullopt);
  void PlaceDynamicInput();
  /// The command line's prompt: the active step's prompt read the same way as the cursor's, options clickable.
  void RefreshCommandBarPrompt(const QString& hint);
  /// The artwork for a command, for CadCommandIcon: its ribbon icon where it has one, else one for its kind of work.
  QString CommandIconName(const QString& command, const QString& description = {});
  void ResetDraftingInput();
  void UpdateDraftingInputFromCommandLine(const QString& text);
  void UpdateCommandLineFromDraftingInput();
  [[nodiscard]] QString DraftingInputText() const;
  [[nodiscard]] QString DraftingInputDisplayText() const;
  bool SubmitDraftingInput(bool click = false);
  bool DraftingInputEvent(QObject* watched, QEvent* event);
  void CancelDraftingInput();
  void ShowPolarSettings();
  void ShowSnapModes(QToolButton* button, const std::vector<ObjectSnapMode>& modes);
  void ShowSnapOverride(const QPoint& position);
  /// The user manual, open at `topicCommand`'s page, else the page for the hovered control's
  /// `uiTooltip`, else (both empty) the running or last command's.
  void ShowContextualHelp(const QString& topicCommand = {}, const QString& uiTooltip = {});
  /// The in-place text editor and its Text Editor ribbon tab (EditorTextEditor.cpp, issue #1624).
  struct InPlaceFrame {
    QPointF topLeft;
    double fontPx = 0, widthPx = 0, heightWorld = 0, pxPerWorld = 0;
    double unitsPerInch = 1.0;
    std::string family, styleName;
    int attach = 1;
    bool annotative = false, paper = false;
    QColor ink;
  };
  bool InPlaceTextFrame(InPlaceFrame* out) const;
  void OpenInPlaceTextEditor();
  void PlaceInPlaceTextEditor();
  void CloseInPlaceTextEditor(bool commit);
  bool InPlaceTextEditorEvent(QObject* watched, QEvent* event);
  void FillTextEditorPanel(const QString& panelName, QWidget* panel, QGridLayout* grid);
  void SyncTextEditorRibbon();
  void ShowTextFindReplace();
  // Its controls (EditorTextEditorTools.cpp): the ribbon tab and the floating Text Formatting toolbar run the
  // same tools by name.
  void RunTextEditorTool(const QString& id, bool on);
  void SetTextEditorFactor(int which, double value);
  QToolButton* TextEditorButton(QWidget* parent, const char* id, bool large = false, int rowHeight = 18,
                                bool showText = false);
  QToolButton* TextEditorMenuButton(QWidget* parent, const char* objectName, const char* icon, const QString& text,
                                    const QString& tip, const std::vector<std::pair<QString, QString>>& items,
                                    bool large = false, int rowHeight = 18);
  QToolButton* TextJustifyButton(QWidget* parent, bool large, int rowHeight = 18);
  void FillTextSymbolMenu(QToolButton* button);
  QComboBox* TextEditorStyleBox(QWidget* parent, int width, int rowHeight);
  QWidget* TextEditorFactorBox(QWidget* parent, int which, int rowHeight);
  QComboBox* TextEditorHeightBox(QWidget* parent, int width, int rowHeight);
  QFontComboBox* TextEditorFontBox(QWidget* parent, int width, int rowHeight);
  QToolButton* TextEditorColorButton(QWidget* parent, int rowHeight);
  void BuildTextFormattingToolbar();
  void PlaceTextFormattingToolbar(const QRect& editor, double tickPx);
  void PropertiesInputEvent(QObject* watched, QEvent* event);
  void BuildPropertiesPanel();
  void RefreshProperties();
  void AddPipeRunProperties(const std::vector<int>& runs, QWidget* body, const std::function<void(const QString&, QWidget*)>& addRow);
  void Refresh();
  void NewDrawing(std::uint32_t projectUid = 0);
  bool CreateDrawingFromTemplate(std::uint32_t projectUid = 0, const QString& templatePath = {});
  bool RefuseDrawingChangeDuringBlockEdit(const QString& title);
  bool WarnIfDrawingSaveRefused(const QString& title);
  /// What the drawing was opened with that a save to \p path leaves out or changes.
  std::vector<DwgExportLoss> SaveLosses(const QString& path, DwgSaveVersion version) const;
  /// Shows \p losses and asks whether to save. True to save.
  static bool ConfirmSaveLosses(QWidget* parent, const QString& path, const std::vector<DwgExportLoss>& losses);
  void ShowDrawingTemplateChooser();
  bool SwitchDrawing(int index);
  void CloseDrawing(int index);
  enum class DrawingSaveMode { QuickSave, SaveCopy, SaveAs };
  struct DrawingSavePrompt {
    enum class Step { Format, Filename, Replace };
    DrawingSaveMode mode;
    Step step;
    DwgSaveVersion version;
    std::uint32_t drawingUid;
    QString path;
    bool dxf = false;
  };
  std::optional<DrawingSavePrompt> m_DrawingSavePrompt;
  struct BackgroundSave {
    std::uint32_t uid;
    std::uint32_t revision;
    QString path;
    bool hasDwgLoss;
    std::future<bool> work;
    std::shared_ptr<const AppCommandState> snapshot;
    std::shared_ptr<std::vector<std::string>> log;
  };
  std::optional<BackgroundSave> m_BackgroundSave;
  void ServiceBackgroundSave();
  /// Reading a DWG shares LibreDWG with the background writer. Show the wait instead of freezing silently.
  void WaitForBackgroundSave();
  void FinishDrawingSave(int index, std::uint32_t revision, const QString& path, bool hasDwgLoss,
                         const DrawingContent& savedContent);
  bool m_SetFileDialogPending = false;
  bool SaveDrawing(DrawingSaveMode mode = DrawingSaveMode::QuickSave, bool command = false,
                   const DrawingSavePrompt* destination = nullptr);
  void SubmitDrawingSavePrompt(const QString& input);
  bool SaveDrawingTemplate();
  bool ConfirmSave();
  void ShowWhatsNew();
  void CreateStartPage(std::filesystem::path dataDir);
  static bool HasVisibleDrawingPreview(const QImage& image);
  void RefreshRecentDrawings();
  void RefreshRecentProjects(bool keepPictures = false);
  void MaybeAutoOpenWhatsNew();
  void ShowPdf();
  void ShowPdfSplit();
  bool RunPdfSmokeChecks(const QString& path, QString& error);
  void ShowAdjustment();
  void ShowProjectSettings(std::uint32_t projectUid);
  /// REQ-358 / REQ-363 (issue #1083): load the bundled CS-MAP dictionary if it is not loaded yet.
  /// A failed load leaves geo::DictionaryError() set for the Zone group and the online map to report.
  void LoadCoordinateSystemDictionaries();
  void ShowProjectHealth(std::uint32_t projectUid);
  void ShowProjectShare(std::uint32_t projectUid);
  /// Saves the drawing in \p tab and comes back to what was on screen.
  void SaveDrawingInPlace(int tab);
  void ShowProjectTurnover(std::uint32_t projectUid);
  void OpenPackedProject(const QString& pack = {});  ///< asks which file when \p pack is empty
  void RefreshProjectFiles();
  void ShowAddDrawing(std::uint32_t projectUid, const QString& sourcePath = {});
  /// Opens a project, or finds it already open. `showHome` brings its Home page to the front.
  std::uint32_t OpenProject(const QString& path, bool showHome);
  /// The project Home page (#1931): the document tab every open project has, beside its drawings' tabs.
  void CreateProjectHomePage();
  void ShowProjectHome(std::uint32_t projectUid);
  void RefreshProjectHome();
  ProjectHomeModel BuildProjectHomeModel(std::uint32_t projectUid);
  /// Compares past turnovers with the files on disk, off the UI thread.
  void ServiceTurnoverCheck();
  /// Closes the project's drawings, asking about unsaved work, then the project. False when the user cancels.
  bool CloseProject(std::uint32_t projectUid);
  /// Makes a drawing of the project active: an open one, else its last saved one, else a new one.
  bool ActivateProjectDrawing(std::uint32_t projectUid);
  /// The document tabs are Start, one Home per open project, then the drawings.
  [[nodiscard]] int DocumentTabOf(int drawingIndex) const;
  void ActivateDocumentTab(int tab);
  void CloseDocumentTab(int tab);
  /// The saved picture of a recent drawing, or null (EditorStartPage.cpp).
  [[nodiscard]] QImage DrawingThumbnail(const QString& drawingPath, const std::vector<recent::Entry>& recents) const;
  /// Opens the New Project form, with \p files already listed to bring in.
  void NewProject(const QStringList& files = {});
  void RefreshProjects();
  void ServiceUiRequests();
  void ShowLayers();
  void RefreshLayers();
  void ShowUnits();
  void ShowQuickSelect();
  void ShowViewManager();
  void ShowCreatePoints();
  void ShowPoints(bool database);
  void ShowFieldToFinishLibrary();
  void ShowFieldToFinishTemplateCreator();
  void ShowFieldReviewDock();
  void ShowClientStandardWindow();
  void ShowRawObservationsWindow(int focusPointId = 0);
  void PromptImportRw5RawObservations();
  void ShowFieldPhotosDialog();
  void ShowFieldPhotoViewer(int pointId, const std::string& initialPhotoId = {});
  void ShowFieldReplayDock();
  void SyncFieldReplayDock();
  static QPixmap LoadFieldPhotoThumbnailPixmap(const QString& absPath, QSize maxSize = QSize(220, 150));
  QString BundledFieldCodeTemplatesDir() const;
  void SeedFieldToFinishLibraryForActiveDrawing(std::uint32_t projectUid);
  bool SaveFieldToFinishLibraryToUserDefault(const GoSurvey::Survey::f2f::FieldCodeLibrary& lib, std::string* err);
  bool SaveFieldToFinishLibraryToProject(std::uint32_t projectUid, const GoSurvey::Survey::f2f::FieldCodeLibrary& lib,
                                         std::string* err);
  /// Merges ONLY the alias additions/removals between \p beforeAliases and \p afterAliases into the
  /// user default library and active writable project library without overwriting their code entries.
  bool SyncRememberedAliasDeltas(const std::vector<GoSurvey::Survey::f2f::FieldCodeAlias>& beforeAliases,
                                 const std::vector<GoSurvey::Survey::f2f::FieldCodeAlias>& afterAliases,
                                 std::string* err);
  bool ImportFieldToFinishLibraryFromFile(const QString& path, GoSurvey::Survey::f2f::FieldCodeLibrary* outLib,
                                          QString* outSummary, QString* outErr);
  bool ExportFieldToFinishLibraryToFile(const QString& path, const GoSurvey::Survey::f2f::FieldCodeLibrary& lib,
                                        QString* outErr);
  void EditPointLabelStyle(const QString& styleName);
  void CopyPointLabelStyle(const QString& styleName);
  void CreatePointLabelStyle();
  void DeletePointLabelStyle(const QString& styleName);
  void EditPointStyle(const QString& styleName);
  void CopyPointStyle(const QString& styleName);
  void CreatePointStyle();
  void DeletePointStyle(const QString& styleName);
  void ShowProjectPointWarning();
  void ShowPointTransfer(bool importing);
  void ShowSurveyReports();
  void ApplySurveyReportsAppearance(bool dark);
  /// REQ-486: the Alignment Layout table, docked like Civil 3D's Panorama, showing `name` (empty: keep the current one).
  void ShowAlignmentLayout(const std::string& name);
  /// Refills the docked Alignment Layout table when the drawing changed (called from Refresh).
  void SyncAlignmentLayout();
  /// REQ-485.1: shows, retitles or hides the Alignment Layout Tools window (called from Refresh).
  void SyncAlignmentLayoutTools();
  /// REQ-485: runs the Create Alignment dialog a command asked for and submits what it collected.
  void ShowCreateAlignmentDialog(bool fromObjects);
  // Issue #893: surface and surface-style dialogs (EditorSurfaces / EditorSurfaceManager / EditorSurfaceStyles).
  void ShowCreateSurface();
  void ShowSurfaceProperties(int surfaceIndex);
  void ShowSurfaceManager();
  void ShowQuickProfile();
  void ShowVolumes();
  void ShowSurfaceCrossings(int surfaceIndex);
  void ShowSurfaceSpotGrid(int surfaceIndex);
  void ShowCreateSurfaceProfile(int preferredSurfaceIndex = -1);
  void ShowSurfaceCoverageDock();
  void SyncSurfaceCoverageDock();
  void ShowFieldLegendDialog();
  void ShowSurfaceStyles(const QString& focusName, bool surfacesTitle);
  void ShowLayoutManager();
  void ShowBatchPlot();
  void ShowPageSetupManager(int layoutIndex = -1);
  void ShowPageSetupEditor(int targetIndex);
  void ShowViewportScale();
  void ShowViewportsManager();
  bool ActiveDrawingReadOnly() const;
  /// True, with a line in the command history, when the active drawing is read-only and must not be edited.
  bool RefuseReadOnlyEdit();
  void CutSelection();  // Cut (issue #805): ribbon, context menu and Ctrl+X share the read-only guard.
  /// LandXML import (REQ-506): asks Overwrite or Offset for point numbers that already exist.
  void AskLandXmlPointConflicts();
  void ShowToolspaceContextMenu(QTreeWidget* tree, const QPoint& position);
  QMenu* BuildToolspaceMenu(QTreeWidgetItem* item);
  toolspace::SelectionSummary DescribeToolspaceSelection(QTreeWidget* tree, QTreeWidgetItem* item);
  void ShowPdfFile(const QString& path);
  void PreviewActiveLayout();
  void ShowActiveLayoutDetails();
  void ShowPasteWarning();
  void ShowAlignResultsDialog();
  void ShowProjectAttachPrompt();
  void ShowPdfAttachDialog();
  void AddPdfToProjectFromDisk();
  // Issue #916: point-cloud attach / export dialogs and the background-import progress window.
  void ShowPointCloudAttach();
  void ShowPointCloudExport(int formatIndex = 0);
  void ServicePointCloudImport();
  // Issue #1953: a scan's classes, and the tools that work on a whole scan.
  void ShowPointCloudClasses();
  void ShowPointCloudSetups();
  void ShowPointCloudGround();
  /// Settings of a new surface from the scan, or of the one at \p surfaceIndex, which is linked to a scan.
  void ShowPointCloudSurface(int surfaceIndex = -1);
  void ShowPointCloudPoint();
  void ShowPointCloudGrid();
  /// Whether there is a scan to work on and it may be; tells the user when not.
  bool PointCloudToolReady(const QString& title);
  /// Ends whatever command is active and runs \p command.
  void RunPointCloudTool(const QString& command);
  void ServicePointCloudTools();
  void ShowPointCloudSlice();
  void ServicePointCloudShapes();
  /// The windows of POINTCLOUDCOMPARE and POINTCLOUDCLASH.
  void ShowPointCloudCompare();
  void ShowPointCloudClash();
  void ServicePointCloudChecks();
  /// The window of POINTCLOUDFIT.
  void ServicePointCloudFit();
  void ShowSettings();
  void ShowSurveyPointDisplay();
  void SyncSurveyPointDisplay();
  bool VerifySurveyPointDisplayUndoSync(QString& error);
  void ShowDrawingContextMenu(const QPoint& globalPosition);
  void ShowRightClickCustomization();
  void ShowSelectionList();
  void ShowOutlierInspector(std::vector<DrawingOutlier> outliers);
  void ShowBlockAuthoringPalette();
  // Issue #1084: the REQ-350 Pipe Fittings palette (EditorPipePalette.cpp).
  void ShowPipeFittingPalette();
  // Issue #1816: Annotate > Add Labels, modeless (EditorAddLabelsDialog.cpp).
  void ShowAddLabels();
  /// Properties of the selected layout viewports, or of the one being edited. False when there are none.
  bool FillViewportProperties(QWidget* body, QVBoxLayout* root);
  /// The ribbon's Fitting drop-down: a picture of every library part that fits the pipe size, by category.
  void FillPipeFittingMenu(QMenu* menu);
  /// The dialog PIPERUN opens when it is run alone: size, pressure class and wall from drop-downs. Returns the
  /// PIPERUN command those answers make, so the typed and the dialog forms share one path; empty when cancelled.
  [[nodiscard]] QString RunPipeRunDialog();
  /// Issue #813: the Grading Optimization window (EditorGradingOptimizer.cpp): watch the solver step by step, then Apply.
  /// Returns the GRADINGOPTIMIZE command to submit for the applied result; empty when closed without applying.
  /// Issue #1783: opens the modeless Grading Optimization window, or brings back the one already open.
  void ShowGradingOptimizationWindow();
  void RefreshPipeFittingPalette(QDialog* dialog, bool opening = false);
  void ShowBlockEditorPicker();
  void ShowConnectionModes();
  void ShowBlockEditorClosePrompt();
  void ServiceTelemetry();
  void InitUpdates();
  void ServiceUpdate();
  void ShowUpdateDialog();
  bool UpdateBlocksLaunch() const;
  void InitAutosave(const std::filesystem::path& userDataDir = {});
  void StartAutosave();
  void SyncAutosaveSettings();
  void RunAutosavePass();
  bool AutosaveTabAtIndex(int index);
  void OnDrawingSaved(std::uint32_t tabUid);
  void OnDrawingClosed(std::uint32_t tabUid);
  void ShutdownAutosave();
  bool CheckForAutosaveRecovery(bool userInitiated);
  void ShowAutosaveRecoveryDialog(bool userInitiated);
  void ShowAutosaveRecoveryDialog(const std::vector<autosave::RecoveryEntry>& entries, bool userInitiated);
  bool RecoverAutosaveEntry(const autosave::RecoveryEntry& entry);
  [[nodiscard]] std::filesystem::path AutosaveRootDirectory() const;
  QString m_DevelopmentBranchLabel;
  std::uint64_t m_DocumentGeneration = 0;
  std::uint64_t m_SurfaceWindowsGeneration = 0;
  bool m_ModalOpen = false;
  AppCommandState m_State;
  std::vector<std::string> m_Log;
  std::size_t m_LogShown = 0;
  QStringList m_ToolspaceKey;  ///< What the Toolspace tree last listed; see RefreshToolspace().
  EditorViewport* m_Viewport = nullptr;
  QTabBar* m_Tabs = nullptr;
  QTabBar* m_SpaceTabs = nullptr;
  QStackedWidget* m_Pages = nullptr;
  ProjectHomePage* m_ProjectHome = nullptr;
  std::shared_ptr<TurnoverCheck> m_TurnoverCheck;
  std::filesystem::path m_StartDataDirectory;
  QWidget* m_RecentTiles = nullptr;
  QWidget* m_ProjectTiles = nullptr;
  QLineEdit* m_RecentSearch = nullptr;
  std::vector<std::pair<std::filesystem::path, QImage>> m_ProjectPictures;  ///< a picture for each recent project, by its file
  struct RecentProjectFacts {
    QString jobNumber, client, location;
    int drawings = -1;  ///< -1 when the project file cannot be read
  };
  std::map<std::string, RecentProjectFacts> m_ProjectFacts;  ///< for each recent project, by its path in the list
  QPlainTextEdit* m_Transcript = nullptr;
  QLineEdit* m_Command = nullptr;
  QListView* m_CommandSuggestions = nullptr;
  QStandardItemModel* m_CommandSuggestionModel = nullptr;
  FloatingCommandBar* m_CommandBar = nullptr;
  QFrame* m_DynamicInput = nullptr;
  QLabel* m_DynamicPrompt = nullptr;
  QWidget* m_DynamicFieldRow = nullptr;
  QWidget* m_DynamicOptions = nullptr;  ///< the prompt's keyword options, while the command line is hidden
  QLabel* m_DynamicAlignment = nullptr;  ///< REQ-501.2: station / offset / bearing near an alignment
  /// The dynamic input is showing for a command (its fields take typing and Enter). During a grip drag with no command
  /// it may show only the alignment readout, and then takes no input.
  bool m_DynamicInputForCommand = false;
  [[nodiscard]] bool DynamicInputAcceptsInput() const;
  QLabel* m_DynamicLabels[3]{};
  QLineEdit* m_DynamicFields[3]{};
  dyninput::Group m_DynamicGroup;
  WikiBundle m_WikiBundle;
  bool m_WikiLoaded = false;
  CadDynInputPrompt m_DynamicGeometry;
  QString m_DynamicHint;
  QHash<QString, QString> m_CommandIconNames;
  QString m_DynamicPromptKey;  ///< the prompt the card's lines were last read from
  QString m_DynamicDefault;    ///< that prompt's blank-Enter default
  ray3d::Vec3 m_DynamicCursor{};
  bool m_DynamicReset = true;
  QDockWidget* m_PropertiesDock = nullptr;
  QDockWidget* m_ToolspaceDock = nullptr;
  QPointer<PdfWindow> m_LastActivePdf;
  QPointer<QDialog> m_GradingOptimizer;  ///< issue #1783: the open Grading Optimization window
  QToolBar* m_PropertiesRail = nullptr;
  EditorCustomToolbars* m_CustomToolbars = nullptr;
  QToolBar* m_ToolspaceRail = nullptr;
  bool m_PropertiesRailInstalled = false;
  bool m_ToolspaceRailInstalled = false;
  QTreeWidget* m_Toolspace = nullptr;              ///< Prospector tab (REQ-142): the active drawing's objects.
  QTreeWidget* m_ToolspaceProject = nullptr;       ///< Project tab (REQ-142): projects, tracked items and open drawings.
  QTreeWidget* m_ToolspaceSettings = nullptr;      ///< Settings tab (REQ-142): drawing-level style tables.
  QPushButton* m_ToolspaceRefresh = nullptr;       ///< Project tab's Refresh (REQ-379 clause 6).
  QPushButton* m_ToolspaceProjectHealth = nullptr; ///< Project tab's Project Health (REQ-379 clause 4).
  QPushButton* m_ToolspaceAddPdf = nullptr;        ///< Project tab's Add PDF... (REQ-379 clause 5).
  QScrollArea* m_PropertiesScroll = nullptr;
  std::uint64_t m_PropertiesFingerprint = ~0ull;
  QString m_PropertiesNote;
  QLabel* m_Coordinates = nullptr;
  bool m_Refreshing = false;
  bool m_UpdatingAdaptiveDocks = false;
  bool m_PropertiesDockWanted = true;
  bool m_ToolspaceDockWanted = true;
  bool m_PropertiesDockExpandedCompact = false;
  bool m_ToolspaceDockExpandedCompact = false;
  bool m_TextDialogOpen = false;
  QPointer<QTextEdit> m_InPlaceText;
  QPointer<QWidget> m_TextToolbar, m_TextRuler;
  QPoint m_TextToolbarAt{-1, -1};  ///< where the floating toolbar was dragged, or (-1, -1)
  /// Object settings chosen on the Text Editor tab, applied when the edit is kept.
  struct TextEditChoices {
    std::string styleName;
    double heightWorld = 0, widthWorld = 0;
    double unitsPerInch = 1.0;
    int attach = 0;
    bool annotativeSet = false, annotative = false;
  } m_TextEdit;
  bool m_StartupInitialized = false;
  bool m_WhatsNewAutoOpened = false;
  bool m_InitialUpdateOfferDue = false;   ///< #1202: the one-second wait after the window appeared has elapsed
  bool m_RecentListView = false;
  bool m_RecentShowAll = false;
  bool m_ShowAllProjects = false;
  std::unique_ptr<update::UpdateState> m_Update;
  /// Hands the verified installer to the OS; replaceable so tests never run one.
  std::function<bool(update::UpdateState&)> m_LaunchInstaller;
  bool m_UpdateExitPending = false;
  std::unique_ptr<telemetry::TelemetryTask> m_TelemetryTask;
  std::shared_ptr<EditorAutosaveState> m_Autosave;
  QStringList m_CommandHistory;
  int m_HistoryIndex = 0;
};

QString QtAsset(const QString& relative);

QIcon CadCommandIcon(const QString& icon);

constexpr int kAdaptiveDockWidthThreshold = 1320;
int ToolspaceTabIndex(AppCommandState::ToolspaceTab tab);
