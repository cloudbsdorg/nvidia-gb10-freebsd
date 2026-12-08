#!/usr/local/bin/python3 -I
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
"""
summary.py - read the results of the application compatibility run (Track #2375) and say, for
every application and every identity, whether the result is the one the matrix expects.

usage: summary.py [--matrix FILE] [--json] RESULTS.jsonl
       summary.py --check-matrix FILE
       summary.py --help
  RESULTS.jsonl  one app-compat-result/3 object per line (schema/app-compat-result-3.schema.json),
                 written by tests/app-compat/run.sh
  --matrix FILE  the matrix (default: matrix.tsv beside this script)
  --json         print one app-compat-summary/1 object (schema/app-compat-summary-1.schema.json)
                 instead of the table; the exit status is the same
  --check-matrix FILE  validate the matrix and print nothing; exit 0 or 2

The matrix is a tab separated file, one application per line, '#' lines and blank lines ignored:
  name package program exercises command signal-kind signal-arg session ungranted root refusal note
No field is empty ("-" says none).  The result vocabulary below is the one place that names the
outcomes, identities, exercises and signal kinds; run.sh writes the same words.

A cell is one application run as one identity:
  expected    the outcome is the one the matrix says (a crash or a hang never is)
  unexpected  anything else, and a console the runner could not restore; the kind says what:
              unexpected-success, unexpected-refusal, crash, hang, error, mismatch,
              console-not-restored
  missing     the package or program is not on the host; the cell cannot say anything
  skipped     the matrix says n/a and the runner did not run it (an expected cell)
  not-run     the matrix has the application and the run has no line for it
Verdict: fail when any cell is unexpected, incomplete when none is but some are missing or
not-run, pass otherwise.  Exit: 0 pass, 1 fail, 3 incomplete, 2 unreadable input or usage.
"""

import json
import os
import re
import sys

RESULT_SCHEMA = "app-compat-result/3"
SUMMARY_SCHEMA = "app-compat-summary/1"
SCHEMA_VERSION = "1.0"
SCHEMA_MAJOR, SCHEMA_MINOR, SCHEMA_PATCH = 1, 0, 0
# the result lines are version 3.0: 2 added the driver, seat policy and nvidia-drm fields, 3 added refused_by as required
RESULT_SCHEMA_VERSION = "3.0"
RESULT_SCHEMA_MAJOR = 3
RESULT_SCHEMA_MINOR = 0
RESULT_MINORS_READ = (0,)

EXIT_PASS, EXIT_FAIL, EXIT_USAGE, EXIT_INCOMPLETE = 0, 1, 2, 3
USAGE_LINE = "usage: summary.py [--matrix FILE] [--json] RESULTS.jsonl | --check-matrix FILE | --help"

IDENTITIES = ("session", "ungranted", "root")
# the words of the outcome of one run (run.sh classifies, this file reads)
OUTCOME_WORKS, OUTCOME_REFUSED, OUTCOME_FAILED, OUTCOME_NOSIGNAL = "works", "refused", "failed", "nosignal"
OUTCOME_CRASH, OUTCOME_HANG, OUTCOME_MISSING, OUTCOME_SKIPPED, OUTCOME_ERROR = "crash", "hang", "missing", "skipped", "error"
OUTCOMES = (OUTCOME_WORKS, OUTCOME_REFUSED, OUTCOME_FAILED, OUTCOME_NOSIGNAL, OUTCOME_CRASH, OUTCOME_HANG,
            OUTCOME_MISSING, OUTCOME_SKIPPED, OUTCOME_ERROR)
CONSOLE_RESTORED, CONSOLE_FAILED, CONSOLE_NONE = "restored", "failed", "none"
CONSOLE_STATES = (CONSOLE_RESTORED, CONSOLE_FAILED, CONSOLE_NONE)
# what the matrix may expect of a cell
EXPECT_WORKS, EXPECT_REFUSED, EXPECT_NA = "works", "refused", "n/a"
EXPECTED_WORDS = (EXPECT_WORKS, EXPECT_REFUSED, EXPECT_NA)
SIGNAL_KINDS = ("exit", "line", "frames", "shot")
EXERCISES = ("kms-modeset", "atomic-commit", "page-flip", "cursor", "gamma", "vulkan", "opengl", "cuda",
             "video-decode", "screen-capture", "drm-master", "prime-export", "seat-session", "gpu-report")
# cell states
STATE_EXPECTED, STATE_UNEXPECTED, STATE_MISSING = "expected", "unexpected", "missing"
STATE_SKIPPED, STATE_NOT_RUN = "skipped", "not-run"
STATES = (STATE_EXPECTED, STATE_UNEXPECTED, STATE_MISSING, STATE_SKIPPED, STATE_NOT_RUN)
KIND_SUCCESS, KIND_REFUSAL = "unexpected-success", "unexpected-refusal"
KIND_MISMATCH, KIND_CONSOLE = "mismatch", "console-not-restored"
KINDS = (KIND_SUCCESS, KIND_REFUSAL, "crash", "hang", "error", "skipped", KIND_MISMATCH, KIND_CONSOLE)
VERDICT_PASS, VERDICT_FAIL, VERDICT_INCOMPLETE = "pass", "fail", "incomplete"

MATRIX_FIELDS = 12
FIELD_NAME, FIELD_PACKAGE, FIELD_PROGRAM, FIELD_EXERCISES, FIELD_COMMAND, FIELD_KIND, FIELD_ARG = range(7)
FIELD_SESSION, FIELD_UNGRANTED, FIELD_ROOT, FIELD_REFUSAL, FIELD_NOTE = range(7, 12)
# how a refusal is proven: the driver logs it, or the host rule of the row (an anchored regex) matches the output
REFUSAL_DRIVER, REFUSAL_HOST_PREFIX = "driver", "host:"
REFUSED_BY_DRIVER, REFUSED_BY_HOST, REFUSED_BY_NONE = "driver", "host", "none"
REFUSED_BY_WORDS = (REFUSED_BY_DRIVER, REFUSED_BY_HOST, REFUSED_BY_NONE)
NAME_CHARS = "abcdefghijklmnopqrstuvwxyz0123456789-"
FRAMES_ARG_PARTS = 2

# the integer fields of a result line and the least each may be (the schema says the same)
RESULT_INT_MIN = {"exit": -1, "signal": 0, "seconds": 0, "timeout_seconds": 1, "driver_version_major": 0,
                  "driver_version_minor": 0, "driver_version_patch": 0}
RESULT_FIXED_PARTS = {"schema_version_patch": SCHEMA_PATCH}
RESULT_STRINGS = ("app", "identity", "user", "outcome", "signal_value", "detail", "console", "driver_version",
                  "driver_packages", "seat_policy")
# whether the driver has the seat policy (our driver) or not (NVIDIA's stock driver)
SEAT_PRESENT, SEAT_ABSENT = "present", "absent"
SEAT_POLICIES = (SEAT_PRESENT, SEAT_ABSENT)
# driver_version_available says whether the version could be read: 0 or 1
AVAILABLE_VALUES = (0, 1)
CELL_WIDTH = 17
NAME_WIDTH = 18
CLIP = 100


class InputError(Exception):
    """Unreadable matrix or results: the run says nothing."""


def check_signal(where, kind, arg):
    """The signal kind is known and its argument has the shape the kind needs."""
    if kind not in SIGNAL_KINDS:
        raise InputError("%s: unknown signal kind '%s' (known: %s)" % (where, kind, " ".join(SIGNAL_KINDS)))
    if kind == "frames":
        parts = arg.rsplit(":", 1)
        if len(parts) != FRAMES_ARG_PARTS or not parts[1].isdigit() or int(parts[1]) < 1:
            raise InputError("%s: the frames signal needs REGEX:MINIMUM with a minimum of 1 or more, got '%s'"
                             % (where, arg))
    elif kind != "exit" and arg == "-":
        raise InputError("%s: the %s signal needs an argument" % (where, kind))


def check_refusal(where, value):
    """The refusal column: the word driver, or host: and one anchored regular expression."""
    if value == REFUSAL_DRIVER:
        return
    if not value.startswith(REFUSAL_HOST_PREFIX):
        raise InputError("%s: the refusal must be '%s' or '%sREGEX', got '%s'" % (where, REFUSAL_DRIVER, REFUSAL_HOST_PREFIX, value))
    regex = value[len(REFUSAL_HOST_PREFIX):]
    if not regex.startswith("^") or len(regex) < 2:
        raise InputError("%s: the host rule must be an anchored regular expression (it starts with ^), got '%s'" % (where, regex))
    try:
        re.compile(regex)
    except re.error as e:
        raise InputError("%s: the host rule is not a regular expression: %s" % (where, e))


def check_expected(where, fields):
    """{identity: word}: the three expected words are words the matrix knows."""
    expected = {}
    for ident, index in zip(IDENTITIES, (FIELD_SESSION, FIELD_UNGRANTED, FIELD_ROOT)):
        if fields[index] not in EXPECTED_WORDS:
            raise InputError("%s: expected word '%s' for %s must be one of %s"
                             % (where, fields[index], ident, " ".join(EXPECTED_WORDS)))
        expected[ident] = fields[index]
    return expected


def parse_row(where, fields, seen):
    """One matrix row as a dict, or InputError naming what is wrong with the line."""
    if len(fields) != MATRIX_FIELDS:
        hint = " (the refusal column is before the note: write driver there)" if len(fields) == MATRIX_FIELDS - 1 else ""
        raise InputError("%s: %d tab separated fields are needed; this line has %d%s"
                         % (where, MATRIX_FIELDS, len(fields), hint))
    if any(not x.strip() for x in fields):
        raise InputError("%s: an empty field (write - for none)" % where)
    name = fields[FIELD_NAME]
    if any(c not in NAME_CHARS for c in name):
        raise InputError("%s: the name '%s' must be lowercase letters, digits and dashes" % (where, name))
    if name in seen:
        raise InputError("%s: duplicate name '%s'" % (where, name))
    seen_ex = set()
    for ex in fields[FIELD_EXERCISES].split(","):
        if ex not in EXERCISES:
            raise InputError("%s: unknown exercise '%s' (known: %s)" % (where, ex, " ".join(EXERCISES)))
        if ex in seen_ex:
            raise InputError("%s: duplicate exercise '%s'" % (where, ex))
        seen_ex.add(ex)
    check_signal(where, fields[FIELD_KIND], fields[FIELD_ARG])
    check_refusal(where, fields[FIELD_REFUSAL])
    return {"name": name, "package": fields[FIELD_PACKAGE], "program": fields[FIELD_PROGRAM],
            "exercises": fields[FIELD_EXERCISES].split(","), "expected": check_expected(where, fields), "refusal": fields[FIELD_REFUSAL],
            "note": fields[FIELD_NOTE]}


def parse_matrix(path):
    """The matrix rows in file order, each a dict; InputError names the line that is wrong."""
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        raise InputError("cannot read the matrix %s: %s" % (path, e))
    rows, seen = [], set()
    for number, line in enumerate(lines, 1):
        if not line.strip() or line.startswith("#"):
            continue
        row = parse_row("%s line %d" % (path, number), line.split("\t"), seen)
        seen.add(row["name"])
        rows.append(row)
    if not rows:
        raise InputError("the matrix %s has no application" % path)
    return rows


def check_versions(where, rec):
    """The patch part, the minor part (this version or the one before) and refused_by of a result line."""
    for key, want in RESULT_FIXED_PARTS.items():
        if type(rec.get(key)) is not int or rec[key] != want:
            raise InputError("%s: %s must be %d, got %r" % (where, key, want, rec.get(key)))
    if type(rec.get("schema_version_minor")) is not int or rec["schema_version_minor"] not in RESULT_MINORS_READ:
        raise InputError("%s: schema_version_minor must be one of %s, got %r" % (where, RESULT_MINORS_READ, rec.get("schema_version_minor")))
    if rec.get("refused_by") not in REFUSED_BY_WORDS:
        raise InputError("%s: refused_by must be one of %s, got %r" % (where, " ".join(REFUSED_BY_WORDS), rec.get("refused_by")))


def check_result(where, rec, known):
    """The result line is an app-compat-result/1 object the matrix knows, or InputError says why not."""
    if not isinstance(rec, dict):
        raise InputError("%s: not a JSON object" % where)
    if rec.get("schema") != RESULT_SCHEMA:
        raise InputError("%s: schema must be %s, got %r" % (where, RESULT_SCHEMA, rec.get("schema")))
    for key in RESULT_STRINGS:
        if not isinstance(rec.get(key), str):
            raise InputError("%s: field %s is missing or not a string" % (where, key))
    for key, least in RESULT_INT_MIN.items():
        if type(rec.get(key)) is not int:
            raise InputError("%s: field %s is missing or not an integer" % (where, key))
        if rec[key] < least:
            raise InputError("%s: field %s must be at least %d, got %d" % (where, key, least, rec[key]))
    if type(rec.get("schema_version_major")) is not int or rec["schema_version_major"] != RESULT_SCHEMA_MAJOR:
        raise InputError("%s: schema_version_major must be %d, got %r" % (where, RESULT_SCHEMA_MAJOR,
                                                                          rec.get("schema_version_major")))
    check_versions(where, rec)
    if type(rec.get("driver_version_available")) is not int or rec["driver_version_available"] not in AVAILABLE_VALUES:
        raise InputError("%s: driver_version_available must be 0 or 1, got %r" % (where, rec.get("driver_version_available")))
    if type(rec.get("nvidia_drm_loaded")) is not bool:
        raise InputError("%s: field nvidia_drm_loaded is missing or not a boolean" % where)
    for key, words in (("outcome", OUTCOMES), ("identity", IDENTITIES), ("console", CONSOLE_STATES),
                       ("seat_policy", SEAT_POLICIES)):
        if rec[key] not in words:
            raise InputError("%s: unknown %s '%s' (known: %s)" % (where, key, rec[key], " ".join(words)))
    if known is not None and rec["app"] not in known:
        raise InputError("%s: application '%s' is not in the matrix" % (where, rec["app"]))


def parse_results(path, known):
    """{(app, identity): result}; known is the set of application names the matrix has, or None for any.
    InputError names the line that is wrong."""
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        raise InputError("cannot read the results %s: %s" % (path, e))
    cells = {}
    for number, line in enumerate(lines, 1):
        if not line.strip():
            continue
        where = "%s line %d" % (path, number)
        try:
            rec = json.loads(line)
        except ValueError as e:
            raise InputError("%s: not JSON: %s" % (where, e))
        check_result(where, rec, known)
        key = (rec["app"], rec["identity"])
        if key in cells:
            raise InputError("%s: duplicate result for %s as %s" % (where, rec["app"], rec["identity"]))
        cells[key] = rec
    return cells


def judge(expected, rec):
    """(state, kind) of one cell from the matrix word and the result line."""
    if rec is None:
        return STATE_NOT_RUN, ""
    outcome = rec["outcome"]
    if outcome == OUTCOME_MISSING:
        return STATE_MISSING, ""
    if rec["console"] == CONSOLE_FAILED:
        return STATE_UNEXPECTED, KIND_CONSOLE
    if outcome == OUTCOME_SKIPPED:
        return (STATE_SKIPPED, "") if expected == EXPECT_NA else (STATE_UNEXPECTED, OUTCOME_SKIPPED)
    if outcome in (OUTCOME_CRASH, OUTCOME_HANG, OUTCOME_ERROR):
        return STATE_UNEXPECTED, outcome
    if outcome == expected:
        return STATE_EXPECTED, ""
    if expected == EXPECT_REFUSED and outcome == OUTCOME_WORKS:
        return STATE_UNEXPECTED, KIND_SUCCESS
    if expected == EXPECT_WORKS and outcome == OUTCOME_REFUSED:
        return STATE_UNEXPECTED, KIND_REFUSAL
    return STATE_UNEXPECTED, KIND_MISMATCH


def build(rows, cells):
    """The summary document."""
    counts = dict.fromkeys(STATES, 0)
    out_rows, unexpected = [], []
    for row in rows:
        out_cells = {}
        for ident in IDENTITIES:
            rec = cells.get((row["name"], ident))
            state, kind = judge(row["expected"][ident], rec)
            counts[state] += 1
            cell = {"outcome": rec["outcome"] if rec else STATE_NOT_RUN, "expected": row["expected"][ident],
                    "state": state, "kind": kind, "detail": rec["detail"] if rec else "",
                    "console": rec["console"] if rec else CONSOLE_NONE}
            out_cells[ident] = cell
            if state == STATE_UNEXPECTED:
                unexpected.append({"app": row["name"], "identity": ident, "outcome": cell["outcome"],
                                   "expected": cell["expected"], "kind": kind, "detail": cell["detail"]})
        out_rows.append({"app": row["name"], "package": row["package"], "exercises": row["exercises"],
                         "cells": out_cells})
    if counts[STATE_UNEXPECTED]:
        verdict = VERDICT_FAIL
    elif counts[STATE_MISSING] or counts[STATE_NOT_RUN]:
        verdict = VERDICT_INCOMPLETE
    else:
        verdict = VERDICT_PASS
    return {"schema": SUMMARY_SCHEMA, "schema_version": SCHEMA_VERSION, "schema_version_major": SCHEMA_MAJOR,
            "schema_version_minor": SCHEMA_MINOR, "schema_version_patch": SCHEMA_PATCH, "verdict": verdict,
            "counts": counts, "rows": out_rows, "unexpected": unexpected}


def mark(cell):
    state = cell["state"]
    if state == STATE_EXPECTED:
        return "%s ok" % cell["outcome"]
    if state == STATE_UNEXPECTED:
        return "%s !!" % cell["outcome"]
    return "skipped" if state == STATE_SKIPPED else "%s --" % cell["outcome"]


def table(doc):
    """The one-screen text: a header, one row per application, the unexpected list, the verdict word."""
    lines = ["%-*s%-*s%-*s%s" % (NAME_WIDTH, "application", CELL_WIDTH, "session", CELL_WIDTH, "ungranted", "root"),
             "(ok = the cell is the one the matrix expects, !! = it is not, -- = no answer)"]
    for row in doc["rows"]:
        cells = [mark(row["cells"][i]) for i in IDENTITIES]
        lines.append("%-*s%-*s%-*s%s" % (NAME_WIDTH, row["app"], CELL_WIDTH, cells[0], CELL_WIDTH, cells[1], cells[2]))
    for u in doc["unexpected"]:
        detail = u["detail"] if len(u["detail"]) <= CLIP else u["detail"][:CLIP] + " ..."
        lines.append("unexpected: %s as %s: %s, the matrix says %s (%s): %s"
                     % (u["app"], u["identity"], u["outcome"], u["expected"], u["kind"], detail))
    c = doc["counts"]
    lines.append("cells: %d expected, %d unexpected, %d missing, %d skipped, %d not-run"
                 % (c[STATE_EXPECTED], c[STATE_UNEXPECTED], c[STATE_MISSING], c[STATE_SKIPPED], c[STATE_NOT_RUN]))
    lines.append(doc["verdict"].upper())
    return "\n".join(lines)


def usage():
    print(USAGE_LINE, file=sys.stderr)
    return EXIT_USAGE


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    matrix, as_json, check, results = os.path.join(here, "matrix.tsv"), False, None, None
    args = list(argv[1:])
    if args in (["--help"], ["-h"]):
        print(__doc__.strip("\n"))
        return EXIT_PASS
    while args:
        a = args.pop(0)
        if a == "--json":
            as_json = True
        elif a in ("--matrix", "--check-matrix") and args:
            if a == "--matrix":
                matrix = args.pop(0)
            else:
                check = args.pop(0)
        elif a.startswith("-") or results is not None:
            return usage()
        else:
            results = a
    try:
        if check is not None:
            parse_matrix(check)
            return EXIT_PASS
        if results is None:
            return usage()
        rows = parse_matrix(matrix)
        cells = parse_results(results, {r["name"] for r in rows})
    except InputError as e:
        print("summary.py: %s" % e, file=sys.stderr)
        return EXIT_USAGE
    doc = build(rows, cells)
    print(json.dumps(doc, sort_keys=True, separators=(",", ":")) if as_json else table(doc))
    return {VERDICT_PASS: EXIT_PASS, VERDICT_FAIL: EXIT_FAIL, VERDICT_INCOMPLETE: EXIT_INCOMPLETE}[doc["verdict"]]


if __name__ == "__main__":
    sys.exit(main(sys.argv))
