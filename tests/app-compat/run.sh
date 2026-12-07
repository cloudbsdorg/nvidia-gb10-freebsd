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
#                                   [-t SECONDS] [-C COMMAND] [-r NAMES] [-B | -g BASELINE]
#        sh tests/app-compat/run.sh -n [-S STAGE] [-m MATRIX]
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
#   -C COMMAND  restores the console after every program (default: vidcontrol -s 1 on the console;
#               an empty value: do nothing, the cells say console none)
#   -r NAMES    only these rows, comma separated (the others read not-run)
#   -B          baseline mode, for a run on the stock driver (NVIDIA's own, loaded, no reboot): the run is
#               recorded as DIR/baseline.jsonl and nothing is judged against the matrix (exit 0); a driver
#               with no seat policy needs no -P, and the session cells run as the user without a grant
#   -g BASELINE compare the run with a baseline (the baseline.jsonl of a -B run) with baseline.py: a change
#               for the session user or root is a regression, for the ungranted user only a refusal is wanted
#   -n          dry run: check which packages and programs are there, print the plan, run nothing;
#               exit 0 when the matrix is sound, whatever is missing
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
REFUSAL_WORDS='denied|not permitted|permission|refused|not allowed|forbidden|EPERM|EACCES'
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted
EXIT_SETUP=2
UNKNOWN_VERSION=unknown		# the driver version when no source gives one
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
console_cmd=default
rows_only=
dry=0
baseline_mode=0
golden=
usage() { die "usage: run.sh -u USER [-P PROBE] [-S STAGE] [-d NODE] [-o DIR] [-m MATRIX] [-t SECONDS] [-C COMMAND] [-r NAMES] [-B | -g BASELINE] | -n [-S STAGE] [-m MATRIX]"; }
while getopts u:P:S:d:o:m:t:C:r:g:Bnh opt; do
	case $opt in
	u) user=$OPTARG ;;
	P) probe=$OPTARG ;;
	S) stage=$OPTARG ;;
	d) drm_node=$OPTARG ;;
	o) out=$OPTARG ;;
	m) matrix=$OPTARG ;;
	t) timeout_s=$OPTARG ;;
	C) console_cmd=$OPTARG ;;
	r) rows_only=$OPTARG ;;
	n) dry=1 ;;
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
[ -f "$matrix" ] || die "no matrix $matrix"
[ "$baseline_mode" = 0 ] || [ -z "$golden" ] || die "-B records a baseline and -g compares with one: not both"
[ -z "$golden" ] || [ -f "$golden" ] || die "no baseline $golden"
[ -z "$stage" ] || [ -d "$stage" ] || die "-S $stage is not a directory"
[ -z "$stage" ] || PATH=$stage:$PATH
export PATH

hooks=0
[ "${APPC_TEST_HOOKS:-0}" = 1 ] && [ "$(id -u)" != 0 ] && hooks=1
pkg_cmd=pkg
[ "$hooks" = 1 ] && pkg_cmd=${APPC_PKG:-pkg}
command -v python3 > /dev/null 2>&1 || die "python3 is needed (summary.py reads the matrix and the results)"
python3 -I "$HERE/summary.py" --check-matrix "$matrix" || die "the matrix $matrix is not sound"

# ---- the matrix, row by row --------------------------------------------------------------------
# rows: the matrix lines that count, one per application
rows=$(grep -v -e '^#' -e '^[[:space:]]*$' "$matrix")

row_wanted() { # NAME: whether -r lets the row run
	[ -n "$rows_only" ] || return 0
	case ",$rows_only," in *",$1,"*) return 0 ;; esac
	return 1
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

# ---- the host: which NVIDIA driver, which packages, which policy, nvidia-drm ----------------
# The driver version is read from the integer sysctls of our driver when it has them, else from the version
# string of the stock driver (hw.nvidia.version), else it is unknown.  Every result line records these facts.
is_num() { # TEXT: whether TEXT is made of digits only
	case $1 in '' | *[!0-9]*) return 1 ;; esac
	return 0
}
dec() { # TEXT: the decimal value of a number without leading zeros (08 is 8, 0 is 0); expr exits 1 for a zero, so its status is not read
	expr "$1" + 0 || :
}
host_facts() {
	driver_version=$UNKNOWN_VERSION
	driver_major=0
	driver_minor=0
	driver_patch=0
	driver_available=0
	_ma=$(sysctl -n hw.nvidia.version_major 2> /dev/null)
	_mi=$(sysctl -n hw.nvidia.version_minor 2> /dev/null)
	_pa=$(sysctl -n hw.nvidia.version_patch 2> /dev/null)
	if is_num "$_ma" && is_num "$_mi" && is_num "$_pa"; then
		driver_major=$(dec "$_ma")
		driver_minor=$(dec "$_mi")
		driver_patch=$(dec "$_pa")
		driver_version=$driver_major.$driver_minor.$driver_patch
		driver_available=1
	else
		_v=$(sysctl -n hw.nvidia.version 2> /dev/null | grep -o -E '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -n 1)
		if [ -n "$_v" ]; then
			driver_version=$_v
			driver_major=$(dec "$(echo "$_v" | cut -d. -f1)")
			driver_minor=$(dec "$(echo "$_v" | cut -d. -f2)")
			_p=$(echo "$_v" | cut -d. -f3)
			driver_patch=0
			[ -z "$_p" ] || driver_patch=$(dec "$_p")
			driver_available=1
		fi
	fi
	driver_packages=
	if command -v "$pkg_cmd" > /dev/null 2>&1; then
		driver_packages=$("$pkg_cmd" query -g '%n-%v' 'nvidia*' 2> /dev/null | tr '\n' ' ' | sed 's/ *$//')
	fi
	seat_policy=$SEAT_ABSENT
	sysctl -n "$SYSCTL_GRANTED" > /dev/null 2>&1 && seat_policy=$SEAT_PRESENT
	drm_loaded=false
	kldstat -q -m nvidia-drm > /dev/null 2>&1 && drm_loaded=true
}
host_facts

# ---- the dry run -------------------------------------------------------------------------------
dry_run() {
	_missing_pkgs=
	_missing_progs=
	_count=0
	echo "app-compat plan (dry run, nothing is run): $matrix"
	printf '%-18s %-26s %-30s %s\n' application packages programs "session/ungranted/root"
	while IFS=$TAB read -r name pkgs progs _ex _cmd _kind _arg es eu er _note; do
		_count=$((_count + 1))
		_ps=
		for _p in $(echo "$pkgs" | tr , ' '); do
			_s=$(pkg_state "$_p")
			_ps="$_ps$_p:$_s "
			[ "$_s" != MISSING ] || case " $_missing_pkgs " in *" $_p "*) ;; *) _missing_pkgs="$_missing_pkgs $_p" ;; esac
		done
		_gs=
		for _g in $(echo "$progs" | tr , ' '); do
			if have_program "$_g"; then _gs="$_g:found "; else _gs="$_g:MISSING "; _missing_progs="$_missing_progs $name/$_g"; fi
		done
		printf '%-18s %-26s %-30s %s/%s/%s\n' "$name" "${_ps% }" "${_gs% }" "$es" "$eu" "$er"
	done << EOF
$rows
EOF
	echo "applications: $_count; hard timeout $timeout_s s per program (kill after $KILL_GRACE_SECONDS s more)"
	echo "driver: $driver_version ($driver_major $driver_minor $driver_patch)"
	echo "driver packages: ${driver_packages:-none}"
	echo "seat policy: $seat_policy"
	if [ "$drm_loaded" = true ]; then echo "nvidia-drm loaded: yes"; else echo "nvidia-drm loaded: no"; fi
	echo "identities: $IDENTITY_UNGRANTED, then $IDENTITY_SESSION (the seat is granted through PROBE and revoked), then $IDENTITY_ROOT"
	echo "missing packages:${_missing_pkgs:- none}"
	echo "missing programs:${_missing_progs:- none}"
	return 0
}
if [ "$dry" = 1 ]; then dry_run; exit 0; fi

# ---- the real run: checks ---------------------------------------------------------------------
[ -n "$user" ] || usage
if [ "$hooks" = 0 ]; then
	[ "$(id -u)" -eq 0 ] || die "run as root"
	uid=$(id -u "$user" 2> /dev/null) || die "no user $user"
	[ "$uid" -ne 0 ] || die "the user must not be root"
	id -Gn "$user" | tr ' ' '\n' | grep -qx video || die "$user is not in the video group"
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
case $out$user in *"'"*) die "a quote in -o or -u is not allowed" ;; esac
if [ -z "$out" ]; then
	out=$(mktemp -d "${TMPDIR:-/var/tmp}/app-compat.XXXXXXXX") || die "no scratch directory"
else
	mkdir -p "$out" || die "cannot create $out"
fi
out=$(CDPATH= cd -- "$out" && pwd -P) || die "cannot enter $out"
chmod 0755 "$out"
results=$out/results.jsonl
: > "$results" || die "cannot write $results"
[ "$console_cmd" != default ] || {
	console_cmd=
	if [ "$hooks" = 0 ] && command -v vidcontrol > /dev/null 2>&1; then
		console_cmd="vidcontrol -s $CONSOLE_VT < $CONSOLE_TTY"
	fi
}

granted_by_us=0
revoke_seat() {
	[ "$granted_by_us" = 1 ] || return 0
	granted_by_us=0
	"$probe" revoke > /dev/null 2>&1 || echo "run.sh: the seat revoke failed: revoke the grant by hand" >&2
}
finish() { revoke_seat; }
trap finish EXIT
trap 'exit 130' HUP INT TERM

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

# ---- the pass signal ----------------------------------------------------------------------------
signal_value=
signal_ok() { # KIND ARG OUTPUT WORKDIR: sets signal_value; 0 when the signal is there
	signal_value=
	case $1 in
	exit) return 0 ;;
	line)
		signal_value=$(grep -E -m 1 -e "$2" "$3" 2> /dev/null)
		[ -n "$signal_value" ]
		;;
	frames)
		_re=${2%:*}
		_min=${2##*:}
		signal_value=$(grep -E -c -e "$_re" "$3" 2> /dev/null)
		[ "${signal_value:-0}" -ge "$_min" ]
		;;
	shot)
		_f=$4/$2
		[ -s "$_f" ] || return 1
		signal_value=$(sha256 -q "$_f" 2> /dev/null)
		[ "$(tr -d '\000' < "$_f" | wc -c)" -gt "$SHOT_MIN_BYTES" ]
		;;
	*) return 1 ;;
	esac
}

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
	APPC_DIR=$HERE APPC_OUT=$_dir/work APPC_STAGE=$stage APPC_DRM_NODE=$drm_node APPC_IDENTITY=$_ident \
	    XDG_RUNTIME_DIR=$_dir/run
	export APPC_DIR APPC_OUT APPC_STAGE APPC_DRM_NODE APPC_IDENTITY XDG_RUNTIME_DIR
	_t0=$(date +%s)
	if [ "$_ident" = "$IDENTITY_ROOT" ] || [ "$hooks" = 1 ]; then
		timeout -k "$KILL_GRACE_SECONDS" "$timeout_s" sh "$_dir/cmd.sh" < /dev/null > "$_dir/output.txt" 2>&1
	else
		su "$user" -c "exec timeout -k $KILL_GRACE_SECONDS $timeout_s sh '$_dir/cmd.sh'" < /dev/null > "$_dir/output.txt" 2>&1
	fi
	_rc=$?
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
	elif grep -E -i -q -e "$REFUSAL_WORDS" "$_dir/output.txt" 2> /dev/null; then
		# a clean refusal: a non-zero exit and a message that says so; any other failure is not one
		_outcome=$OUTCOME_REFUSED
		_detail=$(grep -E -i -m 1 -e "$REFUSAL_WORDS" "$_dir/output.txt")
	elif [ -s "$_dir/output.txt" ]; then
		_outcome=$OUTCOME_FAILED
		_detail="exit $_rc, and the message does not say a refusal: $(tail -n 1 "$_dir/output.txt")"
	else
		_outcome=$OUTCOME_FAILED
		_detail="exit $_rc and no message"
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
	[ "$setup_rc" -eq 0 ] || exit "$setup_rc"
	exit 0
fi
python3 -I "$HERE/summary.py" --matrix "$matrix" --json "$results" > "$out/summary.json"
python3 -I "$HERE/summary.py" --matrix "$matrix" "$results"
src=$?
if [ -n "$golden" ]; then
	echo "compared with the baseline $golden:"
	python3 -I "$HERE/baseline.py" --json "$golden" "$results" > "$out/baseline-compare.json"
	python3 -I "$HERE/baseline.py" "$golden" "$results"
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
