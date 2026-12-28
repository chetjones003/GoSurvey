#pragma once
// The New Rule dialog of Grading Optimization: a rule picked from a list and filled in, instead of typed.

#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

class QWidget;

namespace gradingopt {

/// One comma-separated part of a GRADINGRULE: its text, or a point still to be clicked, whose \c prompt says which.
struct RulePart {
  QString text;
  QString prompt;
};

/// The rule the user filled in, in the order GRADINGRULE takes its parts, or nothing when they cancelled.
[[nodiscard]] std::optional<std::vector<RulePart>> AskForGradingRule(QWidget* parent, const QStringList& members,
                                                                     const QStringList& lines);

}  // namespace gradingopt
