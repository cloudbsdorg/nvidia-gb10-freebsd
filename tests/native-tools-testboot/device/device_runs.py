# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""The device runs recorded in this tree and the evidence sentence each row gets from them.

runs/runs.tsv has one line for each run: id, date, card, boot environment, kit
commit.  runs/ID.tsv is the table the run wrote (device-cuda-rows.tsv): row id,
result, output file.  A row has card evidence only when the table of a run
names it with the result pass, and the sentence says the date, the card and the
kit commit of that run.  No row gets it because another row ran.
runs/ID.log is the log the kit row wrote while it ran (the lines "running
PROGRAM for ROW" and the last line "F of N failed"); the output files of the
programs were not kept, so the table and this log are what a run leaves.
runs/ID.excluded names rows the table lists with a pass that still get no
evidence: a line is the row id, a tab and the reason (the call the table
names is not in the library of this tree, so the table cannot be speaking of
it).
"""
from pathlib import Path
import re

KIT_ROW = "device-cuda-rows"
RESULT_PASS = "pass"
RESULT_EXCLUDED = "excluded"
COMMIT_SHORT = 8
RUNS = Path(__file__).with_name("runs")
# One sentence of a run at the start of an evidence text.
SENTENCE = re.compile(
    r"^[A-Za-z0-9 ]+ test boot[0-9 ]*\([^()]*\), kit row " + KIT_ROW + r": [^()]* passed \([^()]*\)\.\s*")
PENDING = re.compile(r"(?:^|\s)Pending ")
HOST_ONLY = "Host only: "
HOST_SIDE = "Host side: "


def read_runs():
    """The runs in the order of runs.tsv: id, date, card, boot environment, kit commit, rows."""
    runs = []
    last_date = ""
    for line in (RUNS / "runs.tsv").read_text().splitlines():
        run_id, date, card, boot_env, kit = line.split("\t")
        if date < last_date:
            raise SystemExit(f"{run_id}: runs.tsv is in the order of the runs, and {date} comes after {last_date}")
        last_date = date
        rows = {}
        for entry in (RUNS / f"{run_id}.tsv").read_text().splitlines():
            row_id, result, output = entry.split("\t")
            if row_id in rows:
                raise SystemExit(f"{run_id}: {row_id} twice")
            rows[row_id] = (result, output)
        excluded = RUNS / f"{run_id}.excluded"
        for entry in (excluded.read_text().splitlines() if excluded.exists() else []):
            row_id, _reason = entry.split("\t")
            if row_id not in rows:
                raise SystemExit(f"{run_id}: {row_id} is excluded and not in the table")
            if rows[row_id][0] != RESULT_PASS:
                raise SystemExit(f"{run_id}: {row_id} is excluded, and the table says {rows[row_id][0]}, not a pass")
            rows[row_id] = (RESULT_EXCLUDED, rows[row_id][1])
        log = RUNS / f"{run_id}.log"
        if not log.exists():
            raise SystemExit(f"{run_id}: a run without its log {log.name}")
        runs.append({"id": run_id, "date": date, "card": card, "boot": boot_env, "kit": kit, "rows": rows,
                     "log": log.read_text().splitlines()})
    return runs


def invocation(output):
    """The program and its argument that wrote the output file: device_math-mma_fp8.out."""
    stem = output[:-len(".out")] if output.endswith(".out") else output
    return stem.replace("-", " ", 1)


def sentence(run, row_id):
    result, output = run["rows"][row_id]
    if result != RESULT_PASS:
        return None
    return (f"{run['card']} test boot ({run['date']}, BE {run['boot']}, kit commit "
            f"{run['kit'][:COMMIT_SHORT]}), kit row {KIT_ROW}: {invocation(output)} passed ({output}).")


def latest_sentences(runs):
    """row id -> the sentence of the latest run that names the row with a pass."""
    found = {}
    for run in runs:
        for row_id in run["rows"]:
            text = sentence(run, row_id)
            if text:
                found[row_id] = text
    return found


def host_part(evidence):
    """What an evidence text says besides a run sentence: the host checks, without a claim that a run is still to come."""
    text = SENTENCE.sub("", evidence or "")
    text = PENDING.split(text, maxsplit=1)[0].strip()
    if text.startswith(HOST_ONLY):
        text = HOST_SIDE + text[len(HOST_ONLY):]
    return text


def evidence_for(row_evidence, text):
    host = host_part(row_evidence)
    return text + (" " + host if host else "")
