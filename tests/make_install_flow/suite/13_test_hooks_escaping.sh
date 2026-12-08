#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 13 of 18: test hooks escaping
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# ---- test hooks, package list, escaping, hand-restore hint, rollback ------

# fn_extract FILE NAME...: the named top-level shell functions of FILE.
fn_extract() {
	_fe_file=$1
	shift
	for _fe_n in "$@"; do
		awk -v n="$_fe_n" '$0 ~ "^" n "\\(\\) \\{" { copy = 1 } copy { print } copy && /^}/ { copy = 0 }' "$_fe_file"
	done
}
fn_extract "$repo/scripts/lib.sh" test_hook > "$S/hook-fns.sh"
fn_extract "$repo/scripts/make/common.sh" mk_hook tool_table pkgs_needed \
    pkgs_needed_list >> "$S/hook-fns.sh"
fn_extract "$repo/scripts/make/preflight.sh" esc_bytes json_str >> "$S/hook-fns.sh"
fn_extract "$repo/scripts/make/stage.sh" blk_esc blk_unesc >> "$S/hook-fns.sh"
fn_extract "$repo/scripts/make/transaction.sh" sh_quote >> "$S/hook-fns.sh"
for _fn in test_hook mk_hook esc_bytes json_str blk_esc blk_unesc tool_table pkgs_needed pkgs_needed_list sh_quote; do
	( . "$S/hook-fns.sh"; command -v "$_fn" > /dev/null ) \
	    || bad "the function $_fn is missing from the make steps or lib.sh"
done

# A test hook never takes effect for root, nor while installing without a
# DESTDIR; it needs GB10_TEST_HOOKS=1 and works for a user with a DESTDIR.
hook_try() {
	# hook_try UID INSTALLING DESTDIR HOOKS: what mk_hook prints (and its status)
	(
		. "$S/hook-fns.sh"
		_uid=$1
		id() { printf '%s\n' "$_uid"; }
		_installing=$2
		DESTDIR=$3
		GB10_TEST_HOOKS=$4
		GB10_TEST_INSTALL=/some/where/install
		export GB10_TEST_HOOKS GB10_TEST_INSTALL
		mk_hook GB10_TEST_INSTALL /usr/bin/install 2>/dev/null
		echo "rc=$?"
	)
}
_h1=$(hook_try 0 1 /stage 1)
_h2=$(hook_try 1001 1 '' 1)
_h3=$(hook_try 1001 1 /stage 1)
_h4=$(hook_try 1001 1 /stage 0)
_h5=$(hook_try 1001 0 '' 1)
if [ "$_h1" = "rc=1" ] && [ "$_h2" = "rc=1" ] \
    && [ "$_h3" = "/some/where/install
rc=0" ] && [ "$_h4" = "/usr/bin/install
rc=0" ] && [ "$_h5" = "/some/where/install
rc=0" ]; then
	ok "a test hook is refused for root and when installing without a DESTDIR, and needs GB10_TEST_HOOKS=1"
else
	bad "test hook gate: root=[$_h1] nodest=[$_h2] user=[$_h3] nohooks=[$_h4] notinstalling=[$_h5]"
fi
sed -n '/^# Test hooks\./,/^# Exit status/p' "$repo/scripts/make.sh" > "$S/hook-doc.txt"
_undoc=$(for _hk in $(cat "$repo/scripts/make.sh" "$repo"/scripts/make/*.sh | grep -o 'GB10_TEST_[A-Z_]*' | sort -u); do
	grep -q "$_hk" "$S/hook-doc.txt" || printf '%s ' "$_hk"
done)
if [ -z "$_undoc" ] && [ -s "$S/hook-doc.txt" ]; then
	ok "every GB10_TEST_ hook is documented in the make.sh header"
else
	bad "undocumented test hooks: ${_undoc:-the header section is missing}"
fi

# The package list is stdout only; stderr is the reason after a failure and
# nothing otherwise.
_pl=$(. "$S/hook-fns.sh"
	pkgs_needed() { printf 'nvgb10-test-pkg\n'; echo 'warning: -f bogus' >&2; }
	pkgs_needed_list)
_pf1=$(. "$S/hook-fns.sh"
	pkgs_needed() { printf 'half\n'; echo 'pkg: no repository' >&2; return 1; }
	pkgs_needed_list; echo "rc=$?")
if [ "$_pl" = nvgb10-test-pkg ] && [ "$_pf1" = "pkg: no repository
rc=1" ]; then
	ok "a warning on stderr stays out of the package list; a failure's stderr is its reason"
else
	bad "package list: success=[$_pl] failure=[$_pf1]"
fi

# json_str and blk_esc: no byte is special; every control character is
# escaped; blocker fields round-trip any byte.
_bytes=$(printf 'a\001b\002c\003d\033e\177f\rg\th|i\\j"k\nl')
_rt=$(. "$S/hook-fns.sh"; _e=$(blk_esc "$_bytes"); blk_unesc "$_e")
_one=$(. "$S/hook-fns.sh"; blk_esc "$_bytes" | grep -c '[^ -~]')
if [ "$_rt" = "$_bytes" ] && [ "$_one" = 0 ] \
    && [ "$(. "$S/hook-fns.sh"; blk_esc "$(printf 'x|y')")" = 'x\py' ]; then
	ok "a blocker field round-trips every control character, a pipe and a backslash"
else
	bad "blocker escaping round trip: [$(printf '%s' "$_rt" | od -An -c | head -n 2 | tr '\n' ' ')]"
fi
_js=$(. "$S/hook-fns.sh"; json_str "$_bytes")
if printf '%s' "$_js" | JS_WANT=$_bytes python3 -I -c '
import json, os, sys
raw = sys.stdin.read()
assert all(ord(c) >= 32 for c in raw), raw
assert json.loads("\"" + raw + "\"") == os.environ["JS_WANT"], raw'; then
	ok "json_str output is valid JSON for every control character and gives the input back"
else
	bad "json_str: $(printf '%s' "$_js" | od -An -c | head -n 3 | tr '\n' ' ')"
fi

# The hand-restore hint can be pasted: paths with a space, a quote or a
# command substitution.
TH="$S/txn hint \$(touch $S/pwned) it's"
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	printf 'original\n' > "$_txn_root/f"
	txn_backup /f
	printf 'replacement\n' > "$_txn_root/f"
	printf '/f F:%s\n' "$(/sbin/sha256 -q "$_txn_root/f")" > "$_txn_intents"
	mv() { return 1; }
	false
	txn_exit
) > "$S/txn-hint.out" 2>&1
_cmd=$(sed -n 's/.*restore it by hand with: //p' "$S/txn-hint.out" | head -n 1)
if [ -n "$_cmd" ] && sh -c "$_cmd" && [ "$(cat "$TH/root/f")" = original ] && [ ! -e "$S/pwned" ]; then
	ok "the hand-restore hint is pasteable for a path with a space, a quote and a command substitution"
else
	bad "hand-restore hint: [$_cmd] $(cat "$TH/root/f" 2>/dev/null)"
fi

# A restore file which cannot be removed is named, not forgotten.
TH=$S/txn-leftrm
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	printf 'original\n' > "$_txn_root/f"
	txn_backup /f
	printf 'replacement\n' > "$_txn_root/f"
	printf '/f F:%s\n' "$(/sbin/sha256 -q "$_txn_root/f")" > "$_txn_intents"
	mv() { return 1; }
	rm() { return 1; }
	false
	txn_exit
) > "$TH.out" 2>&1
if grep -q 'the private restore file .*f\.rollback\.[A-Za-z0-9]* is left' "$TH.out"; then
	ok "a private restore file which cannot be removed is named in the rollback report"
else
	bad "leftover restore file hidden: $(tr '\n' ' ' < "$TH.out")"
fi

# A directory this run created is removed or reported even after another
# directory failed to go.
TH=$S/txn-dirs
(
	. "$S/txn-test-lib.sh"
	txn_fixture "$TH/root"
	_w=$_txn_root/a/w
	_txn_dir=$_w/backups
	_txn_records=$_w/backup.list
	_txn_intents=$_w/intents
	mkdir -p -- "$_txn_dir" "$_txn_root/a/b"
	: > "$_txn_records"
	: > "$_txn_intents"
	_newdirs="
/a
/a/b"
	rmdir() { case $2 in */a/b) return 1 ;; esac; command rmdir "$@"; }
	false
	txn_exit
) > "$TH.out" 2>&1
if grep -q 'rollback-failed /a/b:' "$TH.out" && grep -q 'rollback-failed /a:' "$TH.out" \
    && ! grep -q '^rollback: restored$' "$TH.out"; then
	ok "a directory this run created is never skipped without a report"
else
	bad "directory left unreported: $(tr '\n' ' ' < "$TH.out")"
fi

# Install stubs: a link written then a signal; a signal right after the name
# of a temporary neighbour is made.
LB=$S/linkbin
mkdir -p -- "$LB"
cat > "$LB/ln" <<'XEOF'
#!/bin/sh
/bin/ln "$@"
_rc=$?
case $* in *"${TEST_LN_KILL:-@@none@@}"*) kill -TERM "$PPID" ;; esac
exit $_rc
XEOF
cat > "$LB/mktemp" <<'XEOF'
#!/bin/sh
_out=$(/usr/bin/mktemp "$@") || exit 1
printf '%s\n' "$_out"
case $* in
*"${TEST_MKTEMP_KILL:-@@none@@}"*) kill -TERM "$PPID" ;;
esac
exit 0
XEOF
chmod 755 "$LB/ln" "$LB/mktemp"
for _scase in ln mktemp; do
	D19=$S/d19-$_scase
	new_dest "$D19"
	snap "$D19" > "$S/stub-$_scase.before"
	if [ "$_scase" = ln ]; then _senv=TEST_LN_KILL=libnvrm.so.new; else _senv=TEST_MKTEMP_KILL=/boot/modules/nvidia.ko.new; fi
	(export "$_senv" GB10_TEST_LN="$LB/ln" GB10_TEST_MKTEMP="$LB/mktemp"
	 run_install "$W8" "$D19" "$S/stub-$_scase.out" ACCEPT_NVIDIA_LICENSE=1)
	rc=$?
	snap "$D19" > "$S/stub-$_scase.after"
	if [ "$rc" = 1 ] && cmp -s "$S/stub-$_scase.before" "$S/stub-$_scase.after" \
	    && ! grep -q 'another process' "$S/stub-$_scase.out" \
	    && grep -q 'was restored' "$S/stub-$_scase.out"; then
		ok "a signal during the $_scase step of a temporary neighbour leaves the destination as it was"
	else
		bad "signal during $_scase (rc $rc): $(diff "$S/stub-$_scase.before" "$S/stub-$_scase.after" | head -n 4 | tr '\n' ' ') $(tail -n 5 "$S/stub-$_scase.out" | tr '\n' ' ')"
	fi
done

# The licence question appears on the terminal, not in a captured log.
W11=$S/w11
D11=$S/d11
plant_work "$W11"
new_dest "$D11"
run_tty "$W11" "$D11" "$S/lic.out" '\nyes\n'
if grep -q 'Do you accept the NVIDIA driver licence' "$S/lic.out" \
    && grep -q 'install: installed' "$S/lic.out" \
    && ! grep -rq 'Do you accept' "$W11/logs"; then
	ok "the licence explanation and question are shown on the terminal"
else
	bad "licence prompt: $(tr -d '\r' < "$S/lic.out" | tail -n 6 | tr '\n' ' ')"
fi

# A DESTDIR that is not the user's needs root.
_pf=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=none MK_DESTDIR=/usr/local sh "$repo/scripts/make.sh" preflight --json 2>/dev/null)
_pu=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=none MK_DESTDIR="$D11" sh "$repo/scripts/make.sh" preflight --json 2>/dev/null)
if printf '%s\n' "$_pf" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
r = [x for x in d["status"] if x["name"] == "root"][0]
assert r["state"] == "missing", r' \
    && printf '%s\n' "$_pu" | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
r = [x for x in d["status"] if x["name"] == "root"][0]
assert r["state"] == "ok", r'; then
	ok "preflight needs root for a DESTDIR the user does not own"
else
	bad "root item: $(printf '%s' "$_pf" | head -c 300)"
fi

# The transaction trap is set before its private directory exists.
_trap=$(grep -n 'trap txn_exit' "$repo/scripts/make/transaction.sh" | head -n 1 | cut -d: -f1)
_mk=$(grep -n 'mktemp -d "\$_d\$STATEDIR' "$repo/scripts/make/transaction.sh" | head -n 1 | cut -d: -f1)
if [ -n "$_trap" ] && [ -n "$_mk" ] && [ "$_trap" -lt "$_mk" ]; then
	ok "the rollback trap is set before the private directory is made"
else
	bad "trap at line ${_trap:-none}, mktemp at line ${_mk:-none}"
fi

# JSON=1 with JSONL=1: JSONL wins, one stderr note, help says so.
D12=$S/d12
new_dest "$D12"
run_install "$W11" "$D12" "$S/both.out" ACCEPT_NVIDIA_LICENSE=1 JSON=1 JSONL=1
rc=$?
if [ "$rc" = 0 ] && [ "$(grep -c 'JSON=1 is ignored' "$S/both.out.err")" = 1 ] \
    && python3 -I - "$S/both.out" <<'PEOF'
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
assert len(rows) > 1 and all(r.get("kind") == "progress" for r in rows[:-1])
PEOF
then ok "JSON=1 JSONL=1 gives JSONL and one note on stderr"
else bad "both switches (rc $rc): $(head -c 300 "$S/both.out.err" | tr '\n' ' ')"; fi
if (cd "$repo" && make -s help) | grep -q 'JSONL=1 wins'; then
	ok "the help says JSONL wins over JSON"
else
	bad "help does not say JSONL wins"
fi

# Success instructions: the staged case, and the root tool the user has.
if python3 -I - "$S/installed.json" <<'PEOF'
import json, sys
d = json.load(open(sys.argv[1]))
# A staged install has no next step: the files are only staged, so there is
# nothing to run here, and the explanation is the note.
assert d["next"] == [], d["next"]
assert not any("kldload" in n for n in d["next"]), d["next"]
assert "staged under" in d["note"], d["note"]
PEOF
then ok "a DESTDIR install says the files are staged, and has no next step"
else bad "DESTDIR next steps: $(tr -d '\n' < "$S/installed.json" | head -c 300)"; fi
_ns=
for _m in root doas sudo su; do
	_ns="$_ns$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=$_m MK_DESTDIR= sh "$repo/scripts/make.sh" _next-steps 2>/dev/null | grep kldload | head -n 1)|"
done
if [ "$_ns" = "kldload nvidia-drm|doas kldload nvidia-drm|sudo kldload nvidia-drm|su root -c 'kldload nvidia-drm'|" ]; then
	ok "the root tool the user has is the one named"
else
	bad "next steps by root method: $_ns"
fi

# GB10_WORK with a tilde; bench-report without HOME.
mkdir -p -- "$S/fakehome"
if HOME=$S/fakehome GB10_WORK='~/tw' SCRIPT_UNDER_TEST=$repo/scripts/native-llm-bench python3 -I -c '
import os, runpy
m = runpy.run_path(os.environ["SCRIPT_UNDER_TEST"])
o = m["parse_cli"](["--gpu", "radeon"])
assert o["out"].startswith(os.environ["HOME"] + "/tw/"), o["out"]'; then
	ok "GB10_WORK with a tilde expands again"
else
	bad "native-llm-bench GB10_WORK tilde"
fi
if env -u HOME ONLY=none sh "$repo/scripts/bench-report.sh" cuda "$S/bench-out" > "$S/bench.out" 2>&1; then
	ok "bench-report runs without HOME"
else
	bad "bench-report without HOME: $(head -c 200 "$S/bench.out")"
fi

# Schema registration and fixture are part of the machine-output contract.
if python3 -I - "$repo" "$S/installed.json" "$S/blocked.json" <<'EOF'
import json, os, re, sys
repo = sys.argv[1]
schema = json.load(open(os.path.join(repo, "schema/make-install-2.schema.json")))
fixture = json.load(open(os.path.join(repo, "tests/fixtures/make-install.json")))
samples = json.load(open(os.path.join(repo, "schema/samples.json")))["samples"]
row = [s for s in samples if s.get("schema") == "schema/make-install-2.schema.json"
       and s.get("fixture") == "tests/fixtures/make-install.json"]
assert len(row) == 1, row
# The progress records of the same contract are registered too: the schema
# has both shapes.
prow = [s for s in samples if s.get("fixture") == "tests/fixtures/make-install-progress.jsonl"]
assert len(prow) == 1 and prow[0]["schema"] == "schema/make-install-2.schema.json", prow
# The driver emits the version of the schema: one constant, one contract.
_mk = open(os.path.join(repo, "scripts/make/install.sh")).read()
_mv = re.search(r"^install_schema_version=(\S+)$", _mk, re.M)
assert _mv, "make.sh has no install_schema_version"
assert _mv.group(1) == schema["version"], (_mv.group(1), schema["version"])
# Version 2 is a union of the two shapes the contract has: the progress
# record and the summary record.  A consumer dispatches on the version and
# on kind, and every record it gets validates against one of the branches.
assert "oneOf" in schema, sorted(schema)
assert len(schema["oneOf"]) == 2, schema["oneOf"]
summary = schema["$defs"]["summary"]
progress = schema["$defs"]["progress"]
assert summary["properties"]["tool"]["const"] == "install"
assert summary["properties"]["outcome"]["enum"] == ["installed", "blocked", "interrupted"]
assert set(summary["required"]) == {"schema_version", "schema_version_major",
                                     "schema_version_minor", "tool", "kind",
                                     "outcome", "blockers", "installed", "next"}
assert progress["properties"]["kind"]["const"] == "progress"
assert set(progress["required"]) == {"schema_version", "schema_version_major",
                                     "schema_version_minor", "tool", "kind",
                                     "phase", "message"}
# The summary record carries the discriminator the contract promises: a
# consumer dispatches on kind, and every record it gets has one.
assert summary["properties"]["kind"]["const"] == "summary"
assert "kind" in summary["required"]
assert fixture.get("kind") == "summary", fixture
# The notes about the next steps are their own field, and it is optional (a
# blocked install has no next steps and so no note).
assert summary["properties"]["note"]["type"] == "string"
assert "note" not in summary["required"]
assert fixture.get("note"), fixture
# How to resume an interrupted install is its own field too, and it is
# optional: only the interrupted outcome has one.
assert summary["properties"]["resume"]["type"] == "string"
assert "resume" not in summary["required"]
# The next steps belong to an installed install alone.  The schema says so,
# and the wording names the other outcomes.
_next_doc = summary["properties"]["next"]["description"]
assert "installed install" in _next_doc, _next_doc
assert "blocked install" in _next_doc, _next_doc
assert "interrupted install" in _next_doc, _next_doc
# The steps that need a root shell are named by index; the field is optional.
assert summary["properties"]["requires_root_shell"]["type"] == "array"
assert "requires_root_shell" not in summary["required"]
# The note is prose and it may name a command; the commands to run are in
# next.  The schema says so, and the note that is emitted says it too.
assert "make configure YES=1" in summary["properties"]["note"]["description"], \
    summary["properties"]["note"]["description"]
assert "Never a command" not in summary["properties"]["note"]["description"], \
    summary["properties"]["note"]["description"]
for doc in (fixture, json.load(open(sys.argv[2])), json.load(open(sys.argv[3]))):
    # The document names the contract it follows: the version of the schema
    # is the version every document carries, with its parts as integers.
    assert doc["schema_version"] == schema["version"], (doc["schema_version"], schema["version"])
    assert doc["schema_version_major"] == 2 and doc["schema_version_minor"] == 1, doc
    assert doc["tool"] == "install"
    assert doc["outcome"] in ("installed", "blocked", "interrupted")
    assert isinstance(doc["blockers"], list) and isinstance(doc["installed"], list) and isinstance(doc["next"], list)
    for i, b in enumerate(doc["blockers"]):
        assert b["index"] == i and set(b) == {"index", "name", "reason", "fix"}
    for item in doc["installed"]:
        assert set(item) == {"path", "mode"} and item["path"].startswith("/")
EOF
then ok "install schema, sample registration and fixture agree with real output"; else bad "install schema or fixture"; fi

