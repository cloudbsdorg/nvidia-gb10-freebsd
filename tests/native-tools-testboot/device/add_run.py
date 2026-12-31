#!/usr/bin/env python3
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""Record a card run in runs/, whole, whatever its rows say: the table of the kit row, its log, the record of the build, and the output of
every program, kept.

Usage: add_run.py RESULTS_DIR ID DATE CARD BOOT_ENV KIT_REVISION
  RESULTS_DIR   the directory the kit wrote its results to: device-cuda-rows.tsv, results.jsonl, device-build.tsv, the manifest it ran
                (device-cuda-rows.txt), compiler-build.tsv when the stage carried a compiler, and the NAME.out file of every program
  ID            the name of the run, YYYYMMDD-card (20261231-gb10)
  DATE          YYYY-MM-DD; CARD the card (the card generation: a failure takes back only a pass on the same card); BOOT_ENV the boot
                environment; KIT_REVISION the revision of the kit (8 to 40 hex digits)
Writes runs/ID.tsv (one line for each row of the manifest: the row, its result, its output), runs/ID.log, runs/ID.build, runs/ID.compiler,
the directory runs/ID/ with the outputs, and a line of runs/runs.tsv.  The results of a row: pass, fail, timeout (the limit killed it; its
output is kept), missing (its output is not
there: the row did not pass), interrupted (the run ended while it ran), skipped, notreached (the run ended before it).  A run whose
kit row never ended (panic, reboot by the dead-man) is recorded too, marked incomplete in runs.tsv with the last row it reached; that
needs the manifest the kit copied.  Refused, because nothing can be trusted then: a results directory with no record of the build (or
one that does not start with the full revision), a compiler that is not the pin (compiler-pin.tsv; ADD_RUN_PIN names another file), a
name that is taken, a date before the last run, and a run in which no row was reached.  Then: record_run.py and coverage_test.py.
Exit 0 recorded; 1 refused; 2 usage.
"""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

KIT_ROW = "device-cuda-rows"
RUNNING = re.compile(r"^running (\S+) for (\S+)$")
RUN_ID = re.compile(r"^\d{8}-[a-z0-9]+$")
DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
KIT_REVISION = re.compile(r"^[0-9a-f]{8,40}$")
FULL_REVISION = re.compile(r"^commit\t[0-9a-f]{40}$")
OPENMESA = re.compile(r"^openmesa\t([0-9a-f]{40})$")
USAGE_ARGUMENTS = 7
PASS, FAIL, TIMEOUT, MISSING, INTERRUPTED, NOT_REACHED = "pass", "fail", "timeout", "missing", "interrupted", "notreached"
SKIPPED = "skipped"
KNOWN = (PASS, FAIL, TIMEOUT, "skipped", MISSING, INTERRUPTED, NOT_REACHED)
NO_OUTPUT = "-"


def refuse(message):
    print(f"add_run.py: {message}", file=sys.stderr)
    sys.exit(1)


def check_arguments(run_id, date, card, boot, revision):
    for text, pattern, what in ((run_id, RUN_ID, "ID"), (date, DATE, "DATE"), (revision, KIT_REVISION, "KIT_REVISION")):
        if not pattern.match(text):
            refuse(f"{what} {text!r} is not of the form {pattern.pattern}")
    if "\t" in card + boot or "," in card + boot or not card or not boot:
        refuse("CARD and BOOT_ENV are words without a tab or a comma")


def check_new(runs, run_id, date):
    index = runs / "runs.tsv"
    known = [line.split("\t") for line in index.read_text().splitlines()] if index.exists() else []
    if any(entry[0] == run_id for entry in known) or list(runs.glob(f"{run_id}.*")) or (runs / run_id).exists():
        refuse(f"the run {run_id} exists already")
    if known and date < known[-1][1]:
        refuse(f"{date} is before the last run ({known[-1][0]}, {known[-1][1]})")


def repo_answer(repo, *args):
    """What the version control tool says in the repository, or None when it cannot be asked or fails."""
    done = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True)
    return done.stdout.strip() if done.returncode == 0 else None


def check_commit(commit, revision):
    """The commit of the build is a commit of this repository (ADD_RUN_REPO, else the one the script is in) and is part of the history of
    the kit revision: 40 hex digits that name nothing, or a commit the kit does not contain, prove nothing about the code that ran."""
    repo = os.environ.get("ADD_RUN_REPO") or Path(__file__).resolve().parent
    if repo_answer(repo, "rev-parse", "--git-dir") is None:
        refuse(f"the repository cannot be asked ({repo}), so the commit {commit} of device-build.tsv cannot be shown to exist")
    if repo_answer(repo, "cat-file", "-t", commit) != "commit":
        refuse(f"the commit {commit} of device-build.tsv names nothing in the repository: the programs were not built from code it holds")
    kit = repo_answer(repo, "rev-parse", "--verify", "--quiet", f"{revision}^{{commit}}")
    if kit is not None and subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", commit, kit]).returncode:
        refuse(f"the commit {commit} of device-build.tsv is not part of the history of the kit revision {revision}")


def check_build(results, revision):
    """The record of the build, and the compiler it names: with no record nothing can be trusted, and a compiler that is not the pin is
    not the compiler the card tip is run with."""
    build = results / "device-build.tsv"
    lines = build.read_text().splitlines() if build.is_file() else []
    if not lines or not FULL_REVISION.match(lines[0]):
        refuse("device-build.tsv is missing or does not start with the full revision: a run of programs not built from a clean tree")
    check_commit(lines[0].split("\t")[1], revision)
    if not any(line.endswith("\tnvptx-compile") for line in lines):
        return build
    named = OPENMESA.match(lines[1]) if len(lines) > 1 else None
    pin_file = Path(os.environ.get("ADD_RUN_PIN") or Path(__file__).resolve().parent.parent / "compiler-pin.tsv")
    pinned = OPENMESA.match(pin_file.read_text().splitlines()[0]) if pin_file.is_file() and pin_file.read_text() else None
    if named is None:
        refuse("the programs were run with a compiler and device-build.tsv does not name the openmesa commit it was built from")
    if pinned is None or named.group(1) != pinned.group(1):
        refuse(f"the compiler of the run was built from openmesa {named.group(1)}, which is not the pin ({pin_file})")
    return build


def kit_log(results):
    """(the lines 'running PROGRAM for ROW' of the kit row, its last word or None when it never ended) from results.jsonl."""
    running, final = [], None
    for raw in (results / "results.jsonl").read_text().splitlines():
        record = json.loads(raw)
        if record.get("row") != KIT_ROW:
            continue
        if record.get("status") == "running":
            if not RUNNING.match(record["detail"]):
                refuse(f"a running line of the kit row that is no run of a row: {record['detail']!r}")
            running.append(record["detail"])
        elif record.get("status") in ("pass", "fail"):
            final = record["detail"]
    return running, final


def read_table(results):
    table = results / "device-cuda-rows.tsv"
    rows = {}
    for line in (table.read_text().splitlines() if table.is_file() else []):
        fields = line.split("\t")
        if len(fields) != 3 or fields[1] not in KNOWN or fields[0] in rows:
            refuse(f"a line of {table.name} is not 'row, result, output' with a known result and a row once: {line!r}")
        rows[fields[0]] = (fields[1], fields[2])
    return rows


def read_manifest(results):
    manifest = results / "device-cuda-rows.txt"
    return [line.split()[0] for line in manifest.read_text().splitlines() if line.strip()] if manifest.is_file() else None


def settle(results, table, manifest, running, incomplete):
    """The table as it is recorded, for every row of the manifest: a pass or a failure whose output is not there is missing; a row the
    kit never wrote, when the run did not end, is interrupted when it was the one running, notreached otherwise."""
    order = manifest if manifest is not None else list(table)
    if set(table) - set(order):
        refuse(f"rows in the table that the manifest does not have: {sorted(set(table) - set(order))}")
    last = RUNNING.match(running[-1]).group(2) if running else None
    settled = {}
    for row_id in order:
        result, output = table.get(row_id, (None, NO_OUTPUT))
        if result is None:
            if not incomplete:
                refuse(f"{row_id} is in the manifest, the kit row ended, and the table has no line for it")
            result = INTERRUPTED if row_id == last else NOT_REACHED
        elif result in (PASS, FAIL, TIMEOUT) and not (results / output).is_file():
            result, output = MISSING, NO_OUTPUT
        elif result == SKIPPED and output != NO_OUTPUT and not (results / output).is_file():
            output = NO_OUTPUT
        settled[row_id] = (result, output)
    return settled


def put_into_place(staging, runs, run_id, names):
    """Move what was written beside the run into runs/: the files first, the directory of the outputs next; the line of runs.tsv, which
    makes the run exist, comes after all of it."""
    for name in names:
        os.rename(staging / name, runs / name)
    os.rename(staging / run_id, runs / run_id)


def write_run(runs, results, run_id, settled, log, build, flags, fields):
    """A run is written beside runs/ (.ID.new), then moved in, and only then is the line of runs.tsv added: a copy that fails leaves
    nothing of the run behind, so that the next try is not blocked by a half-written directory."""
    staging = runs / f".{run_id}.new"
    shutil.rmtree(staging, ignore_errors=True)
    names = [f"{run_id}.tsv", f"{run_id}.build", f"{run_id}.log"] + ([f"{run_id}.compiler"] if (results / "compiler-build.tsv").is_file() else [])
    try:
        (staging / run_id).mkdir(parents=True)
        for name in sorted({output for result, output in settled.values() if result in (PASS, FAIL, TIMEOUT, SKIPPED) and output != NO_OUTPUT}):
            shutil.copyfile(results / name, staging / run_id / name)
        (staging / f"{run_id}.tsv").write_text("".join(f"{row}\t{result}\t{output}\n" for row, (result, output) in settled.items()))
        shutil.copyfile(build, staging / f"{run_id}.build")
        if (results / "compiler-build.tsv").is_file():
            shutil.copyfile(results / "compiler-build.tsv", staging / f"{run_id}.compiler")
        (staging / f"{run_id}.log").write_text("\n".join(log) + "\n")
        put_into_place(staging, runs, run_id, names)
        with (runs / "runs.tsv").open("a") as handle:
            handle.write("\t".join(fields + ([flags] if flags else [])) + "\n")
    except BaseException:
        for name in names:
            (runs / name).unlink(missing_ok=True)
        shutil.rmtree(runs / run_id, ignore_errors=True)
        raise
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def main(argv, runs):
    if len(argv) != USAGE_ARGUMENTS:
        print(__doc__, file=sys.stderr)
        return 2
    results = Path(argv[1])
    run_id, date, card, boot, revision = argv[2:]
    check_arguments(run_id, date, card, boot, revision)
    check_new(runs, run_id, date)
    build = check_build(results, revision)
    running, final = kit_log(results)
    if not running:
        refuse("the kit row ran no row: there is nothing to record")
    incomplete = final is None
    manifest = read_manifest(results)
    if incomplete and manifest is None:
        refuse("the kit row did not end and the manifest it ran (device-cuda-rows.txt) is not in the results: the rows it did not reach "
               "cannot be named")
    settled = settle(results, read_table(results), manifest, running, incomplete)
    flags = f"incomplete={RUNNING.match(running[-1]).group(2)}" if incomplete else ""
    write_run(runs, results, run_id, settled, running + ([final] if final else []), build, flags, [run_id, date, card, boot, revision])
    counts = {name: sum(1 for result, _ in settled.values() if result == name) for name in KNOWN}
    print(f"recorded {run_id}{' (incomplete: ' + flags[len('incomplete='):] + ' was the last row reached)' if incomplete else ''}: "
          + ", ".join(f"{count} {name}" for name, count in counts.items() if count) + "; now record_run.py and coverage_test.py")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv, Path(__file__).resolve().parent / "runs"))
