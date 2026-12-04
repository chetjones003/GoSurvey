"""Tests for the CI file-size gate (ADR-0005, issues #1213 and #1580)."""

import subprocess
import tempfile
import unittest
from pathlib import Path

import check_file_size as gate


class CountLinesTests(unittest.TestCase):
    def test_counts_newline_terminated_lines(self):
        self.assertEqual(gate.count_lines("a\nb\n"), 2)

    def test_counts_unterminated_last_line(self):
        self.assertEqual(gate.count_lines("a\nb"), 2)

    def test_empty_text_has_no_lines(self):
        self.assertEqual(gate.count_lines(""), 0)

    def test_form_feed_is_not_a_line_break(self):
        self.assertEqual(gate.count_lines("a\x0cb\n"), 1)

    def test_crlf_counts_one_line_per_break(self):
        self.assertEqual(gate.count_lines("a\r\nb\r\n"), 2)

    def test_cr_only_line_endings_count_each_break(self):
        self.assertEqual(gate.count_lines("a\rb\rc"), 3)


class FindViolationsTests(unittest.TestCase):
    def test_under_limit_file_passes(self):
        self.assertEqual(gate.find_violations({"src/a.cpp": 2999}), [])

    def test_exactly_at_limit_passes(self):
        self.assertEqual(gate.find_violations({"src/a.cpp": 3000}), [])

    def test_file_one_line_over_limit_fails(self):
        result = gate.find_violations({"src/a.cpp": 3001})
        self.assertEqual(result, ["src/a.cpp: 3001 lines exceeds 3000"])

    def test_multiple_oversized_files_are_sorted(self):
        result = gate.find_violations({"src/b.cpp": 3002, "src/a.cpp": 3001, "src/ok.cpp": 10})
        self.assertEqual(result, [
            "src/a.cpp: 3001 lines exceeds 3000",
            "src/b.cpp: 3002 lines exceeds 3000",
        ])


def _write(root, relative, lines):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("".join("x\n" for _ in range(lines)), encoding="utf-8")


def _git(root, *args):
    subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True)


class FixtureTreeTests(unittest.TestCase):
    """Run the CLI against real temporary git repositories."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        _git(self.root, "init", "-q")
        _write(self.root, "src/small.cpp", 10)
        self._commit("base")

    def tearDown(self):
        self._tmp.cleanup()

    def _commit(self, message):
        _git(self.root, "add", "-A")
        _git(self.root, "-c", "user.name=t", "-c", "user.email=t@example.invalid",
             "commit", "-q", "--allow-empty", "-m", message)

    def _gate(self):
        return gate.main(["--root", str(self.root)])

    def test_under_limit_tree_passes(self):
        self.assertEqual(self._gate(), 0)

    def test_file_at_limit_passes(self):
        _write(self.root, "src/at_limit.cpp", 3000)
        self._commit("at limit")
        self.assertEqual(self._gate(), 0)

    def test_file_under_limit_passes(self):
        _write(self.root, "src/new.cpp", 2999)
        self._commit("under limit")
        self.assertEqual(self._gate(), 0)

    def test_file_over_limit_fails(self):
        _write(self.root, "src/new.cpp", 3001)
        self._commit("over limit")
        self.assertEqual(self._gate(), 1)

    def test_ipp_implementation_file_over_limit_fails(self):
        _write(self.root, "src/new.ipp", 3001)
        self._commit("over limit ipp")
        self.assertEqual(self._gate(), 1)

    def test_inl_implementation_file_over_limit_fails(self):
        _write(self.root, "src/new.inl", 3001)
        self._commit("over limit inl")
        self.assertEqual(self._gate(), 1)

    def test_third_party_file_over_limit_is_exempt(self):
        _write(self.root, "third_party/vendored/big.cpp", 5000)
        self._commit("vendored")
        self.assertEqual(self._gate(), 0)

    def test_allow_growth_option_is_rejected(self):
        with self.assertRaises(SystemExit):
            gate.main(["--root", str(self.root), "--allow-growth", "src/small.cpp"])


if __name__ == "__main__":
    unittest.main()
