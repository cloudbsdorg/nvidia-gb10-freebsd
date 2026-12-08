#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_steps_test.sh - the steps of tests/app-compat (Track #2375), with stub servers and tools: no module, no
# root, no display.  Case (g): with-xorg.sh, with-sway.sh, vt-return.sh and find-drm-node.sh as the runner calls them.
# Shared fixtures: tests/lib/app_compat_fakes.sh.  The runner itself is tests/app_compat_run_test.sh.
# Run: sh tests/app_compat_steps_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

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
# the compositor's private directory is made under a short base, whatever the cell's runtime directory
# (a Wayland socket path must fit sun_path, so the base is short and made outside TMPDIR)
SWAY_BASE=$(mktemp -d /var/tmp/appc-sway.XXXXXX) || exit 99
trap 'rm -rf "$W" "$SWAY_BASE"' EXIT
export APPC_SWAY_RUNTIME_BASE=$SWAY_BASE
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
make_wrapper_xorg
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
runtime_under "g: the command sees the compositor's runtime directory, under the base" "$W/g5c.out" "$SWAY_BASE"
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
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s2/check-sway" > "$W/g5e.out" 2>&1
expect_rc "g: with-sway.sh starts when the cell's runtime directory is past the socket path limit" $? 0
expect_in "g: the command connected to the compositor with the long runtime directory" "$W/g5e.out" '^connected$'
runtime_under "g: the long runtime directory case uses the configured base" "$W/g5e.out" "$SWAY_BASE"
# the default base with a long runtime directory: the step starts, and its directory is removed after it
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$LONG_RUN APPC_DRM_NODE=/dev/dri/cardX env -u APPC_SWAY_RUNTIME_BASE \
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s2/check-sway" > "$W/g5i.out" 2>&1
expect_rc "g: with the default base and a long runtime directory the step starts" $? 0
expect_in "g: and the command connected" "$W/g5i.out" '^connected$'
runtime_under "g: and the directory is under the default base" "$W/g5i.out" /var/tmp
_dflt=$(sed -n 's/^runtime=//p' "$W/g5i.out" | head -n 1)
if [ -n "$_dflt" ] && [ ! -e "$_dflt" ]; then ok "g: the directory of the default base is removed"; else bad "g: the directory of the default base was left behind: $_dflt"; fi
# control: the same stub with a short base starts sway, so the check below that sway was not started can fail
rm -f "$W/mark.log"
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5g.out" 2>&1
expect_in "g: control: with a short base the stub sway is started" "$W/mark.log" 'devices='
# the default base is a short directory too
APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX env -u APPC_SWAY_RUNTIME_BASE \
	PATH=$W/bin-s2:$PATH sh "$KIT/steps/with-sway.sh" "$W/bin-s2/check-sway" > "$W/g5h.out" 2>&1
runtime_under "g: the default base is /var/tmp" "$W/g5h.out" /var/tmp
# a base so long that the socket path cannot fit: a harness error that names the limit, and sway is not started
LONG_BASE=$W/base-long/$(printf 'b%.0s' $(seq 1 110))
mkdir -p "$LONG_BASE"
[ "${#LONG_BASE}" -gt 103 ] || exit 99
: > "$W/mark.log"
APPC_SWAY_RUNTIME_BASE=$LONG_BASE APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5f.out" 2>&1
expect_rc "g: with-sway.sh exits 3 when the socket path cannot fit" $? 3
expect_in "g: it says harness-error and names the limit" "$W/g5f.out" 'harness-error: .*socket path.*limit'
expect_not_in "g: sway was not started" "$W/mark.log" 'devices='
if ls "$LONG_BASE"/sway.* > /dev/null 2>&1; then bad "g: the refused step left a directory behind"; else ok "g: the refused step left no directory behind"; fi
# a relative base is refused: it would make XDG_RUNTIME_DIR relative
: > "$W/mark.log"
(cd "$W" && APPC_SWAY_RUNTIME_BASE=run-g APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark.log \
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
APPC_SWAY_RUNTIME_BASE=$_edge APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5j.out" 2>&1
expect_rc "g: a base of 56 characters (a socket path of 104) is refused" $? 3
expect_in "g: and names the limit" "$W/g5j.out" 'harness-error: .*socket path.*limit.*at most 55 characters'
expect_not_in "g: and sway was not started" "$W/mark.log" 'devices='
_edge=$(_pad 55)
rm -f "$W/mark.log"
APPC_SWAY_RUNTIME_BASE=$_edge APPC_OUT=$W/out-g XDG_RUNTIME_DIR=$W/run-g APPC_DRM_NODE=/dev/dri/cardX FK_MARK=$W/mark.log \
	PATH=$W/bin-s:$PATH sh "$KIT/steps/with-sway.sh" true > "$W/g5k.out" 2>&1
expect_rc "g: a base of 55 characters (a socket path of exactly 103) starts" $? 0
expect_in "g: and sway was started" "$W/mark.log" 'devices='
unset APPC_SWAY_RUNTIME_BASE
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
expect_in "g: swaylock saw the compositor's socket and runtime directory" "$W/mark.log" "^swaylock display=wayland-1 runtime=/var/tmp/sway\.[A-Za-z0-9]+$"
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
PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat steps: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
