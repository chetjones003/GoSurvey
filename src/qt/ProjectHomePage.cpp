#include "ProjectHomePage.hpp"
#include "QtTheme.hpp"

#include <QApplication>
#include <QCursor>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

constexpr int kGap = 12;
constexpr int kCardMinWidth = 190;
constexpr int kCardHeight = 176;
constexpr int kPanelMinWidth = 330;
constexpr int kMaxFileName = 130;  ///< width of a changed file's name in a turnover row
constexpr size_t kMaxRows = 6;  ///< rows a panel lists before "Show all"

/// One line of text that elides instead of widening the page.
class LineLabel final : public QLabel {
 public:
  LineLabel(const QString& text, const char* objectName, QWidget* parent) : QLabel(text, parent) {
    setObjectName(objectName);
    setTextFormat(Qt::PlainText);
    setMinimumWidth(24);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
  }
};

/// Lays its children out in equal columns, as many as fit. Rows take the height of their tallest child.
class ColumnGrid final : public QWidget {
 public:
  ColumnGrid(int minWidth, int maxColumns, QWidget* parent)
      : QWidget(parent), m_MinWidth(minWidth), m_MaxColumns(maxColumns) {
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
  }
  void Add(QWidget* child) { m_Children.push_back(child); }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return Arrange(width, false); }
  QSize sizeHint() const override { return {m_MinWidth, Arrange(std::max(width(), m_MinWidth), false)}; }
  QSize minimumSizeHint() const override { return {m_MinWidth, 0}; }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    setFixedHeight(Arrange(event->size().width(), true));
  }

 private:
  int Arrange(int width, bool apply) const {
    if (m_Children.empty()) return 0;
    const int columns = std::clamp((width + kGap) / (m_MinWidth + kGap), 1, m_MaxColumns);
    const int cell = (width - kGap * (columns - 1)) / columns;
    int y = 0;
    for (size_t first = 0; first < m_Children.size(); first += static_cast<size_t>(columns)) {
      const size_t last = std::min(m_Children.size(), first + static_cast<size_t>(columns));
      int height = 0;
      for (size_t i = first; i < last; ++i) height = std::max(height, m_Children[i]->sizeHint().height());
      if (apply)
        for (size_t i = first; i < last; ++i)
          m_Children[i]->setGeometry(static_cast<int>(i - first) * (cell + kGap), y, cell, height);
      y += height + kGap;
    }
    return y - kGap;
  }
  int m_MinWidth;
  int m_MaxColumns;
  std::vector<QWidget*> m_Children;
};

QPushButton* TextButton(const QString& text, const QString& name, const char* objectName, QWidget* parent) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(objectName);
  button->setAccessibleName(name);
  button->setCursor(Qt::PointingHandCursor);
  return button;
}

/// An action written as amber text, for a row or a section heading.
QPushButton* LinkButton(const QString& text, const QString& name, QWidget* parent) {
  auto* button = TextButton(text, name, "projectHomeLink", parent);
  button->setFlat(true);
  button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  return button;
}

QLabel* Heading(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setObjectName("projectHomeHeading");
  return label;
}

/// A raised card with a heading; rows are added below it.
class Panel final : public QFrame {
 public:
  Panel(const QString& title, QWidget* parent) : QFrame(parent) {
    setObjectName("projectHomePanel");
    m_Layout = new QVBoxLayout(this);
    m_Layout->setContentsMargins(12, 10, 12, 8);
    m_Layout->setSpacing(0);
    m_Header = new QHBoxLayout;
    m_Header->setSpacing(8);
    m_Header->addWidget(Heading(title, this));
    m_Header->addStretch(1);
    m_Layout->addLayout(m_Header);
    m_Layout->addSpacing(4);
    m_Layout->addStretch(1);
  }
  QHBoxLayout* Header() const { return m_Header; }
  /// A row, separated from the one above by a hairline.
  QHBoxLayout* AddRow() {
    auto* row = new QWidget(this);
    row->setObjectName(m_Rows++ == 0 ? "projectHomeFirstRow" : "projectHomeRow");
    row->setAttribute(Qt::WA_StyledBackground);
    row->setMinimumHeight(30);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 3, 0, 3);
    line->setSpacing(8);
    m_Layout->insertWidget(m_Layout->count() - 1, row);
    return line;
  }
  void AddNote(const QString& text) {
    auto* label = new QLabel(text, this);
    label->setObjectName("projectHomeNote");
    label->setWordWrap(true);
    AddRow()->addWidget(label, 1);
  }

 private:
  QVBoxLayout* m_Layout = nullptr;
  QHBoxLayout* m_Header = nullptr;
  int m_Rows = 0;
};

QLabel* Dot(const char* tone, QWidget* parent) {
  auto* dot = new QLabel(QString::fromUtf8("●"), parent);
  QtSetTone(dot, tone);
  dot->setFixedWidth(12);
  return dot;
}

/// A drawing: its picture over its name and state. The whole card opens it.
class DrawingCard final : public QToolButton {
 public:
  DrawingCard(const ProjectHomeModel::Drawing& drawing, QWidget* parent) : QToolButton(parent) {
    setObjectName("projectHomeDrawing");
    setCursor(Qt::PointingHandCursor);
    setAccessibleName("Open drawing " + drawing.name);
    setToolTip(drawing.path.isEmpty() ? drawing.name : drawing.path);
    auto* card = new QVBoxLayout(this);
    card->setContentsMargins(1, 1, 1, 1);
    card->setSpacing(0);
    card->addWidget(MakeDrawingPreview(drawing.picture, this), 1);
    auto* caption = new QVBoxLayout;
    caption->setContentsMargins(12, 8, 12, 8);
    caption->setSpacing(1);
    for (auto* label : {new LineLabel(drawing.name, "startTileTitle", this),
                        new LineLabel(drawing.status, "startTileDetail", this)}) {
      label->setAttribute(Qt::WA_TransparentForMouseEvents);
      caption->addWidget(label);
    }
    card->addLayout(caption);
  }
  QSize sizeHint() const override { return {kCardMinWidth, kCardHeight}; }
};

/// By contents: a picture is read from disk again for every refresh, so its cache key always differs.
QString PictureKey(const QImage& picture) {
  return QString::number(picture.isNull() ? 0 : qHashBits(picture.constBits(), static_cast<size_t>(picture.sizeInBytes()), 1));
}

QString Fingerprint(const ProjectHomeModel& m) {
  QStringList key{m.name, m.detail, m.folder, QString::number(m.readOnly), QString::number(m.hasCoordinateSystem),
                  QString::number(m.pointsAvailable),
                  QString::number(m.pointCount), qApp->property("cadLightTheme").toString()};
  for (const auto& d : m.drawings)
    key << "d" << d.name << d.path << d.status << QString::number(d.tab) << PictureKey(d.picture);
  for (const auto& p : m.problems) key << "p" << p.text << p.tip << p.id << QString::number(p.tab);
  for (const auto& t : m.turnovers)
    key << "t" << t.recipient << t.detail << QString::number(static_cast<int>(t.state)) << t.differences << t.package;
  for (const auto& f : m.files) key << "f" << f.label << f.paths;
  return key.join(QChar(0x1f));
}

QString FixLabel(ProjectHomeModel::Problem::Kind kind) {
  using Kind = ProjectHomeModel::Problem::Kind;
  switch (kind) {
    case Kind::Unsaved: return "Save";
    case Kind::Linked: return "Copy in";
    case Kind::Missing: return QString::fromUtf8("Find…");
    case Kind::Untracked: return QString::fromUtf8("Add…");
    case Kind::Notice: break;
  }
  return {};
}

}  // namespace

ProjectHomePage::ProjectHomePage(ProjectHomeActions actions, QWidget* parent)
    : QWidget(parent), m_Actions(std::move(actions)) {
  setObjectName("projectHomePage");
  setAttribute(Qt::WA_StyledBackground);
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto* scroll = new QScrollArea(this);
  scroll->setObjectName("projectHomeScroll");
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new QWidget(scroll);
  body->setObjectName("projectHomeBody");
  m_Body = new QVBoxLayout(body);
  m_Body->setContentsMargins(24, 16, 24, 20);
  scroll->setWidget(body);
  outer->addWidget(scroll);
}

void ProjectHomePage::SetModel(const ProjectHomeModel& model) {
  const QString key = Fingerprint(model);
  if (key == m_Shown) return;
  if (model.folder != m_Model.folder) m_AllProblems = m_AllTurnovers = false;  // another project
  m_Shown = key;
  m_Model = model;
  Rebuild(m_Model);
}

void ProjectHomePage::Rebuild(const ProjectHomeModel& model) {
  auto* scroll = findChild<QScrollArea*>("projectHomeScroll");
  const int position = scroll->verticalScrollBar()->value();
  if (m_Content) {
    // A click inside the page can be what caused this, so the old content must outlive the handler.
    m_Body->removeWidget(m_Content);
    m_Content->hide();
    m_Content->deleteLater();
  }
  m_Content = new QWidget(this);
  auto* page = new QVBoxLayout(m_Content);
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(8);
  // A button's action can rebuild the page; run it once the click is finished.
  const auto run = [this](QAbstractButton* button, std::function<void()> action) {
    connect(button, &QAbstractButton::clicked, this,
            [this, action = std::move(action)] { QTimer::singleShot(0, this, action); });
  };

  auto* header = new QHBoxLayout;
  header->setSpacing(8);
  auto* identity = new QVBoxLayout;
  identity->setSpacing(1);
  auto* name = new LineLabel(model.name, "projectHomeTitle", m_Content);
  name->setToolTip(model.folder);
  identity->addWidget(name);
  auto* about = new QHBoxLayout;
  about->setSpacing(8);
  if (model.hasCoordinateSystem || model.readOnly) {
    auto* detail = new LineLabel(model.detail, "projectHomeDetail", m_Content);
    detail->setToolTip(model.detail.toHtmlEscaped());
    about->addWidget(detail, 1);
  } else {
    auto* detail = new LineLabel(model.detail, "projectHomeDetail", m_Content);
    detail->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);  // Choose… stays right after it
    detail->setToolTip(model.detail.toHtmlEscaped());
    auto* choose = LinkButton(QString::fromUtf8("Choose…"), "Choose the coordinate system", m_Content);
    run(choose, m_Actions.settings);
    about->addWidget(detail);
    about->addWidget(choose);
    about->addStretch(1);
  }
  identity->addLayout(about);
  header->addLayout(identity, 1);
  if (model.readOnly) {
    auto* tag = new QLabel("Read-only", m_Content);
    tag->setObjectName("projectHomeTag");
    tag->setToolTip("Someone else has this project open, so nothing in it can be changed here.");
    header->addWidget(tag);
  }
  auto* folder = TextButton("Open folder", "Open the project folder", "projectHomeFolder", m_Content);
  run(folder, m_Actions.openFolder);
  auto* settings = TextButton(QString::fromUtf8("Settings…"), "Project settings", "projectHomeSettings", m_Content);
  run(settings, m_Actions.settings);
  auto* share = TextButton(QString::fromUtf8("Share…"), "Share this project", "projectHomeShare", m_Content);
  share->setToolTip("Put the whole project in one file to send to another GoSurvey user");
  run(share, m_Actions.share);
  auto* turnover = TextButton("Create turnover", "Create turnover", "projectHomeTurnover", m_Content);
  // One main action on the page: an empty project has nothing to hand over yet, so there it is the first drawing.
  const bool empty = model.drawings.empty();
  turnover->setProperty("primaryAction", !empty);
  turnover->setToolTip("Make one file with your sheets, drawings and points for a client");
  turnover->setEnabled(!model.readOnly);
  run(turnover, m_Actions.turnover);
  for (auto* button : {folder, settings, share, turnover}) header->addWidget(button);
  page->addLayout(header);
  page->addSpacing(8);

  auto* drawingsHeader = new QHBoxLayout;
  drawingsHeader->setSpacing(12);
  drawingsHeader->addWidget(Heading("Drawings", m_Content));
  drawingsHeader->addStretch(1);
  const QString addText = QString::fromUtf8("Add existing…"), addName = "Add an existing drawing";
  const QString createText = "New drawing", createName = "New drawing in this project";
  auto* add = empty ? TextButton(addText, addName, "projectHomeAddDrawing", m_Content) : LinkButton(addText, addName, m_Content);
  auto* create = empty ? TextButton(createText, createName, "projectHomeNewDrawing", m_Content)
                       : LinkButton(createText, createName, m_Content);
  if (empty) create->setProperty("primaryAction", true);
  run(add, m_Actions.addDrawing);
  run(create, m_Actions.newDrawing);
  add->setEnabled(!model.readOnly);
  create->setEnabled(!model.readOnly);
  if (!empty) {
    drawingsHeader->addWidget(create);
    drawingsHeader->addWidget(add);
  }
  page->addLayout(drawingsHeader);
  if (empty) {
    auto* card = new QFrame(m_Content);
    card->setObjectName("projectHomePanel");
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(16, 16, 16, 16);
    box->setSpacing(4);
    auto* lead = Heading("This project has no drawings yet", card);
    auto* note = new QLabel("Start a new one, or bring in a drawing you already have. "
                            "Every drawing here shares the same survey points and coordinate system.", card);
    note->setObjectName("projectHomeNote");
    note->setWordWrap(true);
    box->addWidget(lead);
    box->addWidget(note);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 8, 0, 0);
    buttons->setSpacing(8);
    buttons->addWidget(create);
    buttons->addWidget(add);
    buttons->addStretch(1);
    box->addLayout(buttons);
    page->addWidget(card);
  } else {
    auto* cards = new ColumnGrid(kCardMinWidth, 6, m_Content);
    for (const auto& drawing : model.drawings) {
      auto* card = new DrawingCard(drawing, cards);
      run(card, [this, drawing] { m_Actions.openDrawing(drawing); });
      if (!drawing.path.isEmpty()) {
        card->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(card, &QWidget::customContextMenuRequested, this, [this, card, drawing](const QPoint& at) {
          QMenu menu(this);  // not the card: a refresh while the menu is open replaces the cards
          auto* open = menu.addAction("Open");
          auto* show = menu.addAction("Show in folder");
          const auto* picked = menu.exec(card->mapToGlobal(at));
          if (picked == open) QTimer::singleShot(0, this, [this, drawing] { m_Actions.openDrawing(drawing); });
          else if (picked == show) m_Actions.showInFolder(drawing.path);
        });
      }
      cards->Add(card);
    }
    page->addWidget(cards);
  }
  page->addSpacing(8);

  auto* panels = new ColumnGrid(kPanelMinWidth, 2, m_Content);
  auto* attention = new Panel("Needs attention", panels);
  if (model.problems.empty()) {
    auto* row = attention->AddRow();
    row->addWidget(Dot("good", attention));
    row->addWidget(new LineLabel("Everything is saved and in the project", "projectHomeText", attention), 1);
  }
  const auto addShowAll = [&](Panel* panel, size_t count, bool* all) {
    if (*all || count <= kMaxRows) return;
    auto* row = panel->AddRow();
    row->addStretch(1);
    auto* show = LinkButton(QString("Show all %1").arg(count), "Show all", panel);
    run(show, [this, all] { *all = true; Rebuild(m_Model); });
    row->addWidget(show);
  };
  for (size_t i = 0; i < model.problems.size() && (m_AllProblems || i < kMaxRows); ++i) {
    const auto& problem = model.problems[i];
    auto* row = attention->AddRow();
    row->addWidget(Dot("warning", attention));
    auto* text = new LineLabel(problem.text, "projectHomeText", attention);
    text->setToolTip(problem.tip.isEmpty() ? problem.text : problem.tip);
    row->addWidget(text, 1);
    if (model.readOnly) continue;
    if (problem.kind == ProjectHomeModel::Problem::Kind::Missing) {
      auto* forget = LinkButton("Remove", "Remove from the project's list: " + problem.text, attention);
      forget->setProperty("quiet", true);
      forget->setToolTip("Stop listing this file. Nothing on disk is deleted.");
      run(forget, [this, problem] { m_Actions.forget(problem); });
      row->addWidget(forget);
    }
    if (const QString label = FixLabel(problem.kind); !label.isEmpty()) {
      auto* fix = LinkButton(label, label + ": " + problem.text, attention);
      run(fix, [this, problem] { m_Actions.fix(problem); });
      row->addWidget(fix);
    }
  }
  addShowAll(attention, model.problems.size(), &m_AllProblems);
  panels->Add(attention);

  auto* turnovers = new Panel("Turnovers", panels);
  if (model.turnovers.empty())
    turnovers->AddNote("Nothing handed over yet. Each turnover you create is listed here, "
                       "with what has changed since.");
  for (size_t i = 0; i < model.turnovers.size() && (m_AllTurnovers || i < kMaxRows); ++i) {
    const auto& record = model.turnovers[i];
    auto* row = turnovers->AddRow();
    auto* who = new QVBoxLayout;
    who->setSpacing(0);
    auto* recipient = new LineLabel(record.recipient, "projectHomeText", turnovers);
    recipient->setToolTip(record.recipient);
    who->addWidget(recipient);
    who->addWidget(new LineLabel(record.detail, "projectHomeDetail", turnovers));
    row->addLayout(who, 1);
    using State = ProjectHomeModel::Turnover::State;
    const auto count = record.differences.size();
    // Only the file name is shortened, so who it went to and "changed since" stay readable; the tooltip has it in full.
    const auto changedFile = [&] {
      return fontMetrics().elidedText(record.differences.front().section('/', -1), Qt::ElideMiddle, kMaxFileName);
    };
    auto* state = new LineLabel(record.state == State::Checking ? QString::fromUtf8("Checking…")
                                : record.state == State::Current ? QStringLiteral("Still current")
                                : count == 1 ? changedFile() + " changed since"
                                             : QString("%1 files changed since").arg(count), "projectHomeState", turnovers);
    state->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    QtSetTone(state, record.state == State::Checking ? "secondary" : record.state == State::Current ? "good" : "warning");
    state->setToolTip(count ? "Different from what was handed over:\n" + record.differences.join('\n')
                            : record.state == State::Current ? QStringLiteral("Every file is the same as when it was handed over.")
                                                             : QString());
    row->addWidget(state);
    if (!record.package.isEmpty()) {
      auto* show = LinkButton("Show", "Show the package for " + record.recipient + " in its folder", turnovers);
      show->setToolTip(record.package.toHtmlEscaped());
      run(show, [this, path = record.package] { m_Actions.showInFolder(path); });
      row->addWidget(show);
    }
  }
  addShowAll(turnovers, model.turnovers.size(), &m_AllTurnovers);
  panels->Add(turnovers);

  auto* points = new Panel("Survey points", panels);
  auto* pointRow = points->AddRow();
  pointRow->addWidget(new LineLabel(!model.pointsAvailable ? QStringLiteral("The shared points could not be read")
                                    : model.pointCount == 0 ? QStringLiteral("No shared points yet")
                                    : QString("%1 shared by every drawing").arg(QLocale().toString(model.pointCount)),
                                    "projectHomeText", points), 1);
  if (model.pointsAvailable && model.pointCount > 0) {
    auto* open = LinkButton("Open", "Open the shared survey points", points);
    run(open, m_Actions.openPoints);
    pointRow->addWidget(open);
  }
  auto* importRow = points->AddRow();
  importRow->addWidget(new LineLabel("Field data from a point file", "projectHomeText", points), 1);
  auto* import = LinkButton(QString::fromUtf8("Import…"), "Import survey points", points);
  import->setEnabled(!model.readOnly && model.pointsAvailable);
  run(import, m_Actions.importPoints);
  importRow->addWidget(import);
  panels->Add(points);

  auto* files = new Panel("Files", panels);
  auto* addPdf = LinkButton(QString::fromUtf8("Add PDF…"), "Add a PDF to the project", files);
  addPdf->setEnabled(!model.readOnly);
  run(addPdf, m_Actions.addPdf);
  files->Header()->addWidget(addPdf);
  if (model.files.empty()) files->AddNote("PDFs, scans and point files you attach to a drawing are listed here.");
  for (const auto& file : model.files) {
    auto* row = files->AddRow();
    row->addWidget(new LineLabel(file.label, "projectHomeText", files), 1);
    auto* list = LinkButton(QLocale().toString(file.paths.size()) + QString::fromUtf8(" ▾"), "List " + file.label, files);
    connect(list, &QPushButton::clicked, this, [this, list, paths = file.paths] {
      QMenu menu(this);
      menu.setToolTipsVisible(true);
      for (const QString& path : paths) {
        QString name = path.section('/', -1);
        auto* action = menu.addAction(name.replace('&', "&&"));
        action->setData(path);
        action->setToolTip(path);
      }
      if (const auto* picked = menu.exec(list->mapToGlobal(QPoint(0, list->height())))) m_Actions.openFile(picked->data().toString());
    });
    row->addWidget(list);
  }
  panels->Add(files);
  page->addWidget(panels);
  page->addStretch(1);
  m_Body->addWidget(m_Content);
  QTimer::singleShot(0, scroll, [scroll, position] { scroll->verticalScrollBar()->setValue(position); });
}
