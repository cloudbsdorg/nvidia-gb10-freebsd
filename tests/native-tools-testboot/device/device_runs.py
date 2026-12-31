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
# What a table of a run can say of a row: it passed, or failed, or its program left no output, or the run ended while it ran (interrupted),
# or it was not run (skipped, or not reached because the run ended earlier).  A run is recorded whole, whatever its rows say.
RESULT_FAIL = "fail"
RESULT_MISSING = "missing"
RESULT_TIMEOUT = "timeout"
RESULT_INTERRUPTED = "interrupted"
RESULT_SKIPPED = "skipped"
RESULT_NOT_REACHED = "notreached"
FAILED_RESULTS = (RESULT_FAIL, RESULT_TIMEOUT, RESULT_MISSING, RESULT_INTERRUPTED)
KNOWN_RESULTS = (RESULT_PASS, RESULT_SKIPPED, RESULT_NOT_REACHED) + FAILED_RESULTS
NO_OUTPUT = "-"
REPORTED = "reported"
INCOMPLETE = "incomplete"
COMMIT_SHORT = 8
RUNS = Path(__file__).with_name("runs")
# One sentence of a run at the start of an evidence text.
VERBS = {RESULT_PASS: "passed", RESULT_FAIL: "FAILED", RESULT_TIMEOUT: "timed out", RESULT_MISSING: "left no output", RESULT_INTERRUPTED: "was running when the run ended"}
SENTENCE_BODY = (r"[A-Za-z0-9 ]+ test boot[0-9 ]*\([^()]*\), kit row " + KIT_ROW + r": [^()]* (?:passed|FAILED|timed out|left no output|"
                 r"was running when the run ended) \([^()]*\)\.")
SENTENCE = re.compile(r"^" + SENTENCE_BODY + r"\s*")
# After a failure on the card that a pass promoted the row on: the pass is named, and that it was taken back.
TAKEN_BACK = "The pass before it was taken back: a later run failed this row on the same card."
# The sentence that says the code of a row changed after the run that is named in front of it.
# (or that the run cannot be compared, because this repository does not hold the commit of the run).
LATE_SENTENCE = "The code of this row changed after that run (%s): the run does not cover it."
UNCOMPARED_SENTENCE = "The commit of that run is not in this repository, so the run cannot be compared with the code of this row."
NO_LINE_SENTENCE = ("This row has no line in device-cuda-rows.txt, so the code the run exercised for it cannot be told: "
                    "the run does not cover it.")
REPORTED_SENTENCE = ("Reported by an old run: its test programs were not committed, so the exact code that ran is not recorded; "
                     "a new run is needed.")
NO_BUILD_SENTENCE = "That run kept no record of its build, so the code that ran is not known: the run does not cover this row."
STALE_INNER = (r"(?:Reported by an old run: its test programs were not committed, so the exact code that ran is not recorded; "
               r"a new run is needed\.|The code of this row changed after that run \([^()]*\): the run does not cover it\.|"
               r"The commit of that run is not in this repository, so the run cannot be compared with the code of this row\.|"
               r"This row has no line in device-cuda-rows\.txt, so the code the run exercised for it cannot be told: "
               r"the run does not cover it\.|That run kept no record of its build, so the code that ran is not known: "
               r"the run does not cover this row\.)")
STALE = re.compile(STALE_INNER + r"\s*")
# What stands in front of the host part of an evidence text: run sentences, the sentence of a pass taken back, the sentences of staleness.
LEADING = re.compile(r"^(?:" + SENTENCE_BODY + "|" + re.escape(TAKEN_BACK) + "|" + STALE_INNER + r")\s*")
PENDING = re.compile(r"(?:^|\s)Pending ")
HOST_ONLY = "Host only: "
HOST_SIDE = "Host side: "


EXIT_LINE = re.compile(r"^exit (\d+)$")


def kept_outputs(run_id, rows):
    """The output of every program a run names, as the kit wrote it, kept in runs/ID/NAME.  A row that passed has its output, and its last
    line is "exit 0"; a row that failed has its output too (what it printed is what is wanted), and says nothing more about the end;
    a skipped row keeps the output the program wrote (it says by name why it was skipped) when it has one; a row with no output (was running
    when the run ended, not reached) has no file to keep, and a pass, a failure or a timeout with no output is refused.  A run whose outputs are
    not kept names evidence nobody can read (the run of 2026-12-22 is marked reported for that reason, among others); the tool that adds a
    run (add_run.py) records a missing output as missing."""
    kept = {}
    for row_id, (result, output) in rows.items():
        if output == NO_OUTPUT and result in (RESULT_PASS, RESULT_EXCLUDED, RESULT_FAIL, RESULT_TIMEOUT):
            raise SystemExit(f"{run_id}: {row_id} is a {result} and names no output: a result with no output is evidence of nothing")
        if output in kept or output == NO_OUTPUT or result not in (RESULT_PASS, RESULT_EXCLUDED, RESULT_FAIL, RESULT_TIMEOUT, RESULT_SKIPPED):
            continue
        path = RUNS / run_id / output
        if not path.is_file() or path.is_symlink():
            raise SystemExit(f"{run_id}: the output {output} of {row_id} is not kept in runs/{run_id}/")
        lines = path.read_text(errors="replace").splitlines()
        found = EXIT_LINE.match(lines[-1]) if lines else None
        if result in (RESULT_PASS, RESULT_EXCLUDED) and found is None:
            raise SystemExit(f"{run_id}: the output {output} does not end with the line 'exit N' of the kit")
        if result in (RESULT_PASS, RESULT_EXCLUDED) and found.group(1) != "0":
            raise SystemExit(f"{run_id}: {row_id} is a pass and its output {output} ends with '{lines[-1]}'")
        kept[output] = lines
    return kept


def read_table(run_id):
    """The table of a run, row id -> (result, output), with the rows its .excluded file takes out of the evidence."""
    rows = {}
    for entry in (RUNS / f"{run_id}.tsv").read_text().splitlines():
        row_id, result, output = entry.split("\t")
        if row_id in rows:
            raise SystemExit(f"{run_id}: {row_id} twice")
        if result not in KNOWN_RESULTS:
            raise SystemExit(f"{run_id}: {row_id} has the result {result!r}, which is none of {', '.join(KNOWN_RESULTS)}")
        rows[row_id] = (result, output)
    excluded = RUNS / f"{run_id}.excluded"
    for entry in (excluded.read_text().splitlines() if excluded.exists() else []):
        row_id, _reason = entry.split("\t")
        if row_id not in rows:
            raise SystemExit(f"{run_id}: {row_id} is excluded and not in the table")
        if rows[row_id][0] != RESULT_PASS:
            raise SystemExit(f"{run_id}: {row_id} is excluded, and the table says {rows[row_id][0]}, not a pass")
        rows[row_id] = (RESULT_EXCLUDED, rows[row_id][1])
    return rows


def read_build(run_id):
    """The full commit the programs of a run were built from, from the record the kit wrote (runs/ID.build, device-build.tsv: its first
    line, written by device/build-guard.sh from a tree with nothing uncommitted), or None: a run without one proves nothing."""
    build = RUNS / f"{run_id}.build"
    first = build.read_text().splitlines()[:1] if build.exists() else []
    found = re.fullmatch(r"commit\t([0-9a-f]{40})", first[0]) if first else None
    return found.group(1) if found else None


def read_flags(field):
    """The flags of the sixth field of runs.tsv, separated by commas: "reported" (the run reported passes and its test programs were not
    committed, so the exact code that ran is not recorded: the rows it names are reported by an old run and never proven by it) and
    "incomplete=ROW" (the run ended before its kit row did, panic or reboot, with ROW the last row it reached).  -> (reported, incomplete)"""
    flags = field.split(",") if field else []
    incomplete = next((flag[len(INCOMPLETE) + 1:] for flag in flags if flag.startswith(INCOMPLETE + "=")), None)
    return REPORTED in flags, incomplete


def read_runs():
    """The runs in the order of runs.tsv: id, date, card, boot environment, kit commit, and an optional sixth field of flags (read_flags).
    Then the rows."""
    runs = []
    last_date = ""
    for line in (RUNS / "runs.tsv").read_text().splitlines():
        fields = line.split("\t")
        run_id, date, card, boot_env, kit = fields[:5]
        reported, incomplete = read_flags(fields[5] if len(fields) > 5 else "")
        if date < last_date:
            raise SystemExit(f"{run_id}: runs.tsv is in the order of the runs, and {date} comes after {last_date}")
        last_date = date
        rows = read_table(run_id)
        log = RUNS / f"{run_id}.log"
        if not log.exists():
            raise SystemExit(f"{run_id}: a run without its log {log.name}")
        runs.append({"id": run_id, "date": date, "card": card, "boot": boot_env, "kit": kit, "reported": reported,
                     "incomplete": incomplete, "build_commit": read_build(run_id), "rows": rows,
                     "outputs": {} if reported else kept_outputs(run_id, rows), "log": log.read_text().splitlines()})
    return runs


def invocation(output):
    """The program and its argument that wrote the output file: device_math-mma_fp8.out."""
    stem = output[:-len(".out")] if output.endswith(".out") else output
    return stem.replace("-", " ", 1)


def sentence(run, row_id):
    """The sentence of one run about one row: that it passed, or failed, left no output, or was running when the run ended; None for a
    row the run did not run (skipped, not reached) or excluded."""
    result, output = run["rows"][row_id]
    if result != RESULT_PASS and result not in FAILED_RESULTS:
        return None
    shown = output if output != NO_OUTPUT else "no output kept"
    text = (f"{run['card']} test boot ({run['date']}, BE {run['boot']}, kit commit "
            f"{run['kit'][:COMMIT_SHORT]}), kit row {KIT_ROW}: {invocation(output)} {VERBS[result]} ({shown}).")
    return text + (" " + REPORTED_SENTENCE if run.get("reported") and result == RESULT_PASS else "")


def row_states(runs):
    """row id -> what the runs say of it, card by card: the latest event of each card (a pass or a failure), in the order of the runs, with
    the pass a failure follows on the same card.  A failure on one card takes back the pass of that card only."""
    states = {}
    for run in runs:
        for row_id, (result, _output) in run["rows"].items():
            if result != RESULT_PASS and result not in FAILED_RESULTS:
                continue
            cards = states.setdefault(row_id, {})
            before = cards.pop(run["card"], None)
            earlier = before["pass"] if before else None
            cards[run["card"]] = {"run": run, "result": result, "pass": run if result == RESULT_PASS else earlier}
    return states


def state_text(row_id, cards):
    """The evidence sentences of a row: for each card its latest event, a failure followed by the pass it took back."""
    pieces = []
    for entry in cards.values():
        pieces.append(sentence(entry["run"], row_id))
        if entry["result"] != RESULT_PASS and entry["pass"] is not None:
            pieces += [sentence(entry["pass"], row_id), TAKEN_BACK]
    return " ".join(pieces)


def proof_run(cards):
    """The latest run that proves the row on a card whose latest word on it is a pass: None when every card ends with a failure."""
    passing = [entry["run"] for entry in cards.values() if entry["result"] == RESULT_PASS]
    return passing[-1] if passing else None


def latest_sentences(runs):
    """row id -> the evidence sentences of every row some run passed or failed."""
    return {row_id: state_text(row_id, cards) for row_id, cards in row_states(runs).items()}


def failure_history(runs):
    """row id -> [(card, the failing run, the pass it took back or None)] for the rows whose latest word on some card is a failure."""
    found = {}
    for row_id, cards in row_states(runs).items():
        history = [(card, entry["run"]["id"], entry["pass"]["id"] if entry["pass"] else None)
                   for card, entry in cards.items() if entry["result"] != RESULT_PASS]
        if history:
            found[row_id] = history
    return found


def taken_back(tree, device_dir, runs):
    """The rows that a run PROMOTED and a later failure on the same card takes back: the pass the failure took back was itself in the state
    proven.  A row that no run promoted (its status came from the host checks) is never demoted by a failure, however often the tools run."""
    manifest = manifest_lines(device_dir)
    by_id = {run["id"]: run for run in runs}
    found = set()
    for row_id, history in failure_history(runs).items():
        for _card, _failing, pass_id in history:
            if pass_id and row_id in manifest and classify(tree, device_dir, manifest, row_id, by_id[pass_id])[0] == PROVEN:
                found.add(row_id)
    return found


def host_part(evidence):
    """What an evidence text says besides run sentences: the host checks, without a claim that a run is still to come."""
    text = evidence or ""
    while LEADING.match(text):
        text = LEADING.sub("", text, count=1)
    text = PENDING.split(text, maxsplit=1)[0].strip()
    if text.startswith(HOST_ONLY):
        text = HOST_SIDE + text[len(HOST_ONLY):]
    return text


NOT_AT_BUILD_SENTENCE = ("The commit that the programs of that run were built from does not hold the line of this row and the build script, "
                         "so the run does not cover it.")


# ---- the state of a row: ONE function decides whether a run proves it -----------------------------------------------------------

# The named states of a row that a run names.  A state is what is decided; the sentence of an evidence text is made from it
# (STATE_SENTENCES), never the other way round, and the header's list, the promotion, the counts of the README and the report all read
# the same states (proof_states).  PROVEN is the only state that promotes.
PROVEN = "proven"
REPORTED_ONLY = "reported"
NO_BUILD = "no-build"
NO_LINE = "no-line"
UNKNOWN = "unknown-kit"
CHANGED = "changed"
NOT_AT_BUILD = "not-at-build"
FAILED = "failed"
STATES = (PROVEN, REPORTED_ONLY, NO_BUILD, NO_LINE, UNKNOWN, CHANGED, NOT_AT_BUILD, FAILED)
# What each state says in an evidence text, after the sentences of the runs (the reported sentence is part of the run's own sentence).
STATE_SENTENCES = {
    PROVEN: "", REPORTED_ONLY: "", FAILED: "", NO_BUILD: NO_BUILD_SENTENCE, NO_LINE: NO_LINE_SENTENCE, UNKNOWN: UNCOMPARED_SENTENCE,
    CHANGED: LATE_SENTENCE, NOT_AT_BUILD: NOT_AT_BUILD_SENTENCE,
}
# What each state says in a report, one row at a time.
STATE_REPORTS = {
    NO_BUILD: "its run kept no record of its build, so the code that ran is not known",
    NO_LINE: "it has no line in device-cuda-rows.txt (or there is no manifest), so the code its run exercised cannot be told",
    UNKNOWN: "the commit of its run is not in this repository, so the run cannot be compared",
    CHANGED: "the code changed after its run (%s)",
    NOT_AT_BUILD: "the commit its programs were built from does not hold its line and the build script",
}


def state_sentence(state, detail=None):
    """The sentence that a state adds to the evidence of a row."""
    text = STATE_SENTENCES[state]
    return text % detail if state == CHANGED else text


def evidence_for(row_evidence, text, state=PROVEN, detail=None):
    """The evidence text: the sentences of the runs, then the sentence of the state of the row (when it is not proven for a reason
    that is not the runs' own), then the host part."""
    host = host_part(row_evidence)
    added = state_sentence(state, detail)
    return text + (" " + added if added else "") + (" " + host if host else "")


# ---- what a run covers ---------------------------------------------------------------------------------------------------------

# The files of the device directory that are not code of a row: the tables of the runs and the scripts that read them.
NOT_CODE = ("runs/", "record_run.py", "device_runs.py", "device-cuda-rows.txt")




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




def code_committed_at(tree, device_dir, kit, row_line):
    """Whether the kit commit of a run holds what the row ran: its line of device-cuda-rows.txt and the build script of the programs.
    False when the repository cannot be asked (no repository, or it does not know the commit): nothing is claimed then."""
    rel = str(Path(device_dir).relative_to(tree))
    manifest = vcs(tree, "show", f"{kit}:{rel}/device-cuda-rows.txt")
    build = vcs(tree, "cat-file", "-t", f"{kit}:{rel}/build.sh")
    return bool(manifest) and build == "blob" and row_line in manifest.splitlines()




def change_after_run(tree, changes, run_kit):
    """The commit of a change that the kit commit of the run does not contain, or None when it contains them all; UNKNOWN when the
    repository does not know the kit commit (nothing can be said, so nothing is promoted)."""
    if vcs(tree, "cat-file", "-t", run_kit) != "commit":
        return UNKNOWN
    for commit in sorted(changes):
        if subprocess.run(["git", "-C", str(tree), "merge-base", "--is-ancestor", commit, run_kit]).returncode:
            return commit[:COMMIT_SHORT]
    return None


def classify(tree, device_dir, manifest, row_id, run):
    """(state, detail) of a row whose latest word on some card is the pass of this run.  PROVEN needs all of: the run is not marked
    reported; it kept the record of its build; the row has a line in the manifest; the repository knows the kit commit and that commit
    holds the last change of the code the row names; and the commit the programs were built from holds the row's line and the build
    script.  Anything else is the first of the states that fits, in this order."""
    if run.get("reported"):
        return REPORTED_ONLY, None
    if not run.get("build_commit"):
        return NO_BUILD, None
    if row_id not in manifest:
        return NO_LINE, None
    late = change_after_run(tree, row_changes(tree, device_dir, row_id, manifest), run["kit"])
    if late == UNKNOWN:
        return UNKNOWN, None
    if late:
        return CHANGED, late
    if not code_committed_at(tree, device_dir, run["build_commit"], manifest[row_id]):
        return NOT_AT_BUILD, None
    return PROVEN, None


def proof_states(tree, device_dir, runs):
    """row id -> (state, detail) for every row some run passed or failed: the one decision that coverage_test.py (the header's list),
    record_run.py (the promotion), the counts of the README and the report all read."""
    manifest = manifest_lines(device_dir)
    found = {}
    for row_id, cards in row_states(runs).items():
        run = proof_run(cards)
        found[row_id] = (FAILED, None) if run is None else classify(tree, device_dir, manifest, row_id, run)
    return found


def count_states(states):
    """state -> number of rows, for every state (zero too)."""
    counts = dict.fromkeys(STATES, 0)
    for state, _detail in states.values():
        counts[state] += 1
    return counts


def counts_line(counts):
    """The one line that says how many rows are in each state: coverage_test.py prints it and the README holds it, so that a number in
    the README is the number of the checker."""
    return ("Rows that a run names, by state: proven by a run of committed code %d; reported by an old run %d; run without a record of its "
            "build %d; with no line in the manifest %d; run at a commit this repository does not know %d; changed after their run %d; "
            "built from a commit that lacks them %d; failed %d."
            % (counts[PROVEN], counts[REPORTED_ONLY], counts[NO_BUILD], counts[NO_LINE], counts[UNKNOWN], counts[CHANGED],
               counts[NOT_AT_BUILD], counts[FAILED]))


def unproven_rows(statuses, states):
    """The rows the header's device_unproven_rows must list: every covered-untested row that no run proves.  statuses is row id -> status.
    The one rule that coverage_test.py checks and record_run.py writes."""
    return {row_id for row_id, status in statuses.items() if status == "covered-untested" and states.get(row_id, (None,))[0] != PROVEN}


def header_problem(statuses, listed, states):
    """What is wrong with the header's list, or None: a row on it that is not covered-untested or that a run proves, or a row that
    should be on it and is not."""
    wanted = unproven_rows(statuses, states)
    extra = sorted(set(listed) - wanted)
    if extra:
        return f"{extra} listed in device_unproven_rows, and not covered-untested rows that no run proves (run record_run.py)"
    lacking = sorted(wanted - set(listed))
    return f"device_unproven_rows lacks {lacking}" if lacking else None


def readme_problem(text, counts):
    """What is wrong with the README, or None: it must hold the line of the counts of the states."""
    line = counts_line(counts)
    return None if line in text else f"README.md does not hold the counts of the checker: {line}"


# ---- the log of a run backs its table (coverage_test.py runs it on every run; the test of the kit row runs it on the rows the kit wrote) ----

LOG_RUNNING = re.compile(r"^running (\S+) for (\S+)$")
LOG_FINAL = re.compile(r"^(\d+) of (\d+) failed")


def log_entries(run):
    """The lines of the log of a run before its end.  A run that ended with its kit row ends with "F of N failed", N the rows of the table
    and F the rows that failed (failed, or left no output).  A run marked incomplete ends with the last row it reached and has no such
    line."""
    final = LOG_FINAL.match(run["log"][-1]) if run["log"] else None
    results = [result for result, _output in run["rows"].values()]
    failed = results.count(RESULT_FAIL) + results.count(RESULT_TIMEOUT)
    absent = results.count(RESULT_MISSING)
    if run["incomplete"] is not None:
        if final is not None or not run["log"] or run["log"][-1].split()[-1] != run["incomplete"]:
            raise SystemExit(f"{run['id']}: an incomplete run's log ends with the last row it reached, {run['incomplete']}: {run['log'][-1:]}")
        return run["log"]
    if final is None or int(final.group(2)) != len(run["rows"]) or not failed <= int(final.group(1)) <= failed + absent:
        raise SystemExit(f"{run['id']}: the log does not end with 'F of {len(run['rows'])} failed' for the {failed} failed rows: "
                 f"{run['log'][-1:] or 'empty'}")
    return run["log"][:-1]


def check_log(run):
    """The log of a run backs its table: every "running PROGRAM for ROW" names a row of the table that was reached, with that program's
    output, and every output of a passed row was run."""
    logged = set()
    reached = (RESULT_PASS, RESULT_EXCLUDED, RESULT_SKIPPED, *FAILED_RESULTS)
    for entry in log_entries(run):
        seen = LOG_RUNNING.match(entry)
        if seen is None:
            raise SystemExit(f"{run['id']}: a line of the log that is no run of a row: {entry}")
        program, row_id = seen.groups()
        result, output = run["rows"].get(row_id, (None, ""))
        if result not in reached or (output != NO_OUTPUT and output.split("-")[0].removesuffix(".out") != program):
            raise SystemExit(f"{run['id']}: the log runs {program} for {row_id}, the table says {result} {output}")
        logged.add(output)
    missing = sorted({out for res, out in run["rows"].values() if res == RESULT_PASS} - logged)
    if missing:
        raise SystemExit(f"{run['id']}: the table names outputs that the log never ran: {missing}")
