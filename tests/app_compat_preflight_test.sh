#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_preflight_test.sh - the preflight of the application compatibility run (Track #2375):
# what a run needs of the host, checked before the first cell, and the commands an operator runs to
# prepare a test host.  Fake programs and fake files only: no module, no root, no display, no real
# DRM node.
#   (a) the preflight: every requirement of a run is checked, the reason and the fix are named, and
#       the rows that need a missing requirement are not run
#   (b) the runner: a row whose prerequisite is missing is not run (the summary reads not-run), the
#       reason is printed, and the other rows still run
#   (c) run.sh -p: the commands an operator runs to prepare a test host, and nothing is changed
# Run: sh tests/app_compat_preflight_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
# the placement base of these cases is a test hook: a production run uses the X server's search
# directory, and a base outside it is allowed only for a test run
APPC_TEST_HOOKS=1
export PATH LC_ALL APPC_TEST_HOOKS
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat

[ "$(id -u)" -ne 0 ] || { echo "app_compat_preflight_test.sh: run as a normal user" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-preflight.XXXXXXXX") || exit 99
trap 'chmod -R u+w "$W" 2> /dev/null; rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

# the tally is a file: the helpers may run in a subshell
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

# ---- the fakes of the host --------------------------------------------------------------------------
mkdir -p "$W/bin"
cat > "$W/bin/sysctl" <<'EOF'
#!/bin/sh
# the fake sysctl: it knows the DRM devices of the fixture (hw.dri.N.name) and nothing else
case $2 in
hw.dri.0.name) [ -n "$FK_DRI0" ] || exit 1; echo "$FK_DRI0" ;;
hw.dri.1.name) [ -n "$FK_DRI1" ] || exit 1; echo "$FK_DRI1" ;;
*) exit 1 ;;
esac
EOF
cat > "$W/bin/sysrc" <<'EOF'
#!/bin/sh
# the fake sysrc: it answers the one name the preflight asks for
case $1 in
-n) [ -n "$FK_SEATD_ENABLED" ] || exit 1; echo "$FK_SEATD_ENABLED" ;;
esac
exit 0
EOF
cat > "$W/bin/service" <<'EOF'
#!/bin/sh
# the fake service: it says whether seatd runs
[ "$1" = seatd ] || exit 1
[ -n "$FK_SEATD_RUNNING" ] || exit 1
exit 0
EOF
# the fake id: the groups of the user of the run, and the real identity of the runner (the X server
# configuration directory must be owned by the runner, so id -u and id -un answer the real values)
REAL_UID=$(id -u)
REAL_USER=$(id -un)
cat > "$W/bin/id" <<EOF
#!/bin/sh
# the fake id: it names the groups of the user, and the runner's real identity
case \$1 in
-u) echo $REAL_UID ;;
-un) echo $REAL_USER ;;
-Gn) echo "\${FK_GROUPS:-wheel video}" ;;
esac
exit 0
EOF
chmod 755 "$W/bin/sysctl" "$W/bin/sysrc" "$W/bin/service" "$W/bin/id"
. "$HERE/lib/app_compat_console.sh"; make_fake_console "$W/bin" "$W/dev-vt"
FK_VT_STATE=$W/vt-state; echo 1 > "$FK_VT_STATE"; export FK_VT_STATE APPC_CONSOLE=/dev/null APPC_VT_DEV_DIR=$W/dev-vt

# the DRM node of the fixture: a card node is a device node, so it is a symlink to one
DRI=$W/dri
mkdir -p "$DRI"
ln -sf /dev/null "$DRI/card0"
# an empty directory: a host with no DRM node
EMPTY=$W/empty
mkdir -p "$EMPTY"
# the X server wrapper of the fixture: the settings the preflight wants
XWRAP=$W/Xwrapper.config
cat > "$XWRAP" <<'EOF'
# the X server wrapper of the fixture
allowed_users = console
needs_root_rights = auto
EOF

# the rows of the preflight: a Wayland row (it needs the seat) and an X server row (it needs the
# wrapper)
TAB=$(printf '\t')
PREFLIGHT_ROWS=$(printf '%s\n' \
	"sway-row${TAB}sway${TAB}sway${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-sway.sh\" true${TAB}line${TAB}^sway-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a wayland row" \
	"xorg-row${TAB}xorg-server${TAB}Xorg${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-xorg.sh\" true${TAB}line${TAB}^xorg-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}an x server row" \
	"xorg-mention${TAB}-${TAB}sh${TAB}kms-modeset${TAB}sh -c \"echo with-xorg.sh\"${TAB}line${TAB}^ok${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a row that only mentions the step name" \
	"sway-direct${TAB}sway${TAB}sway${TAB}kms-modeset${TAB}sh -c \"sway\"${TAB}line${TAB}^sway-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a wayland row that names no step")

# preflight_run NAME [NODE]: the report of the preflight on the fake host
preflight_run() { # NAME [NODE]
	_name=$1
	_node=${2:-}
	(
		HERE=$KIT
		hooks=${PF_HOOKS:-0}
		PATH=$W/bin:$PATH
		export PATH
		export FK_DRI0 FK_DRI1 FK_GROUPS FK_SEATD_ENABLED FK_SEATD_RUNNING
		. "$KIT/lib/preflight.sh"
		preflight_check tester "$_node" "$PREFLIGHT_ROWS"
		preflight_report
	) > "$W/$_name.out" 2>&1
}

# ---- (a) the preflight ------------------------------------------------------------------------------
# everything is in place
export APPC_XWRAPPER_CONFIG=$XWRAP
export APPC_DRI_DIR=$DRI
# the runner places the generated X server configuration in a kit-owned directory under the X server's
# search directory; the preflight says whether it is there and writable
XORG_BASE=$W/etc/x11
mkdir -p "$XORG_BASE/app-compat"
export APPC_XORG_CONFIG_BASE=$XORG_BASE
FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 \
	preflight_run a1
expect_in "a: with everything in place the preflight says the DRM node is there" "$W/a1.out" 'drm-node: present'
expect_in "a: and the seat" "$W/a1.out" 'seatd: present'
expect_in "a: and the video group" "$W/a1.out" 'video-group: present'
expect_in "a: and the X server wrapper" "$W/a1.out" 'xserver-wrapper: present'
expect_not_in "a: and no row is left out" "$W/a1.out" 'rows not run'
# the seat is missing: the Wayland row cannot run
FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" FK_SEATD_ENABLED= FK_SEATD_RUNNING= \
	preflight_run a2
expect_in "a: with no seat the preflight says so" "$W/a2.out" 'seatd: missing'
expect_in "a: and names the fix" "$W/a2.out" 'sysrc seatd_enable=YES'
expect_in "a: and the Wayland row is not run" "$W/a2.out" 'sway-row: not run: seatd'
expect_in "a: and the row that names the program and no step is not run" "$W/a2.out" 'sway-direct: not run: seatd'
expect_not_in "a: and the X server row is not" "$W/a2.out" 'xorg-row: not run'
# the X server wrapper is missing: the X server row cannot run
APPC_XWRAPPER_CONFIG=$W/nothing.config FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a3
expect_in "a: with no X server wrapper file the default rule holds and the preflight says so" "$W/a3.out" 'xserver-wrapper: present: .*keeps the default rule'
expect_in "a: and names the file it looked for" "$W/a3.out" 'nothing.config keeps the default rule'
expect_not_in "a: and the X server row is run" "$W/a3.out" 'xorg-row: not run'
expect_not_in "a: and a row that only mentions the step name is not blocked" "$W/a3.out" 'xorg-mention: not run'
expect_not_in "a: and the Wayland row is not" "$W/a3.out" 'sway-row: not run'
# the kit-owned directory of the generated X server configuration is missing: the X server row cannot run
XORG_NONE=$W/no-x11
mkdir -p "$XORG_NONE"
APPC_XORG_CONFIG_BASE=$XORG_NONE APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a16
expect_in "a16: with no app-compat directory the preflight says so" "$W/a16.out" 'xserver-wrapper: missing'
expect_in "a16: and names the directory on the xserver-wrapper line" "$W/a16.out" '^  xserver-wrapper: missing: .*app-compat'
expect_in "a16: and the X server row is not run" "$W/a16.out" 'xorg-row: not run: xserver-wrapper'
expect_not_in "a16: and the Wayland row is not" "$W/a16.out" 'sway-row: not run'
# the directory is there but not writable: the runner could not place the configuration.  The suite
# refuses to run as root (it exits 99 above), so a 0555 directory really is unwritable to this user:
# root would bypass the mode bits, which is why the suite does not run as root.
XORG_RO=$W/read-only-x11
mkdir -p "$XORG_RO/app-compat"
chmod 0555 "$XORG_RO/app-compat"
APPC_XORG_CONFIG_BASE=$XORG_RO APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a17
expect_in "a17: with an unwritable app-compat directory the preflight says so" "$W/a17.out" 'xserver-wrapper: missing'
expect_in "a17: and says it is not writable on the xserver-wrapper line" "$W/a17.out" '^  xserver-wrapper: missing: .*is not writable'
expect_in "a17: and the X server row is not run" "$W/a17.out" 'xorg-row: not run: xserver-wrapper'
expect_in "a17: and the fix can make it writable" "$W/a17.out" "chmod 0755 '$XORG_RO/app-compat'"
chmod 0755 "$XORG_RO/app-compat"
# a directory another user could write: the generated configuration could be replaced between the
# placement and the server start, so it is refused
XORG_WW=$W/world-writable-x11
mkdir -p "$XORG_WW/app-compat"
chmod 0777 "$XORG_WW/app-compat"
APPC_XORG_CONFIG_BASE=$XORG_WW APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a18
expect_in "a18: a directory writable by others is refused" "$W/a18.out" 'xserver-wrapper: missing'
expect_in "a18: and says another user could replace the configuration" "$W/a18.out" 'writable by group or others'
expect_in "a18: and the X server row is not run" "$W/a18.out" 'xorg-row: not run: xserver-wrapper'
chmod 0755 "$XORG_WW/app-compat"
# the runner does not place the configuration (not root, no placement base): the setuid wrapper would
# refuse the absolute path, so the X server row is blocked and the report says why; the test hooks
# keep the absolute path and block nothing
( unset APPC_XORG_CONFIG_BASE
  APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a19 )
expect_in "a19: without placement the wrapper requirement is missing" "$W/a19.out" 'xserver-wrapper: missing'
expect_in "a19: and the X server row is not run" "$W/a19.out" 'xorg-row: not run: xserver-wrapper'
expect_in "a19: and the reason names the elevated privileges" "$W/a19.out" 'elevated privileges'
( unset APPC_XORG_CONFIG_BASE
  PF_HOOKS=1 APPC_PREFLIGHT_CHECKS=1 APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a19h )
expect_in "a19: with the test hooks the wrapper is present" "$W/a19h.out" 'xserver-wrapper: present'
expect_not_in "a19: and the X server row is not blocked" "$W/a19h.out" 'xorg-row: not run'
# a placement base that is not an absolute path is refused at once (the ancestor walk used to stay on
# "." for ever)
mkdir -p "$W/relbase/app-compat"
( cd "$W/relbase" && export APPC_TEST_HOOKS=1 PF_HOOKS=1 APPC_PREFLIGHT_CHECKS=1 APPC_XORG_CONFIG_BASE=. APPC_XWRAPPER_CONFIG=$XWRAP \
	FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 PREFLIGHT_ROWS
  timeout 20 sh -c '
	HERE=$1; W=$2; hooks=1; PATH=$2/bin:$PATH
	. "$HERE/lib/preflight.sh"
	preflight_check tester "" "$PREFLIGHT_ROWS"
	preflight_report' sh "$KIT" "$W" > "$W/a20.out" 2>&1; echo "rc=$?" >> "$W/a20.out" )
expect_in "a20: a relative placement base does not hang the preflight" "$W/a20.out" '^rc=[01]$'
expect_in "a20: and is reported as not an absolute path" "$W/a20.out" 'not an absolute path'
# a root-owned directory is not writable by a non-root runner: the ownership check must not accept
# root on the runner's behalf (the fake stat reports the owner, the fake id the runner)
mkdir -p "$W/bin-stat" "$W/root-owned/app-compat"
cat > "$W/bin-stat/stat" <<EOF
#!/bin/sh
[ "\$1" = -f ] && [ "\$2" = '%Su' ] && { echo root; exit 0; }
exec /usr/bin/stat "\$@"
EOF
chmod 755 "$W/bin-stat/stat"
( HERE=$KIT; APPC_XORG_CONFIG_BASE=$W/root-owned; PATH=$W/bin-stat:$W/bin:$PATH; . "$KIT/lib/xorg-config.sh"; . "$KIT/lib/preflight.sh"
  xorg_dir_problem "$W/root-owned/app-compat" ) > "$W/a20.out" 2>&1
expect_in "a20: a root-owned directory is not writable by a non-root runner" "$W/a20.out" "is owned by root, not $REAL_USER"
# a directory without search permission cannot be written into (mktemp needs write and search)
XORG_NOX=$W/no-search-x11
mkdir -p "$XORG_NOX/app-compat"
chmod 0200 "$XORG_NOX/app-compat"
APPC_XORG_CONFIG_BASE=$XORG_NOX APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a21
expect_in "a21: a directory without search permission is refused" "$W/a21.out" 'xserver-wrapper: missing'
expect_in "a21: and says it is not writable and searchable" "$W/a21.out" 'is not writable and searchable'
chmod 0755 "$XORG_NOX/app-compat"
# a base another user could write: the directory could be renamed and replaced after the check
XORG_WBASE=$W/group-writable-base
mkdir -p "$XORG_WBASE/app-compat"
chmod 0775 "$XORG_WBASE"
chmod 0755 "$XORG_WBASE/app-compat"
APPC_XORG_CONFIG_BASE=$XORG_WBASE APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a22
expect_in "a22: a group-writable base is refused" "$W/a22.out" 'xserver-wrapper: missing'
expect_in "a22: and names the base that is writable by group or others" "$W/a22.out" "$XORG_WBASE is writable by group or others"
chmod 0755 "$XORG_WBASE"
# a row that runs a step but does not declare the program it needs is malformed, and is refused
BAD_ROWS=$(printf '%s\n' \
	"xorg-undeclared${TAB}-${TAB}sh${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-xorg.sh\" true${TAB}line${TAB}^xorg-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a row that runs the X step and declares no Xorg" \
	"sway-undeclared${TAB}-${TAB}sh${TAB}kms-modeset${TAB}sh \"\$APPC_DIR/steps/with-sway.sh\" true${TAB}line${TAB}^sway-ready${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}a row that runs the sway step and declares no sway")
(
	HERE=$KIT
	hooks=0
	PATH=$W/bin:$PATH
	export PATH
	export FK_DRI0 FK_DRI1 FK_GROUPS FK_SEATD_ENABLED FK_SEATD_RUNNING
	. "$KIT/lib/preflight.sh"
	preflight_check tester "" "$BAD_ROWS"
	preflight_report
) > "$W/a23.out" 2>&1
expect_in "a23: a row that runs with-xorg.sh without Xorg is refused" "$W/a23.out" 'xorg-undeclared: not run: .*does not declare Xorg'
expect_in "a23: a row that runs with-sway.sh without sway is refused" "$W/a23.out" 'sway-undeclared: not run: .*does not declare sway'
# the DRM node is missing: no row can run
APPC_XWRAPPER_CONFIG=$XWRAP APPC_DRI_DIR=$EMPTY FK_DRI0= FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a4
expect_in "a: with no DRM node the preflight says so" "$W/a4.out" 'drm-node: missing'
expect_in "a: and the Wayland row is not run" "$W/a4.out" 'sway-row: not run: drm-node'
expect_in "a: and the X server row is not run" "$W/a4.out" 'xorg-row: not run: drm-node'
# the user is not in the video group: no row can run
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a5
expect_in "a: with the user out of the video group the preflight says so" "$W/a5.out" 'video-group: missing'
expect_in "a: and names the fix" "$W/a5.out" 'pw groupmod video -m tester'
expect_in "a: and the Wayland row is not run" "$W/a5.out" 'sway-row: not run: video-group'
# the X server wrapper of the fixture with a value the preflight refuses
XWRAP2=$W/Xwrapper2.config
cat > "$XWRAP2" <<'EOF'
# a comment, and a blank line

allowed_users = anybody
needs_root_rights = auto
EOF
APPC_XWRAPPER_CONFIG=$XWRAP2 FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a6
expect_in "a: with the wrapper naming another user the preflight says so" "$W/a6.out" 'says allowed_users = anybody'
# the X server wrapper of the fixture with the last line of a key wrong
XWRAP3=$W/Xwrapper3.config
cat > "$XWRAP3" <<'EOF'
allowed_users = console
allowed_users = anybody
needs_root_rights = auto
EOF
APPC_XWRAPPER_CONFIG=$XWRAP3 FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a7
expect_in "a: with the last line of a key wrong the preflight says so" "$W/a7.out" 'says allowed_users = anybody'
# the X server wrapper of the fixture with the last line of a key rootonly
XWRAP5=$W/Xwrapper5.config
cat > "$XWRAP5" <<'EOF'
allowed_users = console
allowed_users = rootonly
needs_root_rights = auto
EOF
APPC_XWRAPPER_CONFIG=$XWRAP5 FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a14
expect_in "a: with the last line of a key rootonly the preflight says so" "$W/a14.out" 'says allowed_users = rootonly'
# the X server wrapper of the fixture with the root rights refused
XWRAP4=$W/Xwrapper4.config
cat > "$XWRAP4" <<'EOF'
allowed_users = console
needs_root_rights = yes
EOF
APPC_XWRAPPER_CONFIG=$XWRAP4 FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 preflight_run a8
expect_in "a: with the wrapper refusing the root rights the preflight says so" "$W/a8.out" 'says needs_root_rights = yes'
# seatd is enabled but not running
APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=YES FK_SEATD_RUNNING= preflight_run a9
expect_in "a: with seatd enabled but not running the preflight says so" "$W/a9.out" 'seatd is enabled but is not running'
# the DRM node the run was given is not on this host
APPC_XWRAPPER_CONFIG=$XWRAP APPC_DRI_DIR=$DRI FK_DRI0="nvidia-drm 0xa8" FK_DRI1= \
	FK_GROUPS="wheel video" FK_SEATD_ENABLED=YES FK_SEATD_RUNNING=1 \
	preflight_run a10 /dev/dri/card9
expect_in "a: with a DRM node that is not there the preflight says so" "$W/a10.out" 'is not on this host'
expect_in "a: and says how to have the node" "$W/a10.out" 'omit -d'
# the run has no user: the video group cannot be checked
(
	HERE=$KIT
	hooks=0
	PATH=$W/bin:$PATH
	export PATH
	export FK_DRI0 FK_DRI1 FK_GROUPS FK_SEATD_ENABLED FK_SEATD_RUNNING
	. "$KIT/lib/preflight.sh"
	preflight_check "" "" ""
	preflight_report
) > "$W/a11.out" 2>&1
expect_in "a: with no user the preflight says the video group is not checked" "$W/a11.out" 'not checked'
# a check can be called on its own
(
	HERE=$KIT
	hooks=0
	PATH=$W/bin:$PATH
	export PATH
	export FK_GROUPS
	. "$KIT/lib/preflight.sh"
	preflight_check_video_group tester
	preflight_state video-group
) > "$W/a15.out" 2>&1
expect_in "a: a check can be called on its own" "$W/a15.out" 'present'
# every requirement is checked: none of them is left unknown
(
	HERE=$KIT
	hooks=0
	PATH=$W/bin:$PATH
	export PATH
	export FK_DRI0 FK_DRI1 FK_GROUPS FK_SEATD_ENABLED FK_SEATD_RUNNING
	. "$KIT/lib/preflight.sh"
	preflight_check tester "" ""
	for _r in $PREFLIGHT_REQUIREMENTS; do
		printf '%s %s\n' "$_r" "$(preflight_state "$_r")"
	done
) > "$W/a12.out" 2>&1
if grep -q ' unknown$' "$W/a12.out"; then bad "a: every requirement is checked"; else ok "a: every requirement is checked"; fi
(
	HERE=$KIT
	hooks=0
	PATH=$W/bin:$PATH
	export PATH
	export FK_DRI0 FK_DRI1 FK_GROUPS FK_SEATD_ENABLED FK_SEATD_RUNNING
	. "$KIT/lib/preflight.sh"
	preflight_check tester "" ""
	for _r in $PREFLIGHT_REQUIREMENTS; do
		printf '%s %s\n' "$_r" "$(preflight_fix "$_r")"
	done
) > "$W/a13.out" 2>&1
if grep -q ' $' "$W/a13.out"; then bad "a: every requirement has a fix"; else ok "a: every requirement has a fix"; fi

# ---- (b) the runner --------------------------------------------------------------------------------
# the matrix of the runner: a row that needs the seat (and cannot run) and a plain row
RUN_MATRIX=$W/matrix.tsv
{
	printf 'sway-row\tsway\tsway\tkms-modeset\tsh "$APPC_DIR/steps/with-sway.sh" true\tline\t^sway-ready\tworks\tworks\tworks\tdriver\ta wayland row\n'
	printf 'plain-row\t-\tsh\tkms-modeset\tsh -c "echo ready"\tline\t^ready\tworks\tworks\tworks\tdriver\ta plain row\n'
} > "$RUN_MATRIX"
# the seat probe: it grants and revokes the seat, and keeps the state in a file
cat > "$W/probe" <<'EOF'
#!/bin/sh
# the fake probe: it grants the seat and revokes it
case $1 in
grant) echo granted > "$FK_PROBE_STATE" ;;
revoke) rm -f "$FK_PROBE_STATE" ;;
esac
exit 0
EOF
chmod 755 "$W/probe"
FK_PROBE_STATE=$W/probe.state
export FK_PROBE_STATE
# the seat is missing: the Wayland row is not run, and the plain row runs
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG=$XWRAP APPC_PREFLIGHT_CHECKS=1 FK_SEATD_ENABLED= \
	PATH=$W/bin:$PATH sh "$KIT/run.sh" -u tester -P "$W/probe" -S "$W/bin" -o "$W/b" -m "$RUN_MATRIX" \
	> "$W/b.out" 2> "$W/b.err"
RC=$?
expect_rc "b: a run with a missing prerequisite exits 3 (the run is incomplete)" "$RC" 3
expect_in "b: and the reason is printed" "$W/b.out" 'sway-row: not run: seatd'
expect_in "b: and the summary reads the row as not run" "$W/b.out" 'not-run'
expect_in "b: and a line says on stderr which rows are not run" "$W/b.err" 'not run:'
CELLS=$(wc -l < "$W/b/results.jsonl" | tr -d ' ')
if [ "$CELLS" -eq 3 ]; then ok "b: and only the row that could run has cells"; else bad "b: the results have $CELLS lines, want 3"; fi

# every row is blocked: the run is incomplete, and it says why
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG=$XWRAP APPC_PREFLIGHT_CHECKS=1 FK_SEATD_ENABLED= \
	FK_GROUPS=wheel PATH=$W/bin:$PATH sh "$KIT/run.sh" -u tester -P "$W/probe" -S "$W/bin" \
	-o "$W/b2" -m "$RUN_MATRIX" > "$W/b2.out" 2> "$W/b2.err"
RC=$?
expect_rc "b: a run with every row blocked exits 3 (the run is incomplete)" "$RC" 3
if [ -s "$W/b2/preflight.txt" ]; then ok "b: and the reason is kept beside the results"; else bad "b: and the reason is kept beside the results"; fi
CELLS=$(wc -l < "$W/b2/results.jsonl" | tr -d ' ')
if [ "$CELLS" -eq 0 ]; then ok "b: and no cell is recorded for a row that did not run"; else bad "b: and no cell is recorded for a row that did not run ($CELLS cells)"; fi

# rc.conf accepts more than YES
APPC_XWRAPPER_CONFIG=$XWRAP FK_DRI0="nvidia-drm 0xa8" FK_DRI1= FK_GROUPS="wheel video" \
	FK_SEATD_ENABLED=yes FK_SEATD_RUNNING=1 preflight_run b3
expect_in "b: with seatd_enable set to yes the seat is there" "$W/b3.out" 'seatd: present'
# a run that asks for one row says nothing about the others
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG=$XWRAP APPC_PREFLIGHT_CHECKS=1 FK_SEATD_ENABLED= \
	PATH=$W/bin:$PATH sh "$KIT/run.sh" -u tester -P "$W/probe" -S "$W/bin" -r plain-row \
	-o "$W/b4" -m "$RUN_MATRIX" > "$W/b4.out" 2> "$W/b4.err"
RC=$?
expect_rc "b: a run that asks for one row ends with the summary of the run (incomplete)" "$RC" 3
expect_not_in "b: and says nothing about the row it did not ask for" "$W/b4.err" 'sway-row'
expect_not_in "b: and keeps nothing about it beside the results" "$W/b4/preflight.txt" 'sway-row'
# -n and -p are two different things
sh "$KIT/run.sh" -n -p > "$W/b5.out" 2> "$W/b5.err"
expect_rc "b: -n with -p is refused" $? 2
expect_in "b: and says so" "$W/b5.err" 'pick one'

# ---- (c) the commands an operator runs ---------------------------------------------------------------
cp "$XWRAP" "$W/Xwrapper.config.before"
# the default paths of the host: the commands the man page carries are the ones of the default
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG= APPC_XORG_CONFIG_BASE= APPC_PREFLIGHT_CHECKS=1 PATH=$W/bin:$PATH \
	sh "$KIT/run.sh" -p -u tester -S "$W/bin" > "$W/c1.out" 2>&1
expect_rc "c: the preparation exits 0" $? 0
expect_in "c: and prints the command for the DRM node" "$W/c1.out" 'kldload nvidia-drm'
expect_in "c: and says to run them in a root shell" "$W/c1.out" 'run them in a root shell'
expect_in "c: and the man page says the same" "$REPO/man/app-compat-run.1" 'root shell'
expect_in "c: and the command for the seat" "$W/c1.out" 'sysrc seatd_enable=YES'
expect_in "c: and the command that starts it" "$W/c1.out" 'service seatd start'
expect_in "c: and the command for the video group" "$W/c1.out" 'pw groupmod video -m tester'
expect_in "c: and the command for the X server wrapper" "$W/c1.out" 'allowed_users'
expect_in "c: and the command for the X server config directory" "$W/c1.out" "install -d -m 0755 '/usr/local/etc/X11/app-compat'"
expect_in "c: and the command that fixes its owner" "$W/c1.out" "chown .*'/usr/local/etc/X11/app-compat'"
expect_in "c: and the command that fixes its mode" "$W/c1.out" "chmod 0755 '/usr/local/etc/X11/app-compat'"
# the recipe of the operator does not depend on the host: a node that is not there does not change it
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG= APPC_XORG_CONFIG_BASE= APPC_PREFLIGHT_CHECKS=1 PATH=$W/bin:$PATH \
	sh "$KIT/run.sh" -p -u tester -S "$W/bin" -d /dev/dri/card9 > "$W/c3.out" 2>&1
expect_in "c: and the recipe of the DRM node is the same" "$W/c3.out" 'kldload nvidia-drm'
expect_in "c: and the recipe uses the default app-compat directory" "$W/c3.out" "install -d -m 0755 '/usr/local/etc/X11/app-compat'"
expect_not_in "c: and not the test directory" "$W/c3.out" "$XORG_BASE"
# without a user the recipe names the placeholder, and says so
APPC_DRI_DIR=$DRI APPC_XWRAPPER_CONFIG= APPC_XORG_CONFIG_BASE= APPC_PREFLIGHT_CHECKS=1 PATH=$W/bin:$PATH \
	sh "$KIT/run.sh" -p -S "$W/bin" > "$W/c2.out" 2>&1
expect_in "c: and the recipe says what USER is" "$W/c2.out" 'replace USER with the user of the run'
if cmp -s "$W/Xwrapper.config.before" "$XWRAP"; then ok "c: and the kit changes nothing"; else bad "c: the kit changed the wrapper file"; fi
# the man page and the -p output carry the same commands
sed -n 's/^\.Dl //p' "$REPO/man/app-compat-run.1" | sed -e 's/USER/tester/' -e 's/\\e/\\/g' > "$W/man.cmds"
grep -E '^    ' "$W/c1.out" | sed -e 's/^    //' | grep -v -E '^needed on this host|^\(replace ' > "$W/cmd.cmds"
if command -v mandoc > /dev/null 2>&1; then
	mandoc -T ascii "$REPO/man/app-compat-run.1" | grep -q -F "sed -i ''" ||
		bad "c: the rendered man page does not carry the sed command"
fi
# the README carries the same commands
awk '/prints the commands an operator runs/{seen=1} seen && /^```sh$/{inb=1; next} inb && /^```$/{exit} inb' \
	"$REPO/README.md" | sed -e 's/USER/tester/' > "$W/readme.cmds"
if cmp -s "$W/readme.cmds" "$W/cmd.cmds"; then
	ok "c: and the README carries the same commands"
else
	bad "c: the README and the -p output differ: $(diff "$W/readme.cmds" "$W/cmd.cmds" | tr '\n' ' ')"
fi
if cmp -s "$W/man.cmds" "$W/cmd.cmds"; then
	ok "c: and the man page and the -p output carry the same commands"
else
	bad "c: the man page and the -p output differ: $(diff "$W/man.cmds" "$W/cmd.cmds" | tr '\n' ' ')"
fi
# the dry run prints the preflight and exits 0 whatever is missing
APPC_DRI_DIR=$EMPTY APPC_XWRAPPER_CONFIG=$XWRAP APPC_PREFLIGHT_CHECKS=1 FK_DRI0= FK_DRI1= \
	FK_GROUPS="wheel" FK_SEATD_ENABLED= PATH=$W/bin:$PATH \
	sh "$KIT/run.sh" -n -m "$RUN_MATRIX" > "$W/c4.out" 2>&1
expect_rc "c: the dry run exits 0 with the prerequisites missing" $? 0
expect_in "c: and prints the preflight" "$W/c4.out" 'app-compat preflight:'
expect_in "c: and names the rows it leaves out" "$W/c4.out" 'rows not run:'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat preflight: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
