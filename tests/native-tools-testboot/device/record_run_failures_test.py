#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""What record_run.py does with a run in which rows fail, a run that ended early, and a pass that a later run takes back.

A run is recorded whole (add_run.py): the failures of a run are as much a part of the tree as its passes.  Only a passed row with its
output and a matching record of its build promotes anything; a failed row takes back the promotion that an older run gave to the same
row on the same card (the card field of runs.tsv is the card generation), and the report names both runs; a failure on another card
takes back nothing and is still said in the evidence.  The cases, on a scratch repository:

  failure   a run with one failed row: the other row is promoted, the failed one is not and says it failed
  taken     a pass, then a later run on the same card in which the row fails: the row goes back to covered-untested and to the header's
            list, the evidence names the failure and the pass it took back, and the output names both runs
  othercard the same failure on another card takes nothing back, and the evidence has both sentences
  again     the row passes again on that card: it is promoted again, and the evidence says only that pass
  incomplete a run that ended while a row ran: the rows it passed are promoted, the row that was running is not, the rows it did
            not reach are not touched
  skipped   a run that skipped or did not reach a row says nothing about it

usage: record_run_failures_test.py   (TMPDIR names the scratch directory)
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

DEVICE, HERMETIC = base.DEVICE, base.HERMETIC
ONE, TWO = base.ROW_ONE, base.ROW_TWO
OUTPUT = {ONE: "device_ptx.out", TWO: "device_math-add.out"}


def write_runs(tree, specs):
    """runs/ for the runs of specs, in order: each (id, date, card, boot, kit, {row: result}, incomplete row or None)."""
    runs = tree / DEVICE / "runs"
    shutil.rmtree(runs, ignore_errors=True)
    runs.mkdir()
    index = []
    for run_id, date, card, boot, kit, results, incomplete in specs:
        index.append("\t".join([run_id, date, card, boot, kit] + ([f"incomplete={incomplete}"] if incomplete else [])))
        (runs / run_id).mkdir()
        lines, log = [], []
        for row, result in results.items():
            output = OUTPUT[row] if result in ("pass", "fail") else "-"
            lines.append(f"{row}\t{result}\t{output}")
            if result in ("pass", "fail", "interrupted"):
                log.append(f"running {OUTPUT[row].split('-')[0].removesuffix('.out')} for {row}")
            if result in ("pass", "fail"):
                (runs / run_id / output).write_text("it ran\nexit %d\n" % (0 if result == "pass" else 1))
        failed = sum(1 for result in results.values() if result == "fail")
        (runs / f"{run_id}.tsv").write_text("\n".join(lines) + "\n")
        (runs / f"{run_id}.log").write_text("\n".join(log + ([] if incomplete else [f"{failed} of {len(results)} failed"])) + "\n")
        (runs / f"{run_id}.build").write_text(f"commit\t{kit}\n")
    (runs / "runs.tsv").write_text("\n".join(index) + "\n")


def inventory_path(tree):
    return tree / "inventory.jsonl"


def new_inventory(tree):
    rows = [{"record": "header", "device_unproven_rows": [ONE, TWO]}]
    rows += [{"record": "item", "id": row, "status": "covered-untested", "min_sm_verified": True,
             "evidence": "Host side: a test of ours."} for row in (ONE, TWO)]
    inventory_path(tree).write_text("\n".join(json.dumps(row) for row in rows))


def record(tree):
    """record_run.py on the inventory as it is (the promotions of the runs before are in it): (the rows, the header, the output)."""
    done = subprocess.run([sys.executable, str(tree / DEVICE / "record_run.py"), str(inventory_path(tree))], capture_output=True,
                          text=True, cwd=str(tree), env=HERMETIC)
    if done.returncode:
        raise SystemExit("FAIL record_run.py: %s" % done.stderr.strip())
    lines = [json.loads(line) for line in inventory_path(tree).read_text().split("\n")]
    return {r["id"]: r for r in lines if r.get("record") == "item"}, lines[0], done.stdout


def run_a(card="GB10", results=None, run_id="a", date="2026-12-20", incomplete=None):
    return (run_id, date, card, f"be-{run_id}", "KIT", results or {ONE: "pass", TWO: "pass"}, incomplete)


def case_failure(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit, results={ONE: "pass", TWO: "fail"})])
    items, header, out = record(tree)
    expect(items[ONE]["status"] == "covered-tested", "failure: the row that passed is promoted")
    expect(items[TWO]["status"] == "covered-untested" and "FAILED" in items[TWO]["evidence"],
           "failure: the row that failed is not, and its evidence says it failed")
    expect(TWO in header["device_unproven_rows"] and ONE not in header["device_unproven_rows"], "failure: the header lists the failed row only")


def spec(kit, **what):
    first = run_a(**what)
    return first[:4] + (kit,) + first[5:]


def case_taken(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit)])
    items, header, _ = record(tree)
    expect(all(items[row]["status"] == "covered-tested" for row in (ONE, TWO)), "taken: a pass promotes both rows")
    write_runs(tree, [spec(kit), spec(kit, run_id="b", date="2026-12-21", results={ONE: "fail", TWO: "pass"})])
    items, header, out = record(tree)
    evidence = items[ONE]["evidence"]
    expect(items[ONE]["status"] == "covered-untested" and ONE in header["device_unproven_rows"],
           "taken: a failure on the same card takes the promotion back, and the row is on the header's list again")
    expect("FAILED" in evidence and "passed" in evidence and "was taken back" in evidence and "be-b" in evidence and "be-a" in evidence,
           "taken: its evidence names the failure, the pass it took back, and both runs")
    expect("failed in b after it passed in a on GB10" in out, "taken: the output names both runs")
    expect(items[ONE]["min_sm_verified"] is False and items[TWO]["min_sm_verified"] is True,
           "taken: the row that went back is no longer min_sm_verified (the checker refuses it for a row no run proves), the other keeps it")
    expect(items[TWO]["status"] == "covered-tested" and "FAILED" not in items[TWO]["evidence"], "taken: the row that passed again is kept")


def inventory_text(tree):
    return inventory_path(tree).read_text()


def case_not_promoted(tree, kit, expect):
    """A row whose status came from the host checks (no run promoted it) and which a run failed is never demoted, however often the tool runs;
    and the tool run again changes nothing, here and after a promotion that a failure takes back."""
    new_inventory(tree)
    lines = [json.loads(line) for line in inventory_text(tree).split("\n")]
    lines[1]["status"] = "covered-tested"
    lines[0]["device_unproven_rows"] = [TWO]
    inventory_path(tree).write_text("\n".join(json.dumps(row) for row in lines))
    write_runs(tree, [spec(kit, results={ONE: "fail", TWO: "pass"})])
    items, header, _ = record(tree)
    after_first = inventory_text(tree)
    expect(items[ONE]["status"] == "covered-tested", "not promoted: a row that no run promoted keeps its status after a failure")
    items, header, _ = record(tree)
    expect(items[ONE]["status"] == "covered-tested" and inventory_text(tree) == after_first,
           "not promoted: the tool run again demotes nothing and changes nothing")


def case_twice(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit), spec(kit, run_id="b", date="2026-12-21", results={ONE: "fail", TWO: "pass"})])
    record(tree)
    first = inventory_text(tree)
    items, header, _ = record(tree)
    expect(inventory_text(tree) == first and items[ONE]["status"] == "covered-untested" and items[TWO]["status"] == "covered-tested",
           "twice: after a pass and a failure the tool run again changes nothing")


def case_other_card(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit), spec(kit, card="RTX3060", run_id="c", date="2026-12-21", results={ONE: "pass", TWO: "fail"})])
    items, header, out = record(tree)
    expect(items[TWO]["status"] == "covered-tested", "othercard: a failure on another card takes back nothing")
    expect("FAILED" in items[TWO]["evidence"] and "RTX3060" in items[TWO]["evidence"] and "passed" in items[TWO]["evidence"] and
           "was taken back" not in items[TWO]["evidence"], "othercard: the evidence has the pass and the failure, and no pass taken back")
    expect("failed" not in out or "taken back" not in out, "othercard: the output takes nothing back")


def case_again(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit), spec(kit, run_id="b", date="2026-12-21", results={ONE: "fail", TWO: "pass"}),
                      spec(kit, run_id="d", date="2026-12-22")])
    items, header, _ = record(tree)
    expect(items[ONE]["status"] == "covered-tested" and "FAILED" not in items[ONE]["evidence"] and ONE not in header["device_unproven_rows"],
           "again: a row that passes again on that card is promoted again, and says only that pass")


def case_incomplete(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit, results={ONE: "pass", TWO: "interrupted", base.ROW_NOLINE: "notreached"}, incomplete=TWO)])
    items, header, _ = record(tree)
    expect(items[ONE]["status"] == "covered-tested", "incomplete: the row the run passed is promoted")
    expect(items[TWO]["status"] == "covered-untested" and "was running when the run ended" in items[TWO]["evidence"],
           "incomplete: the row that was running is not, and its evidence says the run ended while it ran")


def case_skipped(tree, kit, expect):
    new_inventory(tree)
    write_runs(tree, [spec(kit, results={ONE: "pass", TWO: "skipped"})])
    items, _, _ = record(tree)
    expect(items[TWO]["status"] == "covered-untested" and items[TWO]["evidence"] == "Host side: a test of ours.",
           "skipped: a run that skipped a row says nothing about it")


def main():
    failures = []

    def expect(ok, what):
        print("%s %s" % ("ok  " if ok else "FAIL", what))
        if not ok:
            failures.append(what)

    scratch = tempfile.mkdtemp(prefix="record-run-failures.", dir=os.environ.get("TMPDIR"))
    try:
        tree, kit = base.make_tree(scratch, None)
        for case in (case_failure, case_taken, case_not_promoted, case_twice, case_other_card, case_again, case_incomplete, case_skipped):
            case(tree, kit, expect)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("record_run_failures_test: %s" % ("PASS" if not failures else "%d FAILED" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
