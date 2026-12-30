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
import subprocess

KIT_ROW = "device-cuda-rows"
RESULT_PASS = "pass"
RESULT_EXCLUDED = "excluded"
COMMIT_SHORT = 8
RUNS = Path(__file__).with_name("runs")
# One sentence of a run at the start of an evidence text.
SENTENCE = re.compile(
    r"^[A-Za-z0-9 ]+ test boot[0-9 ]*\([^()]*\), kit row " + KIT_ROW + r": [^()]* passed \([^()]*\)\.\s*")
# The sentence that says the code of a row changed after the run that is named in front of it.
# (or that the run cannot be compared, because this repository does not hold the commit of the run).
LATE_SENTENCE = "The code of this row changed after that run (%s): the run does not cover it."
UNCOMPARED_SENTENCE = "The commit of that run is not in this repository, so the run cannot be compared with the code of this row."
NO_LINE_SENTENCE = ("This row has no line in device-cuda-rows.txt, so the code the run exercised for it cannot be told: "
                    "the run does not cover it.")
STALE = re.compile(r"(?:The code of this row changed after that run \([^()]*\): the run does not cover it\.|"
                   r"The commit of that run is not in this repository, so the run cannot be compared with the code of this row\.|"
                   r"This row has no line in device-cuda-rows\.txt, so the code the run exercised for it cannot be told: "
                   r"the run does not cover it\.)\s*")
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
    return {row_id: text for row_id, (text, _kit) in latest_runs(runs).items()}


def latest_runs(runs):
    """row id -> (the sentence, the kit commit) of the latest run that names the row with a pass."""
    found = {}
    for run in runs:
        for row_id in run["rows"]:
            text = sentence(run, row_id)
            if text:
                found[row_id] = (text, run["kit"])
    return found


def host_part(evidence):
    """What an evidence text says besides a run sentence: the host checks, without a claim that a run is still to come."""
    text = STALE.sub("", SENTENCE.sub("", evidence or ""))
    text = PENDING.split(text, maxsplit=1)[0].strip()
    if text.startswith(HOST_ONLY):
        text = HOST_SIDE + text[len(HOST_ONLY):]
    return text


def evidence_for(row_evidence, text, stale=None):
    """The evidence text: the run sentence, then (when the code of the row changed after the run) the sentence that says so, then the
    host part."""
    host = host_part(row_evidence)
    if stale == NO_LINE:
        text += " " + NO_LINE_SENTENCE
    elif stale == UNKNOWN:
        text += " " + UNCOMPARED_SENTENCE
    elif stale:
        text += " " + LATE_SENTENCE % stale
    return text + (" " + host if host else "")


# ---- what a run covers ---------------------------------------------------------------------------------------------------------

# The files of the device directory that are not code of a row: the tables of the runs and the scripts that read them.
NOT_CODE = ("runs/", "record_run.py", "device_runs.py", "device-cuda-rows.txt")
UNKNOWN = "unknown commit"
NO_LINE = "no manifest line"


def vcs(tree, *args):
    """The output of the version control tool in the tree, or None when it fails."""
    done = subprocess.run(["git", "-C", str(tree), *args], capture_output=True, text=True)
    return done.stdout.strip() if done.returncode == 0 else None


def manifest_lines(device_dir):
    """row id -> its line of device-cuda-rows.txt."""
    found = {}
    path = Path(device_dir) / "device-cuda-rows.txt"
    for line in (path.read_text().splitlines() if path.exists() else []):
        if line.strip():
            found[line.split()[0]] = line
    return found


def program_sources(tree, device_dir, program):
    """The sources of a program of the kit row, as paths relative to the tree, from the build lines of build.sh; None when the build
    of the program is not a line of its own (a loop), and the whole device directory stands for it."""
    build = Path(device_dir) / "build.sh"
    name = program[len("device_"):] if program.startswith("device_") else program
    for line in (build.read_text().splitlines() if build.exists() else []):
        words = line.split()
        if len(words) > 2 and words[0] == "build" and words[1] == name:
            found = []
            for word in words[2:]:
                if word.startswith("-"):
                    continue
                word = word.strip('"')
                if word.startswith("$source_dir/"):
                    found.append(str((Path(device_dir) / word[len("$source_dir/"):]).relative_to(tree)))
                else:
                    found.append(str(Path("tests/libcublas") / word))
            return found
    return None


def row_changes(tree, device_dir, row_id, manifest):
    """The commits that last changed the code a row names: its program's sources (the device directory when the build line is not its
    own, without the tables of the runs and the scripts that read them) and its line of device-cuda-rows.txt.  The library under test
    is not here: the kit commit of the run says which library the run proved."""
    line = manifest.get(row_id)
    if line is None:
        return set()
    words = line.split()
    paths = program_sources(tree, device_dir, words[1]) if len(words) > 1 else None
    if paths is None:
        rel = str(Path(device_dir).relative_to(tree))
        paths = [rel] + [f":(exclude){rel}/{item}" for item in NOT_CODE]
    manifest_path = str((Path(device_dir) / "device-cuda-rows.txt").relative_to(tree))
    found = {vcs(tree, "log", "-1", "--format=%H", "--", *paths),
             vcs(tree, "log", "-1", "--format=%H", f"-S{line}", "--", manifest_path)}
    return {commit for commit in found if commit}


def change_after_run(tree, changes, run_kit):
    """The commit of a change that the kit commit of the run does not contain, or None when it contains them all; UNKNOWN when the
    repository does not know the kit commit (nothing can be said, so nothing is promoted)."""
    if vcs(tree, "cat-file", "-t", run_kit) != "commit":
        return UNKNOWN
    for commit in sorted(changes):
        if subprocess.run(["git", "-C", str(tree), "merge-base", "--is-ancestor", commit, run_kit]).returncode:
            return commit[:COMMIT_SHORT]
    return None
