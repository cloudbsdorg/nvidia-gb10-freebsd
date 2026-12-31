#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Write the card evidence of the runs in runs/ into the coverage inventory.

Usage: record_run.py [INVENTORY]   (default docs/coverage/native-cuda.jsonl of this tree)
A row the table of a run names with a pass or a failure gets the sentences of the latest runs in front of its host evidence; a row no
table names loses a run sentence it carried.  The state of a row, and with it whether a run proves it, is decided in one place
(device_runs.proof_states, the same that coverage_test.py reads): a pass proves a row only when the run is not marked reported, kept
the record of its build, the row has a line in the manifest, the repository knows the kit commit and that commit holds the last change
of the code the row names, and the commit the programs were built from holds the row's line and the build script.  One status moves
up: a covered-untested row in the state proven becomes covered-tested and leaves the header's device_unproven_rows.  One moves down:
a row some run promoted, whose latest word on every card is now a failure, goes back to covered-untested and onto the list.  The
sentence that a row carries for any other state is made from the state, and the output says it once for each row.  record_run_test.py
and record_run_failures_test.py check the rules on a scratch repository; proof_agreement_test.py checks that this tool, coverage_test.py
and the counts of the README read the same states.
"""
import importlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
device_runs = importlib.import_module("device_runs")

JSON_STYLES = ({}, {"ensure_ascii": False}, {"ensure_ascii": False, "separators": (",", ":")})


STATUS_UNPROVEN = "covered-untested"
STATUS_PROVEN = "covered-tested"
UNPROVEN_LIST = "device_unproven_rows"


def dump_like(line, row):
    for style in JSON_STYLES:
        if json.dumps(json.loads(line), **style) == line:
            return json.dumps(row, **style)
    raise SystemExit("a line of the inventory is in no known json style")


def record_item(row, text, state=None, detail=None, taken_back=False):
    """The row after the runs: its evidence, and its status when the state moves it.  A row in the state proven is promoted; a row
    that a run PROMOTED (the pass that a later failure on the same card takes back was itself proven) goes back; a row that no run
    promoted keeps its status whatever the failures, and every other state keeps the status and says in the evidence why the run does
    not cover the row.  The tool run twice changes nothing."""
    old = row.get("evidence")
    if text:
        row["evidence"] = device_runs.evidence_for(old, text, state, detail)
        if row["status"] == STATUS_UNPROVEN and state == device_runs.PROVEN:
            row["status"] = STATUS_PROVEN
        elif row["status"] == STATUS_PROVEN and state == device_runs.FAILED and taken_back:
            row["status"] = STATUS_UNPROVEN
            row["min_sm_verified"] = False
    elif old and device_runs.SENTENCE.match(old):
        row["evidence"] = device_runs.host_part(old) or None
    return row


def run_state(tree):
    """(the sentences of the runs about each row, the state of each row, the failures of each row)."""
    runs = device_runs.read_runs()
    device_dir = Path(__file__).resolve().parent
    return (device_runs.latest_sentences(runs), device_runs.proof_states(tree, device_dir, runs), device_runs.failure_history(runs),
            device_runs.taken_back(tree, device_dir, runs))


def record_rows(lines, rows, sentences, states, taken_back=frozenset()):
    """Write the evidence into the lines of the rows; the ids of the rows that moved to covered-tested, those that went back to
    covered-untested, and the number of rows changed."""
    proven, demoted, changed = set(), set(), 0
    for index, row in enumerate(rows):
        if row is None or row.get("record") != "item":
            continue
        before = json.dumps(row, sort_keys=True)
        state, detail = states.get(row["id"], (None, None))
        after = record_item(dict(row), sentences.get(row["id"]), state, detail, row["id"] in taken_back)
        if json.dumps(after, sort_keys=True) == before:
            continue
        if after["status"] != row["status"]:
            (proven if after["status"] == STATUS_PROVEN else demoted).add(row["id"])
        lines[index] = dump_like(lines[index], after)
        changed += 1
    return proven, demoted, changed


def leave_unproven_list(lines, rows, proven, demoted):
    """The rows that moved to covered-tested leave the header's list of unproven rows, and those that went back join it."""
    header = rows[0]
    if (proven or demoted) and header.get("record") == "header":
        listed = [row_id for row_id in header[UNPROVEN_LIST] if row_id not in proven]
        header[UNPROVEN_LIST] = listed + sorted(demoted - set(listed))
        lines[0] = dump_like(lines[0], header)


def say_failure(row_id, history):
    """A row some run failed, with the runs that name it: on each card the failing run and the pass it took back."""
    for card, failing, passing in history:
        if passing:
            print(f"{row_id}: failed in {failing} after it passed in {passing} on {card}: the pass is taken back")
        else:
            print(f"{row_id}: failed in {failing} on {card}")


def report(changed, proven, demoted, states, failures):
    """The output: what changed, the counts of the states (the line of the README), and for each row a state that stops it being proven
    the sentence of that state."""
    print(f"{changed} rows changed, {len(proven)} moved to {STATUS_PROVEN}, {len(demoted)} went back to {STATUS_UNPROVEN}")
    print(device_runs.counts_line(device_runs.count_states(states)))
    for row_id, history in sorted(failures.items()):
        say_failure(row_id, history)
    for row_id, (state, detail) in sorted(states.items()):
        if state in device_runs.STATE_REPORTS:
            print(f"{row_id}: {device_runs.STATE_REPORTS[state] % ((detail,) if state == device_runs.CHANGED else ())}: not promoted, "
                  "it needs a reviewed promotion")


def main(path):
    here = Path(__file__).resolve()
    tree = Path(device_runs.vcs(here.parent, "rev-parse", "--show-toplevel") or here.parents[3])
    sentences, states, failures, taken_back = run_state(tree)
    lines = path.read_text().split("\n")
    rows = [json.loads(line) if line else None for line in lines]
    proven, demoted, changed = record_rows(lines, rows, sentences, states, taken_back)
    leave_unproven_list(lines, rows, proven, demoted)
    path.write_text("\n".join(lines))
    report(changed, proven, demoted, states, failures)


if __name__ == "__main__":
    here = Path(__file__).resolve()
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[3] / "docs/coverage/native-cuda.jsonl")
