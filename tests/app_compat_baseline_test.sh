#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_baseline_test.sh - tests/app-compat/baseline.py and the baseline modes of run.sh
# (Track #2375).  The baseline is the result file of a run on the current driver, before any DRM
# gating; later runs are compared against it.  Any change for the session user or root is a
# regression; for the ungranted user only a new refusal is an expected change.
#   (a) identical results: every cell same, PASS, exit 0
#   (b) regressions, each exit 1 and FAIL: session works -> refused, root works -> crash,
#       session works -> hang, ungranted works -> crash, ungranted refused -> works, and an
#       ungranted cell that stays a refusal but is not the same outcome class (works -> failed)
#   (c) expected refusal: ungranted works -> refused is an expected change, exit 0, PASS, and is
#       listed
#   (d) a new row (in the run, not in the baseline) is noted and is not a regression, exit 0; a
#       dropped row (in the baseline, not in the run) and a cell now missing are incomplete, exit 3
#   (e) refused input exits 2 and says why: not JSON, an unknown outcome, a duplicate cell, a
#       missing baseline, a missing run file
#   (f) --json validates against schema/app-compat-baseline-1.schema.json, with the counts
#   (g) run.sh -B records baseline.jsonl and judges nothing against the matrix; run.sh -g compares
#       with a baseline and exits 1 on a regression, 0 when identical
#   (h) the schema is registered in schema/samples.json with an existing fixture, and its enums
#       are the vocabulary of baseline.py
# Run: sh tests/app_compat_baseline_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat
BASELINE=$KIT/baseline.py
RUN=$KIT/run.sh
VALIDATE=$REPO/tests/libnvrm/schema_validate.py
SCHEMA=$REPO/schema/app-compat-baseline-1.schema.json
TAB=$(printf '\t')

[ "$(id -u)" -ne 0 ] || { echo "app_compat_baseline_test.sh: run as a normal user" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-baseline.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then ok "$1"; else bad "$1 (no line of $2 matches: $3)"; fi
}
expect_not_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then bad "$1 (a line of $2 matches: $3)"; else ok "$1"; fi
}
expect_verdict() { # NAME WORD
	if [ "$(tail -n 1 "$W/$1.out")" = "$2" ] && [ "$(grep -c -x -e PASS -e FAIL -e INCOMPLETE "$W/$1.out")" -eq 1 ]; then
		ok "$1: the last line is $2, the only verdict"
	else
		bad "$1: the last line is not the only verdict $2: $(tail -n 1 "$W/$1.out")"
	fi
}

cellkey() { printf '"app":"%s","identity":"%s"' "$1" "$2"; }
res() { # APP IDENTITY OUTCOME
	printf '{"schema":"app-compat-result/3","schema_version":"3.0","schema_version_major":3,"schema_version_minor":0,"schema_version_patch":0,%s,"user":"u","outcome":"%s","exit":0,"signal":0,"seconds":1,"timeout_seconds":60,"signal_value":"","detail":"d","console":"restored","driver_version":"580.119.02","driver_version_major":580,"driver_version_minor":119,"driver_version_patch":2,"driver_version_available":1,"driver_packages":"nvidia-driver-580.119.02","seat_policy":"absent","refused_by":"none","nvidia_drm_loaded":false}\n' \
	    "$(cellkey "$1" "$2")" "$3"
}
# the baseline: the current driver lets everybody do everything
golden() {
	for a in xorg kms; do
		res "$a" session works
		res "$a" ungranted works
		res "$a" root works
	done
	res info session works
	res info ungranted works
	res info root works
}
drop() { grep -v -F "$(cellkey "$1" "$2")"; }

cmp_run() { # NAME GOLDEN RUN [ARGS...]: output $W/NAME.out, status $W/NAME.rc
	_n=$1
	_g=$2
	_r=$3
	shift 3
	python3 -I "$BASELINE" "$@" "$_g" "$_r" > "$W/$_n.out" 2> "$W/$_n.err"
	echo $? > "$W/$_n.rc"
}
rc_of() { cat "$W/$1.rc"; }

golden > "$W/golden.jsonl"

# (a) identical
cmp_run a "$W/golden.jsonl" "$W/golden.jsonl"
expect_rc "a: identical results exit 0" "$(rc_of a)" 0
expect_verdict a PASS
if [ "$(grep -c -e '^regression:' -e '^changed' "$W/a.out")" -eq 0 ]; then ok "a: nothing is listed as changed"; else bad "a: something is listed as changed"; fi
expect_in "a: the counts say nine same" "$W/a.out" '^cells: 9 same, 0 expected-change, 0 regression, 0 new, 0 dropped, 0 missing'

# (b) regressions
regress() { # NAME APP IDENTITY OUTCOME
	golden | drop "$2" "$3" > "$W/in.jsonl"
	res "$2" "$3" "$4" >> "$W/in.jsonl"
	cmp_run "$1" "$W/golden.jsonl" "$W/in.jsonl"
	expect_rc "b: $1 exits 1" "$(rc_of "$1")" 1
	expect_verdict "$1" FAIL
	expect_in "b: $1 is listed as a regression" "$W/$1.out" "^regression: $2 as $3: works -> $4"
	if [ "$(grep -c '^regression:' "$W/$1.out")" -eq 1 ]; then ok "b: $1 flags exactly one cell"; else bad "b: $1 does not flag exactly one cell"; fi
}
regress b-session xorg session refused
regress b-root xorg root crash
regress b-hang kms session hang
regress b-ungranted-crash kms ungranted crash
regress b-ungranted-failed kms ungranted failed
regress b-ungranted-nosignal info ungranted nosignal
# a refusal that goes away is a regression too
golden | drop xorg ungranted > "$W/g2.jsonl"
res xorg ungranted refused >> "$W/g2.jsonl"
cmp_run b-lifted "$W/g2.jsonl" "$W/golden.jsonl"
expect_rc "b: an ungranted refusal that turns into works exits 1" "$(rc_of b-lifted)" 1
expect_in "b: and is listed" "$W/b-lifted.out" '^regression: xorg as ungranted: refused -> works'

# (c) expected refusal
golden | drop xorg ungranted > "$W/c.jsonl"
res xorg ungranted refused >> "$W/c.jsonl"
cmp_run c "$W/golden.jsonl" "$W/c.jsonl"
expect_rc "c: a new refusal for the ungranted user exits 0" "$(rc_of c)" 0
expect_verdict c PASS
expect_in "c: it is listed as an expected change" "$W/c.out" '^changed \(expected\): xorg as ungranted: works -> refused'
expect_in "c: the counts say one expected change" "$W/c.out" '^cells: 8 same, 1 expected-change, 0 regression'
golden | drop xorg session > "$W/c2.jsonl"
res xorg session refused >> "$W/c2.jsonl"
cmp_run c2 "$W/golden.jsonl" "$W/c2.jsonl"
expect_rc "c: the same refusal for the session user is a regression" "$(rc_of c2)" 1

# (d) new, dropped, missing
{ golden; res fresh session works; res fresh ungranted refused; res fresh root works; } > "$W/d.jsonl"
cmp_run d "$W/golden.jsonl" "$W/d.jsonl"
expect_rc "d: a new row is not a regression, exit 0" "$(rc_of d)" 0
expect_verdict d PASS
expect_in "d: the new row is noted" "$W/d.out" '^new: fresh '
expect_in "d: the counts say three new" "$W/d.out" ', 3 new, '
grep -v -F '"app":"info"' "$W/golden.jsonl" > "$W/d2.jsonl"
cmp_run d2 "$W/golden.jsonl" "$W/d2.jsonl"
expect_rc "d: a row that is gone from the run is incomplete, exit 3" "$(rc_of d2)" 3
expect_verdict d2 INCOMPLETE
expect_in "d: and is named" "$W/d2.out" '^dropped: info '
golden | drop kms root > "$W/d3.jsonl"
res kms root missing >> "$W/d3.jsonl"
cmp_run d3 "$W/golden.jsonl" "$W/d3.jsonl"
expect_rc "d: a cell that is now missing is incomplete, exit 3" "$(rc_of d3)" 3
golden | drop kms root | drop xorg session > "$W/d4.jsonl"
res kms root missing >> "$W/d4.jsonl"
res xorg session refused >> "$W/d4.jsonl"
cmp_run d4 "$W/golden.jsonl" "$W/d4.jsonl"
expect_rc "d: a regression and a missing cell together exit 1" "$(rc_of d4)" 1

# a cell the baseline could not run (its program was missing) and that works now is new, not a regression
golden | drop kms root > "$W/d5g.jsonl"
res kms root missing >> "$W/d5g.jsonl"
cmp_run d5 "$W/d5g.jsonl" "$W/golden.jsonl"
expect_rc "d: a cell that was missing in the baseline and works now is new, exit 0" "$(rc_of d5)" 0
expect_in "d: and is noted as new" "$W/d5.out" '^new: kms as root '

# (e) refused input
refuse() { # NAME PATTERN: the run file comes from stdin
	cat > "$W/in.jsonl"
	cmp_run "$1" "$W/golden.jsonl" "$W/in.jsonl"
	expect_rc "e: $1 exits 2" "$(rc_of "$1")" 2
	expect_in "e: $1 says why" "$W/$1.err" "line [0-9]+: .*$2"
}
printf 'not json\n' | refuse e-json 'not JSON'
res xorg session melted | refuse e-outcome "unknown outcome .melted"
{ res xorg session works; res xorg session works; } | refuse e-dup 'duplicate result'
cmp_run e-nogolden "$W/nonexistent.jsonl" "$W/golden.jsonl"
expect_rc "e: a missing baseline exits 2" "$(rc_of e-nogolden)" 2
cmp_run e-norun "$W/golden.jsonl" "$W/nonexistent.jsonl"
expect_rc "e: a missing run file exits 2" "$(rc_of e-norun)" 2
python3 -I "$BASELINE" > "$W/e-usage.out" 2> "$W/e-usage.err"
expect_rc "e: no arguments exit 2" $? 2
python3 -I "$BASELINE" --help > "$W/e-help.out" 2>&1
expect_rc "e: --help exits 0" $? 0
expect_in "e: and prints the usage" "$W/e-help.out" '^usage: baseline.py '

# (f) --json
cmp_run f "$W/golden.jsonl" "$W/c.jsonl" --json
expect_rc "f: --json keeps the exit status" "$(rc_of f)" 0
if python3 -I "$VALIDATE" "$SCHEMA" "$W/f.out" > "$W/f.v" 2>&1; then ok "f: --json validates against the schema"; else bad "f: --json does not validate: $(head -3 "$W/f.v" | tr '\n' ' ')"; fi
cmp_run f2 "$W/golden.jsonl" "$W/d4.jsonl" --json
if python3 -I "$VALIDATE" "$SCHEMA" "$W/f2.out" > "$W/f2.v" 2>&1; then ok "f: --json with regression and missing cells validates"; else bad "f: --json (regression) does not validate: $(head -3 "$W/f2.v" | tr '\n' ' ')"; fi
if python3 -I - "$W/f2.out" <<'PYEOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["schema"] == "app-compat-baseline/1" and d["verdict"] == "fail"
assert (d["schema_version_major"], d["schema_version_minor"], d["schema_version_patch"]) == (1, 0, 0)
assert d["counts"]["regression"] == 1 and d["counts"]["missing"] == 1, d["counts"]
assert [c["app"] for c in d["changes"] if c["state"] == "regression"] == ["xorg"]
PYEOF
then ok "f: the JSON counts and the list of changes match"; else bad "f: the JSON contents are wrong"; fi

# (g) run.sh -B and -g, with fake programs
STAGE=$W/stage
mkdir -p "$STAGE"
printf '#!/bin/sh\necho ready\n' > "$STAGE/fk-ok"
: > "$W/refusals"
FK_REFUSALS=$W/refusals
APPC_REFUSAL_COUNT="wc -c < $W/refusals"
export FK_REFUSALS APPC_REFUSAL_COUNT
printf '#!/bin/sh\nif [ "$APPC_IDENTITY" = ungranted ] && [ -z "$FK_LIFTED" ]; then echo x >> "$FK_REFUSALS"; echo "operation not permitted" >&2; exit 1; fi\necho ready\n' > "$STAGE/fk-gate"
chmod 755 "$STAGE"/fk-*
printf '#!/bin/sh\nexit 0\n' > "$W/probe"
chmod 755 "$W/probe"
printf '#!/bin/sh\n[ "$1" = info ]\n' > "$W/pkg"
chmod 755 "$W/pkg"
mrow() { printf '%s\n' "$1${TAB}-${TAB}$2${TAB}vulkan${TAB}$2${TAB}line${TAB}^ready${TAB}works${TAB}$3${TAB}works${TAB}driver${TAB}note"; }
{ mrow plain fk-ok works; mrow gated fk-gate refused; } > "$W/m.tsv"
export APPC_TEST_HOOKS=1 APPC_PKG=$W/pkg
# a baseline is of one driver series, so a host that cannot read its driver version is refused: the fakes give one
fake_sysctl() { printf '#!/bin/sh\ncase $2 in hw.nvidia.version) echo "NVIDIA UNIX x86_64 Kernel Module  ${FK_VERSION:-580.119.02}" ;; *) exit 1 ;; esac\n' > "$STAGE/sysctl"; chmod 755 "$STAGE/sysctl"; printf '#!/bin/sh\n[ -n "$FK_DRM_LOADED" ]\n' > "$STAGE/kldstat"; chmod 755 "$STAGE/kldstat"; }
fake_sysctl
sh "$RUN" -u tester -S "$STAGE" -o "$W/b1" -m "$W/m.tsv" -P "$W/probe" -C '' -B > "$W/g-b.out" 2>&1 < /dev/null
expect_rc "g: -B exits 0 whatever the matrix expects" $? 0
if [ -s "$W/b1/baseline.jsonl" ] && cmp -s "$W/b1/baseline.jsonl" "$W/b1/results.jsonl"; then ok "g: -B records baseline.jsonl, the results of the run"; else bad "g: -B did not record baseline.jsonl"; fi
expect_in "g: -B says what it recorded" "$W/g-b.out" '^baseline recorded: .*baseline.jsonl \(6 cells\)'
if grep -q '^PASS$\|^FAIL$\|^INCOMPLETE$' "$W/g-b.out"; then bad "g: -B judged the run against the matrix"; else ok "g: -B judges nothing against the matrix"; fi
sh "$RUN" -u tester -S "$STAGE" -o "$W/b2" -m "$W/m.tsv" -P "$W/probe" -C '' -g "$W/b1/baseline.jsonl" > "$W/g-same.out" 2>&1 < /dev/null
expect_rc "g: -g with an identical run exits 0" $? 0
expect_in "g: the comparison is printed" "$W/g-same.out" '^cells: 6 same'
FK_LIFTED=1 sh "$RUN" -u tester -S "$STAGE" -o "$W/b3" -m "$W/m.tsv" -P "$W/probe" -C '' -g "$W/b1/baseline.jsonl" > "$W/g-reg.out" 2>&1 < /dev/null
expect_rc "g: -g with a refusal that went away exits 1" $? 1
expect_in "g: the regression is listed" "$W/g-reg.out" '^regression: gated as ungranted: refused -> works'
sh "$RUN" -u tester -S "$STAGE" -o "$W/b4" -m "$W/m.tsv" -P "$W/probe" -C '' -g "$W/nonexistent.jsonl" > "$W/g-nog.out" 2>&1 < /dev/null
expect_rc "g: -g with a missing baseline exits 2" $? 2
sh "$RUN" -u tester -S "$STAGE" -o "$W/b5" -m "$W/m.tsv" -P "$W/probe" -C '' -B -g "$W/b1/baseline.jsonl" > "$W/g-both.out" 2>&1 < /dev/null
expect_rc "g: -B with -g is refused, exit 2" $? 2

# a stock driver has no seat policy: -B needs no probe, and the session user runs without a grant
fake_sysctl
sh "$RUN" -u tester -S "$STAGE" -o "$W/b6" -m "$W/m.tsv" -C '' -B > "$W/g-stock.out" 2>&1 < /dev/null
expect_rc "g: -B on a stock driver needs no probe and exits 0" $? 0
expect_in "g: the lines say the stock driver has no seat policy" "$W/b6/baseline.jsonl" '"seat_policy":"absent"'
expect_in "g: and which driver it is" "$W/b6/baseline.jsonl" '"driver_version":"580.119.02","driver_version_major":580'
if grep -F '"app":"gated","identity":"session"' "$W/b6/baseline.jsonl" | grep -q '"outcome":"works"' \
    && grep -F '"app":"gated","identity":"ungranted"' "$W/b6/baseline.jsonl" | grep -q '"outcome":"refused"'; then
	ok "g: on a stock driver the session cell runs as a user cell with no grant, and the ungranted cell still runs first"
else
	bad "g: the session or ungranted cell of the stock-driver baseline is wrong"
fi
rm -f "$STAGE/sysctl"

# baselines are comparable inside one driver series and one nvidia-drm state only
series() { # NAME SEDEXPR: the golden file with a sed expression applied to every line
	sed "$2" "$W/golden.jsonl" > "$W/$1.jsonl"
}
series s-major 's/"driver_version":"580.119.02","driver_version_major":580/"driver_version":"600.1.0","driver_version_major":600/'
cmp_run s1 "$W/golden.jsonl" "$W/s-major.jsonl"
expect_rc "s: a run of another driver major is refused, exit 2" "$(rc_of s1)" 2
expect_in "s: and the message names both majors" "$W/s1.err" 'driver major 580 .* 600'
series s-drm 's/"nvidia_drm_loaded":false/"nvidia_drm_loaded":true/'
cmp_run s2 "$W/golden.jsonl" "$W/s-drm.jsonl"
expect_rc "s: a run with another nvidia-drm state is refused, exit 2" "$(rc_of s2)" 2
expect_in "s: and the message names the states" "$W/s2.err" 'nvidia-drm loaded false .* true'
{ golden; res zed root works; } | sed '1s/"driver_version_major":580/"driver_version_major":600/' > "$W/s-mixed.jsonl"
cmp_run s3 "$W/s-mixed.jsonl" "$W/golden.jsonl"
expect_rc "s: a baseline that mixes two driver majors is refused, exit 2" "$(rc_of s3)" 2
expect_in "s: and says it mixes" "$W/s3.err" 'mixes'
series s-minor 's/"driver_version":"580.119.02","driver_version_major":580,"driver_version_minor":119/"driver_version":"580.126.0","driver_version_major":580,"driver_version_minor":126/'
cmp_run s4 "$W/golden.jsonl" "$W/s-minor.jsonl"
expect_rc "s: another minor of the same major compares" "$(rc_of s4)" 0
series s-seat 's/"seat_policy":"absent"/"seat_policy":"present"/'
cmp_run s5 "$W/golden.jsonl" "$W/s-seat.jsonl"
expect_rc "s: a seat policy that appeared is the point of the comparison, not a refusal" "$(rc_of s5)" 0
expect_in "s: and is printed" "$W/s5.out" '^seat policy: absent -> present'
cmp_run s6 "$W/golden.jsonl" "$W/golden.jsonl"
expect_in "s: the driver series is printed" "$W/s6.out" '^driver: 580 \(580.119.02\), nvidia-drm loaded false'

# two runs whose driver version could not be read (major 0) are not the same series, they are two unknowns
series s-zero 's/"driver_version_major":580/"driver_version_major":0/'
cmp_run s7 "$W/s-zero.jsonl" "$W/s-zero.jsonl"
expect_rc "s: two runs with an unreadable driver version (major 0) are not compared, exit 2" "$(rc_of s7)" 2
expect_in "s: and the message says the driver version is unreadable" "$W/s7.err" 'driver version .*unreadable'
cmp_run s8 "$W/golden.jsonl" "$W/s-zero.jsonl"
expect_rc "s: a run with an unreadable driver version is not compared with a readable baseline, exit 2" "$(rc_of s8)" 2
# a baseline of nothing but error cells holds no behavior to compare with
series s-errors 's/"outcome":"works"/"outcome":"error"/'
cmp_run s9 "$W/s-errors.jsonl" "$W/golden.jsonl"
expect_rc "s: a baseline made only of error cells is refused as a baseline, exit 2" "$(rc_of s9)" 2
expect_in "s: and the message says error cells" "$W/s9.err" 'only error cells'
cmp_run s10 "$W/golden.jsonl" "$W/s-errors.jsonl"
expect_rc "s: a run of only error cells still compares (every cell a regression)" "$(rc_of s10)" 1
# run.sh: a baseline recorded where the driver version could not be read is not found equal to a host that cannot read it
printf '#!/bin/sh\nexit 1\n' > "$STAGE/sysctl"
chmod 755 "$STAGE/sysctl"
sh "$RUN" -u tester -S "$STAGE" -o "$W/z1" -m "$W/m.tsv" -P "$W/probe" -C '' -B > "$W/g-z1.out" 2>&1 < /dev/null
expect_rc "z: -B refuses to record a baseline where the driver version is unreadable, exit 2" $? 2
expect_in "z: and says the driver version of this host is unreadable" "$W/g-z1.out" 'driver version of this host is unreadable'
if [ ! -e "$W/z1/baseline.jsonl" ]; then ok "z: no baseline.jsonl is written"; else bad "z: an unusable baseline.jsonl was written"; fi
printf '#!/bin/sh\ntouch "%s"\nexit 0\n' "$W/z-marker" > "$W/probe-marker"
chmod 755 "$W/probe-marker"
sh "$RUN" -u tester -S "$STAGE" -o "$W/z2" -m "$W/m.tsv" -P "$W/probe-marker" -C '' -g "$W/s-zero.jsonl" > "$W/g-z2.out" 2>&1 < /dev/null
expect_rc "z: -g with major 0 on both sides is refused, exit 2" $? 2
expect_in "z: the message is the one of this host, naming the baseline" "$W/g-z2.out" 'driver version of this host is unreadable.*s-zero.jsonl'
if [ ! -e "$W/z-marker" ]; then ok "z: it is refused before the probe or any program runs"; else bad "z: the probe ran before the refusal"; fi
# the message names the unreadable side: a run file of major 0 against a readable baseline names the run file, not the baseline
P_RUN='s-zero.jsonl'
P_BLAME='golden.jsonl .*unreadable'
expect_in "s: the comparator names the unreadable run file" "$W/s8.err" "$P_RUN"
expect_not_in "s: and does not blame the readable baseline" "$W/s8.err" "$P_BLAME"
# these checks can fail: a planted message that blames the baseline matches the blame pattern, one that names only the run file does not
printf 'baseline.py: the driver version of %s is unreadable; %s\n' "$W/golden.jsonl" "$W/s-zero.jsonl" > "$W/planted-blame.err"
printf 'baseline.py: the driver version of %s is unreadable\n' "$W/s-zero.jsonl" > "$W/planted-ok.err"
if grep -Eq -e "$P_BLAME" "$W/planted-blame.err" && grep -Eq -e "$P_RUN" "$W/planted-blame.err"; then ok "s: both patterns match a message that blames the baseline"; else bad "s: the patterns cannot detect a message that blames the baseline"; fi
if ! grep -Eq -e "$P_BLAME" "$W/planted-ok.err" && grep -Eq -e "$P_RUN" "$W/planted-ok.err"; then ok "s: the patterns accept a message that names only the run file"; else bad "s: the patterns reject a good message"; fi
rm -f "$STAGE/sysctl"

# baselines are stored by host and driver major, and found the same way
fake_sysctl
HOST=$(hostname -s)
sh "$RUN" -u tester -S "$STAGE" -o "$W/k1" -m "$W/m.tsv" -C '' -B -D "$W/store" > "$W/g-k1.out" 2>&1 < /dev/null
expect_rc "k: -B -D stores the baseline" $? 0
if [ -s "$W/store/$HOST/580/baseline.jsonl" ]; then ok "k: the baseline is stored under the host and the driver major"; else bad "k: no $W/store/$HOST/580/baseline.jsonl"; fi
sh "$RUN" -u tester -S "$STAGE" -o "$W/k2" -m "$W/m.tsv" -P "$W/probe" -C "" -g "$W/store" > "$W/g-k2.out" 2>&1 < /dev/null
expect_rc "k: -g with the store finds the baseline of this host and driver major" $? 0
expect_in "k: and compares with it" "$W/g-k2.out" '^cells: 6 same'
FK_VERSION=600.2.1 sh "$RUN" -u tester -S "$STAGE" -o "$W/k3" -m "$W/m.tsv" -C '' -g "$W/store" > "$W/g-k3.out" 2>&1 < /dev/null
expect_rc "k: a driver major with no stored baseline is refused, exit 2" $? 2
expect_in "k: and the message names the host and the major" "$W/g-k3.out" "no baseline for host $HOST and driver major 600"
FK_VERSION=600.2.1 sh "$RUN" -u tester -S "$STAGE" -o "$W/k4" -m "$W/m.tsv" -C '' -g "$W/k1/baseline.jsonl" > "$W/g-k4.out" 2>&1 < /dev/null
expect_rc "k: -g with a file of another driver major is refused, exit 2" $? 2
expect_in "k: and says so before anything is run" "$W/g-k4.out" 'driver major 580 .* 600'
rm -f "$STAGE/sysctl" "$STAGE/kldstat"

# (h) the schema
if python3 -I - "$BASELINE" "$REPO" <<'PYEOF'
import importlib.util, json, os, sys
spec = importlib.util.spec_from_file_location("baseline", sys.argv[1])
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
repo = sys.argv[2]
sch = json.load(open(os.path.join(repo, "schema/app-compat-baseline-1.schema.json")))
p = sch["properties"]
change = sch["$defs"]["change"]["properties"]
assert tuple(change["state"]["enum"]) == m.STATES
assert tuple(p["counts"]["required"]) == m.STATES
assert tuple(p["verdict"]["enum"]) == (m.VERDICT_PASS, m.VERDICT_FAIL, m.VERDICT_INCOMPLETE)
assert p["schema"]["const"] == m.BASELINE_SCHEMA
assert (p["schema_version"]["const"], p["schema_version_major"]["const"], p["schema_version_minor"]["const"], p["schema_version_patch"]["const"]) == (m.SCHEMA_VERSION, m.SCHEMA_MAJOR, m.SCHEMA_MINOR, m.SCHEMA_PATCH)
rows = [r for r in json.load(open(os.path.join(repo, "schema/samples.json")))["samples"] if r["schema"] == "schema/app-compat-baseline-1.schema.json"]
assert len(rows) == 1 and os.path.isfile(os.path.join(repo, rows[0]["fixture"])), rows
PYEOF
then ok "h: the schema is registered with a fixture and its enums are the vocabulary of baseline.py"; else bad "h: the schema, its registration or its vocabulary is wrong"; fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat baseline: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
