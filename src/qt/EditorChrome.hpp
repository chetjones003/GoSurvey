#pragma once
#include <QFrame>
#include <functional>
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
  /// \p command names the running command (empty when idle); \p html is its prompt, options as links.
  void SetPrompt(const QString& command, const QString& html);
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
  QLineEdit* m_Input;
  QPlainTextEdit* m_Transcript = nullptr;
  QLabel* m_Recent;
  QLabel* m_Hint;
  QLabel* m_Badge = nullptr;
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
  QPropertyAnimation* m_Fade;
};
