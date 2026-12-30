#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""One decision says what a run proves of a row, and every reader of it agrees.

device_runs.proof_states is the one function that decides the state of a row.  Four things read it: record_run.py (which rows are
promoted), the header check of coverage_test.py (device_runs.header_problem: which rows device_unproven_rows must list), the counts of the
README (device_runs.readme_problem) and the report that record_run.py prints (the line of the counts).  On a scratch repository with
one row in each state this test says what each state must be, and then that

  - the states are those (proven, reported, no-build, no-line, unknown-kit, changed, not-at-build, failed);
  - record_run.py promotes exactly the rows in the state proven, and no other;
  - the header that record_run.py writes passes the check of coverage_test.py, and a header that lists a proven row or leaves out an
    unproven one does not;
  - the line of counts that record_run.py prints is the line of the counts of the states, and a README without it is refused;
  - a row that is not proven cannot be verified: coverage_test.py refuses min_sm_verified for it (checked in the suite on the real tree).
usage: proof_agreement_test.py   (TMPDIR names the scratch directory)
"""
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("record_run_test", HERE / "record_run_test.py")
base = importlib.util.module_from_spec(SPEC)
sys.modules["record_run_test"] = base
SPEC.loader.exec_module(base)

DEVICE = base.DEVICE
HERMETIC = base.HERMETIC
PLACEHOLDER = base.PLACEHOLDER_BUILD
UNKNOWN_KIT = base.UNKNOWN_KIT
OUTPUTS = {"device_ptx": "device_ptx.out", "device_math add": "device_math-add.out"}


def spec(rows, kit, build, flags=""):
    """One run for one row: (row id, program line of the manifest or None, result, kit, build commit or None, reported)."""
    return rows, kit, build, flags


# row id -> (its manifest line, the program it runs, result, kit, build, reported)
def scenario(c1, c2):
    ptx, add = "device_ptx", "device_math add"
    return {
        "ptx-0101": ("ptx-0101 device_ptx", ptx, "pass", c2, c2, False, "proven"),
        "ptx-0102": ("ptx-0102 device_math add", add, "pass", c1, c1, False, "changed"),
        "ptx-0103": ("ptx-0103 device_ptx", ptx, "pass", c2, None, False, "no-build"),
        "ptx-0104": ("ptx-0104 device_ptx", ptx, "pass", c2, c2, True, "reported"),
        "ptx-0105": ("ptx-0105 device_ptx", ptx, "pass", UNKNOWN_KIT, c2, False, "unknown-kit"),
        "ptx-0106": (None, ptx, "pass", c2, c2, False, "no-line"),
        "ptx-0107": ("ptx-0107 device_ptx", ptx, "pass", c2, PLACEHOLDER, False, "not-at-build"),
        "ptx-0108": ("ptx-0108 device_ptx", ptx, "fail", c2, c2, False, "failed"),
    }


def write_manifest(tree, rows):
    manifest = [line for line, *_ in rows.values() if line]
    (tree / DEVICE / "device-cuda-rows.txt").write_text("\n".join(manifest) + "\n")


def write_world(tree, rows):
    """The runs (one for each row, in order of the dates) and the inventory of the scratch repository."""
    device = tree / DEVICE
    runs = device / "runs"
    shutil.rmtree(runs, ignore_errors=True)
    runs.mkdir()
    index = []
    for n, (row, (_line, program, result, kit, build, reported, _want)) in enumerate(sorted(rows.items())):
        run_id = f"r{n}"
        output = OUTPUTS[program]
        index.append("\t".join([run_id, f"2026-12-{10 + n:02d}", "GB10", f"be-{n}", kit] + (["reported"] if reported else [])))
        (runs / f"{run_id}.tsv").write_text(f"{row}\t{result}\t{output}\n")
        (runs / f"{run_id}.log").write_text(f"running {program.split()[0]} for {row}\n{1 if result == 'fail' else 0} of 1 failed\n")
        if build:
            (runs / f"{run_id}.build").write_text(f"commit\t{build}\n")
        if not reported:
            (runs / run_id).mkdir()
            (runs / run_id / output).write_text("it ran\nexit %d\n" % (1 if result == "fail" else 0))
    (runs / "runs.tsv").write_text("\n".join(index) + "\n")
    items = [{"record": "item", "id": row, "status": "covered-untested", "evidence": "Host side: a test of ours."} for row in sorted(rows)]
    items.append({"record": "item", "id": "ptx-0199", "status": "covered-untested", "evidence": "Host side: a test of ours."})
    header = {"record": "header", "device_unproven_rows": sorted(rows) + ["ptx-0199"]}
    path = tree / "inventory.jsonl"
    path.write_text("\n".join(json.dumps(r) for r in [header] + items))
    return path


def run_python(tree, code):
    done = subprocess.run([sys.executable, "-c", "import sys; sys.path.insert(0, %r); %s" % (str(tree / DEVICE), code)],
                          capture_output=True, text=True, env=HERMETIC, cwd=str(tree))
    if done.returncode:
        raise SystemExit("FAIL python: %s" % done.stderr.strip().splitlines()[-1:])
    return done.stdout


STATES_CODE = ("import json, device_runs; from pathlib import Path; runs = device_runs.read_runs(); "
               "s = device_runs.proof_states(Path(%r), Path(%r), runs); %s")


def states_of(tree):
    """row id -> its state, as device_runs.proof_states says."""
    return json.loads(run_python(tree, STATES_CODE % (str(tree), str(tree / DEVICE), "print(json.dumps({r: x for r, (x, d) in s.items()}))")))


def header_problem(tree, statuses, listed):
    """What device_runs.header_problem (the check of coverage_test.py) says of a header that lists these rows."""
    code = "print(json.dumps([device_runs.header_problem(json.loads(%r), json.loads(%r), s)]))" % (json.dumps(statuses), json.dumps(listed))
    return json.loads(run_python(tree, STATES_CODE % (str(tree), str(tree / DEVICE), code)))[0]


def counts_line(tree):
    code = "print(device_runs.counts_line(device_runs.count_states(s)))"
    return run_python(tree, STATES_CODE % (str(tree), str(tree / DEVICE), code)).strip()


def readme_verdicts(tree, text):
    """(a README that holds the line is fine, a README that does not is refused), as device_runs.readme_problem says."""
    code = "c = device_runs.count_states(s); print(device_runs.readme_problem(%r, c) is None, device_runs.readme_problem('nothing here', c) is None)" % text
    held, absent = run_python(tree, STATES_CODE % (str(tree), str(tree / DEVICE), code)).split()
    return held == "True", absent == "True"


def check_record(tree, path, want, expect):
    """record_run.py promotes exactly the rows in the state proven, and writes a header that the checker accepts."""
    done = subprocess.run([sys.executable, str(tree / DEVICE / "record_run.py"), str(path)], capture_output=True, text=True, cwd=str(tree),
                          env=HERMETIC)
    if done.returncode:
        raise SystemExit("FAIL record_run.py: %s" % done.stderr.strip())
    lines = [json.loads(line) for line in path.read_text().split("\n")]
    header, items = lines[0], {r["id"]: r for r in lines[1:]}
    statuses = {r: item["status"] for r, item in items.items()}
    promoted = {r for r, status in statuses.items() if status == "covered-tested"}
    expect(promoted == {r for r, s in want.items() if s == "proven"}, "record_run.py promotes exactly the rows in the state proven: %s" % sorted(promoted))
    listed = header["device_unproven_rows"]
    problem = header_problem(tree, statuses, listed)
    expect(problem is None, "the header that record_run.py wrote passes the check of coverage_test.py: %s" % problem)
    problem = header_problem(tree, statuses, listed + ["ptx-0101"])
    expect(problem is not None and "ptx-0101" in problem, "a header that lists a proven row is refused: %s" % problem)
    problem = header_problem(tree, statuses, [r for r in listed if r != "ptx-0102"])
    expect(problem is not None and "ptx-0102" in problem, "a header that leaves out an unproven row is refused: %s" % problem)
    return done.stdout


def check_counts(tree, report, expect):
    """The line of counts is the report's, the README's and the checker's: one line, and the states are counted apart."""
    line = counts_line(tree)
    expect(line in report.splitlines(), "the line of counts that record_run.py prints is the line of the counts of the states")
    expect("proven by a run of committed code 1;" in line and "failed 1." in line and "reported by an old run 1;" in line,
           "the line counts the states apart: %s" % line)
    held, absent = readme_verdicts(tree, "text " + line + " more")
    expect(held and not absent, "a README that holds the line passes, one that does not is refused")


def main():
    failures = []

    def expect(ok, what):
        print("%s %s" % ("ok  " if ok else "FAIL", what))
        if not ok:
            failures.append(what)

    scratch = tempfile.mkdtemp(prefix="proof-agreement.", dir=os.environ.get("TMPDIR"))
    try:
        tree, _first = base.make_tree(scratch, None)
        # the manifest is in the commit of the first kit, so that a line of it is not a change after a run
        write_manifest(tree, scenario("x", "y"))
        c1 = base.save(tree, "C1: the manifest")
        (tree / DEVICE / "device_math.c").write_text("two, changed\n")
        c2 = base.save(tree, "C2: a program changes")
        rows = scenario(c1, c2)
        path = write_world(tree, rows)
        want = {row: spec_[-1] for row, spec_ in rows.items()}
        got = states_of(tree)
        expect(got == want, "the states are those of the rows: %s" % ({r: s for r, s in got.items() if want.get(r) != s} or "all eight"))
        report = check_record(tree, path, want, expect)
        check_counts(tree, report, expect)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("proof_agreement_test: %s" % ("PASS" if not failures else "%d FAILED" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
