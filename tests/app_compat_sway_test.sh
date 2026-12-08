#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_sway_test.sh - tests/app-compat/steps/with-sway.sh (Track #2375) with a fake compositor and a fake swaymsg:
# no module, no root, no display.  The fake binds the Wayland socket and the IPC socket the way sway does, so a path past
# the socket limit fails the way it does on a host.  Cases (g): the runtime directory and the socket length, the card
# the compositor is told to use, a decoy socket, and what the step reports about the compositor (ready only when an
# output is active with a mode; a compositor that dies or does not leave cleanly fails the step).
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_sway_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

make_sway_fakes "$W/bin-s"
mkdir -p "$W/run-g" "$W/out-g"
export APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX
# the compositor's private directory is made under a short base, whatever the cell's runtime directory
# (a Wayland socket path must fit sun_path, so the base is short and made outside TMPDIR)
SWAY_BASE=$(mktemp -d /var/tmp/appc-sway.XXXXXX) || exit 99
trap 'rm -rf "$W" "$SWAY_BASE"' EXIT
export APPC_SWAY_RUNTIME_BASE=$SWAY_BASE
export FK_SWAY_DEVICES=$W/mark.log
env -u XDG_RUNTIME_DIR sh "$KIT/steps/with-sway.sh" true > "$W/g4.out" 2>&1
expect_rc "g: with-sway.sh without a runtime directory exits 2" $? 2
expect_in "g: and names the variable" "$W/g4.out" 'XDG_RUNTIME_DIR must name a directory'
PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "socket is $WAYLAND_DISPLAY"; exit 4' > "$W/g5.out" 2>&1
expect_rc "g: with-sway.sh passes the exit status of the command" $? 4
expect_in "g: it says the compositor is ready" "$W/g5.out" '^sway-ready outputs=1 socket=wayland-1$'
expect_in "g: the command ran with WAYLAND_DISPLAY set" "$W/g5.out" '^socket is wayland-1$'
rm -f "$W/run-g"/wayland-*
FK_SWAY_MODE=die-early PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g6.out" 2>&1
expect_rc "g: with-sway.sh exits 1 when the compositor did not start" $? 1
expect_in "g: and prints the last log line" "$W/g6.out" 'cannot open the seat'
# the compositor is told which card is the one under test: the node of -d, else the one find-drm-node.sh finds
rm -f "$W/run-g"/wayland-* "$W/mark.log"
APPC_DRM_NODE=/dev/dri/cardX PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5b.out" 2>&1
expect_in "g: sway gets the node named by -d as WLR_DRM_DEVICES" "$W/mark.log" '^devices=/dev/dri/cardX$'
# a decoy socket in the caller's runtime directory: another compositor's socket, or a stale one.
# with-sway.sh must not pick it; it must use the socket sway created, in a fresh directory.
rm -rf "$W/run-g"
make_decoy "$W/run-g"
cat > "$W/bin-s/check-sway" <<'EOF3'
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
chmod 755 "$W/bin-s/check-sway"
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s/check-sway" > "$W/g5c.out" 2>&1
expect_rc "g: with-sway.sh uses the socket sway created, not a decoy" $? 0
expect_in "g: the command sees the compositor's socket" "$W/g5c.out" '^display=wayland-1$'
runtime_under "g: the command sees the compositor's runtime directory, under the base" "$W/g5c.out" "$SWAY_BASE"
expect_in "g: the command connected to the compositor" "$W/g5c.out" '^connected$'
# two concurrent steps sharing the parent runtime directory get distinct private directories
mkdir -p "$W/run-g2" "$W/out-g1" "$W/out-g2"
rm -f "$W/mark-concurrent.log"
APPC_OUT=$W/out-g1 XDG_RUNTIME_DIR=$W/run-g2 APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark-concurrent.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "$XDG_RUNTIME_DIR" >> "$FK_MARK"' > "$W/g5d1.out" 2>&1 &
_p1=$!
APPC_OUT=$W/out-g2 XDG_RUNTIME_DIR=$W/run-g2 APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark-concurrent.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "$XDG_RUNTIME_DIR" >> "$FK_MARK"' > "$W/g5d2.out" 2>&1 &
_p2=$!
wait "$_p1"; _r1=$?
wait "$_p2"; _r2=$?
expect_rc "g: two concurrent steps both finish" "$((_r1 + _r2))" 0
if [ "$(sort -u "$W/mark-concurrent.log" 2> /dev/null | wc -l | tr -d ' ')" -eq 2 ]; then
	ok "g: two concurrent steps get distinct runtime directories"
else
	bad "g: the concurrent steps shared a runtime directory: $(sort -u "$W/mark-concurrent.log" 2> /dev/null | tr '\n' ';')"
fi
_left=0
for _d in $(sort -u "$W/mark-concurrent.log" 2> /dev/null); do
	[ ! -e "$_d" ] || _left=$((_left + 1))
done
if [ "$_left" -eq 0 ] && [ -z "$(find "$SWAY_BASE" "$W/run-g2" -mindepth 1 -maxdepth 1 -name 'sway.*' 2> /dev/null)" ]; then
	ok "g: both runtime directories are removed"
else
	bad "g: a concurrent step left its runtime directory behind ($_left of the printed ones, or another sway.* under the bases)"
fi
unset APPC_OUT XDG_RUNTIME_DIR APPC_DRM_NODE
# the cell's runtime directory is long (a run directory under a long home): the socket of the compositor
# is still made, because its private directory is under the short base, not under the cell's directory
LONG_RUN=$W/run-long/$(printf 'd%.0s' $(seq 1 60))/$(printf 'e%.0s' $(seq 1 60))
mkdir -p "$LONG_RUN"
[ "${#LONG_RUN}" -gt 103 ] || exit 99
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$LONG_RUN APPC_DRM_NODE=/dev/dri/cardX \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s/check-sway" > "$W/g5e.out" 2>&1
expect_rc "g: with-sway.sh starts when the cell's runtime directory is past the socket path limit" $? 0
expect_in "g: the command connected to the compositor with the long runtime directory" "$W/g5e.out" '^connected$'
runtime_under "g: the long runtime directory case uses the configured base" "$W/g5e.out" "$SWAY_BASE"
# the default base with a long runtime directory: the step starts, and its directory is removed after it
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$LONG_RUN APPC_DRM_NODE=/dev/dri/cardX env -u APPC_SWAY_RUNTIME_BASE \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s/check-sway" > "$W/g5i.out" 2>&1
expect_rc "g: with the default base and a long runtime directory the step starts" $? 0
expect_in "g: and the command connected" "$W/g5i.out" '^connected$'
runtime_under "g: and the directory is under the default base" "$W/g5i.out" /var/tmp
_dflt=$(sed -n 's/^runtime=//p' "$W/g5i.out" | head -n 1)
if [ -n "$_dflt" ] && [ ! -e "$_dflt" ]; then ok "g: the directory of the default base is removed"; else bad "g: the directory of the default base was left behind: $_dflt"; fi
# control: the same stub with a short base starts sway, so the check below that sway was not started can fail
rm -f "$W/mark.log"
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_SWAY_DEVICES=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5g.out" 2>&1
expect_in "g: control: with a short base the stub sway is started" "$W/mark.log" 'devices='
# the default base is a short directory too
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX env -u APPC_SWAY_RUNTIME_BASE \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s/check-sway" > "$W/g5h.out" 2>&1
runtime_under "g: the default base is /var/tmp" "$W/g5h.out" /var/tmp
# a base so long that the socket path cannot fit: a harness error that names the limit, and sway is not started
LONG_BASE=$W/base-long/$(printf 'b%.0s' $(seq 1 110))
mkdir -p "$LONG_BASE"
[ "${#LONG_BASE}" -gt 103 ] || exit 99
: > "$W/mark.log"
APPC_SWAY_RUNTIME_BASE=$LONG_BASE APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_SWAY_DEVICES=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5f.out" 2>&1
expect_rc "g: with-sway.sh exits 3 when the socket path cannot fit" $? 3
expect_in "g: it says harness-error and names the limit" "$W/g5f.out" 'harness-error: .*socket path.*limit'
expect_not_in "g: sway was not started" "$W/mark.log" 'devices='
if ls "$LONG_BASE"/sway.* > /dev/null 2>&1; then bad "g: the refused step left a directory behind"; else ok "g: the refused step left no directory behind"; fi
# a relative base is refused: it would make XDG_RUNTIME_DIR relative
: > "$W/mark.log"
(cd "$W" && APPC_SWAY_RUNTIME_BASE=run-g APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_SWAY_DEVICES=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5l.out" 2>&1)
expect_rc "g: a relative base is refused" $? 2
expect_in "g: and the message says the base must be absolute" "$W/g5l.out" 'APPC_SWAY_RUNTIME_BASE must be an absolute path'
expect_not_in "g: and sway was not started" "$W/mark.log" 'devices='
# the boundary is the whole socket path (base, private directory, socket name), not the base alone:
# a base of 56 characters makes 104 (with the longest socket name, sway's IPC socket), one past the limit, and one of 55 makes exactly the limit
[ "${#SWAY_BASE}" -lt 54 ] || { echo "app_compat_steps_test.sh: the base $SWAY_BASE leaves no room for the boundary cases" >&2; exit 99; }
_pad() { # LENGTH: a directory under SWAY_BASE whose whole path is LENGTH characters
	_n=$(($1 - ${#SWAY_BASE} - 1))
	_d=$SWAY_BASE/$(printf 'p%.0s' $(seq 1 "$_n"))
	mkdir -p "$_d" && printf '%s\n' "$_d"
}
_edge=$(_pad 56)
: > "$W/mark.log"
APPC_SWAY_RUNTIME_BASE=$_edge APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_SWAY_DEVICES=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5j.out" 2>&1
expect_rc "g: a base of 56 characters (a socket path of 104) is refused" $? 3
expect_in "g: and names the limit" "$W/g5j.out" 'harness-error: .*socket path.*limit.*at most 55 characters'
expect_not_in "g: and sway was not started" "$W/mark.log" 'devices='
_edge=$(_pad 55)
rm -f "$W/mark.log"
APPC_SWAY_RUNTIME_BASE=$_edge APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_SWAY_DEVICES=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5k.out" 2>&1
expect_rc "g: a base of 55 characters (a socket path of exactly 103) starts" $? 0
expect_in "g: and sway was started" "$W/mark.log" 'devices='
unset APPC_SWAY_RUNTIME_BASE
# ---- the compositor's truth: ready means an active output with a mode, and the compositor's end is read ----------------
rm -rf "$W/run-g"
mkdir -p "$W/run-g"
export APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX APPC_SWAY_RUNTIME_BASE=$SWAY_BASE APPC_READY_SECONDS=2
PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo "swaysock=$SWAYSOCK"' > "$W/t1.out" 2>&1
expect_rc "t: a compositor with an active output and a mode is ready" $? 0
expect_in "t: SWAYSOCK is exported, the IPC socket of the private directory" "$W/t1.out" "^swaysock=$SWAY_BASE/sway\\.[A-Za-z0-9]{6}/sway-ipc\\.[0-9]+\\.[0-9]+\\.sock$"
expect_in "t: the generated configuration paints the frame colour" "$W/out-g/sway.conf" '^output \* bg #[0-9a-f]{6} solid_color$'
expect_in "t: and has no X server" "$W/out-g/sway.conf" '^xwayland disable$'
for _mode in none inactive nomode; do
	FK_OUTPUTS=$_mode PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo ran >> "$FK_MARK"' > "$W/t2-$_mode.out" 2>&1
	expect_rc "t: a compositor with outputs '$_mode' is not ready: exit 1" $? 1
	expect_in "t: and the step says no output became active ($_mode)" "$W/t2-$_mode.out" 'no output became active'
done
: > "$W/mark.log"
FK_OUTPUTS=none PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'echo ran >> "$FK_MARK"' > "$W/t3.out" 2>&1
expect_not_in "t: the command does not run when no output is active" "$W/mark.log" '^ran$'
PATH=$W/bin-s:$PATH FK_SWAY_MODE=die-early sh "$KIT/steps/with-sway.sh" true > "$W/t4.out" 2>&1
expect_in "t: a compositor that ends before it is ready is reported with its status" "$W/t4.out" 'it exited with status 1'
# a swaymsg that never answers does not block the step: it is bounded and the compositor reads as having no output
FK_SWAYMSG_HANG=1 PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/t8.out" 2>&1
expect_rc "t: a swaymsg that never answers ends the step with exit 1, within the ready time" $? 1
expect_in "t: and the step names the log" "$W/t8.out" '^full log: '
for _bad in abc 0 -2; do
	APPC_READY_SECONDS=$_bad PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/t9.out" 2>&1
	expect_rc "t: APPC_READY_SECONDS=$_bad is refused with exit 2" $? 2
	expect_in "t: and the message names the variable ($_bad)" "$W/t9.out" 'APPC_READY_SECONDS must be a positive'
done
# the compositor dies by a signal while the command runs: the step fails, whatever the command did
FK_SWAY_MODE=die-signal PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'sleep 4; exit 0' > "$W/t5.out" 2>&1
expect_rc "t: a compositor that died by a signal fails the step although the command exited 0" $? 4
expect_in "t: and the step names the signal" "$W/t5.out" 'died during the command: it ended by signal 11'
# it exits non-zero when asked to exit: the step fails
FK_SWAY_EXIT=3 PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/t6.out" 2>&1
expect_rc "t: a compositor that exits non-zero when asked fails the step" $? 4
expect_in "t: and the step names its status" "$W/t6.out" 'did not leave cleanly when asked: it exited with status 3'
# a compositor that leaves cleanly: the status of the command is the status of the step
PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" sh -c 'exit 5' > "$W/t7.out" 2>&1
expect_rc "t: a compositor that leaves cleanly gives the status of the command" $? 5
if ls "$SWAY_BASE"/sway.* > /dev/null 2>&1; then bad "t: a runtime directory was left behind after a failing compositor"; else ok "t: no runtime directory is left behind after a failing compositor"; fi
unset APPC_READY_SECONDS

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat sway: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
