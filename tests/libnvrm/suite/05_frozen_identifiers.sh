#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 5 of 13: frozen identifiers
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- frozen identifiers: reason ids, error codes, sources, capability names ----
# The baseline file lists them; the schema may add but never remove, rename or
# renumber one.  The check also runs on the schema the BUILT tool prints, so a
# library change that the schema file does not show is still caught.
IDS=$L/schema/nvrm-info-1.ids
IDCHK="python3 -I $T/ids_check.py"
$IDCHK --strict "$SCHEMA" "$IDS"; rc=$?
expect_rc "identifiers: the schema file and the frozen baseline list the same identifiers" $rc 0
$INFO --schema >"$W/built-schema.json"
$IDCHK --strict "$W/built-schema.json" "$IDS"; rc=$?
expect_rc "identifiers: the schema the built tool prints and the frozen baseline list the same identifiers" $rc 0
# the schema minor is one number: SCHEMA_MINOR in the library, the constant in the
# schema file, the schema_minor of the output and the minor nvrm(7) names
minor_ok() {	# minor_ok DIR (nvrm_json_priv.h, schema/, man/nvrm.7): 0 when they agree
	_m=$(sed -n 's/^#define SCHEMA_MINOR[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$1/nvrm_json_priv.h")
	[ -n "$_m" ] || return 1
	_s=$(sed -n 's/.*"schema_minor": { "const": \([0-9]*\) }.*/\1/p' "$1/schema/nvrm-info-2.schema.json" | sort -u)
	[ "$_s" = "$_m" ] && grep -q "^minor $_m;\$" "$1/man/nvrm.7"
}
minor_ok "$L"; rc=$?
expect_rc "schema minor: SCHEMA_MINOR, the schema file and nvrm(7) agree" $rc 0
MINOR=$(sed -n 's/^#define SCHEMA_MINOR[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$L/nvrm_json_priv.h")
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete $INFO --json | python3 -I -c "import json,sys; sys.exit(0 if json.load(sys.stdin)['schema_minor']==int(sys.argv[1]) else 1)" "$MINOR"; rc=$?
expect_rc "the output says schema_minor $MINOR (the library's SCHEMA_MINOR)" $rc 0
minor_plant() {	# minor_plant NAME WANT(ok|bad) [lib|schema|man]...: bump that file's minor
	_p=$W/minorplant.$1; _w=$2; shift 2; rm -rf "$_p"; mkdir -p "$_p"
	cp "$L/nvrm_json_priv.h" "$_p/"; cp -R "$L/schema" "$L/man" "$_p/"
	_n=$((MINOR + 1))
	for _f in "$@"; do
		case $_f in
		lib) sed -i '' "s/^#define SCHEMA_MINOR\([[:space:]]*\)$MINOR/#define SCHEMA_MINOR\1$_n/" "$_p/nvrm_json_priv.h" ;;
		schema) sed -i '' "s/\"schema_minor\": { \"const\": $MINOR }/\"schema_minor\": { \"const\": $_n }/" "$_p/schema/nvrm-info-2.schema.json" ;;
		man) sed -i '' "s/^minor $MINOR;\$/minor $_n;/" "$_p/man/nvrm.7" ;;
		esac
	done
	minor_ok "$_p"; _rc=$?
	if [ "$_w" = ok ] && [ $_rc -eq 0 ]; then ok "minor plant: $1 stays consistent"
	elif [ "$_w" = bad ] && [ $_rc -ne 0 ]; then ok "minor plant refused: $1"
	else bad "minor plant $1: wanted $_w, minor_ok gave $_rc"; fi
}
minor_plant all-three ok lib schema man
minor_plant library-only bad lib
minor_plant schema-only bad schema
minor_plant man-only bad man
minor_plant man-and-library bad lib man
# plants: each of these schemas, or baselines, must be refused
# (CUR is the schema minor now; NEXT the one an addition would raise it to)
python3 -I - "$SCHEMA" "$IDS" "$W" "$MINOR" <<'PY'
import json, sys, copy
schema = json.load(open(sys.argv[1]))
w = sys.argv[3]
CUR = int(sys.argv[4]); NEXT = CUR + 1
def dump(name, d):
    json.dump(d, open("%s/ids-%s.json" % (w, name), "w"))
def mod(name, fn):
    d = copy.deepcopy(schema); fn(d); dump(name, d)
def rename_reason(x):
    e = x["$defs"]["reason_id"]["enum"]; e[e.index("family_unknown")] = "no_family_entry"
def renumber_reason(x):
    e = x["$defs"]["reason_id"]["enum"]; e[0], e[1] = e[1], e[0]
def drop_reason(x):
    x["$defs"]["reason_id"]["enum"].remove("class_absent")
def add_reason(x):
    x["$defs"]["reason_id"]["enum"].append("a_new_reason")
def rename_error(x):
    e = x["$defs"]["error"]["properties"]["error"]["properties"]["code"]["enum"]; e[e.index("no_gpu")] = "nogpu"
def rename_source(x):
    e = x["$defs"]["source"]["enum"]; e[e.index("board")] = "decorator"
def rename_cap(x):
    x["$defs"]["device"]["properties"]["capabilities"]["prefixItems"][1]["properties"]["name"]["const"] = "ats2"
def drop_cap(x):
    p = x["$defs"]["device"]["properties"]["capabilities"]["prefixItems"]; p.pop()
def add_cap(x):
    p = x["$defs"]["device"]["properties"]["capabilities"]["prefixItems"]
    q = copy.deepcopy(p[-1]); q["properties"]["index"]["const"] = len(p); q["properties"]["name"]["const"] = "new_cap"; p.append(q)
mod("rename-reason", rename_reason)
mod("renumber-reason", renumber_reason)
mod("drop-reason", drop_reason)
mod("add-reason", add_reason)
mod("rename-error", rename_error)
mod("rename-source", rename_source)
mod("rename-cap", rename_cap)
mod("drop-cap", drop_cap)
mod("add-cap", add_cap)
mod("cap-unpinned", lambda x: x["$defs"]["device"]["properties"]["capabilities"].pop("prefixItems"))
base = open(sys.argv[2]).read().splitlines()
# The number of the reason the plants add is the one the schema gives it: the
# reasons are numbered from 1 (FIRST in ids_check.py), so the reason the plant
# appends to the enum is 1 + the number of reasons the schema has.  It is
# computed, never written down: a hardcoded number collides with the next
# identifier the library adds and the plant then tests the wrong thing.
NEWID = 1 + len(schema["$defs"]["reason_id"]["enum"])
open(w + "/ids-newid.txt", "w").write("%d\n" % NEWID)
open(w + "/ids-empty.txt", "w").write("# nothing\n")
open(w + "/ids-nocap.txt", "w").write("\n".join(l for l in base if not l.startswith("capability ")) + "\n")
open(w + "/ids-extra.txt", "w").write("\n".join(base + ["reason %d never_existed 0" % NEWID]) + "\n")
# an id added without raising the minor names the highest minor the
# baseline already has (TOP), not the current one: the check refuses a
# line that is not above every earlier one
TOP = max(int(l.split()[3]) for l in base
          if len(l.split()) == 4 and l.split()[0] in ("source", "reason", "error", "capability"))
open(w + "/ids-new-m0.txt", "w").write("\n".join(base + ["reason %d a_new_reason %d" % (NEWID, TOP)]) + "\n")
open(w + "/ids-new-m1.txt", "w").write("\n".join(base + ["reason %d a_new_reason %d" % (NEWID, NEXT)]) + "\n")
open(w + "/ids-renamed.txt", "w").write("\n".join(l.replace("family_unknown", "no_family_entry") for l in base) + "\n")
def bump(x):
    add_reason(x)
    def walk(o):
        if isinstance(o, dict):
            if "schema_minor" in o and isinstance(o["schema_minor"], dict):
                o["schema_minor"]["const"] = NEXT
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(x)
mod("add-reason-m1", bump)
open(w + "/ids-garbage.txt", "w").write("\n".join(base + ["reason x"]) + "\n")
open(w + "/ids-gap.txt", "w").write("\n".join(l for l in base if not l.startswith("reason 5 ")) + "\n")
open(w + "/ids-dup.txt", "w").write("\n".join(base + ["reason 5 family_unknown 0"]) + "\n")
open(w + "/ids-trunc.txt", "w").write("\n".join(l for l in base if not (l.startswith("reason ") and int(l.split()[1]) >= 9)) + "\n")
PY
# the number of the reason the plants above added (computed by the plants
# themselves, so it follows the schema and not a number written down here)
NEWID=$(cat "$W/ids-newid.txt")
[ -n "$NEWID" ]; rc=$?
expect_rc "identifiers: the plants computed the number of the added reason" $rc 0
for m in rename-reason renumber-reason drop-reason rename-error rename-source rename-cap drop-cap cap-unpinned; do
	$IDCHK "$W/ids-$m.json" "$IDS" >"$W/ids-$m.out" 2>&1; rc=$?
	if [ $rc -eq 1 ] && [ -s "$W/ids-$m.out" ]; then ok "identifiers plant refused: $m"; else bad "identifiers plant NOT refused: $m (rc=$rc)"; fi
done
grep -q 'family_unknown (number 5) is gone' "$W/ids-rename-reason.out"; rc=$?
expect_rc "identifiers: the message names the removed id (family_unknown)" $rc 0
grep -q 'was number' "$W/ids-renumber-reason.out"; rc=$?
expect_rc "identifiers: the message says an id was renumbered" $rc 0
for m in add-reason add-cap; do
	$IDCHK "$W/ids-$m.json" "$IDS" >/dev/null 2>&1; rc=$?
	expect_rc "identifiers: an ADDED id is allowed ($m)" $rc 0
done
$IDCHK "$SCHEMA" "$W/no-such-baseline.ids" >"$W/ids-nobase.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q 'no baseline' "$W/ids-nobase.out"; then ok "identifiers: a missing baseline FAILs (never a pass for having nothing to compare)"; else bad "identifiers: missing baseline gave rc=$rc"; fi
for b in empty nocap garbage gap dup; do
	$IDCHK "$SCHEMA" "$W/ids-$b.txt" >"$W/ids-$b.out" 2>&1; rc=$?
	if [ $rc -eq 1 ]; then ok "identifiers: an unusable baseline FAILs ($b)"; else bad "identifiers: baseline $b gave rc=$rc"; fi
done
# (the duplicate line has the fourth field, the minor, so that it parses and the
# "repeats" branch is the one that refuses it; a three-field line is refused as malformed)
grep -q 'repeats reason 5' "$W/ids-dup.out"; rc=$?
expect_rc "identifiers: a repeated number is refused as a repeat, not as a malformed line" $rc 0
# a baseline cut short passes the plain check (the cut ids are in the schema,
# which is all it asks) and fails the strict one the suite runs on the tree
$IDCHK "$SCHEMA" "$W/ids-trunc.txt" >/dev/null 2>&1; rc=$?
expect_rc "identifiers: a truncated baseline is a valid freeze for the plain check" $rc 0
$IDCHK --strict "$SCHEMA" "$W/ids-trunc.txt" >"$W/ids-trunc.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q 'append it to the baseline' "$W/ids-trunc.out"; then ok "identifiers: a truncated baseline FAILs the strict check, naming the missing ids"; else bad "identifiers: truncated baseline under --strict gave rc=$rc"; fi
$IDCHK --strict "$W/ids-add-reason.json" "$IDS" >/dev/null 2>&1; rc=$?
if [ $rc -eq 1 ]; then ok "identifiers: an id added to the schema must be appended to the baseline (strict)"; else bad "identifiers: strict accepted an id missing from the baseline"; fi
$IDCHK 2>&1 >/dev/null | grep -q '^usage: ids_check.py'; rc=$?
expect_rc "identifiers: the usage message is printed (not None)" $rc 0
$IDCHK "$SCHEMA" "$W/ids-extra.txt" >"$W/ids-extra.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q "never_existed (number $NEWID) is gone" "$W/ids-extra.out"; then ok "identifiers: a baseline id the schema lacks FAILs (and the check that says so is compare, not the gap check)"; else bad "identifiers: extra baseline id gave rc=$rc"; fi
# the minor of each id: a line cannot name a minor above the schema's, and an id
# added since the parent commit must raise it
$IDCHK --strict "$W/ids-add-reason.json" "$W/ids-new-m1.txt" >"$W/ids-m1.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q "names minor $((MINOR + 1)), above the schema's $MINOR" "$W/ids-m1.out"; then ok "identifiers: a line naming a minor above the schema's is refused (strict)"; else bad "identifiers: minor above the schema gave rc=$rc"; fi
$IDCHK --strict "$W/ids-add-reason-m1.json" "$W/ids-new-m1.txt" >/dev/null 2>&1; rc=$?
expect_rc "identifiers: an id added with the minor raised everywhere is accepted (strict)" $rc 0
$IDCHK --frozen "$IDS" "$W/ids-new-m1.txt" "$W/ids-add-reason-m1.json" >/dev/null 2>&1; rc=$?
expect_rc "identifiers (frozen): an added id that raises the minor is accepted" $rc 0
$IDCHK --frozen "$IDS" "$W/ids-new-m0.txt" "$W/ids-add-reason-m1.json" >"$W/ids-fz0.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q 'an added identifier raises the minor' "$W/ids-fz0.out"; then ok "identifiers (frozen): an id added without raising the minor is refused"; else bad "identifiers (frozen): add at the same minor gave rc=$rc"; fi
$IDCHK --frozen "$IDS" "$W/ids-new-m1.txt" "$SCHEMA" >/dev/null 2>&1; rc=$?
if [ $rc -eq 1 ]; then ok "identifiers (frozen): an added id with the schema minor unchanged is refused"; else bad "identifiers (frozen): add with the schema minor unchanged gave rc=$rc"; fi
$IDCHK --frozen "$IDS" "$W/ids-renamed.txt" "$SCHEMA" >"$W/ids-fzr.out" 2>&1; rc=$?
if [ $rc -eq 1 ] && grep -q 'a frozen line never changes' "$W/ids-fzr.out"; then ok "identifiers (frozen): a renamed line of the baseline itself is refused"; else bad "identifiers (frozen): renamed baseline line gave rc=$rc"; fi
$IDCHK --frozen "$IDS" "$IDS" "$SCHEMA" >/dev/null 2>&1; rc=$?
expect_rc "identifiers (frozen): a baseline equal to its parent is accepted" $rc 0
# The baseline of an earlier revision is the real freeze.  ids_base GITDIR PATH
# prints "STATE REF":
#   ok REF          the base revision has the file: compare with it
#   absent REF      it resolves and has no such file, or HEAD is a root commit
#                   (where the baseline first appears): the only case that skips
#   nohistory -     the repository has no commit yet: skip
#   unavailable REF the base cannot be fetched (shallow clone, wrong
#                   NVRM_IDS_BASE_REF, or an explicit ref without the file): FAIL
# The base is $NVRM_IDS_BASE_REF if set.  Else it is the merge base of HEAD with
# origin/agent/2088-build-host, which checks the whole branch; but a merge base
# that is HEAD itself (the branch was just pushed, or HEAD is behind it) would
# compare the baseline with itself, and a merge base that lacks the file (the
# baseline was born on this branch) would check nothing, so in both cases the
# local rule applies: HEAD while the baseline has uncommitted changes, else HEAD^
# (a clean checkout of a commit is checked against its parent).
MBREF=origin/agent/2088-build-host
ids_ref_local() {
	if git -C "$1" diff --quiet HEAD -- "$2" >/dev/null 2>&1; then echo 'HEAD^'; else echo HEAD; fi
}
ids_has() {	# ids_has GITDIR REF PATH: the tree of REF lists PATH
	[ -n "$(git -C "$1" ls-tree "$2" -- "$3" 2>/dev/null)" ]
}
ids_base() {
	_g=$1; _p=$2
	git -C "$_g" rev-parse -q --verify HEAD >/dev/null 2>&1 || { echo "nohistory -"; return 0; }
	if [ -n "$NVRM_IDS_BASE_REF" ]; then
		_ref=$NVRM_IDS_BASE_REF
		git -C "$_g" rev-parse -q --verify "$_ref^{commit}" >/dev/null 2>&1 || { echo "unavailable $_ref"; return 0; }
		if ids_has "$_g" "$_ref" "$_p"; then echo "ok $_ref"; else echo "unavailable $_ref"; fi
		return 0
	fi
	_mb=$(git -C "$_g" merge-base HEAD "$MBREF" 2>/dev/null)
	if [ -n "$_mb" ] && [ "$_mb" != "$(git -C "$_g" rev-parse HEAD)" ] && ids_has "$_g" "$_mb" "$_p"; then
		echo "ok $_mb"; return 0
	fi
	_ref=$(ids_ref_local "$_g" "$_p")
	if git -C "$_g" rev-parse -q --verify "$_ref^{commit}" >/dev/null 2>&1; then
		if ids_has "$_g" "$_ref" "$_p"; then echo "ok $_ref"; else echo "absent $_ref"; fi
	elif [ "$_ref" = 'HEAD^' ] && [ "$(git -C "$_g" rev-parse --is-shallow-repository 2>/dev/null)" = false ]; then
		echo "absent HEAD^"	# a root commit: nothing came before it
	else
		echo "unavailable $_ref"
	fi
}
base_state() { ids_base "$1" "$IDSREL" | cut -d' ' -f1; }
base_ref() { ids_base "$1" "$IDSREL" | cut -d' ' -f2; }
IDSREL=lib/libnvrm/schema/nvrm-info-1.ids
BSTATE=$(base_state "$REPO"); BASEREF=$(base_ref "$REPO")
# the throwaway-repository tests below set the base themselves
unset NVRM_IDS_BASE_REF
case $BSTATE in
ok)
	git -C "$REPO" show "$BASEREF:$IDSREL" >"$W/ids-head.ids"; rc=$?
	expect_rc "identifiers (frozen): the baseline of $BASEREF was read" $rc 0
	$IDCHK --frozen "$W/ids-head.ids" "$IDS" "$SCHEMA"; rc=$?
	expect_rc "identifiers (frozen): the baseline only adds to the one at $BASEREF, at a higher minor" $rc 0 ;;
unavailable)
	bad "identifiers (frozen): the base revision $BASEREF is not available (shallow clone, or a wrong NVRM_IDS_BASE_REF): fetch more history or set NVRM_IDS_BASE_REF" ;;
*)
	printf 'skip frozen baseline check (%s): there is no earlier baseline to compare with (this is where it first appears)\n' "$BSTATE" ;;
esac
# the selection itself, in throwaway repositories made with plumbing (no hooks)
GE="GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t"
commit_tree() {	# commit_tree DIR PARENT-or-"" MSG: commits the index, prints the id
	_t=$(git -C "$1" write-tree) || return 1
	if [ -n "$2" ]; then env $GE git -C "$1" -c commit.gpgsign=false commit-tree -p "$2" -m "$3" "$_t"
	else env $GE git -C "$1" -c commit.gpgsign=false commit-tree -m "$3" "$_t"; fi
}
advance() {	# advance DIR PARENT MSG: commit the index on PARENT, move HEAD, print the id
	_n=$(commit_tree "$1" "$2" "$3") || return 1
	git -C "$1" update-ref HEAD "$_n" || return 1
	echo "$_n"
}
rename_line() { sed -i '' 's/family_unknown/no_family_entry/' "$1/$IDSREL"; }
# mkgit DIR KIND:
#   yes          the rename is committed (HEAD^ has the old line)
#   no           nothing changes
#   uncommitted  the rename is in the tree only
#   mb           rename, then an unrelated commit; the origin ref is at the base
#   mbtip        rename committed; the origin ref is AT HEAD (just pushed)
#   born         the file is added on the branch (the origin ref predates it), then renamed
#   absent       the file first appears in the last commit
#   root         one commit that adds the file
mkgit() {
	rm -rf "$1"; mkdir -p "$1/lib/libnvrm/schema"
	git -C "$1" init -q || return 1
	case $2 in
	absent|born)
		echo x >"$1/other"; git -C "$1" add -A || return 1
		_c0=$(advance "$1" "" base) || return 1
		cp "$IDS" "$1/$IDSREL"; git -C "$1" add -A || return 1
		_c1=$(advance "$1" "$_c0" ids) || return 1
		if [ "$2" = born ]; then
			rename_line "$1"; git -C "$1" add -A || return 1
			advance "$1" "$_c1" rename >/dev/null || return 1
			git -C "$1" update-ref "refs/remotes/$MBREF" "$_c0" || return 1
		fi
		return 0 ;;
	root)
		cp "$IDS" "$1/$IDSREL"; git -C "$1" add -A || return 1
		advance "$1" "" base >/dev/null; return $? ;;
	esac
	cp "$IDS" "$1/$IDSREL"; git -C "$1" add -A || return 1
	_c0=$(advance "$1" "" base) || return 1
	case $2 in yes|uncommitted|mb|mbtip) rename_line "$1" ;; esac
	case $2 in yes|no|mb|mbtip)
		git -C "$1" add -A || return 1
		_c1=$(advance "$1" "$_c0" second) || return 1 ;;
	esac
	if [ "$2" = mb ]; then
		echo y >"$1/unrelated"; git -C "$1" add -A || return 1
		advance "$1" "$_c1" third >/dev/null || return 1
		git -C "$1" update-ref "refs/remotes/$MBREF" "$_c0" || return 1
	fi
	if [ "$2" = mbtip ]; then
		git -C "$1" update-ref "refs/remotes/$MBREF" "$_c1" || return 1
	fi
	return 0
}
for c in yes uncommitted no mb mbtip born; do
	mkgit "$W/gitcase-$c" $c; rc=$?
	expect_rc "frozen selection: the throwaway repository ($c) was built" $rc 0
	_st=$(base_state "$W/gitcase-$c"); _b=$(base_ref "$W/gitcase-$c")
	[ "$_st" = ok ]; rc=$?
	expect_rc "frozen selection ($c): the base resolves and has the baseline (base $_b)" $rc 0
	git -C "$W/gitcase-$c" show "$_b:$IDSREL" >"$W/gitcase-$c.old" 2>/dev/null
	$IDCHK --frozen "$W/gitcase-$c.old" "$W/gitcase-$c/$IDSREL" "$SCHEMA" >/dev/null 2>&1; rc=$?
	case $c in
	no) expect_rc "frozen selection: an unchanged baseline passes (base $_b)" $rc 0 ;;
	*) if [ $rc -eq 1 ]; then ok "frozen selection: a renamed baseline line is refused ($c, base $_b)"; else bad "frozen selection: rename ($c, base $_b) gave rc=$rc"; fi ;;
	esac
done
[ "$(base_ref "$W/gitcase-yes")" = 'HEAD^' ]; rc=$?
expect_rc "frozen selection: a clean tree without an upstream is compared with HEAD^" $rc 0
[ "$(base_ref "$W/gitcase-uncommitted")" = HEAD ]; rc=$?
expect_rc "frozen selection: a changed baseline is compared with HEAD" $rc 0
[ "$(base_ref "$W/gitcase-mb")" = "$(git -C "$W/gitcase-mb" rev-parse "refs/remotes/$MBREF")" ]; rc=$?
expect_rc "frozen selection: the merge base with $MBREF is preferred (a rename two commits back is still caught)" $rc 0
[ "$(base_ref "$W/gitcase-mbtip")" = 'HEAD^' ]; rc=$?
expect_rc "frozen selection: a merge base that is HEAD itself (just pushed) falls back to HEAD^, not to a self-comparison" $rc 0
[ "$(base_ref "$W/gitcase-born")" = 'HEAD^' ]; rc=$?
expect_rc "frozen selection: a merge base that lacks the file (born on the branch) falls back to HEAD^" $rc 0
mkgit "$W/gitcase-absent" absent; rc=$?
expect_rc "frozen selection: the throwaway repository (absent) was built" $rc 0
[ "$(base_state "$W/gitcase-absent")" = absent ]; rc=$?
expect_rc "frozen selection: a base without the file is a skip (absent)" $rc 0
mkgit "$W/gitcase-root" root; rc=$?
expect_rc "frozen selection: the throwaway repository (root) was built" $rc 0
[ "$(base_state "$W/gitcase-root")" = absent ]; rc=$?
expect_rc "frozen selection: a root commit that adds the file is a skip, not a shallow-clone failure" $rc 0
[ "$(NVRM_IDS_BASE_REF=HEAD^ base_state "$W/gitcase-absent")" = unavailable ]; rc=$?
expect_rc "frozen selection: an explicit base without the file is not a skip (unavailable)" $rc 0
[ "$(NVRM_IDS_BASE_REF=no/such base_state "$W/gitcase-yes")" = unavailable ]; rc=$?
expect_rc "frozen selection: a wrong NVRM_IDS_BASE_REF is unavailable, so the suite FAILs (it was a skip)" $rc 0
[ "$(NVRM_IDS_BASE_REF=origin/x base_state "$W/gitcase-no")" = unavailable ]; rc=$?
expect_rc "frozen selection: an explicit base that does not resolve is unavailable" $rc 0
[ "$(NVRM_IDS_BASE_REF=HEAD^ base_state "$W/gitcase-yes")" = ok ]; rc=$?
expect_rc "frozen selection: an explicit base that has the file is used" $rc 0
git clone -q --depth 1 "file://$W/gitcase-yes" "$W/gitcase-shallow" >/dev/null 2>&1; rc=$?
expect_rc "frozen selection: the shallow clone was made" $rc 0
[ "$(base_state "$W/gitcase-shallow")" = unavailable ]; rc=$?
expect_rc "frozen selection: a shallow clone (no HEAD^) is unavailable, so the suite FAILs (it was a skip)" $rc 0
mkdir -p "$W/nogit" && git -C "$W/nogit" init -q
[ "$(base_state "$W/nogit")" = nohistory ]; rc=$?
expect_rc "frozen selection: no commit yet means no base (the check is skipped, and says so)" $rc 0
# setting NVRM_IDS_BASE_REF, as the FAIL message advises, must not break the self-tests above
unset NVRM_IDS_BASE_REF
# --emit and the baseline agree: the baseline is what --emit writes from the
# baseline before it, so it is a fixed point of --emit
$IDCHK --emit "$SCHEMA" "$IDS" >"$W/emitted.ids"
grep -v '^#' "$IDS" | cmp -s - "$W/emitted.ids"; rc=$?
expect_rc "identifiers: --emit writes exactly the baseline (minors included)" $rc 0
$IDCHK --emit "$W/ids-add-reason-m1.json" "$IDS" >"$W/emitted-m1.ids"; rc=$?
expect_rc "identifiers: --emit with the old baseline runs" $rc 0
grep -q "^reason $NEWID a_new_reason $((MINOR + 1))\$" "$W/emitted-m1.ids" && grep -q '^reason 5 family_unknown 0$' "$W/emitted-m1.ids"; rc=$?
expect_rc "identifiers: --emit keeps the old lines at their minor and gives the new id the schema minor" $rc 0
$IDCHK --frozen "$IDS" "$W/emitted-m1.ids" "$W/ids-add-reason-m1.json" >/dev/null 2>&1; rc=$?
expect_rc "identifiers: a baseline regenerated with --emit and the old baseline passes --frozen" $rc 0
cut -d' ' -f1-3 "$W/emitted.ids" >"$W/ids-3field.txt"
$IDCHK "$SCHEMA" "$W/ids-3field.txt" >/dev/null 2>&1; rc=$?
if [ $rc -eq 1 ]; then ok "identifiers: a baseline line without its minor is refused"; else bad "identifiers: 3-field baseline gave rc=$rc"; fi
$IDCHK --strict "$SCHEMA" "$W/emitted.ids" >/dev/null 2>&1; rc=$?
expect_rc "identifiers: the --emit output is itself a valid baseline (round trip)" $rc 0
$IDCHK >/dev/null 2>&1; rc=$?
expect_rc "identifiers: usage error is rc 2" $rc 2
# the schema pins the capability flags by position (prefixItems with constants)
python3 -I - "$SCHEMA" "$IDS" <<'PY'
import json, sys
s = json.load(open(sys.argv[1]))
p = s["$defs"]["device"]["properties"]["capabilities"]["prefixItems"]
want = [l.split()[2] for l in open(sys.argv[2]).read().splitlines() if l.startswith("capability ")]
assert len(want) >= 7 and len(p) >= len(want)
assert [x["properties"]["index"]["const"] for x in p] == list(range(len(p)))
assert [x["properties"]["name"]["const"] for x in p][:len(want)] == want
PY
rc=$?
expect_rc "schema: every flag is pinned by position with a constant index and name, and the released ones keep theirs" $rc 0

