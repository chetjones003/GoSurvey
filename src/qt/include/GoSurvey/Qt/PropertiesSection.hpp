#pragma once
// The pieces of the Properties panel shared by object and viewport properties: a summary card and titled section cards,
// matching the ribbon's cards.
#include "EditorWindow.hpp"
#include "ElidedComboBox.hpp"
#include "QtTheme.hpp"
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

/// The rules for the summary and section cards inside the widget named `body`.
inline QString PropertiesCardStyle(const QString& body, bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    %1 #propertiesSummaryCard, %1 QFrame[propertiesSection="true"] { %2 }
    %1 #propertiesSectionHeader { background:transparent; border-bottom:1px solid @n6/3@; }
    %1 #propertiesSectionHeading { background:transparent; color:@n17/16@; font-size:11px; font-weight:600; border:0; padding:0; }
    %1 #propertiesSummary { color:@n20/19@; font-size:14px; font-weight:600; background:transparent; }
    %1 #propertiesSummaryDetail { color:@n13/12@; font-size:11px; background:transparent; }
    %1 #propertiesRowLabel { color:@n14/13@; font-size:11px; background:transparent; }
    %1 QLabel[propertiesReadOnly="true"] { color:@n17@; font-size:11px; font-weight:500; background:transparent; border:0; border-bottom:1px solid @n6/3@; padding:3px 7px 3px 2px; }
  )").arg(body, QtCardRules(dark)), dark);
}

/// What is selected: an icon plate, a name and a line of detail. FillViewportProperties() updates it in place.
inline void SetPropertiesSummary(QWidget* body, const QString& icon, const QString& title, const QString& detail) {
  if (auto* plate = body->findChild<QLabel*>("propertiesSummaryIcon"))
    plate->setPixmap(CadCommandIcon("ribbon:" + icon).pixmap(32, 32));
  if (auto* name = body->findChild<QLabel*>("propertiesSummary")) name->setText(title);
  if (auto* line = body->findChild<QLabel*>("propertiesSummaryDetail")) line->setText(detail);
}

inline void AddPropertiesSummary(QWidget* body, QVBoxLayout* root, const QString& icon, const QString& title,
                                 const QString& detail) {
  auto* card = new QFrame(body);
  card->setObjectName("propertiesSummaryCard");
  auto* row = new QHBoxLayout(card);
  row->setContentsMargins(10, 9, 10, 9);
  row->setSpacing(10);
  auto* plate = new QLabel(card);
  plate->setObjectName("propertiesSummaryIcon");
  row->addWidget(plate, 0, Qt::AlignTop);
  auto* text = new QVBoxLayout;
  text->setSpacing(1);
  for (const char* name : {"propertiesSummary", "propertiesSummaryDetail"}) {
    auto* label = new QLabel(card);
    label->setObjectName(name);
    label->setWordWrap(true);
    text->addWidget(label);
  }
  row->addLayout(text, 1);
  root->addWidget(card);
  SetPropertiesSummary(body, icon, title, detail);
}

/// Draws a section's icon in the colours of the current appearance.
inline void SetPropertiesSectionIcon(QLabel* glyph) {
  glyph->setPixmap(CadCommandIcon("ribbon:" + glyph->property("sectionIcon").toString()).pixmap(16, 16));
}

/// A titled card; the caller adds its rows to the returned layout.
inline QVBoxLayout* AddPropertiesSection(QWidget* body, QVBoxLayout* root, const QString& title, const char* name,
                                         const QString& icon) {
  auto* box = new QFrame(body);
  box->setObjectName(name);
  box->setProperty("propertiesSection", true);
  auto* layout = new QVBoxLayout(box);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* header = new QWidget(box);
  header->setObjectName("propertiesSectionHeader");
  header->setAttribute(Qt::WA_StyledBackground);
  auto* headerRow = new QHBoxLayout(header);
  headerRow->setContentsMargins(9, 6, 9, 5);
  headerRow->setSpacing(6);
  auto* glyph = new QLabel(header);
  glyph->setObjectName("propertiesSectionIcon");
  glyph->setProperty("sectionIcon", icon);
  SetPropertiesSectionIcon(glyph);
  headerRow->addWidget(glyph);
  auto* heading = new QLabel(title, header);
  heading->setObjectName("propertiesSectionHeading");
  headerRow->addWidget(heading, 1);
  layout->addWidget(header);
  auto* rows = new QWidget(box);
  rows->setAttribute(Qt::WA_TranslucentBackground);
  auto* grid = new QVBoxLayout(rows);
  grid->setContentsMargins(9, 8, 9, 9);
  grid->setSpacing(5);
  layout->addWidget(rows);
  root->addWidget(box);
  return grid;
}
