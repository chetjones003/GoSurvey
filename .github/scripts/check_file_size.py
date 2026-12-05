#!/usr/bin/env python3
"""File-size gate for C/C++ sources (ADR-0005, issues #1213 and #1580).

Every tracked C/C++ source file outside third_party/ must stay at or under LIMIT lines.
"""

import argparse
import subprocess
import sys
from pathlib import Path

LIMIT = 3000
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".ipp", ".tpp", ".inl")
EXCLUDED_PREFIXES = ("third_party/",)


def find_violations(current):
    """Return human-readable violations for files over LIMIT lines."""
    return [
        f"{path}: {lines} lines exceeds {LIMIT}"
        for path, lines in sorted(current.items())
        if lines > LIMIT
    ]


def count_lines(text):
    """Count lines with CRLF and bare CR as breaks, plus an unterminated last line."""
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    return text.count("\n") + (1 if text and not text.endswith("\n") else 0)


def tracked_source_files(root):
    output = subprocess.run(
        ["git", "-C", str(root), "ls-files", "-z"],
        check=True, capture_output=True,
    ).stdout.decode("utf-8", errors="replace")
    return [
        path for path in output.split("\0")
        if path.lower().endswith(SOURCE_SUFFIXES) and not path.startswith(EXCLUDED_PREFIXES)
    ]


def collect_line_counts(root):
    root = Path(root)
    counts = {}
    for relative in tracked_source_files(root):
        text = (root / relative).read_bytes().decode("utf-8", errors="replace")
        counts[relative] = count_lines(text)
    return counts


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2], help="repository root")
    args = parser.parse_args(argv)

    current = collect_line_counts(args.root)
    problems = find_violations(current)
    for problem in problems:
        print(f"::error::{problem}")
    if problems:
        print(f"File-size gate failed: {len(problems)} problem(s). Limit is {LIMIT} lines.")
        return 1
    print(f"File-size gate passed: {len(current)} source file(s), limit {LIMIT} lines.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
