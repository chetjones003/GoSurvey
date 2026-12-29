#include "ProjectFormParts.hpp"

#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace projectform {

namespace {

QScrollArea* AddPage(QStackedWidget* pages, QWidget** body, QVBoxLayout** page) {
  auto* scroll = new QScrollArea(pages);
  scroll->setObjectName("projectFormScroll");
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  *body = new QWidget(scroll);
  (*body)->setObjectName("projectFormBody");
  (*body)->setProperty("wheelNeedsFocus", true);
  *page = new QVBoxLayout(*body);
  (*page)->setContentsMargins(16, 12, 16, 8);
  (*page)->setSpacing(8);
  scroll->setWidget(*body);
  pages->addWidget(scroll);
  return scroll;
}

}  // namespace

QLabel* Text(const QString& text, const char* objectName, const char* tone, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setObjectName(objectName);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  if (tone) QtSetTone(label, tone);
  return label;
}

QPushButton* Link(const QString& text, const QString& spoken, QWidget* parent) {
  auto* link = new QPushButton(text, parent);
  link->setObjectName("projectHomeLink");
  link->setAccessibleName(spoken);
  link->setFlat(true);
  link->setAutoDefault(false);
  link->setCursor(Qt::PointingHandCursor);
  return link;
}

Shell BuildShell(QDialog* dialog) {
  Shell shell;
  auto* outer = new QVBoxLayout(dialog);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  shell.pages = new QStackedWidget(dialog);
  shell.scroll = AddPage(shell.pages, &shell.body, &shell.page);
  outer->addWidget(shell.pages, 1);
  return shell;
}

void AddFooter(QDialog* dialog, Shell* shell, const QString& name, const QString& action) {
  auto* frame = new QFrame(dialog);
  frame->setObjectName("projectFormFooter");
  auto* footer = new QHBoxLayout(frame);
  footer->setContentsMargins(16, 8, 16, 10);
  footer->setSpacing(8);
  shell->status = new QLabel(frame);
  shell->status->setObjectName("projectFormStatus");
  shell->status->setTextFormat(Qt::PlainText);
  shell->status->setWordWrap(true);
  shell->cancel = new QPushButton("Cancel", frame);
  shell->cancel->setObjectName(name + "Cancel");
  shell->action = new QPushButton(action, frame);
  shell->action->setObjectName(name + "Create");
  shell->action->setProperty("primaryAction", true);
  shell->action->setDefault(true);
  footer->addWidget(shell->status, 1);
  footer->addWidget(shell->cancel);
  footer->addWidget(shell->action);
  dialog->layout()->addWidget(frame);
  QObject::connect(shell->cancel, &QPushButton::clicked, dialog, &QDialog::reject);
}

void SizeToWindow(QDialog* dialog, QSize want) {
  const QWidget* parent = dialog->parentWidget();
  const QSize room = parent ? parent->window()->size() - QSize(60, 40) : want;
  dialog->resize(std::min(want.width(), room.width()), std::min(want.height(), room.height()));
}

void SizeToPage(QDialog* dialog, const Shell& shell, int width) {
  constexpr int kTitleBar = 40, kSpare = 24;  // room for a line that appears under a field
  shell.page->activate();
  const int page = shell.page->hasHeightForWidth() ? shell.page->totalHeightForWidth(width) : shell.page->sizeHint().height();
  SizeToWindow(dialog, {width, page + shell.action->parentWidget()->sizeHint().height() + kTitleBar + kSpare});
}

QVBoxLayout* ShowDone(QDialog* dialog, const Shell& shell, const QString& title, const QString& summary,
                      const QString& path, const QStringList& lines, std::function<void()> showInFolder) {
  QWidget* body = nullptr;
  QVBoxLayout* page = nullptr;
  auto* scroll = AddPage(shell.pages, &body, &page);
  auto* heading = new QLabel(title, body);
  heading->setProperty("dialogTitle", true);
  page->addWidget(heading);
  page->addWidget(Text(summary, "projectFormSummary", "secondary", body));
  auto* card = Card(body);
  auto* list = new QVBoxLayout(card);
  list->setContentsMargins(12, 10, 12, 10);
  list->setSpacing(4);
  auto* file = new ElidedLabel(QFileInfo(path).fileName(), Qt::ElideMiddle, card);
  file->setObjectName("projectFormFileName");
  file->setToolTip(QDir::toNativeSeparators(path).toHtmlEscaped());
  list->addWidget(file);
  for (const QString& line : lines) {
    auto* label = new ElidedLabel(line, Qt::ElideMiddle, card);
    label->setObjectName("projectFormHint");
    QtSetTone(label, "secondary");
    list->addWidget(label);
  }
  page->addWidget(card);
  page->addStretch(1);
  shell.pages->setCurrentWidget(scroll);
  Say(shell.status, {}, "secondary");
  shell.cancel->setText("Close");
  shell.action->setText("Show in folder");
  shell.action->setEnabled(true);
  QObject::disconnect(shell.action, nullptr, dialog, nullptr);
  QObject::connect(shell.action, &QPushButton::clicked, dialog, [dialog, show = std::move(showInFolder)] {
    show();
    dialog->accept();
  });
  shell.action->setFocus();
  return list;
}

}  // namespace projectform
