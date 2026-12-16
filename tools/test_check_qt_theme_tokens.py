import importlib.util
import unittest
from pathlib import Path

SCRIPT = Path(__file__).with_name("check_qt_theme_tokens.py")
SPEC = importlib.util.spec_from_file_location("check_qt_theme_tokens", SCRIPT)
checker = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(checker)


def problems(source):
    return checker.check_text("src/qt/Sample.cpp", source)


class QtThemeTokenTests(unittest.TestCase):
    def test_token_inside_apply_theme_passes(self):
        self.assertEqual(problems('void f(QWidget* w, bool dark) {\n'
                                  '  w->setStyleSheet(QtApplyTheme(dark ? "a{color:@n19@;}" : "a{color:@n2@;}", dark));\n'
                                  '}\n'), [])

    def test_token_without_apply_theme_is_reported(self):
        found = problems('void f(QWidget* w) {\n  w->setStyleSheet(QStringLiteral("a{background:@n3/1@;}"));\n}\n')
        self.assertEqual(len(found), 1)
        self.assertIn("Sample.cpp:2", found[0])
        self.assertIn("never resolved", found[0])

    def test_accent_token_without_apply_theme_is_reported(self):
        self.assertEqual(len(problems('void f(QLabel* l) { l->setStyleSheet("color:@selection@;"); }\n')), 1)

    def test_function_that_returns_apply_theme_passes(self):
        self.assertEqual(problems('namespace {\nQString Style(bool dark) {\n'
                                  '  QString style = dark ? QString::fromLatin1(R"(a { color: @n19@; })") : QString();\n'
                                  '  return QtApplyTheme(style, dark);\n}\n}\n'), [])

    def test_literal_sent_elsewhere_in_a_theming_function_is_reported(self):
        found = problems('QString Style(QWidget* w, bool dark) {\n'
                         '  w->setStyleSheet("a{background:@n3@;}");\n'
                         '  QString other = "b{color:@n19@;}";\n'
                         '  return QtApplyTheme(other, dark);\n}\n')
        self.assertEqual(len(found), 1)
        self.assertIn("Sample.cpp:2", found[0])

    def test_variable_must_reach_apply_theme_by_name(self):
        found = problems('QString Style(bool dark) {\n'
                         '  QString style = "a{color:@n19@;}";\n'
                         '  QString styleSheet = QString();\n'
                         '  return QtApplyTheme(styleSheet, dark);\n}\n')
        self.assertEqual(len(found), 1)

    def test_namespace_level_return_does_not_cover_other_functions(self):
        found = problems('namespace {\nQString Good(bool dark) { return QtApplyTheme("a{color:@n1@;}", dark); }\n'
                         'QString Bad() {\n  return QStringLiteral("a{color:@n4@;}");\n}\n}\n')
        self.assertEqual(len(found), 1)
        self.assertIn("Sample.cpp:4", found[0])

    def test_neutral_steps_must_be_in_range(self):
        found = problems('QString s(bool dark) { return QtApplyTheme("a{color:@n21@; background:@n0/3@;}", dark); }\n'
                         'QColor c(bool dark) { return QColor(QtNeutral(dark, 4, 25)); }\n')
        self.assertEqual(len(found), 3)

    def test_boundary_steps_pass(self):
        self.assertEqual(problems('QString s(bool dark) { return QtApplyTheme("a{color:@n1@;b:@n20/1@;}", dark); }\n'
                                  'QColor c(bool dark) { return QColor(QtNeutral(dark, 20, 1)); }\n'), [])

    def test_tokens_in_comments_and_plain_text_are_ignored(self):
        self.assertEqual(problems('// e.g. "color:@n5@;"\nconst char* email = "user at example.com";\n'), [])

    def test_repository_has_no_problems(self):
        root = Path(__file__).resolve().parent.parent
        self.assertEqual(checker.check(root), [])


if __name__ == "__main__":
    unittest.main()
