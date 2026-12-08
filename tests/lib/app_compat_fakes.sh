#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_fakes.sh - the shared fixtures of the application compatibility suites (tests/app_compat_run_test.sh,
# app_compat_steps_test.sh, app_compat_xorg_test.sh; Track #2375): the scratch directory and its clean-up, the tally and
# the expect_* helpers, the fake programs (a seat probe, pkg, sysctl, kldstat, small stand-ins for the compositor and
# the server) and the run_it / outcome_of helpers.  Sourced by a suite, which sets nothing before it; not a command.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat
RUN=$KIT/run.sh
VALIDATE=$REPO/tests/libnvrm/schema_validate.py
RESULT_SCHEMA=$REPO/schema/app-compat-result-3.schema.json
TAB=$(printf '\t')
SHORT_TIMEOUT=2
# the budget case: a cell that takes SLOW_SLEEP_SECONDS, a per-cell timeout of SLOW_TIMEOUT_SECONDS,
# and one second of margin, so the first two cells start and the third cannot finish
SLOW_SLEEP_SECONDS=3
SLOW_TIMEOUT_SECONDS=4
BUDGET_SECONDS=$((SLOW_SLEEP_SECONDS + SLOW_TIMEOUT_SECONDS + 1))

[ "$(id -u)" -ne 0 ] || { echo "$(basename "$0"): run as a normal user" >&2; exit 99; }
command -v python3 > /dev/null 2>&1 || { echo "$(basename "$0"): python3 is needed for the decoy sockets" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-$(basename "$0" _test.sh | sed "s/^app_compat_//").XXXXXXXX") || exit 99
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

mkdir -p "$W/xlog" "$W/xulog"
APPC_XORG_LOG_DIR=$W/xlog
APPC_XORG_USER_LOG_DIR=$W/xulog
export APPC_XORG_LOG_DIR APPC_XORG_USER_LOG_DIR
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
	printf '%s\n' "$1${TAB}$2${TAB}$3${TAB}vulkan${TAB}$4${TAB}$5${TAB}$6${TAB}$7${TAB}$8${TAB}$9${TAB}driver${TAB}fake row"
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

# the private runtime directory a step printed is directly under BASE: a literal comparison, with the six characters
# mktemp adds checked one by one (a slash is not one of them)
runtime_under() { # NAME FILE BASE [PREFIX]: PREFIX is the compositor's (default sway.)
	_rt=$(sed -n 's/^runtime=//p' "$2" | head -n 1)
	_prefix=${4:-sway.}
	case $_rt in
	"$3"/"$_prefix"[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9]) ok "$1" ;;
	*) bad "$1 (runtime=$_rt, want a directory directly under $3)" ;;
	esac
}

# make_sway_fakes DIR: a fake sway and a fake swaymsg in DIR.  The fake compositor binds the Wayland socket and
# sway-ipc.UID.PID.sock in XDG_RUNTIME_DIR and runs until swaymsg exit is asked of it, then exits with FK_SWAY_EXIT
# (default 0).  FK_SWAY_MODE: ok, die-early (writes a line and exits 1 before any socket), die-signal (a segmentation
# fault 2 s after the sockets).  FK_SWAY_DEVICES names a file that receives WLR_DRM_DEVICES.  The fake swaymsg answers
# get_outputs by FK_OUTPUTS: ok (one active output with a mode), none, inactive, nomode.
make_sway_fakes() {
	mkdir -p "$1"
	cat > "$1/sway" <<'EOF2'
#!/bin/sh
[ -z "${FK_SWAY_DEVICES:-}" ] || echo "devices=$WLR_DRM_DEVICES" > "$FK_SWAY_DEVICES"
[ "${FK_SWAY_MODE:-ok}" != die-early ] || { echo "cannot open the seat" >&2; exit 1; }
# a configuration with a colour that is not #RRGGBB is an error, as in sway: it runs on with no output
conf=
[ "$1 $2" != "--unsupported-gpu -c" ] || conf=$3
if [ -n "$conf" ] && grep -E -q '^output .* bg ([^#]|#[^ ]{0,5} |[^ ]{8,} )' "$conf"; then
	echo "[ERROR] [sway/config.c:815] Error on line 1: Colors should be of the form #RRGGBB" >&2
	export FK_OUTPUTS=none
	: > "$XDG_RUNTIME_DIR/config-bad"
fi
exec python3 -I -c 'import os, signal, socket, sys, time
rt = os.environ["XDG_RUNTIME_DIR"]
keep = []
for name in ("wayland-1", "sway-ipc.%d.%d.sock" % (os.getuid(), os.getpid())):
	s = socket.socket(socket.AF_UNIX)
	s.bind(os.path.join(rt, name))
	s.listen(1)
	keep.append(s)
if os.environ.get("FK_SWAY_MODE") == "die-signal":
	time.sleep(2)
	os.kill(os.getpid(), signal.SIGSEGV)
	time.sleep(5)
for _ in range(600):
	if os.path.exists(os.path.join(rt, "exit-requested")):
		sys.exit(int(os.environ.get("FK_SWAY_EXIT", "0")))
	time.sleep(0.05)
sys.exit(3)'
EOF2
	cat > "$1/swaymsg" <<'EOF2'
#!/bin/sh
# swaymsg [-r] -s SOCKET -t get_outputs | swaymsg [-r] -s SOCKET exit
sock=
type=
cmd=
while [ $# -gt 0 ]; do
	case $1 in
	-s) sock=$2; shift ;;
	-t) type=$2; shift ;;
	-r) ;;
	*) cmd=$1 ;;
	esac
	shift
done
[ -S "$sock" ] || { echo "swaymsg: cannot connect to $sock" >&2; exit 1; }
if [ "$cmd" = exit ]; then : > "$(dirname "$sock")/exit-requested"; exit 0; fi
[ "$type" = get_outputs ] || exit 1
[ -z "${FK_SWAYMSG_HANG:-}" ] || sleep 30
[ ! -e "$(dirname "$sock")/config-bad" ] || FK_OUTPUTS=none
case ${FK_OUTPUTS:-ok} in
ok) echo '[{"name":"DP-1","active":true,"current_mode":{"width":1920,"height":1080,"refresh":60000}}]' ;;
none) echo '[]' ;;
inactive) echo '[{"name":"DP-1","active":false,"current_mode":{"width":1920,"height":1080,"refresh":60000}}]' ;;
nomode) echo '[{"name":"DP-1","active":true}]' ;;
esac
EOF2
	chmod 755 "$1/sway" "$1/swaymsg"
}

# make_wayfire_fakes DIR: a fake wayfire and a fake wlr-randr in DIR.  The fake compositor binds wayland-1 in
# XDG_RUNTIME_DIR and runs until it is sent SIGTERM, then exits with FK_WAYFIRE_EXIT (default 0).  FK_WAYFIRE_MODE: ok,
# die-early (writes a line and exits 1 before any socket), die-signal (a segmentation fault 2 s after the socket),
# ignore-term (keeps running when asked to leave).  FK_WAYFIRE_LOG names a file that receives WLR_DRM_DEVICES and the
# arguments.  The fake wlr-randr answers --json by FK_OUTPUTS: ok (one enabled output with a current mode), none,
# disabled, nomode, and fails when the Wayland socket of WAYLAND_DISPLAY is missing; FK_PROBE_LOG names a file that
# receives the second of every call, so a test can read when the step probed.
make_wayfire_fakes() {
	mkdir -p "$1"
	cat > "$1/wayfire" <<'EOF2'
#!/bin/sh
[ -z "${FK_WAYFIRE_LOG:-}" ] || { echo "devices=$WLR_DRM_DEVICES"; echo "args=$*"; echo "data=$XDG_DATA_HOME"; echo "runtime=$XDG_RUNTIME_DIR"; } > "$FK_WAYFIRE_LOG"
[ "${FK_WAYFIRE_MODE:-ok}" != die-early ] || { echo "cannot open the seat" >&2; exit 1; }
exec python3 -I -c 'import os, signal, socket, sys, time
rt = os.environ["XDG_RUNTIME_DIR"]
s = socket.socket(socket.AF_UNIX)
s.bind(os.path.join(rt, "wayland-1"))
s.listen(1)
mode = os.environ.get("FK_WAYFIRE_MODE", "ok")
if mode != "ignore-term":
	signal.signal(signal.SIGTERM, lambda *_: sys.exit(int(os.environ.get("FK_WAYFIRE_EXIT", "0"))))
else:
	signal.signal(signal.SIGTERM, signal.SIG_IGN)
if mode == "die-signal":
	time.sleep(2)
	os.kill(os.getpid(), signal.SIGSEGV)
	time.sleep(5)
for _ in range(600):
	time.sleep(0.05)
sys.exit(3)'
EOF2
	cat > "$1/wlr-randr" <<'EOF2'
#!/bin/sh
# wlr-randr --json
[ -z "${FK_PROBE_LOG:-}" ] || date +%s >> "$FK_PROBE_LOG"
[ "$1" = --json ] || exit 1
[ -S "$XDG_RUNTIME_DIR/${WAYLAND_DISPLAY:-none}" ] || { echo "failed to connect to display" >&2; exit 1; }
[ -z "${FK_RANDR_HANG:-}" ] || sleep 30
case ${FK_OUTPUTS:-ok} in
ok) echo '[{"name":"DP-1","enabled":true,"modes":[{"width":1920,"height":1080,"refresh":60.0,"preferred":true,"current":true}]}]' ;;
none) echo '[]' ;;
disabled) echo '[{"name":"DP-1","enabled":false,"modes":[{"width":1920,"height":1080,"refresh":60.0,"preferred":true,"current":true}]}]' ;;
nomode) echo '[{"name":"DP-1","enabled":true,"modes":[{"width":1920,"height":1080,"refresh":60.0,"preferred":true,"current":false}]}]' ;;
esac
EOF2
	chmod 755 "$1/wayfire" "$1/wlr-randr"
}

# make_wrapper_xorg: $W/bin-xs/Xorg, a stand-in for the X server behind the setuid wrapper (FK_XORG_SETUID=1 makes it
# refuse an absolute -config), used by the steps suite and the placement suite
make_wrapper_xorg() {
	mkdir -p "$W/bin-xs"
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
# the wrapper's console rule: standard input must be a terminal
if [ -n "${FK_XORG_NEEDS_TTY:-}" ] && [ ! -t 0 ]; then echo "Only console users are allowed to run the X server" >&2; exit 1; fi
if [ -n "${FK_XORG_DIE_USERLOG:-}" ]; then
	echo "(EE) Fatal server error:" >> "$APPC_XORG_USER_LOG_DIR/Xorg.3.log"
	echo "(EE) no screens found in the user log" >> "$APPC_XORG_USER_LOG_DIR/Xorg.3.log"
	exit 1
fi
if [ -n "$FK_XORG_SETUID" ]; then
	for arg in "$@"; do
		if [ "$arg" = -logfile ]; then
			echo "(EE) Fatal server error:" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
			echo "(EE) Invalid argument for -logfile: with elevated privileges it must be a path under the log directory" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
			exit 1
		fi
	done
	case $conf in
	/*)
		echo "(EE) a log line" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) another log line" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) a third log line" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) a fourth log line" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) Fatal server error:" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) Invalid argument for -config - \"$conf\"" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
		echo "(EE) 	With elevated privileges -config must specify a relative path" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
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
echo "(II) the server started" >> "$APPC_XORG_LOG_DIR/Xorg.7.log"
echo 7 >&3
exec sleep 30
EOF3
chmod 755 "$W/bin-xs/Xorg"
}
