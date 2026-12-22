#!/usr/bin/env python3
"""Check that Qt stylesheet theme tokens are resolved and in range (#1820).

Theme colours live in src/qt/QtTheme.hpp. Stylesheets name them with `@token@`s that only
QtApplyTheme resolves, so a string with a token that never reaches QtApplyTheme silently becomes
invalid CSS. This check requires every string literal that contains a token to sit inside a
QtApplyTheme(...) call, or to be assigned to a variable that its function passes to
QtApplyTheme(...). It also requires
every neutral step, in `@n<step>@`, `@n<dark>/<light>@` and QtNeutral(dark, step[, lightStep]),
to be between 1 and kQtNeutralSteps.

Usage: python tools/check_qt_theme_tokens.py [--root ROOT]
"""
import argparse
import re
import sys
from pathlib import Path

STEPS = 20
ACCENT_TOKENS = ("strong", "fill", "fillHover", "tint", "hoverTint", "edge", "link", "linkHover", "quiet", "warn",
                 "selection", "selectionHover", "onTint", "scroll", "scrollHover")
TOKEN = re.compile(r"@(n(\d+)(?:/(\d+))?|" + "|".join(ACCENT_TOKENS) + r")@")
NEUTRAL_CALL = re.compile(r"\bQtNeutral\(\s*[^,()]+(?:\([^()]*\))?[^,()]*,\s*(\d+)\s*(?:,\s*(\d+)\s*)?\)")
THEME_HEADER = "src/qt/QtTheme.hpp"


def scan(text):
    """Yield ('s', start, end) for string literals and ('(' or ')', pos, pos) for brackets."""
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i)
            i = n if j < 0 else j + 2
            continue
        raw = re.match(r'(?:u8|u|U|L)?R"([^(\s]*)\(', text[i:i + 40])
        if raw and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            close = text.find(")" + raw.group(1) + '"', i + raw.end())
            end = n if close < 0 else close + len(raw.group(1)) + 2
            yield ("s", i, end)
            i = end
            continue
        if c == '"':
            start = i
            i += 1
            while i < n and text[i] != '"':
                i += 2 if text[i] == "\\" else 1
            i += 1
            yield ("s", start, i)
            continue
        if c == "'":
            if 0 < i < n - 2 and text[i - 1].isalnum() and text[i + 1].isalnum() and text[i + 2] != "'":
                i += 1  # digit separator
                continue
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == "\\" else 1
            i += 1
            continue
        if c in "({[":
            yield ("(", i, i)
        elif c in ")}]":
            yield (")", i, i)
        if c in ";{}":
            yield (";", i, i)
        i += 1


def call_name(text, pos):
    m = re.search(r"([A-Za-z_][A-Za-z_0-9:]*)\s*$", text[max(0, pos - 80):pos])
    return m.group(1) if m else ""


FUNCTION_BODY = re.compile(r"\)\s*(?:const\s*|noexcept\s*|override\s*)*$")
ASSIGNMENT = re.compile(r"(?:^|[;{}])\s*(?:(?:const\s+)?(?:QString|auto)\s+)?([A-Za-z_][A-Za-z_0-9]*)\s*\+?=(?!=)")


def enclosing_function_body(text, open_brackets):
    """(start, end) of the innermost enclosing function body, or None."""
    for pos in reversed(open_brackets):
        if text[pos] != "{" or not FUNCTION_BODY.search(text[max(0, pos - 80):pos]):
            continue
        depth, j = 0, pos
        while j < len(text):
            if text[j] == "{":
                depth += 1
            elif text[j] == "}":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        return pos, j
    return None


def assigned_variable(text, statement_start, literal_start):
    """Name of the variable the statement holding the literal assigns to, if any."""
    m = ASSIGNMENT.match(text, statement_start)
    return m.group(1) if m and m.end() <= literal_start else None


def reaches_theme_through_variable(text, statement_start, literal_start, open_brackets):
    """True if the literal is assigned to a variable that its function passes to QtApplyTheme(...)."""
    body = enclosing_function_body(text, open_brackets)
    if body is None:
        return False
    name = assigned_variable(text, statement_start, literal_start)
    if name is None:
        return False
    return re.search(r"\bQtApplyTheme\([^;]*\b" + re.escape(name) + r"\b", text[body[0]:body[1]]) is not None


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def check_text(rel, text):
    problems = []
    stack = []
    statement_start = 0
    for kind, start, end in scan(text):
        if kind == ";":
            statement_start = start
            continue
        if kind == "(":
            stack.append(start)
        elif kind == ")":
            if stack:
                stack.pop()
        else:
            literal = text[start:end]
            for m in TOKEN.finditer(literal):
                for step in (m.group(2), m.group(3)):
                    if step is not None and not 1 <= int(step) <= STEPS:
                        problems.append(f"{rel}:{line_of(text, start)}: neutral step {step} is outside 1..{STEPS}")
            if rel == THEME_HEADER or not TOKEN.search(literal):
                continue
            calls = [call_name(text, p) for p in stack if text[p] == "("]
            if "QtApplyTheme" in calls or reaches_theme_through_variable(text, statement_start, start, stack):
                continue
            problems.append(f"{rel}:{line_of(text, start)}: stylesheet token is never resolved by QtApplyTheme")
    if rel != THEME_HEADER:
        for m in NEUTRAL_CALL.finditer(text):
            for step in m.groups():
                if step is not None and not 1 <= int(step) <= STEPS:
                    problems.append(f"{rel}:{line_of(text, m.start())}: QtNeutral step {step} is outside 1..{STEPS}")
    return problems


def check(root):
    problems = []
    for path in sorted((root / "src").rglob("*")):
        if path.suffix not in (".cpp", ".hpp", ".h") or "third_party" in path.parts:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if "@" not in text and "QtNeutral" not in text:
            continue
        problems += check_text(path.relative_to(root).as_posix(), text)
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    args = parser.parse_args(argv)
    problems = check(args.root)
    for problem in problems:
        print(problem)
    print(f"Qt theme tokens: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
