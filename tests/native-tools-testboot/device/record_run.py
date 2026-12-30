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
proves the row.  Every other status is the coverage tools' own.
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


def record_item(row, text):
    """The row after the runs: its evidence, and its status when the evidence proves it."""
    old = row.get("evidence")
    if text:
        row["evidence"] = device_runs.evidence_for(old, text)
        if row["status"] == STATUS_UNPROVEN:
            row["status"] = STATUS_PROVEN
    elif old and device_runs.SENTENCE.match(old):
        row["evidence"] = device_runs.host_part(old) or None
    return row


def main(path):
    sentences = device_runs.latest_sentences(device_runs.read_runs())
    lines = path.read_text().split("\n")
    rows = [json.loads(line) if line else None for line in lines]
    proven = set()
    changed = 0
    for index, row in enumerate(rows):
        if row is None or row.get("record") != "item":
            continue
        before = json.dumps(row, sort_keys=True)
        after = record_item(dict(row), sentences.get(row["id"]))
        if json.dumps(after, sort_keys=True) != before:
            if after["status"] != row["status"]:
                proven.add(row["id"])
            lines[index] = dump_like(lines[index], after)
            changed += 1
    header = rows[0]
    if proven and header.get("record") == "header":
        header[UNPROVEN_LIST] = [row_id for row_id in header[UNPROVEN_LIST] if row_id not in proven]
        lines[0] = dump_like(lines[0], header)
    path.write_text("\n".join(lines))
    print(f"{changed} rows changed, {len(proven)} moved to {STATUS_PROVEN}")


if __name__ == "__main__":
    here = Path(__file__).resolve()
    main(Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[3] / "docs/coverage/native-cuda.jsonl")
