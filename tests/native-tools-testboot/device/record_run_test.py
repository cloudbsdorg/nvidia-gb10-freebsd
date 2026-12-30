#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Check that record_run.py promotes a row only on a run that contains the last change of the code the row names.

Makes a small repository (in the scratch directory) with the two scripts, a build.sh, a manifest, two programs, one run recorded at the
kit commit C1 and an inventory with two covered-untested rows, then changes the source of one program (C2) and records.  The cases:

  stale     the run is C1, the source of the program of row 2 changed in C2: row 1 is promoted, row 2 is not, its evidence says so,
            and the output asks for a reviewed promotion
  fresh     the run is C2: both rows are promoted (the control: the promotion still happens when the run contains the change)
  unknown   the run names a kit commit the repository does not know: neither is promoted
  manifest  the line of a row in device-cuda-rows.txt changed after the run: that row is not promoted either

usage: record_run_test.py   (TMPDIR names the scratch directory)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEVICE = Path("tests/native-tools-testboot/device")
ROW_ONE, ROW_TWO, ROW_NOLINE = "ptx-0001", "ptx-0002", "ptx-0003"
PROMOTABLE = (ROW_ONE, ROW_TWO)
UNKNOWN_KIT = "0" * 40


# The scratch repository is hermetic: it reads none of the global or system configuration of the user (hooks, templates, signing).
HERMETIC = dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_SYSTEM="/dev/null", GIT_CONFIG_NOSYSTEM="1")


def run(tree, *args, check=True):
    done = subprocess.run(["git", "-C", str(tree), "-c", "user.name=t", "-c", "user.email=t@example.org", *args], capture_output=True,
                          text=True, env=HERMETIC)
    if check and done.returncode:
        raise SystemExit("FAIL git %s: %s" % (" ".join(args), done.stderr.strip()))
    return done.stdout.strip()


def save(tree, message):
    run(tree, "add", "-A")
    run(tree, "commit", "-q", "-m", message)
    return run(tree, "rev-parse", "HEAD")


def make_tree(root, kit_at):
    """The repository with the first commit; returns (tree, C1).  The run table names kit_at once C2 exists, so it is written later."""
    tree = Path(root)
    device = tree / DEVICE
    (device / "runs").mkdir(parents=True)
    for name in ("record_run.py", "device_runs.py"):
        shutil.copy(HERE / name, device / name)
    (device / "build.sh").write_text('build ptx "$source_dir/device_ptx.c"\nbuild math "$source_dir/device_math.c"\n')
    (device / "device_ptx.c").write_text("one\n")
    (device / "device_math.c").write_text("two\n")
    (device / "device-cuda-rows.txt").write_text("%s device_ptx\n%s device_math add\n" % (ROW_ONE, ROW_TWO))
    run(tree, "init", "-q", "--template=", ".")
    return tree, save(tree, "C1")


def counts(tree):
    """The counts of the states of the rows, as device_runs.count_states says for the scratch repository."""
    code = ("import sys; sys.path.insert(0, %r); import device_runs, json; from pathlib import Path; "
            "print(json.dumps(device_runs.count_states(device_runs.proof_states(Path(%r), Path(%r), device_runs.read_runs()))))" % (
                str(tree / DEVICE), str(tree), str(tree / DEVICE)))
    done = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, env=HERMETIC)
    if done.returncode:
        raise SystemExit("FAIL proof_states: %s" % done.stderr.strip().splitlines()[-1:])
    return json.loads(done.stdout)


def states_are(tree, **wanted):
    """Whether the rows are in exactly the states given (name=count, the rest zero)."""
    got = counts(tree)
    return got == {state: wanted.get(state.replace("-", "_"), 0) for state in got}


DEFAULT_BUILD = None
PLACEHOLDER_BUILD = "1" * 40  # a full commit that this repository does not hold


def write_run(tree, kit, reported=False, build=DEFAULT_BUILD):
    """The run t1 of the scratch repository.  build is the full commit its record names (a record that is not in the repository by
    default), a text that is not a full commit, or False for a run that kept no record of its build."""
    runs = tree / DEVICE / "runs"
    record = runs / "t1.build"
    if build == DEFAULT_BUILD:
        build = kit  # the programs were built from the commit of the kit, as a run of committed code is
    if build:
        record.write_text("commit\t%s\n%s\tdevice_math\n" % (build, "0" * 64))
    elif record.exists():
        record.unlink()
    (runs / "runs.tsv").write_text("t1\t2026-12-22\tGB10\tbe-1\t%s%s\n" % (kit, "\treported" if reported else ""))
    (runs / "t1.tsv").write_text("%s\tpass\tdevice_ptx.out\n%s\tpass\tdevice_math-add.out\n%s\tpass\tdevice_ptx.out\n"
                                 % (ROW_ONE, ROW_TWO, ROW_NOLINE))
    (runs / "t1.log").write_text("running device_ptx for %s\nrunning device_math for %s\nrunning device_ptx for %s\n0 of 3 failed\n"
                                 % (ROW_ONE, ROW_TWO, ROW_NOLINE))
    # the outputs a run keeps (runs/ID/NAME, ending with the kit's "exit N" line); a run marked reported has none
    (runs / "t1").mkdir(exist_ok=True)
    for name in ("device_ptx.out", "device_math-add.out"):
        (runs / "t1" / name).write_text("it ran\nexit 0\n")


def write_inventory(tree):
    rows = [{"record": "header", "device_unproven_rows": [ROW_ONE, ROW_TWO, ROW_NOLINE]}]
    rows += [{"record": "item", "id": row, "status": "covered-untested", "evidence": "Host side: a test of ours."}
             for row in (ROW_ONE, ROW_TWO, ROW_NOLINE)]
    path = tree / "inventory.jsonl"
    path.write_text("\n".join(json.dumps(row) for row in rows))
    return path


def record(tree):
    path = write_inventory(tree)
    done = subprocess.run([sys.executable, str(tree / DEVICE / "record_run.py"), str(path)], capture_output=True, text=True,
                          cwd=str(tree), env=HERMETIC)
    if done.returncode:
        raise SystemExit("FAIL record_run.py: %s" % done.stderr.strip())
    items = {r["id"]: r for r in (json.loads(line) for line in path.read_text().split("\n")) if r.get("record") == "item"}
    return items, done.stdout


def expect(failures, ok, what):
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        failures.append(what)


def case_stale(failures, tree, c1, c2):
    write_run(tree, c1)
    items, out = record(tree)
    expect(failures, items[ROW_ONE]["status"] == "covered-tested", "stale: a row whose code did not change is promoted")
    expect(failures, items[ROW_TWO]["status"] == "covered-untested", "stale: a row whose code changed after the run is not promoted")
    expect(failures, "changed after that run (%s)" % c2[:8] in items[ROW_TWO]["evidence"],
           "stale: its evidence says the code changed after the run, and names the commit")
    expect(failures, "passed" in items[ROW_TWO]["evidence"], "stale: its evidence still carries the sentence of the run")
    expect(failures, "needs a reviewed promotion" in out and ROW_TWO in out, "stale: the output asks for a reviewed promotion")


def case_fresh(failures, tree, c2):
    write_run(tree, c2)
    items, out = record(tree)
    expect(failures, all(items[row]["status"] == "covered-tested" for row in PROMOTABLE),
           "fresh: a run that contains the change promotes both rows")
    expect(failures, all("kit commit %s" % c2[:8] in items[row]["evidence"] for row in PROMOTABLE),
           "fresh: the evidence of each promoted row shows the kit commit of the run, so a reader sees which tree was proven")
    expect(failures, "changed after that run" not in items[ROW_TWO]["evidence"], "fresh: no stale sentence")
    # a row the table names that has no line in the manifest: the code the run exercised cannot be told, so it is not promoted
    expect(failures, items[ROW_NOLINE]["status"] == "covered-untested", "noline: a row with no line in the manifest is not promoted")
    expect(failures, "has no line in device-cuda-rows.txt" in items[ROW_NOLINE]["evidence"] and "passed" in items[ROW_NOLINE]["evidence"],
           "noline: its evidence says so and keeps the sentence of the run")
    expect(failures, "changed after that run" not in items[ROW_NOLINE]["evidence"], "noline: and does not say the code changed")
    expect(failures, ROW_NOLINE in out and "no line in device-cuda-rows.txt" in out and "needs a reviewed promotion" in out,
           "noline: the output asks for a reviewed promotion and says why")


def case_no_manifest(failures, tree, c2):
    """No manifest at all: no row has a line, so nothing is promoted."""
    manifest = tree / DEVICE / "device-cuda-rows.txt"
    saved = manifest.read_text()
    manifest.unlink()
    write_run(tree, c2)
    items, out = record(tree)
    expect(failures, all(i["status"] == "covered-untested" for i in items.values()), "nomanifest: with no manifest nothing is promoted")
    expect(failures, all("has no line in device-cuda-rows.txt" in i["evidence"] for i in items.values()),
           "nomanifest: every row says it has no line")
    manifest.write_text(saved)


def case_unknown(failures, tree):
    write_run(tree, UNKNOWN_KIT)
    items, out = record(tree)
    expect(failures, all(i["status"] == "covered-untested" for i in items.values()),
           "unknown: a run at a commit the repository does not know promotes nothing")
    expect(failures, "not in this repository, so the run cannot be compared" in items[ROW_ONE]["evidence"],
           "unknown: the evidence says the run cannot be compared")
    expect(failures, "changed after that run" not in items[ROW_ONE]["evidence"],
           "unknown: and does not say the code changed (that is not known)")
    expect(failures, "cannot be compared" in out and "needs a reviewed promotion" in out, "unknown: the output says so too")


def case_no_build(failures, tree, c2):
    """A run that kept no record of its build: which code ran is not known, so none of its rows is promoted."""
    write_run(tree, c2, build=False)
    expect(failures, states_are(tree, no_build=3), "counts: a run that kept no record of its build is in the state no-build for all 3 rows: %s" % (counts(tree),))
    items, out = record(tree)
    expect(failures, all(i["status"] == "covered-untested" for i in items.values()) and
           all("kept no record of its build" in i["evidence"] for i in items.values()),
           "nobuild: a run that kept no record of its build promotes none of its rows, and every row says so")
    expect(failures, "kept no record of its build" in out and "needs a reviewed promotion" in out, "nobuild: the output says so too")


def case_counts(failures, tree, c2):
    """A run of committed code proves the rows that have a line there; a run marked reported proves none, and promotes none."""
    write_run(tree, c2, build=c2)
    expect(failures, states_are(tree, proven=2, no_line=1), "counts: a run of committed code proves the 2 rows that have a line: %s" % (counts(tree),))
    write_run(tree, c2, build=PLACEHOLDER_BUILD)
    expect(failures, states_are(tree, not_at_build=2, no_line=1),
           "counts: programs built from a commit that lacks the rows prove none (state not-at-build): %s" % (counts(tree),))
    write_run(tree, c2, build="abc123")
    expect(failures, states_are(tree, no_build=3), "counts: a record that does not name a full commit is no record of the build")
    write_run(tree, c2, reported=True, build=c2)
    expect(failures, states_are(tree, reported=3), "counts: the same run marked reported proves none: %s" % (counts(tree),))
    items, out = record(tree)
    expect(failures, all(i["status"] == "covered-untested" for i in items.values()),
           "reported: a run marked reported promotes none of its rows")
    expect(failures, all("Reported by an old run" in i["evidence"] and "a new run is needed" in i["evidence"] for i in items.values()),
           "reported: every row says it is reported by an old run and needs a new run")
    expect(failures, all("kit commit %s" % c2[:8] in i["evidence"] for i in items.values()), "reported: the evidence still names the kit commit")
    expect(failures, "reported by an old run 3" in out and "proven by a run of committed code 0" in out,
           "reported: the output says the counts of the states")
    write_run(tree, UNKNOWN_KIT)
    expect(failures, states_are(tree, unknown_kit=2, no_line=1), "counts: a run at a commit the repository does not know proves none: %s" % (counts(tree),))


def case_manifest_change(failures, tree, c2):
    (tree / DEVICE / "device-cuda-rows.txt").write_text("%s device_ptx extra\n%s device_math add\n" % (ROW_ONE, ROW_TWO))
    c3 = save(tree, "C3")
    write_run(tree, c2)
    items, out = record(tree)
    expect(failures, items[ROW_ONE]["status"] == "covered-untested" and "changed after that run (%s)" % c3[:8] in items[ROW_ONE]["evidence"],
           "manifest: a change of the line of the row after the run keeps it from being promoted")
    expect(failures, items[ROW_TWO]["status"] == "covered-tested", "manifest: the other row is promoted")


def main():
    failures = []
    scratch = tempfile.mkdtemp(prefix="record-run-test.", dir=os.environ.get("TMPDIR"))
    try:
        tree, c1 = make_tree(scratch, None)
        (tree / DEVICE / "device_math.c").write_text("two, changed\n")
        c2 = save(tree, "C2")
        case_stale(failures, tree, c1, c2)
        case_fresh(failures, tree, c2)
        case_no_manifest(failures, tree, c2)
        case_unknown(failures, tree)
        case_no_build(failures, tree, c2)
        case_counts(failures, tree, c2)
        write_run(tree, c2)
        case_manifest_change(failures, tree, c2)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("record_run_test: %s" % ("PASS" if not failures else "%d FAILED" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
