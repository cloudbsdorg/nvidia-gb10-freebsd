#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Check that the card evidence of the coverage inventory is exactly what the tables of the recorded runs say.

A row has the evidence of a run when the table of that run (runs/ID.tsv) names its row id with a pass,
with the date, the card and the kit commit of the run in the sentence.  A row no table names has none,
and no row has it because another row ran.  The manifest (device-cuda-rows.txt) lists the programs; a row
of it that no run recorded yet is in `pending` and stays red (not run) until a run records it.
"""
import importlib
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
device_runs = importlib.import_module("device_runs")

root = Path(__file__).resolve().parents[3]
inventory = root / "docs/coverage/native-cuda.jsonl"
areas = {"driver_api", "runtime_api", "cublas", "cublas_types", "ptx", "arch_matrix"}
# Rows with a device program in the manifest that no run has recorded: they are red
# (not run) until a run runs them and its table names them.
pending = {
    "ptx-0004", "ptx-0008", "ptx-0019", "ptx-0023", "ptx-0058", "ptx-0110",
    "ptx-0115", "ptx-0121", "ptx-0123", "ptx-0125", "ptx-0153", "ptx-0154",
    "ptx-0223", "ptx-0224",
    # the CPU and the GPU on one memory: a counter with atom.sys, a flag with
    # st.release and ld.acquire (device_math_coherence.c)
    "ptx-0117", "ptx-0072", "ptx-0076",
    # the resident blocks per multiprocessor of compute capability 12.x: 24 or 32
    # (occupancy_blocks.c); a question, not a row of the inventory, with an id of the
    # form the manifest guard takes (guard_device_manifest)
    "gb20x_blocks_per_sm-0001",
}

runs = device_runs.read_runs()
sentences = device_runs.latest_sentences(runs)
RUNNING = re.compile(r"^running (\S+) for (\S+)$")
FINAL = re.compile(r"^(\d+) of (\d+) failed")
for run in runs:
    # the log of a run backs its table: it ends with "0 of N failed", N the rows of the table, and
    # every "running PROGRAM for ROW" names a row of the table that passed with that program's output
    final = FINAL.match(run["log"][-1]) if run["log"] else None
    if final is None or final.group(1) != "0" or int(final.group(2)) != len(run["rows"]):
        sys.exit(f"{run['id']}: the log does not end with '0 of {len(run['rows'])} failed': "
                 f"{run['log'][-1:] or 'empty'}")
    logged = set()
    for entry in run["log"][:-1]:
        seen = RUNNING.match(entry)
        if seen is None:
            sys.exit(f"{run['id']}: a line of the log that is no run of a row: {entry}")
        program, row_id = seen.groups()
        result, output = run["rows"].get(row_id, (None, ""))
        if result not in (device_runs.RESULT_PASS, device_runs.RESULT_EXCLUDED) or output.split("-")[0].removesuffix(".out") != program:
            sys.exit(f"{run['id']}: the log runs {program} for {row_id}, the table says {result} {output}")
        logged.add(output)
    # and every program output the table names was run: the log names one row for each
    missing = sorted({out for res, out in run["rows"].values() if res == device_runs.RESULT_PASS} - logged)
    if missing:
        sys.exit(f"{run['id']}: the table names outputs that the log never ran: {missing}")
rows = {}
with inventory.open() as source:
    for row in map(json.loads, source):
        if row.get("record") == "item":
            rows[row["id"]] = row

# a pass reported by an old run, whose programs were not committed, proves nothing: the row stays on the list of unproven rows with its
# reported sentence
proving = device_runs.proving_rows(runs)
# the header lists the covered-untested rows no run proves: none of them carries the evidence of a run that proves it
header = json.loads(inventory.read_text().splitlines()[0])
for row_id in header.get("device_unproven_rows", []):
    row = rows.get(row_id)
    if row is None or row["status"] != "covered-untested" or row_id in proving:
        sys.exit(f"{row_id}: listed in device_unproven_rows, and it is not a covered-untested row without the evidence of a run that proves it")
# and the list is complete: every covered-untested row without the evidence of a run is on it
unproven_now = {row_id for row_id, row in rows.items() if row["status"] == "covered-untested" and row_id not in proving}
if unproven_now != set(header.get("device_unproven_rows", [])):
    sys.exit(f"device_unproven_rows lacks {sorted(unproven_now - set(header.get('device_unproven_rows', [])))}"),
claimed = {row_id for row_id, row in rows.items() if device_runs.SENTENCE.match(row.get("evidence") or "")}
if claimed != sentences.keys():
    sys.exit(f"card evidence without a table that names the row: {sorted(claimed - sentences.keys())}; "
             f"rows a table names without the evidence: {sorted(sentences.keys() - claimed)}")
for row_id, text in sentences.items():
    row = rows.get(row_id)
    if row is None or row["area"] not in areas:
        sys.exit(f"{row_id}: a table names a row the inventory does not have in {sorted(areas)}")
    expected = device_runs.evidence_for(row["evidence"], text)
    if row["evidence"] != expected or not row["evidence"].startswith(text):
        sys.exit(f"{row_id}: expected device evidence {text}")
manifest = Path(__file__).with_name(f"{device_runs.KIT_ROW}.txt")
manifest_lines = []
for line in manifest.read_text().splitlines():
    fields = line.split()
    if not fields:
        sys.exit("empty coverage entry")
    if not 2 <= len(fields) <= 3 or any(fields[0] == seen[0] for seen in manifest_lines):
        sys.exit(f"duplicate or malformed coverage entry {line}")
    manifest_lines.append(fields)
run_entries = [(f[0], f[1:]) for f in manifest_lines if f[0] not in pending]
pending_entries = [(f[0], f[1:]) for f in manifest_lines if f[0] in pending]
if {row_id for row_id, _ in pending_entries} != pending:
    sys.exit(f"pending rows missing from the manifest: {sorted(pending - {r for r, _ in pending_entries})}")
for row_id, invocation in run_entries:
    if row_id not in sentences:
        sys.exit(f"{row_id}: in the manifest, not in pending, and no table names it")
    output = "-".join(invocation) + ".out"
    named = next(run["rows"][row_id][1] for run in reversed(runs) if row_id in run["rows"])
    if named != output:
        sys.exit(f"{row_id}: the manifest runs {output}, the table of the run names {named}")
for row_id, _ in pending_entries:
    if row_id in sentences:
        sys.exit(f"{row_id} is recorded as run: take it out of pending")

programs = {invocation[0] for _, invocation in run_entries + pending_entries}
for script in ("make-be.sh", "check-be.sh"):
    lines = (manifest.parent.parent / script).read_text().splitlines()
    allowed = next(line for line in lines if line.startswith("OPTIONAL=")).split('"')[1].split()
    unknown = programs.difference(allowed)
    if unknown:
        sys.exit(f"{script} does not stage or verify {sorted(unknown)}")
outside = sorted(sentences.keys() - {row_id for row_id, _ in run_entries})
# two numbers, never one: the passes a run reported, and the passes a run of committed code proves
tree = Path(device_runs.vcs(Path(__file__).resolve().parent, "rev-parse", "--show-toplevel") or root)
reported, proven = device_runs.proof_counts(tree, Path(__file__).resolve().parent, runs)
print(f"reported by an old run: {reported - proven} rows; proven by a run of committed code: {proven} rows")
print(f"{len(run_entries)} manifest rows run, {len(pending_entries)} pending, {len(programs)} device programs; "
      f"{len(sentences)} rows carry the evidence of a run ({len(outside)} of them have their program outside this "
      f"manifest); latest run {runs[-1]['date']} on {runs[-1]['card']}, kit commit {runs[-1]['kit'][:device_runs.COMMIT_SHORT]}")
unproven = sorted(row_id for row_id in sentences if rows[row_id]["status"] == "missing")
if unproven:
    sys.exit(f"a pass of a table for rows the inventory marks missing (a function this tree does not have): {unproven}")
