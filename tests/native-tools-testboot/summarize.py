#!/usr/local/bin/python3 -I
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# summarize.py - read one native-tools test-boot run (Track #2362) and write summary.json (schema
# native-tools-summary/2, native-tools-summary.schema.json) and a text summary on standard output.
#
# usage: summarize.py RUN_DIR      (the directory holding results.jsonl)
#        summarize.py --row-schema-version   (print the schema_version a row must carry)
#        summarize.py --planned   (print the planned rows, for the kit test)
#
# Reading rule:
#   - every planned row (PLANNED below) appears in summary.json with a status; a planned row the run never wrote is
#     "missing": an error when no row of the run failed (the run lost it), not-run when one did (it was never
#     reached);
#   - a row whose last record is "running" stopped there (a panic or a kill): error;
#   - every row carries a layer, native or linux (Track #2371).  A row with no layer, or one that is neither, is an
#     error: an unlabelled row proves nothing.  A planned row is a native requirement, and only a row of the native
#     layer meets it: a planned row that a linux row wrote is a fail ("not native"), whatever the row said.  A linux
#     row that is not planned is a comparison: it is listed in linux_rows and never counted, never a verdict;
#   - the native rows are the ones of the native layer that ran (pass, fail, error); native_verdict is fail when one
#     of them is fail or error, or a planned row is a linux row, else pass;
#   - a planned row other than done that records info is an error (a check must give a result);
#   - verdict: fail when native_verdict is fail or the run has no final done row; incomplete when no row failed but a
#     planned row is needs-linux, needs-linuxkpi, not-available or not-run; pass only when every planned row passed.
#     A run that measured little therefore reads incomplete, never pass.
# Exit: 0 pass, 1 fail, 3 incomplete, 2 usage or unreadable input, 4 a crash (the run could not be read).  The last line printed is PASS, FAIL or INCOMPLETE.

import json
import os
import sys

SCHEMA_VERSION = 2
SCHEMA = "native-tools-summary/%d" % SCHEMA_VERSION
ROW_SCHEMA_VERSION = 1	# the schema_version every row of results.jsonl carries (native-tools-row/1)
LAYER_NATIVE = "native"
LAYER_LINUX = "linux"
LAYER_UNLABELLED = "unlabelled"
LAYERS = (LAYER_NATIVE, LAYER_LINUX)
PLANNED = [
    "deadman", "panic-settings", "linux-enable", "env-before",
    "hash-nvidia_gsp_ga10x_fw.ko", "hash-nvidia.ko", "hash-nvidia-modeset.ko", "hash-nvrm-info", "hash-libnvrm.so.1", "hash-mem_probe", "hash-chan_probe", "hash-launch_probe", "ko-native-nvidia", "ko-native-nvidia-modeset",
    "load-nvidia_gsp_ga10x_fw", "load-nvidia", "load-nvidia-modeset", "load", "env-loaded",
    "gpu-node", "gpu-detect-native", "root-open", "gpu-verify", "nvidiactl-open", "modeset-open",
    "nvrm-info", "nvrm-info-native", "nvrm-info-no-new-module",
    "uvm-ioctl-suite", "uvm-owner-probe", "uvm-owner-race", "prime-import", "render-uapi", "nvrm-s2-memory", "nvrm-s3-channel", "nvrm-s4-launch", "nvk-nvrm-vulkan", "cuda-mem", "cuda-native-launch",
    "env-after", "env-after-delta", "done",
]
RAN = {"pass", "fail", "error"}
SKIPPED = {"needs-linux", "needs-linuxkpi", "not-available", "not-run"}
KNOWN = RAN | SKIPPED | {"info", "running"}



def parse(lines):
    """The last record of each row, in first-seen order, and the number of lines that do not parse."""
    order, last, bad = [], {}, 0
    for ln in lines:
        try:
            rec = json.loads(ln)
            name, status, detail = rec["row"], rec["status"], rec.get("detail", "")
        except (ValueError, KeyError, TypeError, AttributeError):
            bad += 1
            continue
        if name not in last:
            order.append(name)
        layer = rec.get("layer")
        if layer not in LAYERS:
            why = 'has no "layer" field' if layer is None else 'has layer %r' % (layer,)
            status, detail, layer = "error", ('this row %s; every row must carry "layer":"native" or "layer":"linux" '
                                              '(ROWS.md); check the step that wrote it. It said status=%s, detail=%s' %
                                              (why, status, detail)), LAYER_UNLABELLED
        elif type(rec.get("schema_version")) is not int or rec["schema_version"] != ROW_SCHEMA_VERSION:
            # a row of an unknown version cannot be trusted for its label either: it reads as unlabelled
            status, detail, layer = "error", ('this row has schema_version %r, want the integer %d (native-tools-row/1); '
                                              'check the step that wrote it. It said status=%s, detail=%s' %
                                              (rec.get("schema_version"), ROW_SCHEMA_VERSION, status, detail)), LAYER_UNLABELLED
        if status not in KNOWN:
            status, detail = "error", "unknown status %r: %s" % (status, detail)
        if status == "running":
            status, detail = "error", "the run stopped in this step (a panic or a kill): " + detail
        last[name] = {"status": status, "detail": detail, "layer": layer}
    return order, last, bad


def can_fail_run(name, row):
    """Whether a row can fail the run: it failed or hit an error, and it is a native or unlabelled row or a planned row.
    A linux row that is not planned is a comparison: it is never a verdict."""
    return row["status"] in ("fail", "error") and (row["layer"] != LAYER_LINUX or name in PLANNED)


def complete(rows, bad):
    """Give every planned row a status.  A planned row the run never wrote has no place in the write order, so the
    rule looks at the whole run: when any written row (planned or not: preloaded, guard-lib, ...) failed, the missing
    row was not reached (not-run); when none failed, the run lost it (an error)."""
    for name in PLANNED:
        if name in rows and name != "done" and rows[name]["status"] == "info":
            rows[name] = {"status": "error", "layer": rows[name]["layer"],
                          "detail": "a planned check recorded info, not a result: " + rows[name].get("detail", "")}
    for name in PLANNED:
        # a native requirement is met only by a native row: a linux row on a planned row is a fail, not a pass
        if name in rows and rows[name]["layer"] == LAYER_LINUX:
            rows[name] = {"status": "fail", "layer": LAYER_LINUX,
                          "detail": "not native: a linux row cannot meet a native requirement. This kit writes native rows "
                                    "only, so check the step that wrote this one (it said %s: %s)" %
                                    (rows[name]["status"], rows[name]["detail"])}
    # a linux comparison row that is not planned is never a verdict, so its failure does not make a lost row "not reached"
    any_failed = any(can_fail_run(n, r) for n, r in rows.items())
    for name in PLANNED:
        if name not in rows:
            rows[name] = ({"status": "not-run", "layer": LAYER_NATIVE, "detail": "not reached: an earlier row failed"} if any_failed else
                          {"status": "error", "layer": LAYER_NATIVE, "detail": "missing: the run never wrote this row and no row failed"})
    if bad:
        rows["results-jsonl"] = {"status": "error", "layer": LAYER_NATIVE, "detail": "%d line(s) of results.jsonl do not parse" % bad}
    return rows


def rows_where(rows, wanted):
    """The names of the rows for which wanted(name, row) holds, in the order of the run."""
    return [n for n, r in rows.items() if wanted(n, r)]


def reading(rows):
    """The two verdicts and the row lists they rest on."""
    native = rows_where(rows, lambda n, r: r["status"] in RAN and r["layer"] == LAYER_NATIVE)
    linux = rows_where(rows, lambda n, r: r["layer"] == LAYER_LINUX)
    failed = rows_where(rows, can_fail_run)
    answered = [n for n in linux if n in PLANNED]
    linux = [n for n in linux if n not in PLANNED]
    unlabelled = rows_where(rows, lambda n, r: r["layer"] == LAYER_UNLABELLED)
    native_failed = [n for n in failed if n not in answered + unlabelled]
    skipped = [n for n in PLANNED if rows[n]["status"] in SKIPPED]
    done_ok = rows["done"]["status"] == "info"
    verdict = "fail" if failed or not done_ok else ("incomplete" if skipped else "pass")
    return {"verdict": verdict, "native_verdict": "fail" if failed else "pass", "native_rows": native,
            "linux_rows": linux, "failed_rows": failed, "answered_rows": answered, "unlabelled_rows": unlabelled,
            "native_failed_rows": native_failed, "skipped_rows": skipped, "done": done_ok}


def clip(text, n=200):
    return text if len(text) <= n else text[:n] + " ... (full text in summary.json)"


def report(run, rows, order, r):
    counts = {}
    for row in rows.values():
        counts[row["status"]] = counts.get(row["status"], 0) + 1
    names = PLANNED + [n for n in order + list(rows) if n not in PLANNED]
    names = list(dict.fromkeys(names))
    doc = {"schema": SCHEMA, "version": SCHEMA_VERSION, "run": os.path.basename(os.path.normpath(run)),
           "verdict": r["verdict"], "native_verdict": r["native_verdict"], "counts": counts, "planned": PLANNED,
           "native_rows": r["native_rows"], "linux_rows": r["linux_rows"], "answered_rows": r["answered_rows"], "unlabelled_rows": r["unlabelled_rows"],
           "native_failed_rows": r["native_failed_rows"], "failed_rows": r["failed_rows"], "skipped_rows": r["skipped_rows"],
           "rows": [dict(name=n, **rows[n]) for n in names]}
    with open(os.path.join(run, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=2, sort_keys=True)
        f.write("\n")
    for n in names:
        print("%-15s %-28s %s%s" % (rows[n]["status"], n, clip(rows[n]["detail"]),
                                    "  [not native]" if rows[n]["layer"] == LAYER_LINUX else ""))
    print("native rows that ran: %d, failed: %d (%s)" % (len(r["native_rows"]), len(r["native_failed_rows"]),
                                                       ", ".join(r["native_failed_rows"]) or "none"))
    for text, listed in (("planned rows written by the linux layer, not native (each is a fail; this kit writes native "
                          "rows only, check the step that wrote them)", r["answered_rows"]),
                         ("rows with no valid layer label or schema_version (each is an error)", r["unlabelled_rows"]),
                         ("linux comparison rows (not native, never counted)", r["linux_rows"])):
        if listed:
            print("%s: %s" % (text, ", ".join(listed)))
    print("not run natively: %s" % (", ".join("%s (%s)" % (n, rows[n]["status"]) for n in r["skipped_rows"]) or "none"))
    if not r["done"]:
        print("the run has no final done row: it did not finish")
    print(r["verdict"].upper())


def main(argv):
    if argv[1:] == ["--planned"]:
        print(" ".join(PLANNED))
        return 0
    if argv[1:] == ["--row-schema-version"]:
        print(ROW_SCHEMA_VERSION)
        return 0
    if len(argv) != 2 or not os.path.isdir(argv[1]):
        print("usage: summarize.py RUN_DIR | --planned | --row-schema-version", file=sys.stderr)
        return 2
    try:
        with open(os.path.join(argv[1], "results.jsonl"), encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print("summarize: cannot read results.jsonl: %s" % e, file=sys.stderr)
        return 2
    order, rows, bad = parse(lines)
    rows = complete(rows, bad)
    r = reading(rows)
    report(argv[1], rows, order, r)
    return {"pass": 0, "fail": 1, "incomplete": 3}[r["verdict"]]


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except Exception as e:  # a crash is not a verdict: exit 4, and the one-shot writes a FAIL summary
        print("summarize: could not read the run: %s: %s" % (type(e).__name__, e), file=sys.stderr)
        sys.exit(4)
