#pragma once
#include <QMainWindow>
#include "CadCommands.hpp"
#include "AdjustmentEditor.hpp"
#include <atomic>
#include <future>
#include <functional>
#include <memory>
#include <set>
#include <tuple>
#include <utility>
#include <QStringList>
#include <vector>
class QPlainTextEdit;
class QTableWidget;
class QLabel;
class QTimer;
class QAction;
class QListWidget;
class QStackedWidget;
class QDragEnterEvent;
class QDropEvent;
class QLineEdit;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QEvent;
class QTabWidget;
class QPushButton;
class QSyntaxHighlighter;
class AdjustmentPlanView;

class AdjustmentWindow final : public QMainWindow {
public:
  AdjustmentWindow(AppCommandState& state, std::vector<std::string>& log, QWidget* parent);
  ~AdjustmentWindow() override;
  bool RunSmokeChecks(QString& error);
  bool LoadFile(const QString& path, QString& error);
  int ImportFiles(const QStringList& paths, QStringList& failures);
  bool SaveFile(const QString& path, QString& error);
  bool ExportReportFile(const QString& path, QString& error);
  bool AcceptResult(QString& error);
  int CommitToDrawing();
  bool IsBusy() const { return m_Work.valid(); }
  bool HasUnsavedChanges() const;
  /// REQ-431: check the text now instead of after the typing pause.
  void ValidateNow();
  std::function<void()> drawingChanged;
protected:
  void closeEvent(QCloseEvent* event) override;
  void changeEvent(QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;
private:
  /// One shot of the table: which round it is in, its set and its face.
  struct ShotKey {
    int role = -1;
    std::size_t parent = 0, set = 0;
    bool isF2 = false;
    bool operator<(const ShotKey& other) const {
      return std::tie(role, parent, set, isF2) < std::tie(other.role, other.parent, other.set, other.isF2);
    }
  };
  /// The traverse after one edit. Undo goes back to the one before.
  struct EditStep {
    QString label;
    TraverseData data;  ///< without its raw files, which \ref sources shares between steps
    std::shared_ptr<const std::vector<TraverseData::RawSourceFile>> sources;
    LsaWeights weights;
  };
  void Import();
  void OpenPaths(const QStringList& paths);
  QWidget* BuildSessionPanel(QWidget* parent);
  void BuildToolbar();
  QWidget* BuildObservationsPage(QWidget* parent);
  QWidget* BuildPlanPanel(QWidget* parent);
  void Calculate();
  void SaveText();
  bool Save(bool saveAs = false);
  bool ConfirmDiscard();
  bool ParseEditor(QString& error);
  void PollCalculation();
  void PresentResult();
  void ExportReport();
  void ExportReportAs(const QString& extension);
  void ApplySettingsDraft();
  void ResetSettingsDraft();
  void RefreshUneditedSettings(const LsaWeights& was);
  bool SettingsDraftIsDirty() const;
  void UpdateSettingsDraftActions();
  void ShowSettings();
  void SetBusy(bool busy);
  void RefreshImportedFiles();
  void RefreshRawObservations();
  void RefreshLegReductions();
  void RefreshStationsTable();
  void RefreshSetups();
  void RefreshReview();
  void RefreshDashboard();
  bool CanAdjust() const;
  static bool HasShots(const TraverseData& data);
  static bool HasNetwork(const TraverseData& data);
  std::vector<TraverseMeasSet>* RoundOf(const ShotKey& shot);
  ShotKey ShotAt(int row) const;
  std::vector<ShotKey> SelectedShots() const;
  void SelectRows(const std::vector<int>& rows);
  void OnShotClicked(int row);
  /// Selects a sight's shots, or only one of them when \p setIndex is given.
  void ShowSight(int fromId, int toId, int setIndex = -1, bool isF2 = false);
  /// Shows a network measurement's own command line; false when there is none.
  bool ShowNetworkLine(int fromId, int toId, const QString& measurement = {});
  void ShowStation(int stationId);
  void ShowSetup(int setup);
  void OnFindingClicked(int index);
  std::pair<QString, QString> FindingText(const TraverseFinding& finding) const;
  QStringList SightNote(int fromId, int toId) const;
  void UpdateShotActions();
  void ReduceParent(int role, std::size_t parent);
  void EditSelectedShots(const QString& label, const std::function<void(const ShotKey&, TraverseMeasSet&)>& change);
  bool ParseLength(QString text, bool allowMillimetres, double* value) const;
  void CommitEdit(const QString& label);
  void ShowData(const QString& toast, bool canUndo);
  void RecordEdit(const QString& label);
  void ResetEdits();
  void StepEdits(bool back);
  void UpdateUndoActions();
  void SyncDimensionChips();
  void ForgetView();
  void RefreshRawSourceView();
  void JumpToRawSourceLine(int line, int fileIndex);
  void OnRawObservationEdited(int row, int col);
  void OnStationCellEdited(int row, int col);
  void AddRawObservation();
  void RemoveSelectedRawObservation();
  void EnableAllObservations();
  void BatchSetObservationFlag(bool isUseZ, bool value);
  void BatchPromptObservationValue(int kind);
  void TriggerAutoAdjustIfEnabled();
  void JumpFromResidualRow(int row);
  void RefreshResidualsTable();
  void RefreshPreview();
  void RefreshFilesAndSummary();
  QWidget* BuildReductionOptions(QWidget* parent);
  void InvalidateResult();
  void SyncOptionsFromText();
  void WriteScaleDirective();
  void ApplyOptionsToData();
  void RefreshOptionsBar();
  QString ApplyResolvedScale();
  QString UnitSuffix() const;
  AppCommandState& m_State;
  std::vector<std::string>& m_Log;
  AdjustmentCodeEdit* m_Editor;
  AdjustmentCommandsPage* m_CommandsPage;
  QLabel* m_Summary;
  QLabel* m_TextStatus = nullptr;
  bool m_TextStatusIsError = false;
  QTimer* m_ValidateTimer;
  TraverseData m_PreviewData;  ///< the text as last read without error, solved for the plan only
  QPlainTextEdit* m_Output;
  QSyntaxHighlighter* m_ReportHighlighter = nullptr;
  QTableWidget* m_Coordinates;
  QTableWidget* m_Residuals;
  AdjustmentPlanView* m_ResultPlan = nullptr;
  QTabWidget* m_ContextTabs = nullptr;
  QTabWidget* m_WorkspaceTabs = nullptr;
  QTabWidget* m_ResultsTabs = nullptr;
  QWidget* m_RawObsPage = nullptr;
  LsaChipBar* m_RawObsFilter = nullptr;
  QComboBox* m_AngleFormat = nullptr;
  QStackedWidget* m_ShotBar = nullptr;  ///< the filter, or the actions on the selected shots
  QLabel* m_EmptyTitle = nullptr;
  QLabel* m_EmptyHint = nullptr;
  QStackedWidget* m_ObservationPages = nullptr;
  QLabel* m_SelectedCount = nullptr;
  QTableWidget* m_RawObservations = nullptr;
  QTableWidget* m_LegReductionTable = nullptr;
  QPushButton* m_AddRawObsButton = nullptr;
  QAction* m_RemoveRawObsAction = nullptr;
  QPushButton* m_EnableAllObsButton = nullptr;
  QAction* m_ViewRawSourceAction = nullptr;
  QPushButton* m_OmitSelectedBtn = nullptr;
  QPushButton* m_IncludeSelectedBtn = nullptr;
  QPushButton* m_EditShotsButton = nullptr;
  QCheckBox* m_AutoAdjustCheck = nullptr;
  QTimer* m_AutoAdjustTimer = nullptr;
  bool m_HasEverSolved = false;
  bool m_AutoTriggeredRun = false;
  QWidget* m_StationsPage = nullptr;
  QCheckBox* m_LoopCheck = nullptr;
  QCheckBox* m_EndControlCheck = nullptr;
  QLineEdit* m_StartBearingEdit = nullptr;
  QTableWidget* m_StationsTable = nullptr;
  QCheckBox* m_SortResidualsCheck = nullptr;
  QCheckBox* m_FlaggedOnlyCheck = nullptr;
  LsaChipBar* m_DimMode = nullptr;
  QListWidget* m_SetupList = nullptr;
  QListWidget* m_FindingList = nullptr;
  QLabel* m_ReviewTitle = nullptr;
  std::vector<TraverseFinding> m_Findings;
  std::set<int> m_CollapsedSetups;
  QWidget* m_PlanDock = nullptr;
  QAction* m_PlanToggleAction = nullptr;
  LsaDashboard* m_Dashboard = nullptr;
  LsaToast* m_Toast = nullptr;
  QString m_ToastText;
  double m_FitBefore = 0.0;  ///< the fit before the latest edit, 0 when there was none
  QVector<double> m_FitHistory;
  std::vector<EditStep> m_Edits;
  std::size_t m_EditAt = 0;
  QAction* m_UndoAction = nullptr;
  QAction* m_RedoAction = nullptr;
  int m_SelectedSetup = -1;  ///< leg index, or -1 for all
  bool m_SyncingStations = false;
  QWidget* m_RawSourcePage = nullptr;
  QComboBox* m_RawSourceSelector = nullptr;
  AdjustmentCodeEdit* m_RawSourceView = nullptr;
  bool m_SyncingRawTable = false;
  std::vector<QDoubleSpinBox*> m_SettingsWeightEditors;
  QComboBox* m_SettingsAdjustmentType = nullptr;
  QSpinBox* m_SettingsMaxIterations = nullptr;
  QLabel* m_SettingsStatus = nullptr;
  QListWidget* m_ImportedFiles;
  TraverseData m_Data;
  LsaWeights m_Weights;
  QString m_Path;
  QString m_SourceText;
  QString m_SavedText;
  bool m_Imported = false;
  std::uint32_t m_ResultDrawingUid = 0;
  std::future<std::pair<TraverseData, LsaResult>> m_Work;
  std::shared_ptr<std::atomic<bool>> m_CancelRequested;
  QTimer* m_Poll;
  QAction* m_RunAction;
  QAction* m_StopAction;
  QAction* m_AcceptAction;
  QAction* m_CommitAction;
  QLabel* m_UnitsLabel = nullptr;
  QCheckBox* m_CurvRefr = nullptr;
  QDoubleSpinBox* m_RefractionK = nullptr;
  QLabel* m_RefractionWarning = nullptr;
  QCheckBox* m_ScaleCheck = nullptr;
  QComboBox* m_ScaleKind = nullptr;
  QLabel* m_ScaleReadout = nullptr;
  QLabel* m_ResidualNote = nullptr;
  bool m_SyncingOptions = false;
  QString m_ScaleNote;
};
