#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the application compatibility run (Track #2375): real programs that use the display and the GPU,
# run as three identities against the seat policy of the driver under test, one result line each.
# The usage, every option and the exit statuses are in lib/usage.txt (sh run.sh -h prints it) and in
# man/app-compat-run.1; the libraries are in lib/, the words of the GPU driver in drivers/, the steps in steps/.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin:/usr/local/sbin
LC_ALL=C
export PATH LC_ALL

run_start=$(date +%s)	# the clock of -T: wall clock from here, so the checks before the first cell count
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
TAB=$(printf '\t')

. "$HERE/lib/words.sh"

die() { echo "run.sh: $*" >&2; exit "$EXIT_SETUP"; }

# ---- arguments -------------------------------------------------------------------------------
user=
probe=
stage=
drm_node=
out=
matrix=$HERE/matrix.tsv
timeout_s=$PROGRAM_TIMEOUT_SECONDS
budget_s=$TOTAL_BUDGET_SECONDS
refusal_cmd=
store=
console_cmd=default
console_explicit=0
rows_only=
dry=0
baseline_mode=0
golden=
prep=0
vt_option=
host_log_cmd=
credentials_file=$CREDENTIALS_FILE
usage() { die "usage: run.sh -u USER [-P PROBE] [-S STAGE] [-d NODE] [-o DIR] [-m MATRIX] [-t SECONDS] [-C COMMAND] [-r NAMES] [-V TTYVN] [-M COMMAND] [-k FILE] [-B | -g BASELINE] | -n [-S STAGE] [-m MATRIX] [-u USER] | -p [-u USER]"; }
while getopts u:P:S:d:o:m:t:T:L:D:C:r:g:V:M:k:Bnph opt; do
	case $opt in
	u) user=$OPTARG ;;
	P) probe=$OPTARG ;;
	S) stage=$OPTARG ;;
	d) drm_node=$OPTARG ;;
	o) out=$OPTARG ;;
	m) matrix=$OPTARG ;;
	t) timeout_s=$OPTARG ;;
	T) budget_s=$OPTARG ;;
	L) refusal_cmd=$OPTARG ;;
	D) store=$OPTARG ;;
	C) console_cmd=$OPTARG; console_explicit=1 ;;
	r) rows_only=$OPTARG ;;
	n) dry=1 ;;
	p) prep=1 ;;
	B) baseline_mode=1 ;;
	g) golden=$OPTARG ;;
	V) vt_option=$OPTARG ;;
	M) host_log_cmd=$OPTARG ;;
	k) credentials_file=$OPTARG ;;
	h) sed -e "s/%VENDOR%/$GPU_VENDOR/g" -e "s/%MODESET_LOG%/$MODESET_LOG/g" -e "s/%DRM_FILE%/$DRM_FILE/g" "$HERE/lib/usage.txt"; exit 0 ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || usage
case $timeout_s in
'' | *[!0-9]* | 0*) die "-t must be a decimal number of seconds without a leading zero, 1 to $TIMEOUT_MAX_SECONDS" ;;
esac
[ "$timeout_s" -le "$TIMEOUT_MAX_SECONDS" ] || die "-t must be at most $TIMEOUT_MAX_SECONDS seconds"
case $budget_s in
'' | *[!0-9]* | 0*) die "-T must be a decimal number of seconds without a leading zero, 1 to $TOTAL_BUDGET_MAX_SECONDS" ;;
esac
[ "$budget_s" -le "$TOTAL_BUDGET_MAX_SECONDS" ] || die "-T must be at most $TOTAL_BUDGET_MAX_SECONDS seconds"
[ "$budget_s" -ge "$timeout_s" ] || die "-T ($budget_s) is below -t ($timeout_s): not even one program could finish"
[ -z "$store" ] || [ "$baseline_mode" = 1 ] || die "-D stores a baseline: it needs -B"
[ -f "$matrix" ] || die "no matrix $matrix"
[ "$baseline_mode" = 0 ] || [ -z "$golden" ] || die "-B records a baseline and -g compares with one: not both"
[ -z "$golden" ] || [ -f "$golden" ] || [ -d "$golden" ] || die "no baseline $golden"
[ -z "$stage" ] || [ -d "$stage" ] || die "-S $stage is not a directory"
[ -z "$stage" ] || PATH=$stage:$PATH
export PATH

hooks=0
[ "${APPC_TEST_HOOKS:-0}" = 1 ] && [ "$(id -u)" != 0 ] && hooks=1
pkg_cmd=pkg
if [ -z "$refusal_cmd" ]; then
	if [ "$hooks" = 1 ] && [ -n "${APPC_REFUSAL_COUNT:-}" ]; then
		refusal_cmd=$APPC_REFUSAL_COUNT
	else
		refusal_cmd="dmesg | grep -E -c '$REFUSAL_LOG_PATTERN' || true"
	fi
fi
[ "$hooks" = 1 ] && pkg_cmd=${APPC_PKG:-pkg}
command -v python3 > /dev/null 2>&1 || die "python3 is needed (summary.py reads the matrix and the results)"
python3 -I "$HERE/summary.py" --check-matrix "$matrix" || die "the matrix $matrix is not sound"

# ---- the matrix, row by row --------------------------------------------------------------------
# rows: the matrix lines that count, one per application
rows=$(grep -v -e '^#' -e '^[[:space:]]*$' "$matrix")

row_wanted() { # NAME: whether -r lets the row run
	[ -n "$rows_only" ] || return 0
	case ",$rows_only," in *",$1,"*) return 0 ;; esac
	return "$STATUS_FALSE"
}

pkg_state() { # NAME: installed, MISSING or unknown (no pkg tool)
	[ "$1" = - ] && { echo base; return; }
	command -v "$pkg_cmd" > /dev/null 2>&1 || { echo unknown; return; }
	if "$pkg_cmd" info -e "$1" > /dev/null 2>&1; then echo installed; else echo MISSING; fi
}

have_program() { # NAME: found on PATH (which starts with the staged directory) or as a staged file
	command -v "$1" > /dev/null 2>&1 && return 0
	[ -n "$stage" ] && [ -e "$stage/$1" ]
}

. "$HERE/lib/host-facts.sh"
host_facts
. "$HERE/lib/xorg-config.sh"
. "$HERE/lib/preflight.sh"
. "$HERE/lib/plan.sh"

if [ "$dry" = 1 ] && [ "$prep" = 1 ]; then die "-n and -p are two different things: pick one"; fi
if [ "$dry" = 1 ]; then dry_run; preflight_check "$user" "$drm_node" "$rows" "$rows_only"; preflight_report; exit 0; fi
if [ "$prep" = 1 ]; then preflight_check "$user" "$drm_node" "" "$rows_only"; preflight_prepare_all; exit 0; fi

# ---- the real run: checks ---------------------------------------------------------------------
[ -n "$user" ] || usage
if [ "$hooks" = 0 ]; then
	[ "$(id -u)" -eq 0 ] || die "run as root"
	uid=$(id -u "$user" 2> /dev/null) || die "no user $user"
	[ "$uid" -ne 0 ] || die "the user must not be root"
	if [ "$baseline_mode" = 1 ]; then
		[ -c "$DRIVER_CONTROL_NODE" ] || die "no $DRIVER_CONTROL_NODE: the $GPU_VENDOR driver is not loaded"
	else
		[ -c "$DRIVER_MODESET_NODE" ] || die "no $DRIVER_MODESET_NODE: the module is not loaded"
		[ "$seat_policy" = "$SEAT_PRESENT" ] || die "no $SYSCTL_GRANTED: the module has no seat policy"
	fi
	if [ "$seat_policy" = "$SEAT_PRESENT" ]; then
		[ "$(sysctl -n "$SYSCTL_GRANTED")" = 0 ] || die "a seat grant is in force: this run changes the grant, stop the seat first"
	fi
else
	uid=$(id -u)
fi
[ -z "$probe" ] || [ -x "$probe" ] || die "-P $probe is not an executable program"
[ "$baseline_mode" = 0 ] || [ "$driver_major" != "$DRIVER_MAJOR_UNKNOWN" ] || die "the driver version of this host is unreadable (major $DRIVER_MAJOR_UNKNOWN): a baseline recorded now could never be compared, so none is recorded"
baseline_series_check
case $out$user in *"'"*) die "a quote in -o or -u is not allowed" ;; esac
if [ -z "$out" ]; then
	out=$(mktemp -d "${TMPDIR:-/var/tmp}/app-compat.XXXXXXXX") || die "no scratch directory"
else
	mkdir -p "$out" || die "cannot create $out"
fi
out=$(CDPATH= cd -- "$out" && pwd -P) || die "cannot enter $out"
_trust=$(path_trust_problem "$out")
[ -z "$_trust" ] || die "the output directory cannot be trusted: $_trust (give -o a directory under a tree only you, root or the user who ran doas can write)"
chmod "$RUN_DIR_MODE" "$out"
# the run id and the run token of the generated X server configuration: the output directory's name
# (made safe) and this process, so two concurrent runs with the same basename do not collide
xorg_run_id=$(printf '%s' "$(basename "$out")" | cut -c "1-$XORG_CONFIG_RUN_ID_MAX" | tr -c 'A-Za-z0-9._-' '_')
[ -n "$xorg_run_id" ] || xorg_run_id=$$
xorg_run_token=$$
results=$out/results.jsonl
: > "$results" || die "cannot write $results"
[ "$console_cmd" != default ] || console_cmd=	# the default is the kit VT of lib/vt.sh (lib/cell.sh), not a command

# the host must be ready for the rows that run: a row whose prerequisite is missing is not run,
# and the reason is printed (and kept beside the results)
preflight_check "$user" "$drm_node" "$rows" "$rows_only"
preflight_report | tee "$out/preflight.txt"
# the run ends with the status of summary.py: a row that did not run makes it incomplete (exit 3)
[ -z "$preflight_blocked_rows" ] || echo "run.sh: not run: $preflight_blocked_rows (see $out/preflight.txt)" >&2

# the cells run on a VT of their own: the console is switched to it before the first cell and given back at the end
home_vt_window=
vt_in_use=0
vt_give_back() {
	[ "$vt_in_use" = 1 ] || return 0
	vt_in_use=0
	_gb=$(vt_switch_wait "$home_vt_window") || echo "run.sh: the console could not be switched back to $(vt_name "$home_vt_window"): $_gb (run vidcontrol -s $home_vt_window on the console)" >&2
	vt_close
}
vt_needed() { # whether a selected row runs a compositor or an X server: only then the console is taken
	while IFS=$TAB read -r _n _p _g _rest; do
		[ -n "$_n" ] || continue
		row_wanted "$_n" || continue
		names_compositor "$_g" && return 0
		case ",$_g," in *",$XSERVER_PROGRAM,"*) return 0 ;; esac
	done << VTEOF
$rows
VTEOF
	return "$STATUS_FALSE"
}
vt_take() {
	[ -n "$kit_vt_window" ] || return 0
	vt_needed || return 0
	if [ -n "${APPC_VTSESSION:-}" ] && [ "$hooks" = 1 ]; then
		vt_session_bin=$APPC_VTSESSION
	else
		vt_build_session "$out" || die "$vt_session_error"
	fi
	home_vt_window=$(vt_active) || die "the active VT cannot be read"
	vt_in_use=1
	vt_open "$kit_vt_window" || { vt_in_use=0; die "cannot open $VT_DEV_DIR/$(vt_name "$kit_vt_window")"; }
	vt_switch_wait "$kit_vt_window" > "$out/vt.log" || { _vt_why=$(cat "$out/vt.log"); vt_give_back; die "$_vt_why"; }
}

granted_by_us=0
revoke_seat() {
	[ "$granted_by_us" = 1 ] || return 0
	granted_by_us=0
	"$probe" revoke > /dev/null 2>&1 || echo "run.sh: the seat revoke failed: revoke the grant by hand" >&2
}
xorg_config_pending=
finish() {
	revoke_seat
	vt_give_back
	xorg_config_cleanup
}
trap finish EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM
vt_take

. "$HERE/lib/result.sh"
. "$HERE/lib/judge.sh"

. "$HERE/lib/hostlog.sh"
. "$HERE/lib/credentials.sh"
. "$HERE/lib/cell.sh"

# ---- one identity: every row ---------------------------------------------------------------------
run_phase() { # IDENTITY USER [ERROR-DETAIL]: every row as that identity; an error detail makes every cell an error
	_who=$1
	cell_user=$2
	_why=${3:-}
	while IFS=$TAB read -r name pkgs progs _ex cmd kind arg es eu er refusal _note; do
		row_wanted "$name" || continue
		case " $preflight_blocked_rows " in *" $name "*) continue ;; esac
		case $_who in
		"$IDENTITY_SESSION") _exp=$es ;;
		"$IDENTITY_UNGRANTED") _exp=$eu ;;
		*) _exp=$er ;;
		esac
		if [ "$_exp" = "$EXPECT_NA" ]; then
			emit "$name" "$_who" "$OUTCOME_SKIPPED" -1 0 0 "" "the matrix says n/a for $_who" "$CONSOLE_NONE"
		elif [ -n "$_why" ]; then
			emit "$name" "$_who" "$OUTCOME_ERROR" -1 0 0 "" "$_why" "$CONSOLE_NONE"
		else
			run_cell "$name" "$_who" "$kind" "$arg" "$cmd" "$progs" "$pkgs" "$refusal"
		fi
	done << EOF
$rows
EOF
}

run_phase "$IDENTITY_UNGRANTED" "$user"

if [ "$seat_policy" = "$SEAT_ABSENT" ] && [ "$baseline_mode" = 1 ]; then
	# the stock driver has no seat policy: the session user is the user, and no grant is needed
	run_phase "$IDENTITY_SESSION" "$user"
elif [ -z "$probe" ]; then
	run_phase "$IDENTITY_SESSION" "$user" "no -P PROBE: nothing can grant the seat to $user"
else
	# the flag comes first: a signal during the grant must still revoke it
	granted_by_us=1
	if "$probe" grant "$uid" > "$out/grant.log" 2>&1; then
		run_phase "$IDENTITY_SESSION" "$user"
	else
		run_phase "$IDENTITY_SESSION" "$user" "the seat grant failed: $(tail -n 1 "$out/grant.log")"
	fi
	revoke_seat
fi

run_phase "$IDENTITY_ROOT" root

setup_rc=0
if [ "$hooks" = 0 ] && [ -n "$probe" ]; then
	left=$(sysctl -n "$SYSCTL_GRANTED" 2> /dev/null)
	if [ "$left" != 0 ]; then
		echo "run.sh: the seat grant is still in force after the revoke ($SYSCTL_GRANTED=$left): revoke it by hand" >&2
		setup_rc=$EXIT_SETUP
	fi
fi

cells=$(wc -l < "$results" | tr -d ' ')
if [ "$baseline_mode" = 1 ]; then
	cp "$results" "$out/baseline.jsonl" || die "cannot write $out/baseline.jsonl"
	echo "baseline recorded: $out/baseline.jsonl ($cells cells)"
	if [ -n "$store" ]; then
		mkdir -p "$store/$host_name/$driver_major" && cp "$results" "$store/$host_name/$driver_major/baseline.jsonl" || die "cannot store the baseline in $store"
		echo "baseline stored: $store/$host_name/$driver_major/baseline.jsonl"
	fi
	[ "$setup_rc" -eq 0 ] || exit "$setup_rc"
	exit 0
fi
python3 -I "$HERE/summary.py" --matrix "$matrix" --json "$results" > "$out/summary.json"
python3 -I "$HERE/summary.py" --matrix "$matrix" "$results"
src=$?
if [ -n "$golden" ]; then
	echo "compared with the baseline $baseline_file:"
	python3 -I "$HERE/baseline.py" --json "$baseline_file" "$results" > "$out/baseline-compare.json"
	python3 -I "$HERE/baseline.py" "$baseline_file" "$results"
	brc=$?
	[ "$brc" -ne 2 ] || setup_rc=$EXIT_SETUP
	case $src:$brc in
	1:* | *:1) src=1 ;;
	3:* | *:3) src=3 ;;
	esac
fi
echo "run: $out"
[ "$setup_rc" -eq 0 ] || exit "$setup_rc"
exit "$src"
