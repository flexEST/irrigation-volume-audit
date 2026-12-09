"""Exercise the compiled CLI, including an interval-reference comparison."""
import csv
import io
import pathlib
import random
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BIN = pathlib.Path(sys.argv.pop(1)).resolve()


class AuditCLI(unittest.TestCase):
    def run_audit(self, plans, evidence, strict=False):
        with tempfile.TemporaryDirectory() as tmp:
            p = pathlib.Path(tmp)
            header = ["event\tvalve\tstart_min\tend_min\tmin_ml\tmax_ml", "valve\tminute\tvolume_ml"]
            for path, h, records in zip((p / "p.tsv", p / "e.tsv"), header, (plans, evidence)):
                path.write_text(h + "\n" + "".join("\t".join(map(str, r)) + "\n" for r in records))
            return subprocess.run([BIN, p / "p.tsv", p / "e.tsv"] + (["--strict"] if strict else []),
                                  capture_output=True, text=True, check=False)

    def rows(self, result):
        self.assertNotEqual(result.returncode, 2, result.stderr)
        return list(csv.DictReader(io.StringIO(result.stdout), delimiter="\t"))

    def test_demo(self):
        r = subprocess.run([BIN, ROOT / "demo/plans.tsv", ROOT / "demo/evidence.tsv", "--strict"],
                           capture_output=True, text=True, check=False)
        by_id = {row["event"]: row for row in self.rows(r)}
        self.assertEqual(r.returncode, 1)
        self.assertEqual(by_id["north-morning"]["status"], "accepted")
        self.assertEqual(by_id["north-morning"]["verified_ml"], "20000")
        self.assertEqual(by_id["north-morning"]["duplicate_rows"], "1")
        self.assertEqual(by_id["west-morning"]["status"], "partial")
        self.assertEqual(by_id["orchard"]["status"], "overrun")
        self.assertIn("off-plan\torchard\t130\t2000", r.stderr)

    def test_complete_shortfall_is_not_partial(self):
        r = self.run_audit([("one", "a", 0, 2, 10, 20)],
                           [("a", 0, 0), ("a", 1, 2)], True)
        row, = self.rows(r)
        self.assertEqual((r.returncode, row["status"], row["missing_min"]), (1, "shortfall", "0"))

    def test_conflict_excludes_all_candidates(self):
        p = [("one", "a", 0, 2, 0, 10)]
        evidence = [("a", 0, 4), ("a", 0, 7), ("a", 0, 4), ("a", 1, 1)]
        rows = self.rows(self.run_audit(p, evidence))
        self.assertEqual(rows, self.rows(self.run_audit(p, list(reversed(evidence)))))
        row, = rows
        self.assertEqual((row["verified_ml"], row["conflict_min"], row["status"]), ("1", "1", "partial"))

    def test_adjacent_and_simultaneous_events(self):
        p = [("late", "b", 2, 3, 6, 6), ("first", "b", 0, 2, 2, 2), ("other", "a", 1, 3, 9, 9)]
        e = [("b", 0, 1), ("b", 1, 1), ("a", 1, 8), ("b", 2, 6), ("a", 2, 1), ("a", 3, 0)]
        r = self.run_audit(p, e, True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual([row["verified_ml"] for row in self.rows(r)], ["9", "2", "6"])
        self.assertFalse(r.stderr)

    def test_overlapping_same_valve_is_rejected(self):
        r = self.run_audit([("one", "a", 0, 5, 0, 10), ("two", "a", 1, 2, 0, 10)], [])
        self.assertEqual((r.returncode, r.stdout), (2, ""))
        self.assertIn("overlapping", r.stderr)

    def test_out_of_range_is_rejected(self):
        for row in [("a", 0, 1000000001), ("a", -1, 1), ("a", 0, "1.2"), ("a", 0, "-0")]:
            with self.subTest(row=row):
                r = self.run_audit([("one", "a", 0, 10, 0, 10)], [row])
                self.assertEqual((r.returncode, r.stdout), (2, ""))

    def test_maximum_duration_sum(self):
        r = self.run_audit([("one", "a", 0, 1440, 0, 10**12)],
                           [("a", minute, 10**9) for minute in range(1440)])
        row, = self.rows(r)
        self.assertEqual((row["verified_ml"], row["status"]), ("1440000000000", "overrun"))

    def test_offplan_conflict_is_actionable(self):
        r = self.run_audit([], [("a", 0, 0), ("a", 0, 7)], True)
        self.assertEqual(r.returncode, 1)
        self.assertEqual(r.stderr, "off-plan\ta\t0\tconflict\n")

    def test_seeded_crosscheck_against_per_minute_reference(self):
        rng = random.Random(1022)
        plans, evidence = [], []
        oracle = {}
        for j in range(4):
            valve = f"v{j}"
            for i in range(15):
                begin = i * 5
                event = f"v{j}-{i}"
                plans.append((event, valve, begin, begin + 4, 5, 30))
                observed, conflict, total, duplicates = 0, 0, 0, 0
                for m in range(begin, begin + 4):
                    readings = [rng.randrange(4) for _ in range(rng.randrange(4))]
                    evidence.extend((valve, m, value) for value in readings)
                    if len(set(readings)) > 1:
                        conflict += 1
                    elif readings:
                        observed += 1
                        total += readings[0]
                        duplicates += len(readings)-1
                oracle[event] = (total, observed, 4-observed-conflict, conflict, duplicates)
        rng.shuffle(plans)
        rng.shuffle(evidence)
        for row in self.rows(self.run_audit(plans, evidence)):
            self.assertEqual(tuple(int(row[k]) for k in ("verified_ml", "observed_min", "missing_min",
                                                        "conflict_min", "duplicate_rows")), oracle[row["event"]])


if __name__ == "__main__":
    unittest.main()
