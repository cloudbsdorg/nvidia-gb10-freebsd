#!/usr/local/bin/python3 -I
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""
baseline.py - compare a run of the application compatibility kit with a baseline.

usage: baseline.py [--json] BASELINE.jsonl RESULTS.jsonl
       baseline.py --help
  BASELINE.jsonl  the results.jsonl of a run on the current driver, before any display gating: what the
                  applications do today (written by run.sh -B as baseline.jsonl)
  RESULTS.jsonl   the results.jsonl of the run to judge
  --json          print one app-compat-baseline/1 object (schema/app-compat-baseline-1.schema.json)
                  instead of the table; the exit status is the same

The driver must keep behaving as it does today for the session user and for root, so every change of
the outcome of such a cell is a regression.  For the ungranted user the one change that is wanted is a
refusal; any other change is a regression too.  A baseline is comparable only inside one driver series: the two files must be of the same driver major
(the 600 series has a new memory management system, so 595 and 620 are different worlds) and of the same
nvidia-drm state, and a file that mixes two of either is refused (exit 2).  A driver version that could not be read is major 0: an
unreadable one cannot show one series and is refused, on either side, and so is a baseline made only of error cells (it records no
behavior).  A seat policy that appeared is the
point of the comparison and is printed.
A cell is:
  same             the outcome is the baseline's
  expected-change  an ungranted cell that now reads refused
  regression       any other change (a crash or a hang included, and a refusal that went away)
  new              the run has the cell and the baseline does not (or the baseline could not run it): noted, not judged
  dropped          the baseline has the cell and the run has no line for it
  missing          the program or package is not on the host now: nothing can be said
Verdict: fail when any cell is a regression, incomplete when none is but some are dropped or missing,
pass otherwise.  Exit: 0 pass, 1 fail, 3 incomplete, 2 unreadable input or usage.
"""

import importlib.util
import json
import os
import sys

BASELINE_SCHEMA = "app-compat-baseline/1"
SCHEMA_VERSION = "1.0"
SCHEMA_MAJOR, SCHEMA_MINOR, SCHEMA_PATCH = 1, 0, 0
EXIT_PASS, EXIT_FAIL, EXIT_USAGE, EXIT_INCOMPLETE = 0, 1, 2, 3
USAGE_LINE = "usage: baseline.py [--json] BASELINE.jsonl RESULTS.jsonl | --help"

STATE_SAME, STATE_EXPECTED_CHANGE, STATE_REGRESSION = "same", "expected-change", "regression"
STATE_NEW, STATE_DROPPED, STATE_MISSING = "new", "dropped", "missing"
STATES = (STATE_SAME, STATE_EXPECTED_CHANGE, STATE_REGRESSION, STATE_NEW, STATE_DROPPED, STATE_MISSING)
VERDICT_PASS, VERDICT_FAIL, VERDICT_INCOMPLETE = "pass", "fail", "incomplete"
IDENTITY_UNGRANTED = "ungranted"
OUTCOME_REFUSED, OUTCOME_MISSING, OUTCOME_ERROR = "refused", "missing", "error"
DRIVER_MAJOR_UNKNOWN = 0  # run.sh records major 0 when no source gave the driver version
NO_OUTCOME = "-"
NAME_WIDTH = 18
CELL_WIDTH = 22


def load_summary():
    """The summary module beside this file: the one reader of result lines."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "summary.py")
    spec = importlib.util.spec_from_file_location("summary", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def series_of(summary, cells, name):
    """(driver major, nvidia-drm loaded, driver version, seat policy) of one file; InputError when it mixes."""
    seen = {(r["driver_version_major"], r["nvidia_drm_loaded"]) for r in cells.values()}
    if not seen:
        raise summary.InputError("%s has no result line" % name)
    majors = sorted({m for m, _ in seen})
    states = sorted({d for _, d in seen})
    if len(majors) > 1:
        raise summary.InputError("%s mixes driver majors %s: a baseline is of one driver series" % (name, " and ".join(map(str, majors))))
    if len(states) > 1:
        raise summary.InputError("%s mixes nvidia-drm states: a baseline is of one nvidia-drm state" % name)
    if majors[0] == DRIVER_MAJOR_UNKNOWN:
        raise summary.InputError("the driver version of %s is unreadable (major %d): an unreadable version cannot show that two runs are of one series, so nothing is compared" % (name, DRIVER_MAJOR_UNKNOWN))
    first = next(iter(cells.values()))
    return majors[0], states[0], first["driver_version"], first["seat_policy"]


def check_baseline_usable(summary, golden, name):
    """InputError when the baseline holds no behavior: every cell an error (a run that never ran anything)."""
    if all(r["outcome"] == OUTCOME_ERROR for r in golden.values()):
        raise summary.InputError("%s holds only error cells: it records no behavior, so it is not a baseline" % name)


def check_series(summary, golden, run, paths):
    """The text lines that say which series was compared; InputError when the two are not comparable."""
    check_baseline_usable(summary, golden, paths[0])
    gm, gd, gv, gs = series_of(summary, golden, paths[0])
    rm, rd, rv, rs = series_of(summary, run, paths[1])
    if gm != rm:
        raise summary.InputError("driver major %d (the baseline %s) is not driver major %d (the run %s): a baseline compares only inside one driver series" % (gm, paths[0], rm, paths[1]))
    if gd != rd:
        raise summary.InputError("nvidia-drm loaded %s (the baseline %s) is not nvidia-drm loaded %s (the run %s): a baseline compares only with the same nvidia-drm state" % (str(gd).lower(), paths[0], str(rd).lower(), paths[1]))
    lines = ["driver: %d (%s), nvidia-drm loaded %s" % (rm, rv, str(rd).lower())]
    if gs != rs:
        lines.append("seat policy: %s -> %s" % (gs, rs))
    return lines


def judge(identity, old, new):
    """The state of one cell from the baseline outcome and the new one (either may be None)."""
    if old is None or (old == OUTCOME_MISSING and new != OUTCOME_MISSING):
        # the baseline could not run it (no program then): nothing to compare with, whatever it does now
        return STATE_NEW
    if new is None:
        return STATE_DROPPED
    if new == OUTCOME_MISSING and old != OUTCOME_MISSING:
        return STATE_MISSING
    if new == old:
        return STATE_SAME
    if identity == IDENTITY_UNGRANTED and new == OUTCOME_REFUSED:
        return STATE_EXPECTED_CHANGE
    return STATE_REGRESSION


def compare(summary, golden, run):
    """The comparison document from two {(app, identity): result} maps."""
    apps = []
    for app, _ in list(golden) + list(run):
        if app not in apps:
            apps.append(app)
    counts = dict.fromkeys(STATES, 0)
    changes, rows = [], []
    for app in apps:
        cells = {}
        for ident in summary.IDENTITIES:
            old = golden.get((app, ident))
            new = run.get((app, ident))
            if old is None and new is None:
                continue
            state = judge(ident, old["outcome"] if old else None, new["outcome"] if new else None)
            counts[state] += 1
            cell = {"baseline": old["outcome"] if old else NO_OUTCOME, "now": new["outcome"] if new else NO_OUTCOME,
                    "state": state}
            cells[ident] = cell
            if state != STATE_SAME:
                changes.append(dict(app=app, identity=ident, **cell))
        rows.append((app, cells))
    if counts[STATE_REGRESSION]:
        verdict = VERDICT_FAIL
    elif counts[STATE_DROPPED] or counts[STATE_MISSING]:
        verdict = VERDICT_INCOMPLETE
    else:
        verdict = VERDICT_PASS
    return {"schema": BASELINE_SCHEMA, "schema_version": SCHEMA_VERSION, "schema_version_major": SCHEMA_MAJOR,
            "schema_version_minor": SCHEMA_MINOR, "schema_version_patch": SCHEMA_PATCH, "verdict": verdict,
            "counts": counts, "changes": changes}, rows


def cell_text(cell):
    if cell is None:
        return ""
    state = cell["state"]
    if state == STATE_SAME:
        return cell["now"]
    if state in (STATE_NEW, STATE_DROPPED, STATE_MISSING):
        return "%s %s" % (state, cell["now"] if state != STATE_DROPPED else cell["baseline"])
    mark = "~" if state == STATE_EXPECTED_CHANGE else "!!"
    return "%s>%s %s" % (cell["baseline"], cell["now"], mark)


def table(doc, rows, notes):
    """The text: the series, a table of the cells, the changes one to a line, the counts, the verdict word."""
    lines = notes + ["%-*s%-*s%-*s%s" % (NAME_WIDTH, "application", CELL_WIDTH, "session", CELL_WIDTH, "ungranted", "root"),
             "(baseline>now: ~ = a wanted refusal, !! = a regression)"]
    for app, cells in rows:
        texts = [cell_text(cells.get(i)) for i in ("session", "ungranted", "root")]
        lines.append("%-*s%-*s%-*s%s" % (NAME_WIDTH, app, CELL_WIDTH, texts[0], CELL_WIDTH, texts[1], texts[2]))
    for c in doc["changes"]:
        if c["state"] == STATE_REGRESSION:
            lines.append("regression: %s as %s: %s -> %s" % (c["app"], c["identity"], c["baseline"], c["now"]))
        elif c["state"] == STATE_EXPECTED_CHANGE:
            lines.append("changed (expected): %s as %s: %s -> %s" % (c["app"], c["identity"], c["baseline"], c["now"]))
        else:
            lines.append("%s: %s as %s (%s -> %s)" % (c["state"], c["app"], c["identity"], c["baseline"], c["now"]))
    n = doc["counts"]
    lines.append("cells: %d same, %d expected-change, %d regression, %d new, %d dropped, %d missing"
                 % tuple(n[s] for s in STATES))
    lines.append(doc["verdict"].upper())
    return "\n".join(lines)


def main(argv):
    args = list(argv[1:])
    if args in (["--help"], ["-h"]):
        print(__doc__.strip("\n"))
        return EXIT_PASS
    as_json = "--json" in args
    paths = [a for a in args if a != "--json"]
    if len(paths) != 2 or any(a.startswith("-") for a in paths):
        print(USAGE_LINE, file=sys.stderr)
        return EXIT_USAGE
    summary = load_summary()
    try:
        golden = summary.parse_results(paths[0], None)
        run = summary.parse_results(paths[1], None)
        notes = check_series(summary, golden, run, paths)
    except summary.InputError as e:
        print("baseline.py: %s" % e, file=sys.stderr)
        return EXIT_USAGE
    doc, rows = compare(summary, golden, run)
    print(json.dumps(doc, sort_keys=True, separators=(",", ":")) if as_json else table(doc, rows, notes))
    return {VERDICT_PASS: EXIT_PASS, VERDICT_FAIL: EXIT_FAIL, VERDICT_INCOMPLETE: EXIT_INCOMPLETE}[doc["verdict"]]


if __name__ == "__main__":
    sys.exit(main(sys.argv))
