#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# gpu_decide_test.sh - the gpu-decide suite (Track #2455, phase 2 slice 1),
# on a FRESH COPY of the STAGED content (checkout-index; after a commit that
# is the commit), built out of tree with base LLD.  Stage new files before
# running it.  No hardware and no loaded driver are needed: the test
# provider and fake device lists stand in.
#
# Steps: toolchain; the library and the tool build; the decision core
# against the test provider (every case of the design that this slice
# covers); the tool against the same fixtures (the text, the JSON and the
# JSON Lines, the schema, the exit codes, a closed pipe); source mutants
# that must be killed; the core lint and its plant; the man pages.
#
# Every check prints "ok" or "FAIL"; the exit status is the number of
# failures.
# Run: sh tests/gpu_decide_test.sh

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# expect NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

mkdir -p "$REPO/tmp" || exit 1
W=$(mktemp -d "$REPO/tmp/gpu-decide-test.XXXXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT INT TERM

# ---- fresh copy ----------------------------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" $rc 0
[ -f "$SRC/lib/libgpudecide/gpudecide_core.c" ] &&
    [ -f "$SRC/tests/gpu_decide/core_test.c" ] &&
    [ -f "$SRC/lib/libgpudecide/schema/gpu-decision-1.schema.json" ]
rc=$?
expect_rc "the fresh copy holds the library, the tests and the schema" $rc 0
[ $rc -eq 0 ] || exit 98
L=$SRC/lib/libgpudecide
T=$SRC/tests/gpu_decide
F=$T/fixtures
SCHEMA=$L/schema/gpu-decision-1.schema.json

# ---- toolchain -----------------------------------------------------------
/usr/bin/ld --version 2>&1 | grep -q LLD
rc=$?
expect_rc "base ld is LLD" $rc 0
command -v mandoc >/dev/null 2>&1
rc=$?
expect_rc "mandoc is installed" $rc 0
command -v python3 >/dev/null 2>&1
rc=$?
expect_rc "python3 is installed" $rc 0

# ---- build ---------------------------------------------------------------
O=$W/obj
mkdir -p "$O/lib" "$O/tool"
(cd "$L" && MAKEOBJDIR="$O/lib" LD=/usr/bin/ld make >"$W/build-lib.log" 2>&1)
rc=$?
expect_rc "libgpudecide builds (WARNS=6 -Werror)" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/build-lib.log"
(cd "$L/gpu-decide" && MAKEOBJDIR="$O/tool" LIBGPUDECIDE_OBJ="$O/lib" \
    LD=/usr/bin/ld make >"$W/build-tool.log" 2>&1)
rc=$?
expect_rc "gpu-decide builds" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/build-tool.log"
readelf -p .comment "$O/lib/libgpudecide.so.1" 2>/dev/null | grep -q 'Linker: LLD'
rc=$?
expect_rc "libgpudecide.so.1 was linked by LLD" $rc 0
TOOL=$O/tool/gpu-decide
export LD_LIBRARY_PATH=$O/lib

# ---- the exported calls --------------------------------------------------
nm -D --defined-only "$O/lib/libgpudecide.so.1" 2>/dev/null |
    awk '$2 == "T" { sub(/@.*/, "", $3); print $3 }' | sort -u >"$W/exported.txt"
printf '%s\n' gpudecide_run gpudecide_run_free gpudecide_write_json \
    gpudecide_write_jsonl gpudecide_write_text >"$W/want-exported.txt"
cmp -s "$W/exported.txt" "$W/want-exported.txt"
rc=$?
expect_rc "the library exports the five calls of GPUDECIDE_1.0" $rc 0
nm -D --defined-only "$O/lib/libgpudecide.so.1" 2>/dev/null |
    grep -q '@@GPUDECIDE_1.0'
rc=$?
expect_rc "the exported calls carry the symbol version" $rc 0

# ---- the decision core ---------------------------------------------------
CINC="-I$L -I$L/include -I$T -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Werror"
COREDIR=$L
cc $CINC -o "$W/core_test" "$T/core_test.c" \
    "$COREDIR"/gpudecide_core.c "$COREDIR"/gpudecide_json.c \
    "$COREDIR"/gpudecide_parse.c "$COREDIR"/gpudecide_text.c \
    "$COREDIR"/gpudecide_util.c "$COREDIR"/gpudecide_fake.c \
    >"$W/cc-core.log" 2>&1
rc=$?
expect_rc "core_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/cc-core.log"
"$W/core_test" "$F" >"$W/core.out" 2>&1
rc=$?
cat "$W/core.out"
nok=$(grep -c '^ok   ' "$W/core.out")
PASS=$((PASS + nok))
if [ "$rc" -eq 0 ]; then
	ok "the decision core passes every case"
else
	bad "the decision core passes every case (rc=$rc)"
fi

# ---- the failure paths behind the seams ------------------------------------
# The library is built with the allocation and fdopen seams and with lowered
# bounds, so an oversized run, a failing calloc and a failing fdopen are
# driven without a hundred-device fixture.
FCSRC="$COREDIR/gpudecide_core.c $COREDIR/gpudecide_json.c $COREDIR/gpudecide_parse.c $COREDIR/gpudecide_text.c $COREDIR/gpudecide_util.c $COREDIR/gpudecide_fake.c"
cc $CINC -DGPUDECIDE_FAULT_INJECT -DGPUDECIDE_MAX_DEVICES=2 \
    -DGPUDECIDE_MAX_PROVIDERS=1 -o "$W/fault_test" "$T/fault_test.c" \
    $FCSRC >"$W/cc-fault.log" 2>&1
rc=$?
expect_rc "fault_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/cc-fault.log"
"$W/fault_test" "$F" >"$W/fault.out" 2>&1
rc=$?
cat "$W/fault.out"
PASS=$((PASS + $(grep -c '^ok   ' "$W/fault.out")))
if [ "$rc" -eq 0 ]; then
	ok "the failure paths pass every case"
else
	bad "the failure paths pass every case (rc=$rc)"
fi
cc $CINC -DGPUDECIDE_FAULT_INJECT -DFAULT_NO_PCICONF \
    '-DGPUDECIDE_PCICONF_PATH="/nonexistent/pciconf"' \
    -o "$W/fault_nopciconf" "$T/fault_test.c" $FCSRC \
    >"$W/cc-fault2.log" 2>&1
rc=$?
expect_rc "fault_test (no pciconf) compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/cc-fault2.log"
"$W/fault_nopciconf" "$F" >"$W/fault2.out" 2>&1
rc=$?
cat "$W/fault2.out"
PASS=$((PASS + $(grep -c '^ok   ' "$W/fault2.out")))
if [ "$rc" -eq 0 ]; then
	ok "a pciconf that cannot start fails closed"
else
	bad "a pciconf that cannot start fails closed (rc=$rc)"
fi

# ---- the tool ------------------------------------------------------------
# The installed tool carries no provider: the library of this slice has
# none.  The tool of the tests carries the test provider, so the CLI is
# driven against the fixtures with a provider behind it.
cc $CINC -o "$W/gpu-decide-provider" "$L/gpu-decide/gpu_decide.c" \
    "$COREDIR"/gpudecide_core.c "$COREDIR"/gpudecide_json.c \
    "$COREDIR"/gpudecide_parse.c "$COREDIR"/gpudecide_text.c \
    "$COREDIR"/gpudecide_util.c "$COREDIR"/gpudecide_fake.c \
    >"$W/cc-tool.log" 2>&1
rc=$?
expect_rc "the tool of the tests builds with the test provider" $rc 0
[ $rc -eq 0 ] || sed -n 1,30p "$W/cc-tool.log"
TPROV=$W/gpu-decide-provider

"$TPROV" --pciconf "$F/supported.txt" --arch arm64 >"$W/t-supported.txt" \
    2>"$W/t-supported.err"
rc=$?
expect_rc "the tool: a card a provider claims exits 0" $rc 0
"$TPROV" --pciconf "$F/no_provider.txt" --arch arm64 >/dev/null 2>&1
rc=$?
expect_rc "the tool: a card no provider names exits 3" $rc 3
"$TPROV" --pciconf "$F/seven.txt" --arch arm64 >/dev/null 2>&1
rc=$?
expect_rc "the tool: a mixed box exits 6" $rc 6
"$TPROV" --pciconf "$F/below_policy.txt" --arch arm64 >/dev/null 2>&1
rc=$?
expect_rc "the tool: a refused card exits 7" $rc 7
"$TPROV" --pciconf "$F/no-such-file.txt" --arch arm64 >/dev/null 2>&1
rc=$?
expect_rc "the tool: a device list that cannot be read exits 4" $rc 4
"$TPROV" --pciconf "$F/selector32.txt" --arch arm64 >/dev/null 2>&1
rc=$?
expect_rc "the tool: a selector of 32 characters exits 4" $rc 4

# the installed tool: the library of this slice carries no provider, so
# every card of the machine is unclaimed.
"$TOOL" --pciconf "$F/supported.txt" --arch arm64 >"$W/t-noprov.txt" 2>&1
rc=$?
expect_rc "the installed tool: no provider claims the card, so it exits 3" \
    $rc 3
grep -q 'no_provider' "$W/t-noprov.txt"
rc=$?
expect_rc "the installed tool: the card is reported as unclaimed" $rc 0
"$TOOL" >/dev/null 2>&1
rc=$?
if [ "$rc" -eq 3 ] || [ "$rc" -eq 4 ]; then
	ok "the tool reads the device list of the machine by default"
else
	bad "the tool reads the device list of the machine by default (rc=$rc)"
fi

# the text of the tool and the JSON of the tool
"$TPROV" --pciconf "$F/seven.txt" --arch arm64 >"$W/text.out" 2>/dev/null
"$TPROV" --pciconf "$F/seven.txt" --arch arm64 --json >"$W/json.out" 2>/dev/null
python3 -I "$T/compare_english.py" "$W/text.out" "$W/json.out" \
    >"$W/english.out" 2>&1
rc=$?
expect_rc "the english field of the JSON is the text line" $rc 0
[ $rc -eq 0 ] || cat "$W/english.out"
wc -l <"$W/json.out" | grep -qx ' *1'
rc=$?
expect_rc "--json is exactly one document on one line" $rc 0
wc -l <"$W/text.out" | grep -qx ' *7'
rc=$?
expect_rc "the text output is one line per device" $rc 0

# the schema
python3 -I "$T/schema_validate.py" "$SCHEMA" "$W/json.out" >"$W/val.out" 2>&1
rc=$?
expect_rc "the JSON document validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/val.out"
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["$schema"].endswith("2020-12/schema") and "oneOf" in d and "$defs" in d else 1)' "$SCHEMA"
rc=$?
expect_rc "the schema is a draft 2020-12 schema" $rc 0
# the schema check is not vacuous: a device without the english field is
# refused.
python3 -I - "$W/json.out" "$W/broken.json" >/dev/null 2>&1 <<'PYEOF'
import json
import sys

with open(sys.argv[1]) as f:
    doc = json.load(f)
del doc["devices"][0]["english"]
with open(sys.argv[2], "w") as f:
    f.write(json.dumps(doc) + "\n")
PYEOF
python3 -I "$T/schema_validate.py" "$SCHEMA" "$W/broken.json" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "schema plant: a device without the english field is refused"; else bad "schema plant: not refused"; fi

"$TPROV" --pciconf "$F/seven.txt" --arch arm64 --jsonl >"$W/jsonl.out" 2>/dev/null
python3 -I "$T/schema_validate.py" "$SCHEMA" "$W/jsonl.out" >"$W/vall.out" 2>&1
rc=$?
expect_rc "every JSON Lines record validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/vall.out"
wc -l <"$W/jsonl.out" | grep -qx ' *9'
rc=$?
expect_rc "the JSON Lines output is a header, seven devices and an end" $rc 0
head -1 "$W/jsonl.out" | grep -q '"tool":"gpu-decide"'
rc=$?
expect_rc "the JSON Lines header names the tool" $rc 0
tail -1 "$W/jsonl.out" | grep -q '"exit"'
rc=$?
expect_rc "the JSON Lines output ends with the exit code" $rc 0

# a reader that is gone is not an error
python3 -I - "$TPROV" "$F/below_policy.txt" >"$W/epipe.out" 2>&1 <<'PYEOF'
import os
import subprocess
import sys

r, w = os.pipe()
os.close(r)
p = subprocess.Popen([sys.argv[1], "--jsonl", "--pciconf", sys.argv[2],
                      "--arch", "arm64"], stdout=w)
os.close(w)
sys.exit(0 if p.wait() == 0 else 1)
PYEOF
rc=$?
expect_rc "a closed pipe exits 0, not the code of the decisions" $rc 0
[ $rc -eq 0 ] || sed -n 1,10p "$W/epipe.out"

# ---- the command line ----------------------------------------------------
"$TOOL" --help >"$W/help.out" 2>&1
rc=$?
expect_rc "--help exits 0" $rc 0
for opt in json jsonl pciconf arch; do
	grep -q -- "--$opt" "$W/help.out"
	rc=$?
	expect_rc "--help names --$opt" $rc 0
	grep -qE "Fl -$opt([^a-z]|$)" "$L/gpu-decide/gpu-decide.8"
	rc=$?
	expect_rc "the man page names -$opt" $rc 0
done
grep -qE 'Fl -act([^a-z]|$)' "$L/gpu-decide/gpu-decide.8"
rc=$?
expect_rc "the man page documents --act" $rc 0
mandoc -T ascii "$L/gpu-decide/gpu-decide.8" >"$W/man.txt" 2>"$W/man.err"
rc=$?
expect_rc "the man page renders" $rc 0
grep -q 'below_policy' "$W/man.txt"
rc=$?
expect_rc "the rendered man page names its codes" $rc 0
grep -q 'No -' "$W/man.txt"
rc=$?
expect_rc "the man page renders no literal No -" $rc 1
"$TOOL" --act >"$W/act.out" 2>"$W/act.err"
rc=$?
expect_rc "--act exits 2" $rc 2
grep -q 'not in this release' "$W/act.err"
rc=$?
expect_rc "--act says it is not in this release" $rc 0
"$TOOL" --arch vax --pciconf "$F/supported.txt" >/dev/null 2>&1
rc=$?
expect_rc "an unknown architecture is a usage error" $rc 2
"$TOOL" --arch amd64 --pciconf "$F/supported.txt" >/dev/null 2>&1
rc=$?
expect_rc "--arch amd64 is accepted" $rc 3
"$TOOL" extra >/dev/null 2>&1
rc=$?
expect_rc "too many arguments is a usage error" $rc 2
"$TOOL" --json --jsonl >/dev/null 2>&1
rc=$?
expect_rc "--json and --jsonl together are a usage error" $rc 2

# A mutant may crash on purpose: no core files.
ulimit -c 0

# ---- source mutants: a wrong core must make a test fail -------------------
mutant() {	# mutant NAME FILE SED-EXPR
	MD=$W/mutsrc.$1
	rm -rf "$MD"; mkdir -p "$MD"
	cp "$L"/*.c "$L"/*.h "$MD"/; cp -R "$L/include" "$MD/include"
	sed -i '' "$3" "$MD/$2"
	if cmp -s "$MD/$2" "$L/$2"; then bad "mutant $1: the edit did not apply"; return; fi
	cc $CINC -o "$MD/core_test" "$T/core_test.c" "$MD"/gpudecide_*.c \
	    >"$MD/cc.log" 2>&1 || { bad "mutant $1: does not compile"; return; }
	cc $CINC -o "$MD/tool" "$L/gpu-decide/gpu_decide.c" "$MD"/gpudecide_*.c \
	    >"$MD/cc2.log" 2>&1 || { bad "mutant $1: the tool does not compile"; return; }
	cc $CINC -DGPUDECIDE_FAULT_INJECT -DGPUDECIDE_MAX_DEVICES=2 \
	    -DGPUDECIDE_MAX_PROVIDERS=1 -o "$MD/fault_test" "$T/fault_test.c" \
	    "$MD"/gpudecide_*.c >"$MD/cc3.log" 2>&1 ||
	    { bad "mutant $1: fault_test does not compile"; return; }
	killed=0
	"$MD/core_test" "$F" >"$MD/core.out" 2>&1 || killed=1
	"$MD/fault_test" "$F" >"$MD/fault.out" 2>&1 || killed=1
	"$MD/tool" --pciconf "$F/seven.txt" --arch arm64 >"$MD/text.out" 2>/dev/null
	"$MD/tool" --pciconf "$F/seven.txt" --arch arm64 --json >"$MD/json.out" 2>/dev/null
	python3 -I "$T/compare_english.py" "$MD/text.out" "$MD/json.out" \
	    >/dev/null 2>&1 || killed=1
	if [ "$killed" -ne 0 ]; then ok "mutant killed: $1"; else bad "mutant SURVIVED: $1"; fi
}
mutant policy-check-removed gpudecide_core.c 's/m->generation_rank < m->policy_min_rank/0/'
mutant firmware-check-removed gpudecide_core.c '/m->nfirmware; i++)/,/continue;/s/if (arch_in(f->archs, f->narchs, arch))/if (1)/'
mutant provider-error-falls-through gpudecide_core.c '/rc != DEV_MINE) {/,/continue;/s/fr.outcome = FACTORY_ERROR;/fr.outcome = FACTORY_NONE;/'
mutant tie-warning-dropped gpudecide_core.c 's/warnings\[nwarnings++\] = GPUDECIDE_CANDIDATE_TIE;/(void)0;/'
mutant unknown-rank-passes gpudecide_core.c 's/rank_known(m->policy_min_rank) && !rank_known(m->generation_rank)/0/'
mutant lower-provider-wins-over-error gpudecide_core.c 's/fr.outcome == FACTORY_ERROR || nclaims == 0/nclaims == 0/'
mutant unnamed-candidate-binds gpudecide_core.c 's/c->name != NULL && //'
mutant device-bound-removed gpudecide_core.c 's/run->ndevices == GPUDECIDE_MAX_DEVICES/0/'
mutant warnings-failure-ignored gpudecide_core.c '/dev->warnings == NULL/,/return (-1);/s/return (-1);/return (0);/'
mutant fdopen-fd-leak gpudecide_core.c '/int err = errno;/,/run->error = err;/s/close(fd);/(void)fd;/'
mutant selector-bound-off-by-one gpudecide_parse.c 's/sellen >= sellen_max/sellen > sellen_max/'
mutant english-json-mismatch gpudecide_json.c 's/gpudecide_json_str(fp, d->english);/gpudecide_json_str(fp, "x");/'

# ---- core lint and its plant ---------------------------------------------
sh "$T/lint_core.sh" "$L" 2>"$W/lint.err"
rc=$?
expect_rc "the core names no chip, no vendor and no family" $rc 0
[ $rc -eq 0 ] || cat "$W/lint.err"
M=$W/mut-lint
mkdir -p "$M" && cp -R "$L" "$M/libgpudecide"
printf '/* plant */\nint plant(const struct dev_id *id)\n{\n\tif (id->vendor == 0x10de)\n\t\treturn (1);\n\treturn (0);\n}\n' \
    >"$M/libgpudecide/gpudecide_plant.c"
sh "$T/lint_core.sh" "$M/libgpudecide" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a vendor check in a new core file is caught"; else bad "lint plant: not caught"; fi
M=$W/mut-lint-name
mkdir -p "$M" && cp -R "$L" "$M/libgpudecide"
printf '/* plant */\nconst char *plant(void) { return ("nvidia"); }\n' \
    >"$M/libgpudecide/gpudecide_plant.c"
sh "$T/lint_core.sh" "$M/libgpudecide" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a vendor name in a new core file is caught"; else bad "lint plant: the vendor name was not caught"; fi
M=$W/mut-lint-arch
mkdir -p "$M" && cp -R "$L" "$M/libgpudecide"
printf '/* plant: an architecture is not a vendor name */\nconst char *plant(void) { return ("amd64 arm64"); }\n' \
    >"$M/libgpudecide/gpudecide_plant.c"
sh "$T/lint_core.sh" "$M/libgpudecide" >/dev/null 2>&1
rc=$?
if [ $rc -eq 0 ]; then ok "lint plant: an architecture name is not a vendor name"; else bad "lint plant: an architecture name was caught"; fi
mkdir -p "$W/empty-lib"
sh "$T/lint_core.sh" "$W/empty-lib" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: an empty file list fails"; else bad "lint plant: an empty file list passed"; fi
sh "$T/lint_core.sh" "$W/no-such-dir" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "lint plant: a missing directory fails"; else bad "lint plant: a missing directory passed"; fi

# ---- man pages -----------------------------------------------------------
for m in "$L/man/gpudecide.3" "$L/gpu-decide/gpu-decide.8"; do
	mandoc -T lint -W warning "$m" >"$W/mandoc.out" 2>&1
	rc=$?
	expect_rc "mandoc -T lint: $(basename "$m")" $rc 0
	[ $rc -eq 0 ] || cat "$W/mandoc.out"
done
printf '.Dd\n' >"$W/bad.8"
mandoc -T lint -W warning "$W/bad.8" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then ok "man lint plant: a broken page fails mandoc"; else bad "man lint plant: a broken page passed"; fi

printf 'passed: %d failed: %d\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
