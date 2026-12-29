#pragma once
#include <QFrame>
#include "CommandLineParts.hpp"
#include <functional>
#include <vector>
class QLineEdit;
class QPlainTextEdit;
class QLabel;
class QPropertyAnimation;

class FloatingCommandBar final : public QFrame {
public:
  explicit FloatingCommandBar(QWidget* viewport);
  QLineEdit* Input() const { return m_Input; }
  QPlainTextEdit* Transcript() const { return m_Transcript; }
  void Append(const QString& line);
  void ToggleConsole();
  void ToggleVisible();
  void SetAdaptiveFullWidth(bool enabled);
  /// What the running command asks for. An empty `command` means idle.
  struct Prompt {
    QString command;
    QString icon;         ///< artwork name for CadCommandIcon
    QString instruction;  ///< rich text
    std::vector<PromptChip> options;
    QString notes;        ///< rich text
    QString transparentBadge;  ///< active nested transparent command, e.g. "'BD Bearing-Distance"
  };
  void SetPrompt(const Prompt& prompt);
  std::function<void(const QString&)> optionSelected;
  /// The viewport paints a blank cursor; refresh it when the pointer moves over this overlay.
  std::function<void()> refreshViewportCursor;
protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void changeEvent(QEvent* event) override;
  bool event(QEvent* event) override;
private:
  void Place();
  void UpdateRecentMessage(int width);
  void RefreshGlyphs();
  void RefreshCommandIcon();
  void RefreshLogHeader();
  void DropOpeningRequest();
  QLineEdit* m_Input;
  QPlainTextEdit* m_Transcript = nullptr;
  QWidget* m_LogPanel = nullptr;
  QWidget* m_LogHeader = nullptr;
  LogHighlighter* m_LogColors = nullptr;
  QLabel* m_Recent;
  QFrame* m_Card = nullptr;
  QWidget* m_PromptRow = nullptr;
  WrapLayout* m_PromptLayout = nullptr;
  QLabel* m_Icon = nullptr;
  QLabel* m_Badge = nullptr;
  QLabel* m_TransparentSep = nullptr;
  QLabel* m_TransparentBadge = nullptr;
  QString m_IconName;
  QString m_PromptKey;
  QWidget* m_Grip = nullptr;
  QWidget* m_SizeGrip = nullptr;
  QStringList m_Lines;
  int m_PreferredWidth = 680;
  double m_Anchor = 0.5;
  bool m_Dragging = false;
  bool m_AdaptiveFullWidth = false;
  QPoint m_DragStart;
  int m_StartX = 0;
  int m_StartWidth = 0;
  int m_StartLogHeight = 0;
  int m_LogHeight = 190;
  QPropertyAnimation* m_Fade;
};
