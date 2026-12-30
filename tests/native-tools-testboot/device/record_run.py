#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Write the card evidence of the runs in runs/ into the coverage inventory.

Usage: record_run.py [INVENTORY]   (default docs/coverage/native-cuda.jsonl of this tree)
A row the table of a run names with pass gets the sentence of the latest such
run in front of its host evidence; a row no table names loses a run sentence
it carried.  One status moves: a covered-untested row (a test of ours drives it,
no run proves it) that a table names with a pass is covered-tested and leaves
the header's device_unproven_rows, as the coverage report asks of evidence that
proves the row, but only when the kit commit of the run contains the last change
of the code the row names (the sources of its program, from build.sh, or the
device directory when the build is not a line of its own; and its line of
device-cuda-rows.txt).  A row changed after its run, or a run at a commit this
repository does not know, keeps its status; its evidence carries the run sentence
and a sentence that the code changed after it, and the output asks for a reviewed
promotion.  Every other status is the coverage tools' own.  record_run_test.py
checks the rule on a scratch repository.
"""
import importlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
device_runs = importlib.import_module("device_runs")

JSON_STYLES = ({}, {"ensure_ascii": False}, {"ensure_ascii": False, "separators": (",", ":")})


def dump_like(line, row):
    for style in JSON_STYLES:
        if json.dumps(json.loads(line), **style) == line:
            return json.dumps(row, **style)
    raise SystemExit("a line of the inventory is in no known json style")


STATUS_UNPROVEN = "covered-untested"
STATUS_PROVEN = "covered-tested"
UNPROVEN_LIST = "device_unproven_rows"


def record_item(row, text, stale=None):
    """The row after the runs: its evidence, and its status when the evidence proves it.  A run proves a row only when the kit commit
    of the run contains the last change of the code the row names; otherwise (stale is the commit the run does not contain, or the
    unknown commit) the evidence says so and the status stays: promoting it needs a review."""
    old = row.get("evidence")
    if text:
        row["evidence"] = device_runs.evidence_for(old, text, stale)
        if row["status"] == STATUS_UNPROVEN and not stale:
            row["status"] = STATUS_PROVEN
    elif old and device_runs.SENTENCE.match(old):
        row["evidence"] = device_runs.host_part(old) or None
    return row


def stale_changes(tree, runs):
    """row id -> the commit that changed the code of the row after its run (or the unknown commit), for the rows where there is one."""
    device_dir = Path(__file__).resolve().parent
    manifest = device_runs.manifest_lines(device_dir)
    stale = {}
    for row_id, (_text, kit) in runs.items():
        if row_id not in manifest:
            # no line (or no manifest at all): which code the run exercised for the row cannot be told, so nothing is compared and
            # nothing is promoted
            stale[row_id] = device_runs.NO_LINE
            continue
        changes = device_runs.row_changes(tree, device_dir, row_id, manifest)
        late = device_runs.change_after_run(tree, changes, kit)
        if late:
            stale[row_id] = late
    return stale


def run_state(tree):
    """The latest sentence of every row, and for each row the commit that changed its code after its run, or why it cannot be promoted: the
    rows of a run marked reported (its programs were not committed) prove nothing, so none is promoted."""
    all_runs = device_runs.read_runs()
    runs = device_runs.latest_runs(all_runs)
    sentences = {row_id: text for row_id, (text, _kit) in runs.items()}
    stale = stale_changes(tree, runs)
    for run in (run for run in all_runs if run.get("reported")):
        for row_id in run["rows"]:
            if row_id in runs and device_runs.sentence(run, row_id) == sentences.get(row_id):
                stale[row_id] = device_runs.REPORTED_ONLY
    return sentences, stale


def record_rows(lines, rows, sentences, stale):
    """Write the evidence into the lines of the rows; the ids of the rows whose status moved, and the number of rows changed."""
    proven, changed = set(), 0
    for index, row in enumerate(rows):
        if row is None or row.get("record") != "item":
            continue
        before = json.dumps(row, sort_keys=True)
        after = record_item(dict(row), sentences.get(row["id"]), stale.get(row["id"]))
        if json.dumps(after, sort_keys=True) == before:
            continue
        if after["status"] != row["status"]:
            proven.add(row["id"])
        lines[index] = dump_like(lines[index], after)
        changed += 1
    return proven, changed


def leave_unproven_list(lines, rows, proven):
    """The rows that moved to covered-tested leave the header's list of unproven rows."""
    header = rows[0]
    if proven and header.get("record") == "header":
        header[UNPROVEN_LIST] = [row_id for row_id in header[UNPROVEN_LIST] if row_id not in proven]
        lines[0] = dump_like(lines[0], header)


def say_why_not_promoted(row_id, why):
    """The sentence for a row whose run did not promote it (not for the rows of a reported run: they are counted once)."""
    if why == device_runs.NO_LINE:
        print(f"{row_id}: it has no line in device-cuda-rows.txt (or there is no manifest), so the code its run exercised cannot be "
              "told: not promoted, it needs a reviewed promotion")
    elif why == device_runs.UNKNOWN:
        print(f"{row_id}: the commit of its run is not in this repository, so the run cannot be compared: not promoted, "
              "it needs a reviewed promotion")
    else:
        print(f"{row_id}: the code changed after its run ({why}): not promoted, it needs a reviewed promotion")


def report(changed, proven, stale):
    print(f"{changed} rows changed, {len(proven)} moved to {STATUS_PROVEN}")
    reported_rows = [row_id for row_id, why in stale.items() if why == device_runs.REPORTED_ONLY]
    if reported_rows:
        print(f"{len(reported_rows)} rows are reported passes of a run whose programs were not committed: none is promoted")
    for row_id, why in sorted(stale.items()):
        if why != device_runs.REPORTED_ONLY:
            say_why_not_promoted(row_id, why)


def main(path):
    here = Path(__file__).resolve()
    tree = Path(device_runs.vcs(here.parent, "rev-parse", "--show-toplevel") or here.parents[3])
    sentences, stale = run_state(tree)
    lines = path.read_text().split("\n")
    rows = [json.loads(line) if line else None for line in lines]
    proven, changed = record_rows(lines, rows, sentences, stale)
    leave_unproven_list(lines, rows, proven)
    path.write_text("\n".join(lines))
    report(changed, proven, stale)


if __name__ == "__main__":
    here = Path(__file__).resolve()
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[3] / "docs/coverage/native-cuda.jsonl")
