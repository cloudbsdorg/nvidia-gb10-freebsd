#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""add_run.py records a run whole, whatever its rows say, and read_runs reads it back: a failed row keeps its output, a missing output is
recorded as missing, a run that ended early is recorded as incomplete with the last row it reached.  Refused, because nothing can be
trusted then: no record of the build, a compiler that is not the pin, a name that is taken, a date before the last run, a run in which no
row was reached.

A scratch copy of device_runs.py and add_run.py (DEVICE_DIR names the directory to take them from, default: this one) sits beside an
empty runs/, and a results directory like the kit's is made by hand: device-cuda-rows.tsv, results.jsonl, device-build.tsv, the
manifest and the outputs.
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

DEVICE_DIR = Path(os.environ.get("DEVICE_DIR", Path(__file__).resolve().parent))
FULL = "0123456789abcdef0123456789abcdef01234567"
COMPILER = "89abcdef0123456789abcdef0123456789abcdef"
OTHER_COMPILER = "f" * 40
ROWS = [("ptx-0001", "device_math-add.out"), ("ptx-0002", "device_math-sub.out"), ("ptx-0003", "device_math-sub.out")]
RUN = "20261231-gb10"


def load(directory, name):
    spec = importlib.util.spec_from_file_location(f"{name}_{abs(hash(str(directory)))}", directory / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Scratch:
    """A device directory with the two modules, an empty runs/, a pin, and a results directory."""

    def __init__(self, root):
        self.device = Path(root) / "device"
        self.runs = self.device / "runs"
        self.runs.mkdir(parents=True)
        for name in ("device_runs.py", "add_run.py"):
            shutil.copy(DEVICE_DIR / name, self.device / name)
        (self.runs / "runs.tsv").write_text("")
        self.results = Path(root) / "results"
        self.results.mkdir()
        self.pin = Path(root) / "compiler-pin.tsv"
        self.pin.write_text(f"openmesa\t{COMPILER}\n")
        self.root = Path(root)
        self.commit_all("first")
        global FULL
        FULL = self.vcs("rev-parse", "HEAD")

    def vcs(self, *args):
        """The version control tool in the scratch repository, with no configuration of the user."""
        env = {**os.environ, "GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_NOSYSTEM": "1"}
        done = subprocess.run(["git", "-C", str(self.root), "-c", "user.name=t", "-c", "user.email=t@example.org", *args],
                              capture_output=True, text=True, env=env, check=True)
        return done.stdout.strip()

    def commit_all(self, message):
        if not (self.root / ".git").exists():
            self.vcs("init", "-q")
        self.vcs("add", "-A")
        self.vcs("commit", "-q", "--allow-empty", "-m", message)

    def write_table(self, results, outputs):
        by_row = dict(ROWS)
        (self.results / "device-cuda-rows.tsv").write_text("".join(f"{row}\t{result}\t{by_row[row]}\n" for row, result in results.items()))
        for row, result in results.items() if outputs else ():
            (self.results / by_row[row]).write_text(f"{by_row[row]} ran\nexit {0 if result == 'pass' else 1}\n")

    def write_log(self, results, ran, ended, final):
        records = [{"row": "device-cuda-rows", "status": "running", "detail": f"running device_math for {row}"} for row in ran]
        records.append({"row": "other", "status": "pass", "detail": "not ours"})
        failed = sum(1 for result in results.values() if result != "pass")
        if ended:
            records.append({"row": "device-cuda-rows", "status": "fail" if failed else "pass",
                            "detail": final or f"{failed} of {len(ROWS)} failed, see device-cuda-rows.tsv"})
        (self.results / "results.jsonl").write_text("".join(json.dumps(r) + "\n" for r in records))

    def write(self, results=None, ended=True, final=None, build=None, manifest=True, running=None, outputs=True):
        """A results directory.  results: row -> kit result (default: all pass); ended: the kit row ended; build: the lines of
        device-build.tsv; running: the rows the kit row ran (default: every row that has a result)."""
        results = results if results is not None else {row: "pass" for row, _ in ROWS}
        self.write_table(results, outputs)
        if manifest:
            (self.results / "device-cuda-rows.txt").write_text("".join(f"{row} device_math {out[12:-4]}\n" for row, out in ROWS))
        self.write_log(results, running if running is not None else list(results), ended, final)
        lines = build if build is not None else [f"commit\t{FULL}", f"{'a' * 64}\tdevice_math"]
        (self.results / "device-build.tsv").write_text("".join(line + "\n" for line in lines))

    def add(self, run_id=RUN, date="2026-12-31", revision="abcdef01"):
        env = {**os.environ, "PYTHONPATH": "", "ADD_RUN_PIN": str(self.pin), "ADD_RUN_REPO": str(self.root)}
        return subprocess.run([sys.executable, str(self.device / "add_run.py"), str(self.results), run_id, date, "GB10", "be-1", revision],
                              capture_output=True, text=True, env=env, cwd=self.device)

    def read(self):
        return load(self.device, "device_runs").read_runs()


class AddRunTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.s = Scratch(self.tmp.name)

    def added(self):
        done = self.s.add()
        self.assertEqual(done.returncode, 0, done.stderr)
        return self.s.read()[0]

    def test_a_run_with_every_row_passed_is_recorded_with_its_outputs(self):
        self.s.write()
        run = self.added()
        self.assertEqual(sorted(run["rows"]), [row for row, _ in ROWS])
        self.assertEqual({result for result, _ in run["rows"].values()}, {"pass"})
        self.assertEqual(sorted(run["outputs"]), ["device_math-add.out", "device_math-sub.out"])
        self.assertEqual(run["build_commit"], FULL)
        self.assertIsNone(run["incomplete"])
        self.assertEqual(run["log"][-1], "0 of 3 failed, see device-cuda-rows.tsv")

    def test_a_run_with_one_failure_is_recorded_whole_and_the_output_of_the_failure_is_kept(self):
        self.s.write(results={"ptx-0001": "pass", "ptx-0002": "fail", "ptx-0003": "pass"})
        run = self.added()
        self.assertEqual(run["rows"]["ptx-0001"][0], "pass")
        self.assertEqual(run["rows"]["ptx-0002"], ("fail", "device_math-sub.out"))
        self.assertTrue((self.s.runs / RUN / "device_math-sub.out").is_file())
        self.assertEqual(run["log"][-1], "1 of 3 failed, see device-cuda-rows.tsv")

    def test_a_skipped_row_keeps_the_output_that_names_why_and_is_a_row_the_run_ran(self):
        self.s.write(results={"ptx-0001": "pass", "ptx-0002": "skipped", "ptx-0003": "skipped"})
        run = self.added()
        self.assertEqual(run["rows"]["ptx-0002"], ("skipped", "device_math-sub.out"))
        self.assertTrue((self.s.runs / RUN / "device_math-sub.out").is_file())

    def test_a_pass_that_names_no_output_is_refused_when_the_run_is_read(self):
        self.s.write()
        self.assertEqual(self.s.add().returncode, 0)
        path = self.s.runs / f"{RUN}.tsv"
        path.write_text(path.read_text().replace("\tdevice_math-add.out", "\t-", 1))
        with self.assertRaises(SystemExit) as raised:
            self.s.read()
        self.assertIn("names no output", str(raised.exception))

    def test_a_copy_that_fails_leaves_nothing_of_the_run_and_the_next_try_works(self):
        self.s.write()
        output = self.s.results / "device_math-sub.out"
        output.chmod(0)
        self.addCleanup(output.chmod, 0o644)
        self.assertNotEqual(self.s.add().returncode, 0)
        self.assertEqual(sorted(path.name for path in self.s.runs.iterdir()), ["runs.tsv"], "a failed run leaves nothing in runs/")
        self.assertEqual((self.s.runs / "runs.tsv").read_text(), "")
        output.chmod(0o644)
        self.assertEqual(self.s.add().returncode, 0)
        self.assertTrue((self.s.runs / RUN / "device_math-sub.out").is_file())

    def test_a_row_whose_output_is_not_there_is_recorded_as_missing_and_not_passed(self):
        self.s.write()
        (self.s.results / "device_math-add.out").unlink()
        run = self.added()
        self.assertEqual(run["rows"]["ptx-0001"], ("missing", "-"))
        self.assertEqual(run["rows"]["ptx-0002"][0], "pass")

    def test_a_run_that_ended_early_is_recorded_incomplete_with_the_last_row_it_reached(self):
        self.s.write(results={"ptx-0001": "pass"}, ended=False, running=["ptx-0001", "ptx-0002"])
        run = self.added()
        self.assertEqual(run["incomplete"], "ptx-0002")
        self.assertEqual([run["rows"][row][0] for row, _ in ROWS], ["pass", "interrupted", "notreached"])
        self.assertEqual(run["log"][-1], "running device_math for ptx-0002")

    def test_an_incomplete_run_needs_the_manifest_the_kit_copied(self):
        self.s.write(results={"ptx-0001": "pass"}, ended=False, manifest=False)
        self.assertEqual(self.s.add().returncode, 1)

    def refused(self, why, revision="abcdef01"):
        done = self.s.add(revision=revision)
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertIn(why, done.stderr)
        self.assertEqual((self.s.runs / "runs.tsv").read_text(), "", "a refused run leaves no line in runs.tsv")
        self.assertFalse((self.s.runs / RUN).exists(), "a refused run leaves no directory of outputs")

    def test_a_run_with_no_record_of_its_build_is_refused(self):
        self.s.write(build=[])
        self.refused("full revision")
        self.s.write(build=["commit\tabc123"])
        self.refused("full revision")

    def test_a_commit_that_names_nothing_is_refused(self):
        self.s.write(build=["commit\t" + "9" * 40, f"{'a' * 64}\tdevice_math"])
        self.refused("names nothing in the repository")
        self.s.write()
        self.assertEqual(self.s.add().returncode, 0)

    def test_a_commit_that_the_kit_does_not_contain_is_refused(self):
        self.s.vcs("checkout", "-q", "-b", "other")
        (self.s.root / "extra").write_text("x\n")
        self.s.commit_all("on another line")
        other = self.s.vcs("rev-parse", "HEAD")
        self.s.write(build=[f"commit\t{other}", f"{'a' * 64}\tdevice_math"])
        self.refused("not part of the history of the kit revision", revision=FULL[:12])
        self.assertEqual(self.s.add(revision=other[:12]).returncode, 0)

    def test_a_directory_with_no_repository_is_refused(self):
        self.s.write()
        done = subprocess.run([sys.executable, str(self.s.device / "add_run.py"), str(self.s.results), RUN, "2026-12-31", "GB10", "be-1", "abcdef01"],
                              capture_output=True, text=True, env={**os.environ, "ADD_RUN_PIN": str(self.s.pin), "ADD_RUN_REPO": str(self.tmp.name) + "/nothing"})
        self.assertEqual(done.returncode, 1)
        self.assertIn("cannot be asked", done.stderr)

    def test_a_compiler_that_is_not_the_pin_is_refused(self):
        self.s.write(build=[f"commit\t{FULL}", f"openmesa\t{OTHER_COMPILER}", f"{'b' * 64}\tnvptx-compile"])
        self.refused("not the pin")
        self.s.write(build=[f"commit\t{FULL}", f"{'b' * 64}\tnvptx-compile"])
        self.refused("does not name the openmesa commit")
        self.s.write(build=[f"commit\t{FULL}", f"openmesa\t{COMPILER}", f"{'b' * 64}\tnvptx-compile"])
        self.assertEqual(self.s.add().returncode, 0)

    def test_a_run_in_which_no_row_was_reached_is_refused(self):
        self.s.write(results={}, ended=False, running=[])
        self.refused("nothing to record")

    def test_a_name_that_is_taken_and_a_date_before_the_last_run_are_refused(self):
        self.s.write()
        self.assertEqual(self.s.add().returncode, 0)
        again = self.s.add()
        self.assertEqual(again.returncode, 1)
        self.assertIn("exists already", again.stderr)
        older = self.s.add(run_id="20261230-gb10", date="2026-12-30")
        self.assertEqual(older.returncode, 1)
        self.assertIn("is before the last run", older.stderr)

    def damaged(self, change, why):
        self.s.write(results={"ptx-0001": "pass", "ptx-0002": "fail", "ptx-0003": "pass"})
        self.assertEqual(self.s.add().returncode, 0)
        change(self.s.runs / RUN / "device_math-sub.out")
        with self.assertRaises(SystemExit) as raised:
            self.s.read()
        self.assertIn(why, str(raised.exception))

    def test_a_run_whose_output_was_deleted_is_refused_for_a_pass_and_for_a_failure(self):
        self.damaged(lambda path: path.unlink(), "is not kept in runs/")

    def test_a_pass_whose_output_has_no_exit_line_or_a_nonzero_one_is_refused(self):
        self.s.write()
        self.assertEqual(self.s.add().returncode, 0)
        path = self.s.runs / RUN / "device_math-add.out"
        path.write_text("it ran\n")
        with self.assertRaises(SystemExit) as raised:
            self.s.read()
        self.assertIn("does not end with the line 'exit N'", str(raised.exception))
        path.write_text("it ran\nexit 3\n")
        with self.assertRaises(SystemExit) as raised:
            self.s.read()
        self.assertIn("ends with 'exit 3'", str(raised.exception))

    def test_a_result_the_tables_do_not_know_is_refused(self):
        self.s.write()
        self.assertEqual(self.s.add().returncode, 0)
        (self.s.runs / f"{RUN}.tsv").write_text("ptx-0001\tmaybe\tdevice_math-add.out\n")
        with self.assertRaises(SystemExit) as raised:
            self.s.read()
        self.assertIn("'maybe'", str(raised.exception))

    def test_a_run_marked_reported_is_read_without_outputs(self):
        (self.s.runs / "runs.tsv").write_text("20261222-gb10\t2026-12-22\tGB10\tbe\t7beea01d\treported\n")
        (self.s.runs / "20261222-gb10.tsv").write_text("ptx-0001\tpass\tdevice_math-add.out\n")
        (self.s.runs / "20261222-gb10.log").write_text("running device_math for ptx-0001\n0 of 1 failed\n")
        runs = self.s.read()
        self.assertTrue(runs[0]["reported"])
        self.assertEqual(runs[0]["outputs"], {})


if __name__ == "__main__":
    unittest.main()
