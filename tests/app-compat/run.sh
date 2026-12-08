#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the application compatibility run (Track #2375): real programs that use the display
# and the GPU, run as three identities against the seat policy of the NVIDIA modules, one result
# line each.  Unit tests prove each seat check exists; this proves that programs people use
# still work for the granted user and are refused cleanly for everyone else.
#
# Usage: sh tests/app-compat/run.sh -u USER [-P PROBE] [-S STAGE] [-d NODE] [-o DIR] [-m MATRIX]
#                                   [-t SECONDS] [-T SECONDS] [-L COMMAND] [-C COMMAND] [-r NAMES]
#                                   [-B [-D DIR] | -g BASELINE]
#        sh tests/app-compat/run.sh -n [-S STAGE] [-m MATRIX] [-u USER]
#        sh tests/app-compat/run.sh -p [-u USER]
#   -u USER     a user of the video group that holds no seat grant (not root)
#   -P PROBE    the program that grants and revokes the seat: PROBE grant UID, PROBE revoke (the
#               display_write_probe of tests/seat-display-write-host); without it the session
#               cells are errors, because nothing can grant
#   -S STAGE    a directory of staged programs (the native CUDA files); it comes first on PATH
#   -d NODE     the DRM node of the NVIDIA card, passed to the rows as APPC_DRM_NODE (default: steps/find-drm-node.sh
#               picks it when a row needs it; no card is ever named by its PCI address)
#   -o DIR      where the run is written (default: a new directory under TMPDIR or /var/tmp)
#   -m MATRIX   the matrix (default: matrix.tsv beside this script)
#   -t SECONDS  the hard timeout of every program, 1 to 3600 (default 60)
#   -T SECONDS  the total budget of the run (default 1500), counted on the wall clock from the moment run.sh starts
#               (the host checks before the first cell are inside it): a cell is not started when it could not finish
#               inside what is left of it; the cells that were not started read missing, the results so far
#               are kept and summarized (the test-boot step passes what is left of its dead-man timer)
#   -L COMMAND  prints how many refusal lines the NVIDIA module has logged so far (default: dmesg and grep for the
#               line it logs, from the start of the line: nvidia-modeset: display <what> refused for uid <N>[ through DRM]: ...).
#               A cell is refused only when that number grows during the cell, so a refusal is proven by the
#               driver and never by words in the output; any other failure is a harness error
#   -C COMMAND  restores the console after every program (default: vidcontrol -s 1 on the console;
#               an empty value: do nothing, the cells say console none)
#   -r NAMES    only these rows, comma separated (the others read not-run)
#   -B          baseline mode, for a run on the stock driver (NVIDIA's own, loaded, no reboot): the run is
#               recorded as DIR/baseline.jsonl and nothing is judged against the matrix (exit 0); a driver
#               with no seat policy needs no -P, and the session cells run as the user without a grant
#   -D DIR      with -B: also store the baseline as DIR/<host>/<driver major>/baseline.jsonl
#   -g BASELINE compare the run with a baseline (a baseline.jsonl, or a store made with -D: the baseline of
#               this host and this driver major is found in it) with baseline.py: a change for the session user
#               or root is a regression, for the ungranted user only a refusal is wanted.  A baseline of another
#               driver major, or of another nvidia-drm state, is refused (exit 2) before anything is run
#   -n          dry run: check which packages and programs are there, print the plan, run nothing;
#               exit 0 when the matrix is sound, whatever is missing
#   -p          print the commands an operator runs to prepare a test host (the preflight of the
#               host, and the commands that fix what it is missing); the kit changes nothing
# Output: DIR/results.jsonl (one app-compat-result/2 line per cell, schema/app-compat-result-2.schema.json),
#   DIR/summary.json (summary.py --json), DIR/<row>.<identity>/ (the output of every program),
#   and the table of summary.py on standard output.
# Exit: the status of summary.py (0 every cell as expected, 1 an unexpected cell, 3 incomplete:
#   something is missing), 2 on a usage or setup problem; with -g, 1 when baseline.py finds a regression too.
#
# The identities: ungranted (the user with no grant; display-changing and scanout-reading steps
# must be refused: an error, not a crash, a hang or a black screen), session (the same user while
# PROBE has granted the seat to it), root.  The grant is revoked on every way out.  This script
# loads and unloads no module and never reboots.
# Environment: with APPC_TEST_HOOKS=1 and not root, programs run as the current user and the
# checks of the real host are skipped (tests/app_compat_run_test.sh); APPC_PKG names the pkg tool.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin:/usr/local/sbin
LC_ALL=C
export PATH LC_ALL

run_start=$(date +%s)	# the clock of -T: wall clock from here, so the checks before the first cell count
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
TAB=$(printf '\t')

# the words of the result lines (summary.py and the schema carry the same ones)
RESULT_SCHEMA=app-compat-result/2
SCHEMA_VERSION=2.0	# of the result lines
SCHEMA_MAJOR=2
SCHEMA_MINOR=0
SCHEMA_PATCH=0
OUTCOME_WORKS=works
OUTCOME_REFUSED=refused
OUTCOME_FAILED=failed
OUTCOME_NOSIGNAL=nosignal
OUTCOME_CRASH=crash
OUTCOME_HANG=hang
OUTCOME_MISSING=missing
OUTCOME_SKIPPED=skipped
OUTCOME_ERROR=error
IDENTITY_SESSION=session
IDENTITY_UNGRANTED=ungranted
IDENTITY_ROOT=root
CONSOLE_RESTORED=restored
CONSOLE_FAILED=failed
CONSOLE_NONE=none
EXPECT_NA=n/a

# limits and statuses
PROGRAM_TIMEOUT_SECONDS=60	# the hard timeout of every program
TIMEOUT_MAX_SECONDS=3600	# the largest value of -t
KILL_GRACE_SECONDS=5		# how long a program may take to leave after the stop signal
STATUS_TIMED_OUT=124		# timeout(1): the program was stopped at the deadline
STATUS_KILLED=137		# timeout(1): the program had to be killed after the stop signal
STATUS_NOT_FOUND=127		# the shell found no such command
STATUS_SIGNAL_BASE=128		# a status above this is 128 plus the signal that ended the program
SHOT_MIN_BYTES=64		# bytes that are not zero in a screenshot; fewer is a black frame
DETAIL_CHARS=200		# characters of a detail kept in a result line
CONSOLE_VT=1			# the virtual terminal the console is restored to
CONSOLE_TTY=/dev/console
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted
EXIT_SETUP=2
EXIT_INTERRUPTED=130	# 128 plus SIGINT: what a stopped run exits with
STATUS_FALSE=1			# the status of a helper that answers no
TOTAL_BUDGET_SECONDS=1500	# the total budget of a run
TOTAL_BUDGET_MAX_SECONDS=86400	# the largest value of -T
# the line the module logs when its seat check or a node check says no, from the start of the line:
# "nvidia-modeset: display <what> refused for uid <N>[ through DRM]: the seat ..." (<what> is lower case words, digits,
# hyphens and underscores; dmesg may put a "[seconds] " timestamp before it); nothing broader counts
REFUSAL_LOG_PATTERN='^(\[[0-9. ]+\] )?nvidia-modeset: display [a-z0-9 _-]+ refused for uid [0-9]+( through DRM)?: '
UNKNOWN_VERSION=unknown		# the driver version when no source gives one
DRIVER_MAJOR_UNKNOWN=0		# the driver major when no source gave the version
DRM_FILE=nvidia-drm		# the file name of the DRM module (kldstat -n)
DRM_MODULE=nvidia_drm		# the name the kernel gives that module (kldstat -m): an underscore, not a hyphen
SEAT_PRESENT=present		# the driver has the seat policy (hw.nvidiamodeset.seat_granted)
SEAT_ABSENT=absent		# the stock driver: no seat policy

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
rows_only=
dry=0
baseline_mode=0
golden=
prep=0
usage() { die "usage: run.sh -u USER [-P PROBE] [-S STAGE] [-d NODE] [-o DIR] [-m MATRIX] [-t SECONDS] [-C COMMAND] [-r NAMES] [-B | -g BASELINE] | -n [-S STAGE] [-m MATRIX] [-u USER] | -p [-u USER]"; }
while getopts u:P:S:d:o:m:t:T:L:D:C:r:g:Bnph opt; do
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
	C) console_cmd=$OPTARG ;;
	r) rows_only=$OPTARG ;;
	n) dry=1 ;;
	p) prep=1 ;;
	B) baseline_mode=1 ;;
	g) golden=$OPTARG ;;
	h) awk 'NR >= 5 && /^#/ { sub(/^# ?/, ""); print; next } NR >= 5 { exit }' "$0"; exit 0 ;;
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

. "$HERE/host-facts.sh"
host_facts
. "$HERE/xorg-config.sh"
. "$HERE/preflight.sh"
. "$HERE/plan.sh"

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
		[ -c /dev/nvidiactl ] || die "no /dev/nvidiactl: the NVIDIA driver is not loaded"
	else
		[ -c /dev/nvidia-modeset ] || die "no /dev/nvidia-modeset: the module is not loaded"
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
chmod 0755 "$out"
# the run id and the run token of the generated X server configuration: the output directory's name
# (made safe) and this process, so two concurrent runs with the same basename do not collide
xorg_run_id=$(printf '%s' "$(basename "$out")" | cut -c "1-$XORG_CONFIG_RUN_ID_MAX" | tr -c 'A-Za-z0-9._-' '_')
[ -n "$xorg_run_id" ] || xorg_run_id=$$
xorg_run_token=$$
results=$out/results.jsonl
: > "$results" || die "cannot write $results"
[ "$console_cmd" != default ] || {
	console_cmd=
	if [ "$hooks" = 0 ] && command -v vidcontrol > /dev/null 2>&1; then
		console_cmd="vidcontrol -s $CONSOLE_VT < $CONSOLE_TTY"
	fi
}

# the host must be ready for the rows that run: a row whose prerequisite is missing is not run,
# and the reason is printed (and kept beside the results)
preflight_check "$user" "$drm_node" "$rows" "$rows_only"
preflight_report | tee "$out/preflight.txt"
# the run ends with the status of summary.py: a row that did not run makes it incomplete (exit 3)
[ -z "$preflight_blocked_rows" ] || echo "run.sh: not run: $preflight_blocked_rows (see $out/preflight.txt)" >&2

granted_by_us=0
revoke_seat() {
	[ "$granted_by_us" = 1 ] || return 0
	granted_by_us=0
	"$probe" revoke > /dev/null 2>&1 || echo "run.sh: the seat revoke failed: revoke the grant by hand" >&2
}
xorg_config_pending=
finish() {
	revoke_seat
	xorg_config_cleanup
}
trap finish EXIT
trap 'exit "$EXIT_INTERRUPTED"' HUP INT TERM

# ---- one result line --------------------------------------------------------------------------
json_text() { # TEXT: printable, escaped, clipped to DETAIL_CHARS, for a JSON string
	printf '%s' "$1" | tr -c '[:print:]' ' ' | cut -c "1-$DETAIL_CHARS" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g'
}

emit() { # APP IDENTITY OUTCOME STATUS SIGNAL SECONDS SIGNAL-VALUE DETAIL CONSOLE
	printf '{"schema":"%s","schema_version":"%s","schema_version_major":%d,"schema_version_minor":%d,"schema_version_patch":%d,"app":"%s","identity":"%s","user":"%s","outcome":"%s","exit":%d,"signal":%d,"seconds":%d,"timeout_seconds":%d,"signal_value":"%s","detail":"%s","console":"%s","driver_version":"%s","driver_version_major":%d,"driver_version_minor":%d,"driver_version_patch":%d,"driver_version_available":%d,"driver_packages":"%s","seat_policy":"%s","nvidia_drm_loaded":%s}\n' \
	    "$RESULT_SCHEMA" "$SCHEMA_VERSION" "$SCHEMA_MAJOR" "$SCHEMA_MINOR" "$SCHEMA_PATCH" "$1" "$2" \
	    "$(json_text "$cell_user")" "$3" "$4" "$5" "$6" "$timeout_s" "$(json_text "$7")" "$(json_text "$8")" "$9" "$(json_text "$driver_version")" "$driver_major" "$driver_minor" \
	    "$driver_patch" "$driver_available" "$(json_text "$driver_packages")" "$seat_policy" "$drm_loaded" >> "$results"
}

. "$HERE/checks.sh"

# ---- one cell ----------------------------------------------------------------------------------
console_state=
restore_console() {
	if [ -z "$console_cmd" ]; then console_state=$CONSOLE_NONE; return 0; fi
	if sh -c "$console_cmd" < /dev/null >> "$out/console.log" 2>&1; then
		console_state=$CONSOLE_RESTORED
	else
		console_state=$CONSOLE_FAILED
	fi
}

cell_user=

run_cell() { # APP IDENTITY KIND ARG COMMAND PROGRAMS PACKAGES
	_app=$1
	_ident=$2
	_kind=$3
	_arg=$4
	_cmd=$5
	_progs=$6
	_pkgs=$7
	if [ $(($(date +%s) - run_start + timeout_s)) -gt "$budget_s" ]; then
		emit "$_app" "$_ident" "$OUTCOME_MISSING" -1 0 0 "" "the total budget of $budget_s seconds is used: the cell was not started (a cell may take $timeout_s seconds)" "$CONSOLE_NONE"
		return 0
	fi
	for _g in $(echo "$_progs" | tr , ' '); do
		if ! have_program "$_g"; then
			emit "$_app" "$_ident" "$OUTCOME_MISSING" -1 0 0 "" "program $_g is not on this host (packages: $_pkgs)" "$CONSOLE_NONE"
			return 0
		fi
	done
	_dir=$out/$_app.$_ident
	mkdir -p "$_dir/work" "$_dir/run" || { emit "$_app" "$_ident" "$OUTCOME_ERROR" -1 0 0 "" "cannot make $_dir" "$CONSOLE_NONE"; return 0; }
	chmod 0755 "$_dir"
	chmod 0700 "$_dir/run"
	printf '%s\n' "$_cmd" > "$_dir/cmd.sh"
	[ "$_ident" = "$IDENTITY_ROOT" ] || [ "$hooks" = 1 ] || chown -R "$user" "$_dir/work" "$_dir/run"
	# the setuid wrapper accepts only a relative -config; the helper places the file for this cell.
	# The matrix declares the need in the row's program column, so a step name in an argument or a
	# comment does not make a row an X server row.
	_xorg_rel=
	_needs_xorg=0
	case ",$_progs," in *",$XORG_CONFIG_PROGRAM,"*) _needs_xorg=1 ;; esac
	xorg_config_for_cell "$_app" "$_ident" "$_needs_xorg" "$IDENTITY_ROOT"
	case $? in
	"$XORG_CONFIG_PLACED") _xorg_rel=$xorg_config_rel; [ -z "$_xorg_rel" ] || xorg_config_pending="$xorg_config_pending$_xorg_rel
" ;;
	"$XORG_CONFIG_FALLBACK") echo "run.sh: the Xorg configuration was not placed for $_ident: $xorg_config_error (the step uses its absolute path)" >&2 ;;
	*) emit "$_app" "$_ident" "$OUTCOME_ERROR" -1 0 0 "" "harness-error: the Xorg configuration could not be placed: $xorg_config_error; run sh tests/app-compat/run.sh -p for the recipe" "$CONSOLE_NONE"; return 0 ;;
	esac
	APPC_XORG_CONF_REL=$_xorg_rel
	APPC_DIR=$HERE APPC_OUT=$_dir/work APPC_STAGE=$stage APPC_DRM_NODE=$drm_node APPC_IDENTITY=$_ident \
	    XDG_RUNTIME_DIR=$_dir/run
	export APPC_DIR APPC_OUT APPC_STAGE APPC_DRM_NODE APPC_IDENTITY XDG_RUNTIME_DIR APPC_XORG_CONF_REL
	_before=$(refusal_count) || _before=
	_t0=$(date +%s)
	if [ "$_ident" = "$IDENTITY_ROOT" ] || [ "$hooks" = 1 ]; then
		timeout -k "$KILL_GRACE_SECONDS" "$timeout_s" sh "$_dir/cmd.sh" < /dev/null > "$_dir/output.txt" 2>&1
	else
		# su(1) leaves the environment unmodified (it sets only USER, HOME and SHELL), so the
		# exported APPC_* values and XDG_RUNTIME_DIR reach the step without an env prefix
		su "$user" -c "exec timeout -k $KILL_GRACE_SECONDS $timeout_s sh '$_dir/cmd.sh'" < /dev/null > "$_dir/output.txt" 2>&1
	fi
	_rc=$?
	if [ -n "$_xorg_rel" ]; then
		if xorg_config_remove "$_xorg_rel"; then
			xorg_config_pending=$(printf '%s\n' "$xorg_config_pending" | grep -v -F -x "$_xorg_rel")
		else
			echo "run.sh: the Xorg configuration $_xorg_rel could not be removed; the exit cleanup will try again" >&2
		fi
	fi
	unset APPC_XORG_CONF_REL 2> /dev/null || :
	_secs=$(($(date +%s) - _t0))
	_sig=0
	_detail=
	signal_value=
	if [ "$_rc" -eq "$STATUS_TIMED_OUT" ] || { [ "$_rc" -eq "$STATUS_KILLED" ] && [ "$_secs" -ge "$timeout_s" ]; }; then
		_outcome=$OUTCOME_HANG
		_detail="no answer within $timeout_s s: stopped"
	elif [ "$_rc" -eq "$STATUS_NOT_FOUND" ]; then
		_outcome=$OUTCOME_MISSING
		_detail="a command of the row was not found (exit $STATUS_NOT_FOUND)"
	elif [ "$_rc" -gt "$STATUS_SIGNAL_BASE" ]; then
		_outcome=$OUTCOME_CRASH
		_sig=$((_rc - STATUS_SIGNAL_BASE))
		_detail="ended by signal $_sig"
	elif [ "$_rc" -eq 0 ]; then
		if signal_ok "$_kind" "$_arg" "$_dir/output.txt" "$_dir/work"; then
			_outcome=$OUTCOME_WORKS
			_detail=$signal_value
		else
			_outcome=$OUTCOME_NOSIGNAL
			_detail="exit 0 but the pass signal ($_kind $_arg) was not seen"
		fi
	else
		# a non-zero exit: a refusal only when the driver logged one during the cell, else a harness error
		_after=$(refusal_count) || _after=
		_last=$(tail -n 1 "$_dir/output.txt" 2> /dev/null)
		if [ -z "$_before" ] || [ -z "$_after" ]; then
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: the refusal log could not be read (-L), so exit $_rc cannot be told from a refusal: $_last"
		elif [ "$_after" -gt "$_before" ]; then
			_outcome=$OUTCOME_REFUSED
			_detail="the driver refused: $((_after - _before)) refusal line(s) in its log during the cell, exit $_rc: $_last"
		else
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: exit $_rc and the driver logged no refusal: $_last"
		fi
	fi
	restore_console
	emit "$_app" "$_ident" "$_outcome" "$_rc" "$_sig" "$_secs" "$signal_value" "$_detail" "$console_state"
}

# ---- one identity: every row ---------------------------------------------------------------------
run_phase() { # IDENTITY USER [ERROR-DETAIL]: every row as that identity; an error detail makes every cell an error
	_who=$1
	cell_user=$2
	_why=${3:-}
	while IFS=$TAB read -r name pkgs progs _ex cmd kind arg es eu er _note; do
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
			run_cell "$name" "$_who" "$kind" "$arg" "$cmd" "$progs" "$pkgs"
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
