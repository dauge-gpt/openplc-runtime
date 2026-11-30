from pathlib import Path
import tempfile
import unittest

from check_reports import junit


class PytestJUnitTests(unittest.TestCase):
    def setUp(self):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.xml = folder / "webserver.xml"
        self.log = folder / "webserver.log"
        self.log.write_text("===== 2 passed, 1 warning, 10 subtests passed in 2.00s =====\n")

    def write_report(self, total=12, failures=0, elements=""):
        self.xml.write_text(
            f'<testsuites name="pytest tests"><testsuite name="pytest" tests="{total}" '
            f'failures="{failures}" errors="0" skipped="0">'
            f"<testcase>{elements}</testcase><testcase/></testsuite></testsuites>"
        )

    def test_preserves_passing_parent_tests_with_subtests(self):
        self.write_report()
        result = junit(self.xml, self.log)
        self.assertEqual(result["total"], 2)
        self.assertEqual(result["passed"], 2)

    def test_accepts_pytest_summary_without_separator(self):
        self.write_report()
        self.log.write_text("2 passed, 10 subtests passed in 123.45s (0:02:03)\n")
        self.assertEqual(junit(self.xml, self.log)["total"], 2)

    def test_regular_junit_does_not_need_a_terminal_log(self):
        self.write_report(total=2)
        self.assertEqual(junit(self.xml)["total"], 2)

    def test_requires_exact_subtest_counts(self):
        self.write_report(total=13)
        with self.assertRaisesRegex(ValueError, "JUnit tests"):
            junit(self.xml, self.log)

    def test_rejects_mismatch_without_pytest_evidence(self):
        self.write_report()
        with self.assertRaisesRegex(ValueError, "JUnit tests"):
            junit(self.xml)
        self.xml.write_text(self.xml.read_text().replace('name="pytest"', 'name="another suite"'))
        with self.assertRaisesRegex(ValueError, "JUnit tests"):
            junit(self.xml, self.log)

    def test_rejects_a_different_parent_total(self):
        self.write_report()
        self.log.write_text("===== 1 passed, 10 subtests passed in 2.00s =====\n")
        with self.assertRaisesRegex(ValueError, "JUnit tests"):
            junit(self.xml, self.log)

    def test_never_reconciles_test_failures(self):
        self.write_report(failures=1, elements="<failure/>")
        with self.assertRaisesRegex(ValueError, "JUnit tests"):
            junit(self.xml, self.log)


if __name__ == "__main__":
    unittest.main()
