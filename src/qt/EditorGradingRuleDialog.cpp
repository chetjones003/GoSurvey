#include "EditorGradingRuleDialog.hpp"

#include "GoSurvey/Qt/FullPrecisionSpinBox.hpp"

#include <GoSurvey/Core/StringUtil.hpp>

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>

namespace gradingopt {

namespace {

enum class PartKind : std::uint8_t { Member, Line, Number, Point };

struct PartSpec {
  PartKind kind;
  const char* label;  ///< The row's label, or what to click for a point.
  double value = 0.0;
  const char* suffix = "";
};

struct RuleSpec {
  const char* name;
  const char* word;  ///< As GRADINGRULE takes it.
  const char* help;
  std::vector<PartSpec> parts;
};

const std::vector<RuleSpec>& Rules() {
  static const std::vector<RuleSpec> rules = {
      {"Slope", "Slope", "Keeps the ground no flatter and no steeper than you say.",
       {{PartKind::Member, "Member"}, {PartKind::Number, "Flattest", 0.5, " %"}, {PartKind::Number, "Steepest", 5.0, " %"}}},
      {"Falls toward a point", "Fall", "Tips the member toward a place. You click the place after Add.",
       {{PartKind::Member, "Member"}, {PartKind::Point, "Click the place it should fall toward."},
        {PartKind::Number, "Within", 30.0, " deg"}}},
      {"Elevation at a point", "Elevation", "Holds one spot at an elevation, such as a door sill. You click the spot after Add.",
       {{PartKind::Point, "Click the spot to hold."}, {PartKind::Number, "Elevation", 100.0}}},
      {"Elevation range at a point", "Range", "Keeps one spot between two elevations. You click the spot after Add.",
       {{PartKind::Point, "Click the spot."}, {PartKind::Number, "Lowest", 100.0}, {PartKind::Number, "Highest", 101.0}}},
      {"One below another", "Below", "Keeps one member lower than another.",
       {{PartKind::Member, "This member"}, {PartKind::Member, "Stays below"}, {PartKind::Number, "By at least", 0.5}}},
      {"Cut or fill depth", "Depth", "Limits how deep a member may cut or fill.",
       {{PartKind::Member, "Member"}, {PartKind::Number, "No deeper than", 2.0}}},
      {"Grade along a line", "Grade", "Limits how steep it is walking along a feature line.",
       {{PartKind::Line, "Feature line"}, {PartKind::Number, "Steepest", 5.0, " %"}}},
      {"Cross slope of a line", "Cross", "Limits how steep it is square to a feature line.",
       {{PartKind::Line, "Feature line"}, {PartKind::Number, "Steepest", 2.0, " %"}}},
      {"Same elevation at two points", "Same", "Keeps two spots level with each other. You click both after Add.",
       {{PartKind::Point, "Click the first spot."}, {PartKind::Point, "Click the second spot."}}},
      {"No standing water", "Drain", "No low area on the group may hold water.", {}},
      {"Water reaches an outlet", "Flow", "Water from every part of the member has to reach a drain or an outlet.",
       {{PartKind::Member, "Member"}}},
      {"Valley fall", "Valley", "The least fall along the valleys the drainage regrade draws.",
       {{PartKind::Number, "Falls at least", 0.5, " %"}}},
  };
  return rules;
}

}  // namespace

std::optional<std::vector<RulePart>> AskForGradingRule(QWidget* parent, const QStringList& members, const QStringList& lines) {
  QDialog dialog(parent);
  dialog.setObjectName("gradingRuleDialog");
  dialog.setWindowTitle("New Rule");
  auto* root = new QVBoxLayout(&dialog);
  auto* top = new QFormLayout;
  auto* type = new QComboBox(&dialog);
  type->setObjectName("gradingRuleType");
  for (const RuleSpec& rule : Rules()) type->addItem(rule.name);
  type->setMaxVisibleItems(static_cast<int>(Rules().size()));
  top->addRow("Rule", type);
  root->addLayout(top);
  auto* help = new QLabel(&dialog);
  help->setWordWrap(true);
  help->setMinimumWidth(320);
  root->addWidget(help);
  auto* body = new QWidget(&dialog);
  auto* fields = new QFormLayout(body);
  fields->setContentsMargins(0, 0, 0, 0);
  root->addWidget(body);
  auto* bottom = new QFormLayout;
  auto* strength = new QComboBox(&dialog);
  strength->setObjectName("gradingRuleStrength");
  strength->addItem("Must - never broken if it can be helped", "Must");
  strength->addItem("Should - kept when it can be", "Should");
  bottom->addRow("Strength", strength);
  root->addLayout(bottom);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
  auto* add = buttons->addButton("Add", QDialogButtonBox::AcceptRole);
  add->setObjectName("gradingRuleAdd");
  root->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  std::vector<QWidget*> editors;  // one per part, null for a point
  const auto rebuild = [&] {
    while (fields->rowCount() > 0) fields->removeRow(0);
    editors.clear();
    const RuleSpec& rule = Rules()[static_cast<size_t>(type->currentIndex())];
    help->setText(rule.help);
    bool canAdd = true;
    int memberRow = 0;
    for (size_t i = 0; i < rule.parts.size(); ++i) {
      const PartSpec& part = rule.parts[i];
      if (part.kind == PartKind::Point) {
        editors.push_back(nullptr);
        continue;
      }
      if (part.kind == PartKind::Number) {
        auto* spin = new FullPrecisionSpinBox(body);
        constexpr double kFarthest = 1.0e6;
        spin->setRange(part.suffix[0] ? 0.0 : -kFarthest, part.suffix[0] ? 180.0 : kFarthest);
        spin->setDecimals(2);
        spin->setSuffix(part.suffix);
        spin->setValue(part.value);
        editors.push_back(spin);
      } else {
        auto* combo = new QComboBox(body);
        combo->addItems(part.kind == PartKind::Member ? members : lines);
        if (part.kind == PartKind::Member) combo->setCurrentIndex(std::min(memberRow++, static_cast<int>(combo->count()) - 1));
        canAdd = canAdd && combo->count() > 0;
        editors.push_back(combo);
      }
      editors.back()->setObjectName("gradingRulePart" + QString::number(i));
      fields->addRow(part.label, editors.back());
    }
    add->setEnabled(canAdd);
    dialog.adjustSize();
  };
  QObject::connect(type, &QComboBox::currentIndexChanged, &dialog, [&](int) { rebuild(); });
  rebuild();
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;

  const RuleSpec& rule = Rules()[static_cast<size_t>(type->currentIndex())];
  std::vector<RulePart> out{{QString(rule.word), {}}};
  for (size_t i = 0; i < rule.parts.size(); ++i) {
    if (!editors[i]) out.push_back({{}, rule.parts[i].label});
    else if (const auto* combo = qobject_cast<QComboBox*>(editors[i])) out.push_back({QString::fromStdString(StringUtil::commaField(combo->currentText().toStdString())), {}});
    else if (const auto* spin = qobject_cast<QDoubleSpinBox*>(editors[i])) out.push_back({QString::number(spin->value(), 'g', 12), {}});
  }
  if (strength->currentData().toString() == "Should") out.push_back({"Should", {}});
  return out;
}

}  // namespace gradingopt
