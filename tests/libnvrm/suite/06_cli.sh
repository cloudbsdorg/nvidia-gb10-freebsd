#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 6 of 13: cli
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- CLI ----------------------------------------------------------------
$INFO --help >/dev/null; rc=$?
expect_rc "--help rc 0" $rc 0
$INFO --help | grep -q -- '--jsonl'
rc=$?
expect_rc "--help describes --jsonl" $rc 0
$INFO --bogus >/dev/null 2>&1; rc=$?
expect_rc "unknown option: rc 2" $rc 2
$INFO extra >/dev/null 2>&1; rc=$?
expect_rc "extra argument: rc 2" $rc 2
$INFO --json --jsonl >/dev/null 2>"$W/u1.err"; rc=$?
expect_rc "two output modes: rc 2" $rc 2
grep -q 'exclude each other' "$W/u1.err"; rc=$?
expect_rc "two output modes: the message says why" $rc 0
$INFO --schema --backend fake >/dev/null 2>"$W/u2.err"; rc=$?
expect_rc "--schema with --backend: rc 2" $rc 2
grep -q 'takes no --backend' "$W/u2.err"; rc=$?
expect_rc "--schema with --backend: the message says why" $rc 0
NVRM_FAKE_PROFILE=discrete $INFO >"$W/text.out"; rc=$?
expect_rc "text mode rc" $rc 0
grep -q 'sm_count  *36' "$W/text.out" && grep -q 'family  *GB20x' "$W/text.out"
rc=$?
expect_rc "text mode shows the values" $rc 0
grep -q 'built for RM 580.178.04, running RM 580.178.04' "$W/text.out"; rc=$?
expect_rc "text mode shows the built-for and the running RM version" $rc 0
for v in 'RM API version 580.178.04' 'library version 2.3.0' 'library symbol version NVRM_2.3' 'schema version 2.8'; do
	grep -Fqx "$v" "$W/text.out"; rc=$?
	expect_rc "text mode shows the version string: $v" $rc 0
done
grep -q 'vbios  *96\.06\.1e\.00\.4a (rm)' "$W/text.out" && grep -q 'gsp_firmware  *580\.178\.04 (rm)' "$W/text.out"; rc=$?
expect_rc "text mode shows the VBIOS and GSP firmware version strings" $rc 0
$INFO --help >"$W/help.out"
grep -Fq '  --json      one JSON document (schema nvrm-info/2); versions are' "$W/help.out" && grep -Fqx '              strings plus integer parts' "$W/help.out" && grep -Fq '  --jsonl     JSON Lines: header, one record per GPU, end record;' "$W/help.out" && grep -Fqx '              versions are strings plus integer parts' "$W/help.out"
rc=$?
expect_rc "--help folds version strings and integer parts into both JSON descriptions" $rc 0
grep -q 'pci_bus  *13 ' "$W/text.out"; rc=$?
expect_rc "text mode prints the PCI location in decimal like pciconf" $rc 0
# the text view lists every field of the table (it walks the same table)
python3 -I - "$W/out.json" "$W/text.out" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))["devices"][0]
text = open(sys.argv[2]).read()
names = [k for g in ("identity", "gpu", "memory", "versions") for k in doc[g]]
missing = [n for n in names if (" " + n + " ") not in text]
assert not missing, missing
PY
rc=$?
expect_rc "text mode names every field of the JSON device" $rc 0
for f in open version list gpu_open limit; do
	NVRM_FAKE_FAIL=$f $INFO --json >"$W/err.json"; rc=$?
	expect_rc "failure '$f': --json exits 1" $rc 1
	$VAL "$W/err.json"; rc=$?
	expect_rc "failure '$f': the error record validates" $rc 0
	NVRM_FAKE_FAIL=$f $INFO --jsonl >"$W/err.jsonl"; rc=$?
	expect_rc "failure '$f': --jsonl exits 1" $rc 1
	grep -q '"kind":"error"' "$W/err.jsonl"; rc=$?
	expect_rc "failure '$f': --jsonl prints an error record" $rc 0
	NVRM_FAKE_FAIL=$f $INFO >"$W/err.txt" 2>"$W/err.stderr"; rc=$?
	expect_rc "failure '$f': text mode exits 1 with a message on stderr" $rc 1
	[ -s "$W/err.stderr" ]; rc=$?
	expect_rc "failure '$f': stderr is not empty" $rc 0
done
# no GPU is a result, not an error: exit 0, empty devices, valid against the schema
NVRM_FAKE_FAIL=nogpu $INFO --json >"$W/nogpu.json"; rc=$?
expect_rc "no GPU: --json exits 0" $rc 0
$VAL "$W/nogpu.json"; rc=$?
expect_rc "no GPU: --json validates (devices may be empty)" $rc 0
python3 -I -c "
import json,sys
d=json.load(open(sys.argv[1]))
assert d['kind']=='document' and d['devices']==[], d
assert d['backend']=='fake'
" "$W/nogpu.json"; rc=$?
expect_rc "no GPU: the document says devices []" $rc 0
NVRM_FAKE_FAIL=nogpu $INFO --jsonl >"$W/nogpu.jsonl"; rc=$?
expect_rc "no GPU: --jsonl exits 0" $rc 0
$VAL "$W/nogpu.jsonl"; rc=$?
expect_rc "no GPU: --jsonl validates" $rc 0
[ "$(wc -l <"$W/nogpu.jsonl" | tr -d ' ')" = 2 ] && grep -q '"kind":"header"' "$W/nogpu.jsonl" && grep -q '"kind":"end","count":0' "$W/nogpu.jsonl"; rc=$?
expect_rc "no GPU: --jsonl is a header and an end record with count 0" $rc 0
NVRM_FAKE_FAIL=nogpu $INFO >"$W/nogpu.txt" 2>"$W/nogpu.err"; rc=$?
expect_rc "no GPU: text mode exits 0" $rc 0
grep -q 'no GPU is attached' "$W/nogpu.txt" && [ ! -s "$W/nogpu.err" ]; rc=$?
expect_rc "no GPU: text mode says so on standard output and not on standard error" $rc 0
# a no-backend failure is still an error (the driver is not there at all)
NVRM_FAKE_FAIL=open $INFO --json >"$W/nodrv.json"; rc=$?
expect_rc "no driver (open fails): still exit 1" $rc 1
unset NVRM_BACKEND
# without a backend (no rm device unless the driver is loaded)
if [ ! -e /dev/nvidiactl ]; then
	$INFO --json >"$W/nb.json"; rc=$?
	expect_rc "no /dev/nvidiactl and no backend named: exit 1" $rc 1
	$VAL "$W/nb.json"; rc=$?
	expect_rc "no backend: the error record validates" $rc 0
	grep -q 'no_backend' "$W/nb.json"; rc=$?
	expect_rc "no backend: the code is no_backend" $rc 0
	grep -q 'kernel module is not loaded' "$W/nb.json" && grep -q -- '--backend fake' "$W/nb.json"; rc=$?
	expect_rc "no backend: the tool names the real fix and its own flag" $rc 0
else
	printf 'skip no-backend check: /dev/nvidiactl exists on this host\n'
fi
$INFO --backend nope --json | grep -q 'no_backend'; rc=$?
expect_rc "--backend nope names the failure" $rc 0
# a failed run into a closed pipe is still a failure
(NVRM_BACKEND=fake NVRM_FAKE_FAIL=version $INFO --json; echo $? >"$W/epipe-fail.rc") | true
[ "$(cat "$W/epipe-fail.rc")" = 1 ]; rc=$?
expect_rc "a failed enumeration into a closed pipe still exits 1" $rc 0
# EPIPE: a reader that quits early is not an error
P32=discrete; i=1; while [ $i -lt 32 ]; do P32="$P32,discrete"; i=$((i+1)); done
(NVRM_BACKEND=fake NVRM_FAKE_PROFILE=$P32 $INFO --jsonl; echo $? >"$W/epipe.rc") | head -1 >/dev/null
[ "$(cat "$W/epipe.rc")" = 0 ]; rc=$?
expect_rc "--jsonl into a closed pipe exits 0, no crash" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=$P32 $INFO --jsonl | $VAL /dev/stdin >/dev/null; rc=$?
expect_rc "32 GPUs stream validates" $rc 0
# the tool really runs in capability mode: ktrace is not needed, procstat is
# not available for a finished process, so the proof is cap_test; here the
# binary must reference cap_enter.
nm -D "$INFO" 2>/dev/null | grep -q cap_enter || nm "$INFO" | grep -q cap_enter
rc=$?
expect_rc "nvrm-info calls cap_enter" $rc 0

