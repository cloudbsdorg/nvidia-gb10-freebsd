#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_console.sh - a fake console for the application compatibility suites (Track #2375): the terminal devices
# ttyv0 to ttyvb as empty files, and a fake vidcontrol, fuser and ps.  FK_VT_STATE names the file that holds the active
# window (1 is ttyv0), FK_VT_BUSY lists "ttyvN:PID" for terminals a process has open, FK_VT_REFUSE makes a switch fail and
# FK_VT_STUCK makes it never take effect.  Sourced by a suite; not a command.

# make_fake_console BINDIR DEVDIR: the programs in BINDIR (put it first on PATH) and the devices in DEVDIR
make_fake_console() {
mkdir -p "$1" "$2"
for _d in 0 1 2 3 4 5 6 7 8 9 a b; do : > "$2/ttyv$_d"; done
: > "$2/ttyvc.not"
# vidcontrol: -i active prints the window kept in FK_VT_STATE; -s N sets it unless FK_VT_STUCK; fuser: FK_VT_BUSY lists "ttyvN:PID"
cat > "$1/vidcontrol" <<'EOF2'
#!/bin/sh
if [ "$1 $2" = "-i active" ]; then cat "$FK_VT_STATE"; exit 0; fi
[ "$1" = -s ] || exit 1
[ -z "$FK_VT_REFUSE" ] || exit 1
# a window exists only while its terminal is open: the run keeps it open on descriptor 9
if [ -n "$FK_VT_NEEDS_OPEN" ] && [ "$2" -gt 1 ] && ! { true <&9; } 2> /dev/null; then echo "vidcontrol: switching vty: Invalid argument" >&2; exit 1; fi
[ -z "$FK_LOCK_DIR" ] || : > "$FK_LOCK_DIR/switched"
[ -n "$FK_VT_STUCK" ] || echo "$2" > "$FK_VT_STATE"
EOF2
cat > "$1/fuser" <<'EOF2'
#!/bin/sh
for p in $FK_VT_BUSY; do
	case $p in "$(basename "$1")":*) echo "$1: ${p#*:}yw"; exit 0 ;; esac
done
echo "$1:"
EOF2
cat > "$1/ps" <<'EOF2'
#!/bin/sh
echo getty
EOF2
chmod 755 "$1"/*
}
