# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# rows.py - the result row of the native-rows harness and the summary that reads rows (Track #2371).
#
# Every row says which layer it ran on.  A row of the native layer ran FreeBSD code with no Linux layer under
# it.  A row of the linux layer ran through the Linuxulator or on Linux user libraries: it is a comparison and
# is never counted for a native requirement.  The row and the summary are versioned JSON; the schemas are
# schema/native-row-1.schema.json and schema/native-rows-summary-1.schema.json.

import json

ROW_SCHEMA = "native-row/1"
SUMMARY_SCHEMA = "native-rows-summary/1"
ROW_SCHEMA_VERSION = 1
SUMMARY_SCHEMA_VERSION = 1

LAYER_NATIVE = "native"
LAYER_LINUX = "linux"
LAYERS = (LAYER_NATIVE, LAYER_LINUX)
# the words people read next to a row of each layer
LAYER_LABEL = {LAYER_NATIVE: "native", LAYER_LINUX: "not native"}

RESULT_PASS = "pass"
RESULT_FAIL = "fail"
RESULT_ERROR = "error"
RESULT_SKIP = "skip"
RESULTS = (RESULT_PASS, RESULT_FAIL, RESULT_ERROR, RESULT_SKIP)

# the state of one native requirement, and of the whole run; the words people read next to each state
STATE_MET = "met"
STATE_FAILED = "failed"
STATE_LINUX_ONLY = "linux-only"
STATE_PARTIAL = "partial"
STATE_UNAVAILABLE = "unavailable"
STATE_UNTESTED = "untested"
VERDICT_PASS = "pass"
VERDICT_FAIL = "fail"
VERDICT_INCOMPLETE = "incomplete"
EXIT_PASS = 0
EXIT_FAIL = 1
EXIT_USAGE = 2
EXIT_INCOMPLETE = 3

STATE_HINT = {
    STATE_MET: "every native row of it passed",
    STATE_FAILED: "a native row failed or hit an error",
    STATE_LINUX_ONLY: "only a linux row passed it, and a linux row never meets a native requirement: run its native provider",
    STATE_PARTIAL: "some native rows passed and others did not run: put their programs on NATIVE_ROWS_BIN or PATH",
    STATE_UNAVAILABLE: "no native row ran: put the programs of its native provider on NATIVE_ROWS_BIN or PATH",
    STATE_UNTESTED: "no row names it: run `native-rows run`",
}

ROW_KEYS = ("row", "layer", "provider", "requirement", "result", "detail")


class RowError(ValueError):
    """A row that cannot be read or built: the message says which field and why."""


def make_row(row, layer, provider, requirement, result, detail, milliseconds=None):
    """One row as a dict in the native-row/1 layout.  An unknown layer or result is refused here, so no row is
    ever written without a label."""
    if layer not in LAYERS:
        raise RowError("row %s: layer %r is not one of %s" % (row, layer, "/".join(LAYERS)))
    if result not in RESULTS:
        raise RowError("row %s: result %r is not one of %s" % (row, result, "/".join(RESULTS)))
    doc = {"schema": ROW_SCHEMA, "schema_version": ROW_SCHEMA_VERSION, "row": row, "layer": layer,
           "provider": provider, "requirement": requirement, "result": result, "detail": detail}
    if milliseconds is not None:
        doc["milliseconds"] = int(milliseconds)
    return doc


def parse_row(line):
    """A row from one line of results.jsonl.  A row with no layer, a layer that is not native or linux, or a
    schema other than native-row/1 is refused: an unlabelled row proves nothing."""
    try:
        doc = json.loads(line)
    except ValueError as exc:
        raise RowError("not JSON: %s" % exc)
    if not isinstance(doc, dict):
        raise RowError("not a JSON object")
    if doc.get("layer") not in LAYERS:
        raise RowError("row %s has no valid layer (%r): every row must carry layer native or linux; make the file again "
                       "with `native-rows run --out DIR`" % (doc.get("row", "?"), doc.get("layer")))
    if doc.get("schema") != ROW_SCHEMA or doc.get("schema_version") != ROW_SCHEMA_VERSION:
        raise RowError("schema is %r version %r, want %s version %d" %
                       (doc.get("schema"), doc.get("schema_version"), ROW_SCHEMA, ROW_SCHEMA_VERSION))
    for key in ROW_KEYS:
        if key not in doc:
            raise RowError("row %s has no %s" % (doc.get("row", "?"), key))
    for key in ("row", "provider", "requirement", "detail"):
        if not isinstance(doc[key], str):
            raise RowError("row %s: %s is not a string" % (doc.get("row", "?"), key))
    if doc["result"] not in RESULTS:
        raise RowError("row %s: result %r is not one of %s" % (doc["row"], doc["result"], "/".join(RESULTS)))
    return doc


def read_rows(lines):
    """(rows, problems): the rows that read and one problem line for each line that did not."""
    rows, problems = [], []
    for number, line in enumerate(lines, 1):
        if not line.strip():
            continue
        try:
            rows.append(parse_row(line))
        except RowError as exc:
            problems.append("line %d: %s" % (number, exc))
    return rows, problems


def requirement_state(rows):
    """The state of one requirement from the rows that name it.  Only rows of the native layer can meet it, and all of
    them must have run: a requirement with a passing native row and a skipped one is partial.  A passing linux row is a
    comparison, and a requirement that only a linux row passed is linux-only."""
    native = [r for r in rows if r["layer"] == LAYER_NATIVE]
    if any(r["result"] in (RESULT_FAIL, RESULT_ERROR) for r in native):
        return STATE_FAILED
    if any(r["result"] == RESULT_PASS for r in native):
        return STATE_PARTIAL if any(r["result"] == RESULT_SKIP for r in native) else STATE_MET
    if any(r["layer"] == LAYER_LINUX and r["result"] == RESULT_PASS for r in rows):
        return STATE_LINUX_ONLY
    if native:
        return STATE_UNAVAILABLE
    return STATE_UNTESTED


def requirement_states(rows, requirements):
    """{requirement: state} for every declared requirement and every requirement a row names; a declared one that no
    row names reads as untested, never as absent."""
    named = {r["requirement"] for r in rows}
    return {req: requirement_state([r for r in rows if r["requirement"] == req]) for req in set(requirements) | named}


def verdict_of(states, problems):
    """fail when a requirement failed, only a linux row passed one, or a line did not read; incomplete when one is
    partial, unavailable or untested (or there is none); pass only when every requirement is met."""
    if problems or any(s in (STATE_FAILED, STATE_LINUX_ONLY) for s in states.values()):
        return VERDICT_FAIL
    if not states or any(s in (STATE_PARTIAL, STATE_UNAVAILABLE, STATE_UNTESTED) for s in states.values()):
        return VERDICT_INCOMPLETE
    return VERDICT_PASS


def summarize(rows, problems, requirements):
    """The summary of a run.  A requirement is met only by a passing row of the native layer; a linux row never meets
    one (see requirement_state and verdict_of)."""
    states = requirement_states(rows, requirements)
    native = [r["row"] for r in rows if r["layer"] == LAYER_NATIVE and r["result"] != RESULT_SKIP]
    comparison = [r["row"] for r in rows if r["layer"] == LAYER_LINUX]
    return {"schema": SUMMARY_SCHEMA, "schema_version": SUMMARY_SCHEMA_VERSION,
            "verdict": verdict_of(states, problems),
            "requirements": [{"requirement": k, "state": states[k]} for k in sorted(states)],
            "native_rows": native, "comparison_rows": comparison, "problems": problems}


def exit_code(summary):
    return {VERDICT_PASS: EXIT_PASS, VERDICT_FAIL: EXIT_FAIL,
            VERDICT_INCOMPLETE: EXIT_INCOMPLETE}[summary["verdict"]]


def render_row(doc):
    """One text line for people: the result, the layer words, the row name and its detail."""
    return "%-5s %-10s %-24s %s" % (doc["result"], LAYER_LABEL[doc["layer"]], doc["row"], doc["detail"])
