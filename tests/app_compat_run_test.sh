#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_run_test.sh - tests/app-compat/run.sh and its steps (Track #2375), with fake
# programs, a fake seat probe and a fake pkg: no module, no root, no display.
#   (a) a clean run: every cell is the one the matrix expects, the three identities run in order
#       (ungranted with no grant, session while the probe holds the grant, root with none), the
#       results validate against the schema, summary.json is written, the default hard timeout
#       is the named constant, exit 0
#   (b) every outcome: works, refused (a clean error), failed (a silent exit), nosignal (exit 0
#       without the signal: a missing line, too few frames, a black screenshot), crash (the
#       signal is recorded), hang (stopped at the deadline), missing (the package and program
#       are named), skipped (n/a); an unexpected success is flagged; exit 1; a run whose only
#       gap is a missing program exits 3
#   (c) the dry run: lists every row, names the missing packages and programs, runs nothing,
#       exits 0 whatever is missing and 2 for an unsound matrix
#   (d) the console is restored after every program that ran; a failing restore command is
#       console failed and exit 1; an empty one says none
#   (e) the seat grant: a failing probe and no probe make every session cell an error and exit 1;
#       the grant is revoked on a normal end and when the run is stopped with a signal
#   (f) setup refusals exit 2: no user, bad timeouts, no matrix, an unsound matrix, a staged
#       directory that is not one, a probe that is not a program, an unknown option
#   (g) the steps: with-xorg.sh, with-sway.sh and vt-return.sh with stub servers and tools
#   (h) the real matrix: the dry run on this host passes and lists every application
# Run: sh tests/app_compat_run_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat
RUN=$KIT/run.sh
VALIDATE=$REPO/tests/libnvrm/schema_validate.py
RESULT_SCHEMA=$REPO/schema/app-compat-result-2.schema.json
TAB=$(printf '\t')
SHORT_TIMEOUT=2
# the budget case: a cell that takes SLOW_SLEEP_SECONDS, a per-cell timeout of SLOW_TIMEOUT_SECONDS,
# and one second of margin, so the first two cells start and the third cannot finish
SLOW_SLEEP_SECONDS=3
SLOW_TIMEOUT_SECONDS=4
BUDGET_SECONDS=$((SLOW_SLEEP_SECONDS + SLOW_TIMEOUT_SECONDS + 1))

[ "$(id -u)" -ne 0 ] || { echo "app_compat_run_test.sh: run as a normal user" >&2; exit 99; }
command -v python3 > /dev/null 2>&1 || { echo "app_compat_run_test.sh: python3 is needed for the decoy sockets" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-run.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

# the tally is a file: helpers may run in a subshell
TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2"; then ok "$1"; else bad "$1 (no line of $2 matches: $3)"; fi
}
expect_not_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2"; then bad "$1 (a line of $2 matches: $3)"; else ok "$1"; fi
}
# every listed identity has one configuration, and the directory held nothing else when it ran
seen_ok() { # FILE IDENTITY...
	_file=$1
	shift
	awk -v want="$*" '
	BEGIN { n = split(want, w, " "); for (i = 1; i <= n; i++) allowed[w[i]] = 1 }
	{
		parts = split($1, a, ".")
		id = a[parts - 1]
		if ($2 != 1) exit 1
		if (!(id in allowed)) exit 1
		if (seen[id]++) exit 1
	}
	END { for (i = 1; i <= n; i++) if (seen[w[i]] != 1) exit 1 }
	' "$_file"
}
# a decoy socket in a runtime directory: another compositor's socket, or a stale one
make_decoy() { # DIR
	mkdir -p "$1"
	XDG_RUNTIME_DIR=$1 python3 -I -c 'import os, socket
s = socket.socket(socket.AF_UNIX)
s.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"], "wayland-9"))
s.close()'
}

# ---- the fakes -----------------------------------------------------------------------------------
STAGE=$W/stage
mkdir -p "$STAGE"
fake() { # NAME BODY
	printf '#!/bin/sh\n%s\n' "$2" > "$STAGE/$1"
	chmod 755 "$STAGE/$1"
}
fake fk-ok 'echo "frame 1"; echo "frame 2"; echo ready; exit 0'
fake fk-deny 'echo "open: permission denied" >&2; exit 1'
fake fk-gated 'echo "$APPC_IDENTITY $(cat "$FK_STATE" 2>/dev/null || echo none)" >> "$FK_ORDER"
if [ "$APPC_IDENTITY" = ungranted ]; then echo x >> "$FK_REFUSALS"; echo "set mode: operation not permitted" >&2; exit 1; fi
echo gated-ok; exit 0'
# the driver's refusal is the log line the module writes: this fake fails the way a refused ioctl does, with no words
fake fk-logonly 'echo x >> "$FK_REFUSALS"; exit 1'
fake fk-crash 'kill -SEGV $$'
fake fk-hang 'sleep 30'
fake fk-slow "sleep $SLOW_SLEEP_SECONDS; echo slow-done"
fake fk-runtime 'echo "$APPC_IDENTITY=$XDG_RUNTIME_DIR" >> "$FK_RUNTIME"'
fake fk-silent 'exit 3'
fake fk-nosig 'echo hello; exit 0'
fake fk-frames 'echo frame; echo frame; echo frame'
fake fk-shot-ok 'printf "P6\n2 2\n255\n" > "$APPC_OUT/s.ppm"; dd if=/dev/urandom bs=200 count=1 >> "$APPC_OUT/s.ppm" 2>/dev/null'
fake fk-shot-black 'printf "P6\n2 2\n255\n" > "$APPC_OUT/s.ppm"; dd if=/dev/zero bs=200 count=1 >> "$APPC_OUT/s.ppm" 2>/dev/null'
fake fk-mark 'echo ran >> "$FK_MARK"'
# the host facts the runner reads: sysctl (the driver version and the seat policy) and kldstat (nvidia-drm)
fake sysctl 'case $2 in
hw.nvidia.version) [ -n "$FK_NO_VERSION" ] && exit 1; echo "NVIDIA UNIX x86_64 Kernel Module  ${FK_VERSION:-580.119.02}  Wed Oct  1 00:00:00 UTC 2026" ;;
hw.nvidia.version_major) [ -n "$FK_OUR_DRIVER" ] || exit 1; echo 600 ;;
hw.nvidia.version_minor) [ -n "$FK_OUR_DRIVER" ] || exit 1; echo ${FK_OUR_MINOR:-7} ;;
hw.nvidia.version_patch) [ -n "$FK_OUR_DRIVER" ] || exit 1; echo 3 ;;
hw.nvidiamodeset.seat_granted) [ -n "$FK_OUR_DRIVER" ] || exit 1; echo 0 ;;
*) exit 1 ;;
esac'
fake kldstat '[ -n "$FK_DRM_LOADED" ]'

# the seat probe: grant UID | revoke, logging every call and keeping the state in a file
cat > "$W/probe" <<EOF
#!/bin/sh
echo "\$*" >> "$W/probe.log"
case \$1 in
grant) echo granted > "$W/probe.state" ;;
revoke) rm -f "$W/probe.state" ;;
esac
exit 0
EOF
chmod 755 "$W/probe"
printf '#!/bin/sh\necho "the grant ioctl failed" >&2\nexit 1\n' > "$W/probe-fail"
chmod 755 "$W/probe-fail"
# the fake pkg: every package is installed but fakepkg
printf '#!/bin/sh\nif [ "$1" = query ]; then echo nvidia-driver-580.119.02; echo nvidia-kmod-580.119.02; exit 0; fi\n[ "$1" = info ] && [ "$2" = -e ] && [ "$3" != fakepkg ]\n' > "$W/fakepkg"
chmod 755 "$W/fakepkg"

FK_STATE=$W/probe.state
FK_ORDER=$W/order.log
# the refusals of the driver, as the runner counts them: one byte for each log line the fakes write
FK_REFUSALS=$W/refusals
: > "$FK_REFUSALS"
APPC_REFUSAL_COUNT="wc -c < $FK_REFUSALS"
export FK_REFUSALS APPC_REFUSAL_COUNT
FK_MARK=$W/mark.log
FK_RUNTIME=$W/runtime.log
export FK_STATE FK_ORDER FK_MARK FK_RUNTIME APPC_TEST_HOOKS=1 APPC_PKG=$W/fakepkg

mrow() { # NAME PKG PROG CMD KIND ARG SESSION UNGRANTED ROOT
	printf '%s\n' "$1${TAB}$2${TAB}$3${TAB}vulkan${TAB}$4${TAB}$5${TAB}$6${TAB}$7${TAB}$8${TAB}$9${TAB}fake row"
}

# run_it NAME MATRIX [ARGS...]: results in $W/NAME/, output in $W/NAME.out, status in $W/NAME.rc
run_it() {
	_n=$1
	_m=$2
	shift 2
	sh "$RUN" -u tester -S "$STAGE" -o "$W/$_n" -m "$_m" "$@" > "$W/$_n.out" 2> "$W/$_n.err" < /dev/null
	echo $? > "$W/$_n.rc"
}
rc_of() { cat "$W/$1.rc"; }
refuse() { # NAME PATTERN ARGS...: exit 2 and a message
	_n=$1
	_p=$2
	shift 2
	sh "$RUN" "$@" > "$W/f-$_n.out" 2> "$W/f-$_n.err" < /dev/null
	expect_rc "f: $_n exits 2" $? 2
	expect_in "f: $_n says why" "$W/f-$_n.err" "$_p"
}
outcome_of() { # RUN APP IDENTITY
	grep -F "\"app\":\"$2\",\"identity\":\"$3\"" "$W/$1/results.jsonl" | sed -n 's/.*"outcome":"\([a-z]*\)".*/\1/p'
}
field_of() { # RUN APP IDENTITY FIELD: a text or number field of the result line
	grep -F "\"app\":\"$2\",\"identity\":\"$3\"" "$W/$1/results.jsonl" | sed -n "s/.*\"$4\":\"\\{0,1\\}\\([^\",}]*\\).*/\\1/p"
}
expect_outcome() { # RUN APP IDENTITY WANT
	_got=$(outcome_of "$1" "$2" "$3")
	if [ "$_got" = "$4" ]; then ok "$1: $2 as $3 is $4"; else bad "$1: $2 as $3 is '$_got', want $4"; fi
}

# ---- (a) a clean run -----------------------------------------------------------------------------
# shot and frames have no gate in their fake programs, so every identity gets works from them
{
	mrow gated - fk-gated 'fk-gated' exit - works refused works
	mrow plain - fk-ok 'fk-ok' line '^ready$' works works works
	mrow nope - fk-ok 'fk-ok' exit - n/a n/a works
	mrow shot - fk-shot-ok 'fk-shot-ok' shot s.ppm works works works
	mrow frames - fk-frames 'fk-frames' frames 'frame:3' works works works
} > "$W/clean.tsv"
run_it a "$W/clean.tsv" -P "$W/probe" -C "echo restored >> $W/console.log"
expect_rc "a: a clean run exits 0" "$(rc_of a)" 0
expect_in "a: the table ends in PASS" "$W/a.out" '^PASS$'
for app in gated plain shot frames; do
	expect_outcome a "$app" session works
	expect_outcome a "$app" root works
done
expect_outcome a gated ungranted refused
expect_outcome a nope session skipped
expect_outcome a nope ungranted skipped
expect_outcome a nope root works
expect_outcome a shot ungranted works
expect_outcome a frames ungranted works
if python3 -I "$VALIDATE" "$RESULT_SCHEMA" "$W/a/results.jsonl" > "$W/a.v" 2>&1; then
	ok "a: every result line validates against the schema"
else
	bad "a: results do not validate: $(head -3 "$W/a.v" | tr '\n' ' ')"
fi
ROWS_A=$(wc -l < "$W/clean.tsv")
CELLS_A=$((ROWS_A * 3))
if [ "$(wc -l < "$W/a/results.jsonl")" -eq "$CELLS_A" ]; then ok "a: one line per cell ($ROWS_A rows, 3 identities)"; else bad "a: results.jsonl does not have $CELLS_A lines"; fi
[ -s "$W/a/summary.json" ] && ok "a: summary.json is written" || bad "a: no summary.json"
# the order: ungranted without a grant, session while it is held, root without
if [ "$(cat "$W/order.log")" = "ungranted none
session granted
root none" ]; then
	ok "a: ungranted ran with no grant, session while the probe held it, root after the revoke"
else
	bad "a: the order of the identities is wrong: $(tr '\n' ';' < "$W/order.log")"
fi
if [ "$(cat "$W/probe.log")" = "grant $(id -u)
revoke" ]; then ok "a: the probe was asked to grant this uid, then to revoke"; else bad "a: probe log: $(tr '\n' ';' < "$W/probe.log")"; fi
if [ "$(field_of a plain session timeout_seconds)" = 60 ]; then ok "a: the default hard timeout is 60 seconds"; else bad "a: the default timeout is not 60"; fi
if grep -q '^PROGRAM_TIMEOUT_SECONDS=60' "$RUN"; then
	ok "a: the hard timeout is the named constant PROGRAM_TIMEOUT_SECONDS"
else
	bad "a: the hard timeout is not the named constant PROGRAM_TIMEOUT_SECONDS"
fi
if [ "$(field_of a plain session driver_version)" = 580.119.02 ] && [ "$(field_of a plain session driver_version_major)" = 580 ] \
    && [ "$(field_of a plain session driver_version_minor)" = 119 ] && [ "$(field_of a plain session driver_version_patch)" = 2 ] \
    && [ "$(field_of a plain session driver_version_available)" = 1 ]; then
	ok "a: every line records the driver version as a string and as integers"
else
	bad "a: the driver version is not recorded: $(field_of a plain session driver_version) $(field_of a plain session driver_version_major)"
fi
expect_in "a: and the driver packages" "$W/a/results.jsonl" '"driver_packages":"nvidia-driver-580.119.02 nvidia-kmod-580.119.02"'
expect_in "a: the stock driver has no seat policy" "$W/a/results.jsonl" '"seat_policy":"absent"'
expect_in "a: nvidia-drm is not loaded" "$W/a/results.jsonl" '"nvidia_drm_loaded":false'
# the facts differ per host: nvidia-drm loaded, our driver (version from its sysctls, a seat policy), no readable version
{ mrow plain - fk-ok 'fk-ok' exit - works works works; } > "$W/hostfacts.tsv"
( export FK_DRM_LOADED=1 FK_OUR_DRIVER=1; run_it hf1 "$W/hostfacts.tsv" -P "$W/probe" -C '' )
expect_in "a: nvidia-drm loaded is recorded" "$W/hf1/results.jsonl" '"nvidia_drm_loaded":true'
expect_in "a: our driver's version comes from its integer sysctls" "$W/hf1/results.jsonl" '"driver_version":"600.7.3","driver_version_major":600,"driver_version_minor":7,"driver_version_patch":3'
expect_in "a: our driver has a seat policy" "$W/hf1/results.jsonl" '"seat_policy":"present"'
( export FK_NO_VERSION=1; run_it hf2 "$W/hostfacts.tsv" -P "$W/probe" -C '' )
# a zero part is a number, not a missing one
( export FK_VERSION=535.104.0; run_it hf3 "$W/hostfacts.tsv" -P "$W/probe" -C '' )
expect_in "a: a version whose patch is 0 keeps its parts" "$W/hf3/results.jsonl" '"driver_version":"535.104.0","driver_version_major":535,"driver_version_minor":104,"driver_version_patch":0,"driver_version_available":1'
( export FK_VERSION=570.0.3; run_it hf4 "$W/hostfacts.tsv" -P "$W/probe" -C '' )
expect_in "a: a version whose minor is 0 keeps its parts" "$W/hf4/results.jsonl" '"driver_version":"570.0.3","driver_version_major":570,"driver_version_minor":0,"driver_version_patch":3'
( export FK_OUR_DRIVER=1 FK_OUR_MINOR=0; run_it hf5 "$W/hostfacts.tsv" -P "$W/probe" -C '' )
expect_in "a: our driver with a minor of 0 still reads its integer sysctls" "$W/hf5/results.jsonl" '"driver_version":"600.0.3","driver_version_major":600,"driver_version_minor":0,"driver_version_patch":3'
expect_in "a: an unreadable version is unavailable, with zero parts" "$W/hf2/results.jsonl" '"driver_version":"unknown","driver_version_major":0,"driver_version_minor":0,"driver_version_patch":0,"driver_version_available":0'
if [ "$(field_of a gated session exit)" = 0 ] && [ "$(field_of a gated ungranted exit)" = 1 ]; then ok "a: the exit status is recorded"; else bad "a: the exit status is not recorded"; fi

# the words of the runner are the words of summary.py
if python3 -I - "$KIT/summary.py" "$RUN" <<'PYEOF'
import importlib.util, re, sys
spec = importlib.util.spec_from_file_location("summary", sys.argv[1])
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
text = open(sys.argv[2]).read()
def words(prefix):
    return {k: v for k, v in re.findall(r"^(%s_[A-Z_]+)=(\S+)" % prefix, text, re.M)}
assert set(words("OUTCOME").values()) == set(m.OUTCOMES), words("OUTCOME")
assert set(words("IDENTITY").values()) == set(m.IDENTITIES), words("IDENTITY")
assert {v for k, v in words("CONSOLE").items() if k not in ("CONSOLE_VT", "CONSOLE_TTY")} == set(m.CONSOLE_STATES)
assert words("EXPECT")["EXPECT_NA"] == m.EXPECT_NA
one = {k: v for k, v in re.findall(r"^([A-Z_]+)=(\S+)", text, re.M)}
assert one["RESULT_SCHEMA"] == m.RESULT_SCHEMA and one["SCHEMA_VERSION"] == m.RESULT_SCHEMA_VERSION
assert (int(one["SCHEMA_MAJOR"]), int(one["SCHEMA_MINOR"]), int(one["SCHEMA_PATCH"])) == (m.RESULT_SCHEMA_MAJOR, m.RESULT_SCHEMA_MINOR, m.SCHEMA_PATCH)
PYEOF
then ok "a: the outcome, identity and console words and the schema version of run.sh are those of summary.py"; else bad "a: run.sh and summary.py disagree on the vocabulary"; fi

# ---- (b) every outcome -----------------------------------------------------------------------------
{
	mrow crashy - fk-crash 'fk-crash' exit - works refused works
	mrow hangy - fk-hang 'fk-hang' exit - works refused works
	mrow silent - fk-silent 'fk-silent' exit - works works works
	mrow nosig - fk-nosig 'fk-nosig' line '^ready$' works works works
	mrow fewframes - fk-frames 'fk-frames' frames 'frame:5' works works works
	mrow black - fk-shot-black 'fk-shot-black' shot s.ppm works works works
	mrow denied - fk-deny 'fk-deny' exit - works works works
	mrow logonly - fk-logonly 'fk-logonly' exit - works refused works
	mrow succeeds - fk-ok 'fk-ok' exit - works refused works
	mrow gone fakepkg fk-absent 'fk-absent' exit - works works works
} > "$W/all.tsv"
run_it b "$W/all.tsv" -P "$W/probe" -t "$SHORT_TIMEOUT" -C "echo restored >> $W/console-b.log"
expect_rc "b: unexpected cells exit 1" "$(rc_of b)" 1
expect_in "b: the table ends in FAIL" "$W/b.out" '^FAIL$'
expect_outcome b crashy session crash
if [ "$(field_of b crashy session signal)" = 11 ]; then ok "b: the signal that ended the crash is recorded (11)"; else bad "b: crash signal is '$(field_of b crashy session signal)'"; fi
expect_outcome b hangy session hang
if [ "$(field_of b hangy session seconds)" -ge "$SHORT_TIMEOUT" ]; then ok "b: the hang was stopped at the deadline, not before"; else bad "b: the hang ended early"; fi
if [ "$(field_of b hangy session timeout_seconds)" = "$SHORT_TIMEOUT" ]; then ok "b: -t sets the recorded timeout"; else bad "b: -t is not recorded"; fi
expect_outcome b silent session error
expect_outcome b nosig session nosignal
expect_outcome b fewframes session nosignal
expect_outcome b black session nosignal
# a refusal is proven by the driver's own log line during the cell, never by words in the output
expect_outcome b denied session error
expect_in "b: words that say denied, with no refusal logged by the driver, are a harness error" "$W/b/results.jsonl" 'harness-error: .*permission denied'
expect_outcome b logonly ungranted refused
expect_in "b: a refusal the driver logged is refused, whatever the output says" "$W/b/results.jsonl" '"app":"logonly","identity":"ungranted".*"outcome":"refused"'
expect_in "b: a harness error is flagged and turns the run red" "$W/b.out" '^unexpected: denied as session: error'
{ mrow denied - fk-deny 'fk-deny' exit - works works works; } > "$W/denied.tsv"
run_it blind "$W/denied.tsv" -P "$W/probe" -C '' -L false
expect_outcome blind denied ungranted error
expect_in "b: a refusal log that cannot be read is a harness error that says so" "$W/blind/results.jsonl" 'harness-error: the refusal log could not be read'
{ mrow gated - fk-gated 'fk-gated' exit - works refused works; } > "$W/gate0.tsv"
run_it eperm "$W/gate0.tsv" -P "$W/probe" -C ''
expect_outcome eperm gated ungranted refused
expect_in "b: a refusal the driver logged during the cell is proven" "$W/eperm/results.jsonl" '"detail":"the driver refused'
# the default refusal count matches the driver's own refusal line, anchored, and nothing broader: the module logs
# "nvidia-modeset: display <what> refused for uid <N>[ through DRM]: the seat ..." (the seat gate and the node checks)
fake dmesg 'cat "$FK_DMESG"'
fake fk-ref-node 'echo "nvidia-modeset: display grab refused for uid 1001: the seat is held" >> "$FK_DMESG"; exit 1'
fake fk-ref-drm 'echo "nvidia-modeset: display write refused for uid 1001 through DRM: the seat is held" >> "$FK_DMESG"; exit 1'
fake fk-ref-stamp 'echo "[  12.345678] nvidia-modeset: display ioctl-v2 refused for uid 1001: the seat is held" >> "$FK_DMESG"; exit 1'
fake fk-ref-other 'echo "sshd: login refused for uid 0 by policy" >> "$FK_DMESG"; echo "drm0: buffer shared through DRM prime" >> "$FK_DMESG"; echo "nvidia-modeset: display grab granted for uid 1001: the seat is free" >> "$FK_DMESG"; echo "  nvidia-modeset: display grab refused for uid 1001: indented, not the driver line" >> "$FK_DMESG"; echo "other: nvidia-modeset: display grab refused for uid 1001: the seat quoted" >> "$FK_DMESG"; exit 1'
{
	mrow node - fk-ref-node 'fk-ref-node' exit - refused refused refused
	mrow drm - fk-ref-drm 'fk-ref-drm' exit - refused refused refused
	mrow stamp - fk-ref-stamp 'fk-ref-stamp' exit - refused refused refused
	mrow other - fk-ref-other 'fk-ref-other' exit - refused refused refused
} > "$W/dmesg.tsv"
: > "$W/dmesg.log"
( unset APPC_REFUSAL_COUNT; FK_DMESG=$W/dmesg.log; export FK_DMESG; run_it dmesg "$W/dmesg.tsv" -P "$W/probe" -C '' )
expect_outcome dmesg node ungranted refused
expect_outcome dmesg drm ungranted refused
expect_outcome dmesg stamp ungranted refused
expect_outcome dmesg other ungranted error
expect_in "b: a dmesg timestamp before the line and a hyphen in what the driver names are still the driver's line" "$W/dmesg/results.jsonl" '"app":"stamp","identity":"ungranted".*"detail":"the driver refused: 1 refusal'
expect_in "b: the node check's line counts as a refusal by default" "$W/dmesg/results.jsonl" '"app":"node","identity":"ungranted".*"detail":"the driver refused: 1 refusal'
expect_in "b: the DRM form counts as a refusal by default" "$W/dmesg/results.jsonl" '"app":"drm","identity":"ungranted".*"detail":"the driver refused: 1 refusal'
expect_in "b: lines that only share words with the refusal line do not count" "$W/dmesg/results.jsonl" '"app":"other","identity":"ungranted".*harness-error: exit 1 and the driver logged no refusal'
expect_outcome b succeeds ungranted works
expect_in "b: an unexpected success is flagged" "$W/b.out" '^unexpected: succeeds as ungranted: works, the matrix says refused \(unexpected-success\)'
expect_in "b: the crash is flagged" "$W/b.out" '^unexpected: crashy as session: crash'
expect_in "b: the hang is flagged" "$W/b.out" '^unexpected: hangy as session: hang'
expect_outcome b gone session missing
expect_in "b: the missing program and package are named" "$W/b/results.jsonl" 'program fk-absent is not on this host \(packages: fakepkg\)'
if [ ! -e "$W/b/gone.session/output.txt" ]; then ok "b: a missing program is not run"; else bad "b: a missing program was run"; fi
# a run whose only gap is a missing program: incomplete, exit 3
{
	mrow plain - fk-ok 'fk-ok' line '^ready$' works works works
	mrow gone fakepkg fk-absent 'fk-absent' exit - works works works
} > "$W/gap.tsv"
run_it gap "$W/gap.tsv" -P "$W/probe" -C ''
expect_rc "b: a missing program alone is incomplete, exit 3" "$(rc_of gap)" 3
expect_in "b: the table ends in INCOMPLETE" "$W/gap.out" '^INCOMPLETE$'

# ---- the total budget: cells stop being started when the next one could not finish inside it
{ mrow slow - fk-slow 'fk-slow' exit - works works works; } > "$W/budget.tsv"
run_it budget "$W/budget.tsv" -P "$W/probe" -C '' -t "$SLOW_TIMEOUT_SECONDS" -T "$BUDGET_SECONDS"
expect_rc "b: a run that ran out of budget is incomplete, exit 3" "$(rc_of budget)" 3
expect_outcome budget slow ungranted works
expect_outcome budget slow session works
expect_outcome budget slow root missing
expect_in "b: the cell that did not start says the budget is why" "$W/budget/results.jsonl" "total budget of $BUDGET_SECONDS seconds"
if [ "$(wc -l < "$W/budget/results.jsonl")" -eq 3 ] && [ -s "$W/budget/summary.json" ]; then ok "b: the results so far are kept and summarized"; else bad "b: the results of a run out of budget are not kept"; fi
for t in 0 08 abc ''; do
	refuse "budget-$t" '-T must be' -u tester -m "$W/budget.tsv" -T "$t"
done
# -T counts from the start of run.sh (wall clock), so the host checks before the first cell are inside it: the test-boot
# step computes the budget from the dead-man timer before it starts the script
printf '#!/bin/sh\nif [ "$1" = query ]; then sleep 3; echo nvidia-driver-1; exit 0; fi\n[ "$1" = info ]\n' > "$W/slowpkg"
chmod 755 "$W/slowpkg"
{ mrow quick - fk-ok 'fk-ok' exit - works works works; } > "$W/clock.tsv"
( APPC_PKG=$W/slowpkg; export APPC_PKG; run_it clock "$W/clock.tsv" -P "$W/probe" -C '' -t 2 -T 4 )
expect_rc "b: a budget already spent by the host checks leaves nothing to start, exit 3" "$(rc_of clock)" 3
expect_outcome clock quick ungranted missing
expect_in "b: and the cell says the budget is why" "$W/clock/results.jsonl" 'total budget of 4 seconds is used'
if grep -q '^PROGRAM_TIMEOUT_SECONDS=' "$RUN" && grep -q '^TOTAL_BUDGET_SECONDS=' "$RUN"; then ok "b: the per-cell timeout and the total budget are named constants"; else bad "b: the timeout or the budget is not a named constant"; fi
sh "$RUN" -n -S "$STAGE" -m "$W/budget.tsv" > "$W/dry-b.out" 2>&1
expect_in "b: the dry run names the budget" "$W/dry-b.out" 'total budget [0-9]+ s'

# ---- (c) the dry run ---------------------------------------------------------------------------------
{
	mrow plain - fk-ok 'fk-mark' exit - works works works
	mrow gone fakepkg fk-absent 'fk-mark' exit - works works works
} > "$W/dry.tsv"
rm -f "$W/mark.log" "$W/probe.log" "$W/console-dry.log"
sh "$RUN" -n -S "$STAGE" -m "$W/dry.tsv" -P "$W/probe" -C "echo x >> $W/console-dry.log" > "$W/dry.out" 2> "$W/dry.err"
expect_rc "c: the dry run exits 0 with a package missing" $? 0
expect_in "c: it lists the first application" "$W/dry.out" '^plain '
expect_in "c: it lists the second application" "$W/dry.out" '^gone '
expect_in "c: it names the missing package" "$W/dry.out" '^missing packages: fakepkg$'
expect_in "c: it names the missing program" "$W/dry.out" '^missing programs: gone/fk-absent$'
expect_in "c: it names the driver, as a string and its parts" "$W/dry.out" '^driver: 580.119.02 \(580 119 2\)'
expect_in "c: it names the driver packages" "$W/dry.out" '^driver packages: nvidia-driver-580.119.02 nvidia-kmod-580.119.02'
expect_in "c: it says whether the stock driver has a seat policy" "$W/dry.out" '^seat policy: absent'
expect_in "c: it says whether nvidia-drm is loaded" "$W/dry.out" '^nvidia-drm loaded: no'
expect_in "c: it says what it will not do" "$W/dry.out" 'nothing is run'
if [ ! -e "$W/mark.log" ] && [ ! -e "$W/probe.log" ] && [ ! -e "$W/console-dry.log" ] && [ ! -d "$W/dry" ]; then
	ok "c: the dry run ran no program, called no probe, restored no console and wrote no results"
else
	bad "c: the dry run did something: a program, the probe, the console or a results directory"
fi
# nvidia-drm is told by the file name (kldstat -n) as well as by the kernel module name, which has an underscore
# (nvidia_drm): a kldstat that knows only one spelling of one kind must still read as loaded
KSTAGE=$W/kstage
mkdir -p "$KSTAGE"
cp "$STAGE/sysctl" "$KSTAGE/sysctl"
printf '#!/bin/sh\n# fake kldstat: answers yes only for the names in FK_KLD_KNOWS (flag:name pairs)\n[ "$1" = -q ] && shift\ncase " $FK_KLD_KNOWS " in *" $1:$2 "*) exit 0 ;; esac\nexit 1\n' > "$KSTAGE/kldstat"
chmod 755 "$KSTAGE/kldstat"
kld_case() { # NAME KNOWS WANT
	FK_KLD_KNOWS=$2 sh "$RUN" -n -S "$KSTAGE" -m "$W/dry.tsv" > "$W/kld-$1.out" 2> "$W/kld-$1.err"
	expect_in "c: nvidia-drm $1 reads as loaded: $3" "$W/kld-$1.out" "^nvidia-drm loaded: $3"
}
kld_case by-file '-n:nvidia-drm' yes
kld_case by-module '-m:nvidia_drm' yes
kld_case absent '-m:nvidia -n:nvidia' no
for t in 1 3600; do
	sh "$RUN" -n -S "$STAGE" -m "$W/dry.tsv" -t "$t" -T 3600 > "$W/dry-t.out" 2> "$W/dry-t.err"
	expect_rc "c: -t $t is accepted (the limits of the range)" $? 0
done
printf 'broken\tline\n' > "$W/broken.tsv"
sh "$RUN" -n -m "$W/broken.tsv" > "$W/dry2.out" 2> "$W/dry2.err"
expect_rc "c: the dry run of an unsound matrix exits 2" $? 2
expect_in "c: and says why" "$W/dry2.err" 'fields are needed'

# ---- (d) the console ----------------------------------------------------------------------------------
# every cell of the clean run that is not n/a ran a program, and each restored the console
NA_A=$(awk -F "$TAB" '{ for (i = 8; i <= 10; i++) if ($i == "n/a") n++ } END { print n + 0 }' "$W/clean.tsv")
RAN_A=$((CELLS_A - NA_A))
if [ "$(wc -l < "$W/console.log")" -eq "$RAN_A" ]; then ok "d: the console was restored after each of the $RAN_A programs that ran"; else bad "d: console restores: $(wc -l < "$W/console.log"), want $RAN_A"; fi
if [ "$(field_of a plain session console)" = restored ] && [ "$(field_of a nope session console)" = none ]; then
	ok "d: a cell records restored, a skipped cell records none"
else
	bad "d: console fields are wrong"
fi
{ mrow plain - fk-ok 'fk-ok' exit - works works works; } > "$W/one.tsv"
run_it dfail "$W/one.tsv" -P "$W/probe" -C false
expect_rc "d: a console that cannot be restored exits 1" "$(rc_of dfail)" 1
expect_in "d: the cell is flagged" "$W/dfail.out" '\(console-not-restored\)'
if [ "$(field_of dfail plain root console)" = failed ]; then ok "d: console failed is recorded"; else bad "d: console failed is not recorded"; fi
run_it dnone "$W/one.tsv" -P "$W/probe" -C ''
expect_rc "d: an empty restore command exits 0" "$(rc_of dnone)" 0
if [ "$(field_of dnone plain root console)" = none ]; then ok "d: an empty restore command records none"; else bad "d: none is not recorded"; fi

# ---- (e) the seat grant --------------------------------------------------------------------------------
{ mrow gated - fk-gated 'fk-gated' exit - works refused works; } > "$W/gate.tsv"
run_it enoprobe "$W/gate.tsv" -C ''
expect_rc "e: no probe exits 1" "$(rc_of enoprobe)" 1
expect_outcome enoprobe gated session error
expect_in "e: and says nothing can grant" "$W/enoprobe/results.jsonl" 'no -P PROBE'
expect_outcome enoprobe gated ungranted refused
expect_outcome enoprobe gated root works
run_it efail "$W/gate.tsv" -P "$W/probe-fail" -C ''
expect_rc "e: a failing probe exits 1" "$(rc_of efail)" 1
expect_outcome efail gated session error
expect_in "e: the failure of the grant is in the detail" "$W/efail/results.jsonl" 'the seat grant failed: the grant ioctl failed'
# a stop with a signal while a program runs: the grant is revoked
rm -f "$W/probe.log" "$W/probe.state"
{ mrow slow - fk-slow 'fk-slow' exit - works works works; } > "$W/slow.tsv"
sh "$RUN" -u tester -S "$STAGE" -o "$W/esig" -m "$W/slow.tsv" -P "$W/probe" -C '' > "$W/esig.out" 2>&1 < /dev/null &
runner=$!
tries=0
until grep -q '^grant' "$W/probe.log" 2> /dev/null || [ "$tries" -ge 100 ]; do
	sleep 0.2
	tries=$((tries + 1))
done
kill -TERM "$runner" 2> /dev/null
wait "$runner"
expect_rc "e: a run stopped with TERM exits 130" $? 130
if [ "$(tail -n 1 "$W/probe.log")" = revoke ] && [ ! -e "$W/probe.state" ]; then
	ok "e: the grant was revoked when the run was stopped"
else
	bad "e: no revoke after the stop: $(tr '\n' ';' < "$W/probe.log")"
fi

# ---- (f) setup refusals ----------------------------------------------------------------------------------
refuse nouser 'usage' -m "$W/one.tsv"
for t in 0 08 3601 abc ''; do
	refuse "timeout-$t" '-t must be' -u tester -m "$W/one.tsv" -t "$t"
done
refuse nomatrix 'no matrix' -u tester -m "$W/nonexistent.tsv"
refuse badmatrix 'is not sound' -u tester -m "$W/broken.tsv"
refuse nostage '-S .* is not a directory' -u tester -m "$W/one.tsv" -S "$W/nonexistent-dir"
refuse noprobe '-P .* is not an executable' -u tester -m "$W/one.tsv" -P "$W/nonexistent-probe"
refuse badopt 'usage' -Z
refuse extra 'usage' -u tester -m "$W/one.tsv" extra-argument
# a real run needs root: without the test hooks it says so
APPC_TEST_HOOKS=0 sh "$RUN" -u tester -m "$W/one.tsv" > "$W/f-root.out" 2> "$W/f-root.err" < /dev/null
expect_rc "f: without the hooks a normal user is refused" $? 2
expect_in "f: with the words run as root" "$W/f-root.err" 'run as root'

# ---- (g) the steps -----------------------------------------------------------------------------------------
STUBS=$W/stubs
mkdir -p "$STUBS" "$W/out-g"
cat > "$STUBS/Xorg" <<'EOF'
#!/bin/sh
# a stub server: writes the display number to the descriptor it was given, then waits
echo 7 >&3
exec sleep 30
EOF
cat > "$STUBS/Xorg-dies" <<'EOF'
#!/bin/sh
echo "(EE) no screens found" >> "$APPC_OUT/Xorg.log"
exit 1
EOF
cat > "$STUBS/sway" <<'EOF'
#!/bin/sh
python3 -I -c 'import os, socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"], "wayland-1"))
time.sleep(30)'
EOF
cat > "$STUBS/sway-dies" <<'EOF'
#!/bin/sh
echo "cannot open the seat" >&2
exit 1
EOF
chmod 755 "$STUBS"/*
mkdir -p "$W/bin-x" "$W/bin-xd" "$W/bin-s" "$W/bin-sd" "$W/run-g"
cp "$STUBS/Xorg" "$W/bin-x/Xorg"
cp "$STUBS/Xorg-dies" "$W/bin-xd/Xorg"
cp "$STUBS/sway" "$W/bin-s/sway"
cp "$STUBS/sway-dies" "$W/bin-sd/sway"
export APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX
sh "$KIT/steps/with-xorg.sh" > "$W/g1.out" 2>&1
expect_rc "g: with-xorg.sh without a command exits 2" $? 2
PATH=$W/bin-x:$PATH sh "$KIT/steps/with-xorg.sh" sh -c 'echo "display is $DISPLAY"; exit 5' > "$W/g2.out" 2>&1
expect_rc "g: with-xorg.sh passes the exit status of the command" $? 5
expect_in "g: it says the server is ready" "$W/g2.out" '^xorg-ready display=:7$'
expect_in "g: the command ran with DISPLAY set" "$W/g2.out" '^display is :7$'
cat > "$W/bin-x/Xorg" <<'EOF2'
#!/bin/sh
echo "$*" > "$FK_MARK"
echo 7 >&3
exec sleep 30
EOF2
chmod 755 "$W/bin-x/Xorg"
rm -f "$W/mark.log"
PATH=$W/bin-x:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g2b.out" 2>&1
CONF=$(sed -n 's/.*-config \([^ ]*\).*/\1/p' "$W/mark.log")
if [ -n "$CONF" ] && grep -q 'Driver "nvidia"' "$CONF" && ! grep -qi 'BusID' "$CONF"; then
	ok "g: Xorg is given a config that names the nvidia driver and no PCI address"
else
	bad "g: the Xorg config is wrong or missing: '$CONF'"
fi
PATH=$W/bin-xd:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g3.out" 2>&1
expect_rc "g: with-xorg.sh exits 1 when the server did not start" $? 1
expect_in "g: and prints the error of the log" "$W/g3.out" '\(EE\) no screens found'
# the setuid wrapper accepts only a -config path relative to the X server's search directories:
# the step passes the relative name the runner placed, and it reports the server's fatal message
mkdir -p "$W/bin-xs" "$W/etc/X11/app-compat"
printf 'Section "Device"\n' > "$W/etc/X11/app-compat/test.conf"
cat > "$W/bin-xs/Xorg" <<'EOF3'
#!/bin/sh
# a stub server: it refuses an absolute -config when it is told it is setuid, and writes the
# display number when it accepts the config
conf=
prev=
for arg in "$@"; do
	[ "$prev" = -config ] && conf=$arg
	prev=$arg
done
echo "$conf" > "$FK_XORG_CONF"
if [ -n "$FK_XORG_SETUID" ]; then
	case $conf in
	/*)
		echo "(EE) a log line" >> "$APPC_OUT/Xorg.log"
		echo "(EE) another log line" >> "$APPC_OUT/Xorg.log"
		echo "(EE) a third log line" >> "$APPC_OUT/Xorg.log"
		echo "(EE) a fourth log line" >> "$APPC_OUT/Xorg.log"
		echo "(EE) Fatal server error:" >> "$APPC_OUT/Xorg.log"
		echo "(EE) Invalid argument for -config - \"$conf\"" >> "$APPC_OUT/Xorg.log"
		echo "(EE) 	With elevated privileges -config must specify a relative path" >> "$APPC_OUT/Xorg.log"
		exit 1
		;;
	esac
fi
if [ -n "${FK_XORG_BASE:-}" ]; then
	if [ -f "$FK_XORG_BASE/$conf" ]; then echo yes > "$FK_XORG_FILE"; else echo no > "$FK_XORG_FILE"; fi
	# what the kit's directory holds when this cell starts: the current config and nothing else
	if [ -n "${FK_XORG_SEEN:-}" ]; then
		echo "$conf $(ls "$FK_XORG_BASE/app-compat" 2> /dev/null | wc -l | tr -d ' ')" >> "$FK_XORG_SEEN"
	fi
fi
echo 7 >&3
exec sleep 30
EOF3
chmod 755 "$W/bin-xs/Xorg"
rm -f "$W/xorg-conf" "$W/xorg-file"
FK_XORG_SETUID=1 FK_XORG_CONF=$W/xorg-conf FK_XORG_BASE=$W/etc/X11 FK_XORG_FILE=$W/xorg-file \
	APPC_XORG_CONF_REL=app-compat/test.conf APPC_XORG_CONFIG_BASE=$W/etc/X11 \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" sh -c 'echo "display is $DISPLAY"; exit 6' > "$W/g2c.out" 2>&1
expect_rc "g: with-xorg.sh passes the relative config and the command's status" $? 6
expect_in "g: it says the server is ready" "$W/g2c.out" '^xorg-ready display=:7$'
expect_in "g: the command ran with DISPLAY set" "$W/g2c.out" '^display is :7$'
expect_in "g: Xorg was given the relative path" "$W/xorg-conf" '^app-compat/test.conf$'
expect_in "g: the relative config file was there" "$W/xorg-file" '^yes$'
rm -f "$W/xorg-conf"
FK_XORG_SETUID=1 FK_XORG_CONF=$W/xorg-conf FK_XORG_BASE=$W/etc/X11 FK_XORG_FILE=$W/xorg-file \
	PATH=$W/bin-xs:$PATH sh "$KIT/steps/with-xorg.sh" true > "$W/g3b.out" 2>&1
expect_rc "g: with-xorg.sh exits 1 when the setuid server refuses the absolute config" $? 1
expect_in "g: the fatal message is reported, not only the (EE) lines" "$W/g3b.out" 'With elevated privileges -config must specify a relative path'
if tail -n 1 "$W/g3b.out" | grep -q 'With elevated privileges'; then
	ok "g: the fatal message is the last line, so it is the detail of the harness error"
else
	bad "g: the fatal message is not the last line: $(tail -n 1 "$W/g3b.out")"
fi
if [ "$(grep -c 'With elevated privileges' "$W/g3b.out")" -eq 1 ] && ! grep -q '(EE)' "$W/g3b.out"; then
	ok "g: the fatal message is printed once, and the (EE) lines are not repeated"
else
	bad "g: the fatal message is repeated or an (EE) line is printed beside it"
fi
env -u XDG_RUNTIME_DIR sh "$KIT/steps/with-sway.sh" true > "$W/g4.out" 2>&1
expect_rc "g: with-sway.sh without a runtime directory exits 2" $? 2
expect_in "g: and names the variable" "$W/g4.out" 'XDG_RUNTIME_DIR must name a directory'
PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "socket is $WAYLAND_DISPLAY"; exit 4' > "$W/g5.out" 2>&1
expect_rc "g: with-sway.sh passes the exit status of the command" $? 4
expect_in "g: it says the compositor is ready" "$W/g5.out" '^sway-ready socket=wayland-1$'
expect_in "g: the command ran with WAYLAND_DISPLAY set" "$W/g5.out" '^socket is wayland-1$'
rm -f "$W/run-g"/wayland-*
PATH=$W/bin-sd:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g6.out" 2>&1
expect_rc "g: with-sway.sh exits 1 when the compositor did not start" $? 1
expect_in "g: and prints the last log line" "$W/g6.out" 'cannot open the seat'
# the compositor is told which card is the NVIDIA one: the node of -d, else the one find-drm-node.sh finds
cat > "$W/bin-s/sway" <<'EOF2'
#!/bin/sh
echo "devices=$WLR_DRM_DEVICES" > "$FK_MARK"
python3 -I -c 'import os, socket, time
s = socket.socket(socket.AF_UNIX)
s.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"], "wayland-1"))
time.sleep(30)'
EOF2
chmod 755 "$W/bin-s/sway"
rm -f "$W/run-g"/wayland-* "$W/mark.log"
APPC_DRM_NODE=/dev/dri/cardX PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5b.out" 2>&1
expect_in "g: sway gets the node named by -d as WLR_DRM_DEVICES" "$W/mark.log" '^devices=/dev/dri/cardX$'
# a decoy socket in the caller's runtime directory: another compositor's socket, or a stale one.
# with-sway.sh must not pick it; it must use the socket sway created, in a fresh directory.
rm -rf "$W/run-g"
make_decoy "$W/run-g"
mkdir -p "$W/bin-s2"
cat > "$W/bin-s2/sway" <<'EOF3'
#!/bin/sh
python3 -I -c 'import os, socket, time
s = socket.socket(socket.AF_UNIX)
s.bind(os.path.join(os.environ["XDG_RUNTIME_DIR"], "wayland-1"))
s.listen(1)
time.sleep(30)'
EOF3
cat > "$W/bin-s2/check-sway" <<'EOF3'
#!/bin/sh
echo "runtime=$XDG_RUNTIME_DIR"
echo "display=$WAYLAND_DISPLAY"
# the socket file exists from bind; listen follows at once, so retry the connect briefly rather
# than fail on the window between the two
python3 -I -c 'import os, socket, sys, time
path = os.path.join(os.environ["XDG_RUNTIME_DIR"], os.environ["WAYLAND_DISPLAY"])
for _ in range(100):
	s = socket.socket(socket.AF_UNIX)
	try:
		s.connect(path)
	except OSError:
		s.close()
		time.sleep(0.01)
		continue
	print("connected")
	sys.exit(0)
print("cannot connect")
sys.exit(1)'
EOF3
chmod 755 "$W/bin-s2/sway" "$W/bin-s2/check-sway"
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX \
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s2/check-sway" > "$W/g5c.out" 2>&1
expect_rc "g: with-sway.sh uses the socket sway created, not a decoy" $? 0
expect_in "g: the command sees the compositor's socket" "$W/g5c.out" '^display=wayland-1$'
expect_in "g: the command sees the compositor's runtime directory" "$W/g5c.out" "^runtime=$W/run-g/sway\.[A-Za-z0-9]+$"
expect_in "g: the command connected to the compositor" "$W/g5c.out" '^connected$'
# two concurrent steps sharing the parent runtime directory get distinct private directories
mkdir -p "$W/run-g2" "$W/out-g1" "$W/out-g2"
rm -f "$W/mark-concurrent.log"
APPC_OUT=$W/out-g1 XDG_RUNTIME_DIR=$W/run-g2 APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark-concurrent.log \
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "$XDG_RUNTIME_DIR" >> "$FK_MARK"' > "$W/g5d1.out" 2>&1 &
_p1=$!
APPC_OUT=$W/out-g2 XDG_RUNTIME_DIR=$W/run-g2 APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark-concurrent.log \
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "$XDG_RUNTIME_DIR" >> "$FK_MARK"' > "$W/g5d2.out" 2>&1 &
_p2=$!
wait "$_p1"; _r1=$?
wait "$_p2"; _r2=$?
expect_rc "g: two concurrent steps both finish" "$((_r1 + _r2))" 0
if [ "$(sort -u "$W/mark-concurrent.log" 2> /dev/null | wc -l | tr -d ' ')" -eq 2 ]; then
	ok "g: two concurrent steps get distinct runtime directories"
else
	bad "g: the concurrent steps shared a runtime directory: $(sort -u "$W/mark-concurrent.log" 2> /dev/null | tr '\n' ';')"
fi
if ls "$W/run-g2"/sway.* > /dev/null 2>&1; then
	bad "g: a concurrent step left its runtime directory behind"
else
	ok "g: both runtime directories are removed"
fi
unset APPC_OUT XDG_RUNTIME_DIR APPC_DRM_NODE
# the DRM node of the NVIDIA card (the step finds it with the kernel's hw.dri sysctl and with
# drm_info(1)): its own cases are in app_compat_host_prep_test.sh
# vt-return.sh: a switch to another terminal and back, then a capture that must not be black
mkdir -p "$W/bin-v"
cat > "$W/bin-v/vidcontrol" <<'EOF2'
#!/bin/sh
echo "$*" >> "$FK_MARK"
[ -z "$FK_NO_SWITCH" ] || { echo "vidcontrol: permission denied" >&2; exit 1; }
EOF2
cat > "$W/bin-v/grim" <<'EOF2'
#!/bin/sh
if [ -n "$FK_BLACK" ]; then head -c 200 /dev/zero > "$3"; else head -c 200 /dev/urandom > "$3"; fi
EOF2
cat > "$W/bin-v/swaylock" <<'EOF2'
#!/bin/sh
echo "swaylock $*" >> "$FK_MARK"
[ -z "$FK_LOCK_FAIL" ] || { echo "swaylock: cannot lock" >&2; exit 1; }
printf '\n' >&3
trap 'echo "swaylock stopped" >> "$FK_MARK"; exit 0' TERM
trap 'echo "swaylock unlocked" >> "$FK_MARK"; exit 0' USR1
[ -z "$FK_PAM_FAIL" ] || echo "in _pam_exec(): pam_sm_setcred: pam_get_authtok(): authentication token not available" >&2
while :; do sleep 1; done
EOF2
cat > "$W/bin-v/pkill" <<'EOF2'
#!/bin/sh
echo "pkill $*" >> "$FK_MARK"
EOF2
chmod 755 "$W/bin-v"/*
mkdir -p "$W/out-v"
rm -f "$W/mark.log"
APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10.out" 2>&1 < /dev/null
expect_rc "g: vt-return.sh passes when both switches work and the capture is not black" $? 0
expect_in "g: it says so" "$W/g10.out" '^vt-return-ok$'
if [ "$(grep -c '^-s' "$W/mark.log")" -eq 2 ] && [ "$(grep '^-s' "$W/mark.log" | tr '\n' ' ')" = "-s 2 -s 1 " ]; then ok "g: it switched to VT 2 and back to VT 1, in that order"; else bad "g: switches: $(tr '\n' ' ' < "$W/mark.log")"; fi
expect_in "g: it locked the session before the first switch" "$W/mark.log" '^swaylock '
expect_in "g: the lock is taken off after the capture, by the unlock signal" "$W/mark.log" '^swaylock unlocked'
if grep -q '^swaylock stopped' "$W/mark.log"; then bad "g: the locker was stopped, not unlocked"; else ok "g: the locker was not just stopped"; fi
# a PAM stack that fails at setcred (no password in a non-interactive run) does not stop the step:
# the lock is released by signal, PAM is never asked
rm -f "$W/mark.log"
FK_PAM_FAIL=1 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10pam.out" 2>&1 < /dev/null
expect_rc "g: a PAM failure of the locker does not stop the step" $? 0
expect_in "g: and the lock is released by signal" "$W/mark.log" '^swaylock unlocked'
# seatd cannot set the VT mode for an ssh session: vidcontrol answers with that message on stderr, the switch itself works
mkdir -p "$W/bin-seatd"
cat > "$W/bin-seatd/vidcontrol" <<'EOF2'
#!/bin/sh
echo "$*" >> "$FK_MARK"
echo "seatd: Could not set VT mode to enable/disable process switching: Operation not permitted" >&2
EOF2
chmod 755 "$W/bin-seatd/vidcontrol"
APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-seatd:$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10seat.out" 2>&1 < /dev/null
expect_rc "g: the seatd VT-mode refusal on stderr does not stop the step" $? 0
rm -f "$W/mark.log"
mv "$W/bin-v/swaylock" "$W/bin-v/swaylock.away"
APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:/sbin:/bin:/usr/sbin:/usr/bin sh "$KIT/steps/vt-return.sh" > "$W/g10b.out" 2>&1 < /dev/null
expect_rc "g: vt-return.sh exits 3 when the lock is requested and there is no swaylock" $? 3
expect_in "g: and calls it a harness error" "$W/g10b.out" '^harness-error: swaylock'
if ! grep -q '^-s' "$W/mark.log" 2> /dev/null; then ok "g: no switch was made without the lock"; else bad "g: a switch was made without the lock"; fi
APPC_LOCK=no APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:/sbin:/bin:/usr/sbin:/usr/bin sh "$KIT/steps/vt-return.sh" > "$W/g10c.out" 2>&1 < /dev/null
expect_rc "g: with the lock not requested (APPC_LOCK=no) the step goes on without swaylock" $? 0
mv "$W/bin-v/swaylock.away" "$W/bin-v/swaylock"
# a step limit that is not a positive integer is a harness error that names the variable, not a
# refused switch or a missing capture
for _bad in abc 0 -1; do
	APPC_LOCK=no APPC_STEP_TIMEOUT_SECONDS=$_bad APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v \
		PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10t.out" 2>&1 < /dev/null
	expect_rc "g: a step limit of $_bad is a harness error" $? 3
	expect_in "g: and names the variable" "$W/g10t.out" 'APPC_STEP_TIMEOUT_SECONDS must be a positive integer'
	expect_not_in "g: and does not blame the switch" "$W/g10t.out" 'was refused'
	expect_not_in "g: and does not blame the capture" "$W/g10t.out" 'no capture'
done
FK_LOCK_FAIL=1 APPC_STEP_TIMEOUT_SECONDS=2 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10d.out" 2>&1 < /dev/null
expect_rc "g: vt-return.sh exits 3 when swaylock fails" $? 3
expect_in "g: and says swaylock failed, as a harness error" "$W/g10d.out" '^harness-error: swaylock failed'
# a locker that never signals readiness: no switch is made, and the step names the lock
mkdir -p "$W/bin-noready"
cat > "$W/bin-noready/swaylock" <<'EOF3'
#!/bin/sh
sleep 2
exit 1
EOF3
chmod 755 "$W/bin-noready/swaylock"
rm -f "$W/mark.log"
APPC_STEP_TIMEOUT_SECONDS=3 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_LOCK=yes \
	PATH=$W/bin-noready:/sbin:/bin:/usr/sbin:/usr/bin sh "$KIT/steps/vt-return.sh" > "$W/g10f.out" 2>&1 < /dev/null
expect_rc "g: a locker that never signals readiness is a harness error" $? 3
expect_in "g: and names the lock" "$W/g10f.out" '^harness-error: swaylock'
expect_not_in "g: and does not report success" "$W/g10f.out" 'vt-return-ok'
if ! grep -q '^-s' "$W/mark.log" 2> /dev/null; then ok "g: no switch was made without a lock"; else bad "g: a switch was made without a lock"; fi
# a locker that signals readiness and then exits: the step must not report success
mkdir -p "$W/bin-exitlock"
cat > "$W/bin-exitlock/swaylock" <<'EOF3'
#!/bin/sh
printf '\n' >&3
sleep 1
exit 1
EOF3
chmod 755 "$W/bin-exitlock/swaylock"
APPC_STEP_TIMEOUT_SECONDS=5 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_LOCK=yes \
	PATH=$W/bin-exitlock:$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10g.out" 2>&1 < /dev/null
expect_rc "g: a locker that exits after readiness is a harness error" $? 3
expect_in "g: and says the locker exited" "$W/g10g.out" '^harness-error: swaylock exited before the step finished'
expect_not_in "g: and does not report success" "$W/g10g.out" 'vt-return-ok'
# a leading zero is a valid positive number, not a rejected value
for _ok in 01 0001; do
	APPC_LOCK=no APPC_STEP_TIMEOUT_SECONDS=$_ok APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v \
		PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10h.out" 2>&1 < /dev/null
	expect_rc "g: a step limit of $_ok is accepted" $? 0
	expect_in "g: and the step passes" "$W/g10h.out" '^vt-return-ok$'
done
# the output directory must belong to the runner, and must not be writable by group or others: a
# privileged run must not write into a directory another user could have planted a symlink in
mkdir -p "$W/bin-owner"
cat > "$W/bin-owner/stat" <<'EOF3'
#!/bin/sh
[ "$1" = -f ] && [ "$2" = '%Su' ] && { echo other; exit 0; }
exec /usr/bin/stat "$@"
EOF3
chmod 755 "$W/bin-owner/stat"
APPC_LOCK=no APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v \
	PATH=$W/bin-owner:$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10i.out" 2>&1 < /dev/null
expect_rc "g: an output directory owned by another user is refused" $? 3
expect_in "g: and names the owner" "$W/g10i.out" 'APPC_OUT is owned by other'
mkdir -p "$W/out-ww"
chmod 0777 "$W/out-ww"
APPC_LOCK=no APPC_CONSOLE=/dev/null APPC_OUT=$W/out-ww \
	PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10j.out" 2>&1 < /dev/null
expect_rc "g: a world-writable output directory is refused" $? 3
expect_in "g: and says it is writable by group or others" "$W/g10j.out" 'APPC_OUT is writable by group or others'
chmod 0755 "$W/out-ww"
# an ancestor of the output directory that another user can write (and that is not sticky) lets that
# user rename the directory after the check and put their own in its place: refused before the lock
mkdir -p "$W/anc-ww/out"
chmod 0777 "$W/anc-ww"
APPC_LOCK=no APPC_CONSOLE=/dev/null APPC_OUT=$W/anc-ww/out \
	PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10l.out" 2>&1 < /dev/null
expect_rc "g: an output directory under a directory others can write is refused" $? 3
expect_in "g: and names the ancestor" "$W/g10l.out" "harness-error: $W/anc-ww is writable by group or others"
chmod 0755 "$W/anc-ww"
# a sticky directory is exempt (only an entry's owner can rename it), and a symlink in APPC_OUT is
# resolved: the step writes under the path that was checked
mkdir -p "$W/anc-st/out" "$W/anc-ok/out"
chmod 1777 "$W/anc-st"
APPC_LOCK=no APPC_CONSOLE=/dev/null APPC_OUT=$W/anc-st/out \
	PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10m.out" 2>&1 < /dev/null
expect_rc "g: an output directory under a sticky world-writable directory is accepted" $? 0
chmod 0755 "$W/anc-st"
ln -s "$W/anc-ok" "$W/anc-lnk"
rm -f "$W/mark.log"
APPC_CONSOLE=/dev/null APPC_OUT=$W/anc-lnk/out PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10n.out" 2>&1 < /dev/null
expect_rc "g: an output directory reached through a symlink works" $? 0
if ls "$W/anc-ok/out" | grep -q '^after-return\.'; then ok "g: the capture is written under the resolved directory"; else bad "g: no capture under the resolved directory"; fi
# a pre-existing swaylock.log symlink is not followed: the log is a fresh mktemp file
printf 'sentinel\n' > "$W/lock-sentinel"
ln -sf "$W/lock-sentinel" "$W/out-v/swaylock.log"
APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g10k.out" 2>&1 < /dev/null
expect_rc "g: a pre-existing log symlink does not stop the step" $? 0
if [ "$(cat "$W/lock-sentinel")" = sentinel ]; then ok "g: the log symlink's target is unchanged"; else bad "g: the log symlink's target was written"; fi
rm -f "$W/out-v/swaylock.log"
FK_NO_SWITCH=1 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g11.out" 2>&1 < /dev/null
expect_rc "g: vt-return.sh exits 1 when a switch is refused" $? 1
expect_in "g: and says which" "$W/g11.out" 'the switch to VT 2 was refused'
FK_BLACK=1 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v PATH=$W/bin-v:$PATH sh "$KIT/steps/vt-return.sh" > "$W/g12.out" 2>&1 < /dev/null
expect_rc "g: vt-return.sh exits 1 when the screen is black after the return" $? 1
expect_in "g: and says so" "$W/g12.out" 'the screen is black after the return to VT 1'
# the same decoy: the locker must reach the compositor sway started, not another socket
cat > "$W/bin-s2/swaylock" <<'EOF3'
#!/bin/sh
echo "swaylock display=$WAYLAND_DISPLAY runtime=$XDG_RUNTIME_DIR" >> "$FK_MARK"
python3 -I -c 'import os, socket, sys, time
path = os.path.join(os.environ["XDG_RUNTIME_DIR"], os.environ["WAYLAND_DISPLAY"])
for _ in range(100):
	s = socket.socket(socket.AF_UNIX)
	try:
		s.connect(path)
	except OSError as e:
		s.close()
		time.sleep(0.01)
		continue
	print("locked")
	os.write(3, b"\n")
	time.sleep(30)
	sys.exit(0)
print("Unable to connect to the compositor", file=sys.stderr)
sys.exit(1)'
EOF3
chmod 755 "$W/bin-s2/swaylock"
rm -rf "$W/run-g"
make_decoy "$W/run-g"
rm -f "$W/mark.log"
APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_DRM_NODE=/dev/dri/cardX XDG_RUNTIME_DIR=$W/run-g \
	PATH=$W/bin-s2:$W/bin-v:$PATH sh "$KIT/steps/with-sway.sh" sh "$KIT/steps/vt-return.sh" > "$W/g10e.out" 2>&1
expect_rc "g: vt-return.sh locks and returns when the compositor is reachable" $? 0
expect_in "g: it says so" "$W/g10e.out" '^vt-return-ok$'
expect_in "g: swaylock saw the compositor's socket and runtime directory" "$W/mark.log" "^swaylock display=wayland-1 runtime=$W/run-g/sway\.[A-Za-z0-9]+$"
# the root case: the lock succeeds, the switch hangs. The step must end with a harness error that
# names the step, not wait for the runner's cell timeout.
mkdir -p "$W/bin-hang"
cat > "$W/bin-hang/vidcontrol" <<'EOF3'
#!/bin/sh
echo "vidcontrol $*" >> "$FK_MARK"
sleep 30
EOF3
cat > "$W/bin-hang/swaylock" <<'EOF3'
#!/bin/sh
echo "swaylock $*" >> "$FK_MARK"
printf '\n' >&3
trap 'exit 0' TERM
while :; do sleep 1; done
EOF3
chmod 755 "$W/bin-hang/vidcontrol" "$W/bin-hang/swaylock"
rm -f "$W/mark.log"
APPC_STEP_TIMEOUT_SECONDS=2 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_LOCK=yes \
	PATH=$W/bin-hang:/sbin:/bin:/usr/sbin:/usr/bin timeout 10 sh "$KIT/steps/vt-return.sh" > "$W/g13.out" 2>&1 < /dev/null
expect_rc "g: the root case ends with a harness error when the switch does not answer" $? 3
expect_in "g: and names the step that did not answer" "$W/g13.out" 'harness-error: the switch to VT 2 did not answer within 2 s'
# the limit is the knob, not a fixed two seconds: the same hang with another value says that value
rm -f "$W/mark.log"
APPC_STEP_TIMEOUT_SECONDS=1 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_LOCK=yes \
	PATH=$W/bin-hang:/sbin:/bin:/usr/sbin:/usr/bin timeout 10 sh "$KIT/steps/vt-return.sh" > "$W/g13b.out" 2>&1 < /dev/null
expect_rc "g: another step limit still ends with a harness error" $? 3
expect_in "g: and reports the limit it was given" "$W/g13b.out" 'harness-error: the switch to VT 2 did not answer within 1 s'
# and the capture: the step must not wait for the runner's cell timeout there either
mkdir -p "$W/bin-hang2"
cat > "$W/bin-hang2/grim" <<'EOF3'
#!/bin/sh
sleep 30
EOF3
chmod 755 "$W/bin-hang2/grim"
rm -f "$W/mark.log"
APPC_STEP_TIMEOUT_SECONDS=2 APPC_CONSOLE=/dev/null APPC_OUT=$W/out-v APPC_LOCK=no \
	PATH=$W/bin-hang2:$W/bin-v:$PATH timeout 10 sh "$KIT/steps/vt-return.sh" > "$W/g14.out" 2>&1 < /dev/null
expect_rc "g: the root case ends with a harness error when the capture does not answer" $? 3
expect_in "g: and names the capture" "$W/g14.out" 'harness-error: the capture after the return did not answer within 2 s'

# ---- (h) the real matrix, dry run, on this host -----------------------------------------------------------
env -u APPC_TEST_HOOKS -u APPC_PKG sh "$RUN" -n > "$W/h2.out" 2> "$W/h2.err"
H_RC=$?
expect_rc "h: the dry run of the real matrix passes on this host" "$H_RC" 0
for app in xorg-nvidia sway-wayland vt-return; do
	expect_in "h: the plan lists $app" "$W/h2.out" "^$app "
done
expect_in "h: the plan has a line for the missing packages (empty or not)" "$W/h2.out" '^missing packages:'
expect_in "h: the plan names the hard timeout" "$W/h2.out" 'hard timeout 60 s'
# no bare exit code in the runner, the steps or the helpers: a status that means something has a
# name (the signal exits and 0 stay).  Quoted words go first, so "$#" and "${#v}" keep their #, then
# only a # that starts a word is a comment: a line that prints "exit 1" does not hide exit 2 beside it.
lint_bare() { # FILE: the lines with an unquoted numeric exit or return
	sed -e 's/"[^"]*"//g' -e "s/'[^']*'//g" -e 's/^[[:space:]]*#.*//' -e 's/[[:space:]]#.*//' "$1" |
		grep -nE '(exit|return)[[:space:]]+[1-9][0-9]*' | sed "s|^|$1:|"
}
mkdir -p "$W/lint"
printf '%s\n' '[ $# -lt 1 ] && exit 2' '# exit 3' 'echo "exit 4"; exit 5' > "$W/lint/fixture.sh"
lint_bare "$W/lint/fixture.sh" > "$W/lint/found"
expect_in "h: the lint flags an exit after a count check" "$W/lint/found" 'exit 2'
expect_in "h: and an exit beside a printed one" "$W/lint/found" 'exit 5'
expect_not_in "h: the lint ignores a comment" "$W/lint/found" 'exit 3'
expect_not_in "h: and a quoted exit" "$W/lint/found" 'exit 4'
LINT_FILES="$RUN $KIT/steps/*.sh $KIT/preflight.sh $KIT/checks.sh $KIT/host-facts.sh $KIT/xorg-config.sh $KIT/plan.sh"
bare=$(for f in $LINT_FILES; do
	[ -r "$f" ] || { echo "$f: not readable"; continue; }
	lint_bare "$f"
done)
if [ -z "$bare" ]; then ok "h: no bare exit or return code in run.sh, the steps and the helpers"; else bad "h: bare exit codes: $(echo "$bare" | head -3 | tr '\n' ' ')"; fi
for f in $LINT_FILES; do
	if sh -n "$f" 2> /dev/null; then ok "h: $(basename "$f") is valid sh"; else bad "h: $(basename "$f") is not valid sh"; fi
done
# the real run, with TMPDIR at a scratch directory and no -o: its output directory is made there, nothing
# named app-compat appears in the shared /tmp (other users of /tmp come and go: only our own names count)
ls -A /tmp 2> /dev/null | grep '^app-compat' > "$W/tmp-before.txt"
mkdir -p "$W/own-tmp"
{ mrow plain - fk-ok 'fk-ok' exit - works works works; } > "$W/one-h.tsv"
TMPDIR=$W/own-tmp sh "$RUN" -u tester -S "$STAGE" -m "$W/one-h.tsv" -P "$W/probe" -C '' > "$W/h3.out" 2> "$W/h3.err" < /dev/null
ls -A /tmp 2> /dev/null | grep '^app-compat' > "$W/tmp-after.txt"
if [ "$(ls "$W/own-tmp" | wc -l)" -eq 1 ] && cmp -s "$W/tmp-before.txt" "$W/tmp-after.txt"; then
	ok "h: the run made its directory under TMPDIR and nothing in /tmp"
else
	bad "h: the run did not keep to TMPDIR ($(ls "$W/own-tmp" | wc -l) entries there), or /tmp changed"
fi

# ---- (i) the Xorg configuration under the setuid wrapper ------------------------------------------------
# The runner places the generated configuration under the X server's search directory, passes the
# relative path, and removes the file when the cell ends, also on failure and on a signal.  Every
# cell must find only its own file (an end-of-run cleanup would leave an earlier cell's file), and
# the kit's directory must survive.  The root identity keeps working.  Without the placement base
# (the runner is not root, or a test hook) the step keeps its absolute path.
XORG_BASE=$W/etc-x11
mkdir -p "$XORG_BASE/app-compat"
( unset APPC_XORG_CONFIG_BASE; . "$KIT/xorg-config.sh"; printf '%s\n' "$XORG_CONFIG_BASE" ) > "$W/xorg-base"
expect_in "i: the production X server search directory is /usr/local/etc/X11" "$W/xorg-base" '^/usr/local/etc/X11$'
# the placement rule: a root runner places, a runner that names a placement base places, and a
# runner that is neither keeps the step's absolute path (this suite runs as a normal user)
if ( unset APPC_XORG_CONFIG_BASE; . "$KIT/xorg-config.sh"; xorg_config_placeable ); then
	bad "i: a normal user with no placement base must not place"
else
	ok "i: a normal user with no placement base does not place"
fi
# a runner that is not root and has no placement base cannot give the setuid wrapper a relative
# -config: the Xorg cell is refused with the reason, never started with an absolute path (the failure
# on the real hosts); only the test hooks keep the absolute path
( unset APPC_XORG_CONFIG_BASE; hooks=0; . "$KIT/xorg-config.sh"; xorg_config_for_cell app session 1 root > /dev/null 2>&1; _rc=$?; printf '%s %s\n' "$_rc" "$xorg_config_error" ) > "$W/xorg-noplace"
expect_in "i: a non-root runner with no placement base refuses the Xorg cell" "$W/xorg-noplace" "^2 "
expect_in "i: and says why, naming the elevated privileges and run.sh -p" "$W/xorg-noplace" 'elevated privileges.*run.sh -p'
( unset APPC_XORG_CONFIG_BASE; hooks=1; . "$KIT/xorg-config.sh"; xorg_config_for_cell app session 1 root > /dev/null 2>&1; echo "$?" ) > "$W/xorg-noplace-h"
expect_in "i: the test hooks keep the absolute path (placed, nothing to place)" "$W/xorg-noplace-h" '^0$'
if ( APPC_XORG_CONFIG_BASE=$XORG_BASE; . "$KIT/xorg-config.sh"; xorg_config_placeable ); then
	ok "i: a runner that names a placement base places"
else
	bad "i: a runner that names a placement base does not place"
fi
mkdir -p "$W/bin-id"
printf '#!/bin/sh\n[ "$1" = -u ] && { echo 0; exit 0; }\nexec /usr/bin/id "$@"\n' > "$W/bin-id/id"
chmod 755 "$W/bin-id/id"
if ( APPC_XORG_CONFIG_BASE= PATH=$W/bin-id:$PATH; . "$KIT/xorg-config.sh"; xorg_config_placeable ); then
	ok "i: a root runner places without a placement base"
else
	bad "i: a root runner does not place"
fi
# the file name is one path component: a row or an identity with a slash or a space cannot make a
# directory or a second argument for the server
( . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_config_relative 'a/b' 'x y' ) > "$W/xorg-rel"
expect_in "i: the file name is one component, made safe" "$W/xorg-rel" '^app-compat/run1\.[A-Za-z0-9._-]+\.a_b\.x_y\.conf$'
# two runs get different names: the run token is process-unique, so concurrent runs with the same
# output basename do not overwrite or remove each other's file
( . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=one; xorg_config_relative app ident ) > "$W/rel-a"
( . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=two; xorg_config_relative app ident ) > "$W/rel-b"
if cmp -s "$W/rel-a" "$W/rel-b"; then
	bad "i: two runs with the same basename get the same file name"
else
	ok "i: two runs with the same basename get different file names"
fi
# the run token is sanitized too: a slash in an inherited value cannot add a path component
( . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token='../../escape'; xorg_config_relative app ident ) > "$W/rel-esc"
expect_in "i: the run token cannot add a path component" "$W/rel-esc" '^app-compat/run1\.[A-Za-z0-9._-]+\.app\.ident\.conf$'
expect_not_in "i: and the name has no second slash" "$W/rel-esc" '^app-compat/[^/]*/'
# a placement that fails says why, in the caller's shell (the reason is what the runner reports)
XORG_MISSING=$W/missing-x11
mkdir -p "$XORG_MISSING"
( APPC_XORG_CONFIG_BASE=$XORG_MISSING; . "$KIT/xorg-config.sh"; xorg_config_prepare app ident; printf '%s\n' "$xorg_config_error" ) > "$W/xorg-prep-fail"
expect_in "i: a missing kit directory names the directory it could not place into" "$W/xorg-prep-fail" "^the directory $XORG_MISSING/app-compat is not there$"
# a predictable destination planted as a symlink is replaced, never followed: the sentinel is unchanged
XORG_SENT=$W/xorg-sentinel
printf 'sentinel\n' > "$XORG_SENT"
( . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok; xorg_config_relative app ident ) > "$W/xorg-rel2"
_rel2=$(cat "$W/xorg-rel2")
ln -sf "$XORG_SENT" "$XORG_BASE/$_rel2"
( APPC_XORG_CONFIG_BASE=$XORG_BASE; . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok; xorg_config_prepare app ident ) > "$W/xorg-prep-sym" 2>&1
expect_rc "i: placement over a planted symlink succeeds" $? 0
if [ "$(cat "$XORG_SENT")" = sentinel ]; then
	ok "i: the sentinel the symlink pointed at is unchanged"
else
	bad "i: the sentinel the symlink pointed at was changed"
fi
if [ -f "$XORG_BASE/$_rel2" ] && [ ! -L "$XORG_BASE/$_rel2" ]; then
	ok "i: the published file is a regular file, not the symlink"
else
	bad "i: the published file is not a regular file"
fi
rm -f "$XORG_BASE/$_rel2"
# a failed chmod fails the placement and leaves neither the destination nor a temporary file
mkdir -p "$W/bin-chmod"
printf '#!/bin/sh\nexit 1\n' > "$W/bin-chmod/chmod"
chmod 755 "$W/bin-chmod/chmod"
( APPC_XORG_CONFIG_BASE=$XORG_BASE; PATH=$W/bin-chmod:$PATH; . "$KIT/xorg-config.sh"; xorg_run_id=run1; xorg_run_token=tok2; xorg_config_prepare app ident; _rc=$?; printf '%s\n' "$xorg_config_error"; exit "$_rc" ) > "$W/xorg-prep-chmod" 2>&1
expect_rc "i: a failed chmod fails the placement" $? 1
expect_in "i: and says the mode could not be set" "$W/xorg-prep-chmod" 'cannot set the mode'
if ls "$XORG_BASE/app-compat"/.xorg-config.* > /dev/null 2>&1; then
	bad "i: a failed placement left a temporary file"
else
	ok "i: a failed placement leaves no file"
fi
cp "$W/bin-xs/Xorg" "$STAGE/Xorg"
{ mrow xorg-row - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" true' line '^xorg-ready' works works works; } > "$W/xorg.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
APPC_XORG_CONFIG_BASE=$XORG_BASE
FK_XORG_SETUID=1
FK_XORG_BASE=$XORG_BASE
FK_XORG_CONF=$W/xorg-conf
FK_XORG_FILE=$W/xorg-file
FK_XORG_SEEN=$W/xorg-seen
export APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN
run_it i "$W/xorg.tsv" -P "$W/probe" -C ''
expect_rc "i: a run whose Xorg row uses the placed config exits 0" "$(rc_of i)" 0
for who in session ungranted root; do
	expect_outcome i xorg-row "$who" works
done
expect_in "i: Xorg was given the exact relative name" "$W/xorg-conf" '^app-compat/[A-Za-z0-9._-]+\.[A-Za-z0-9._-]+\.xorg-row\.[a-z]+\.conf$'
expect_in "i: the config file was there when Xorg started" "$W/xorg-file" '^yes$'
# every cell found only its own file: a cleanup that ran only at the end of the run would leave the
# previous cell's file, and the listing would then hold more than one
# each of the three identities has its own file, once: a shared name or a missing identity fails
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted session root; then
	ok "i: every identity found its own config, and only its own, in the kit directory"
else
	bad "i: a cell found another cell's config or an identity has none: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after the cells"
else
	ok "i: the config file is removed after the cells"
fi
if [ -d "$XORG_BASE/app-compat" ]; then
	ok "i: the kit's directory is still there after the cells"
else
	bad "i: the kit's directory was removed with the last config"
fi
_xorg_conf=$(cat "$W/xorg-conf")
if [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after the cells"; else bad "i: the exact config file is still there: $_xorg_conf"; fi
# a failure: the config is removed as well.  The command exits 1, so the cell is a harness error: the
# matrix's expected words are works, refused and n/a, and an error is never expected, so the row is
# deliberately red; this test is about the cleanup of the placed configuration.
{ mrow xorg-fail - Xorg "sh \"\$APPC_DIR/steps/with-xorg.sh\" sh -c 'exit 1'" line '^xorg-ready' works works works; } > "$W/xorg-fail.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
run_it i-fail "$W/xorg-fail.tsv" -P "$W/probe" -C ''
expect_rc "i-fail: a failing Xorg cell turns the run red" "$(rc_of i-fail)" 1
expect_outcome i-fail xorg-fail session error
expect_in "i-fail: the config file was there when Xorg started" "$W/xorg-file" '^yes$'
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted session root; then
	ok "i: every failing identity found its own config, and only its own"
else
	bad "i: a failing cell found another cell's config: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after a failure"
else
	ok "i: the config file is removed after a failure"
fi
_xorg_conf=$(cat "$W/xorg-conf")
if [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after a failure"; else bad "i: the exact config file is still there: $_xorg_conf"; fi
# a signal: the config is removed on the way out
{ mrow xorg-slow - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" sleep 30' line '^xorg-ready' works works works; } > "$W/xorg-slow.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file" "$W/xorg-seen"
APPC_XORG_CONFIG_BASE=$XORG_BASE FK_XORG_SETUID=1 FK_XORG_BASE=$XORG_BASE \
	FK_XORG_CONF=$W/xorg-conf FK_XORG_FILE=$W/xorg-file FK_XORG_SEEN=$W/xorg-seen \
	sh "$RUN" -u tester -S "$STAGE" -o "$W/i-slow" -m "$W/xorg-slow.tsv" -P "$W/probe" -C '' > "$W/i-slow.out" 2>&1 < /dev/null &
runner=$!
tries=0
until find "$XORG_BASE/app-compat" -name '*.conf' | grep -q . || [ "$tries" -ge 100 ]; do
	sleep 0.1
	tries=$((tries + 1))
done
if [ "$tries" -lt 100 ]; then ok "i: the config file was placed before the signal"; else bad "i: no config file appeared before the signal"; fi
# wait for the listing the stub writes after the config: both files are there before the signal
tries=0
until [ -s "$W/xorg-seen" ] || [ "$tries" -ge 100 ]; do
	sleep 0.1
	tries=$((tries + 1))
done
kill -TERM "$runner" 2> /dev/null
wait "$runner"
expect_rc "i: a run stopped with TERM exits 130" $? 130
if find "$XORG_BASE/app-compat" -name '*.conf' | grep -q .; then
	bad "i: the config file is still there after a signal"
else
	ok "i: the config file is removed after a signal"
fi
_xorg_conf=$(cat "$W/xorg-conf" 2> /dev/null)
if [ -n "$_xorg_conf" ] && [ ! -e "$XORG_BASE/$_xorg_conf" ]; then ok "i: the exact config file is gone after a signal"; else bad "i: the exact config file is still there: ${_xorg_conf:-none}"; fi
if [ -s "$W/xorg-seen" ] && seen_ok "$W/xorg-seen" ungranted; then
	ok "i: the ungranted cell found only its own config before the signal"
else
	bad "i: the cell found another cell's config: $(tr '\n' ';' < "$W/xorg-seen" 2> /dev/null)"
fi
if [ -d "$XORG_BASE/app-compat" ]; then
	ok "i: the kit's directory is still there after a signal"
else
	bad "i: the kit's directory was removed with the config"
fi
# without a placement base a runner that is not root does not place, so the step keeps its absolute
# path: the runner places nothing, so every identity, root included, writes its own file in its cell
{ mrow xorg-abs - Xorg 'sh "$APPC_DIR/steps/with-xorg.sh" true' line '^xorg-ready' works works works; } > "$W/xorg-abs.tsv"
rm -f "$W/xorg-conf" "$W/xorg-file"
APPC_XORG_CONFIG_BASE=
FK_XORG_SETUID=
FK_XORG_BASE=
FK_XORG_CONF=$W/xorg-conf
FK_XORG_FILE=$W/xorg-file
FK_XORG_SEEN=
export APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN
run_it i-abs "$W/xorg-abs.tsv" -P "$W/probe" -C ''
expect_rc "i: without the placement base the step keeps its absolute config" "$(rc_of i-abs)" 0
expect_in "i: Xorg was given an absolute path" "$W/xorg-conf" '^/'
# the runner gives every cell the runtime directory of its own cell: the command records the value it
# sees, so a value that never reaches the cell fails here (a source line alone would not prove it)
{ mrow runtime - fk-runtime 'fk-runtime' exit - works works works; } > "$W/runtime.tsv"
rm -f "$W/runtime.log"
run_it i-rt "$W/runtime.tsv" -P "$W/probe" -C ''
expect_rc "i: the runtime row exits 0" "$(rc_of i-rt)" 0
for who in ungranted session root; do
	if grep -Fxq "$who=$W/i-rt/runtime.$who/run" "$W/runtime.log" 2> /dev/null; then
		ok "i: $who got the runtime directory of its own cell"
	else
		bad "i: $who did not get its own runtime directory: $(tr '\n' ';' < "$W/runtime.log" 2> /dev/null)"
	fi
done
unset APPC_XORG_CONFIG_BASE FK_XORG_SETUID FK_XORG_BASE FK_XORG_CONF FK_XORG_FILE FK_XORG_SEEN

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat run: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
