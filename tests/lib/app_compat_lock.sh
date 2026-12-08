#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_lock.sh - fakes of the lock screen for the application compatibility suites (Track #2375): a fake swaylock
# that locks, reads the password a fake wtype types and exits 0 only on the right one, a fake grim that returns the
# frame of the state the lock is in, and the fake console of app_compat_console.sh.  State lives in FK_LOCK_DIR.
# Knobs (environment): FK_PASSWORD the right password; FK_LOCK_CRASH the locker dies by a segmentation fault after the
# password; FK_GRIM_DRIFT the locked frame changes after the first switch; FK_GRIM_AFTER the desktop frame after the
# unlock is another colour; FK_GRIM_BLACK the locked frame is black.  Sourced by a suite; not a command.

# make_lock_fakes DIR: swaylock, wtype and grim in DIR (put it first on PATH)
make_lock_fakes() {
	mkdir -p "$1"
	cat > "$1/swaylock" <<'EOF2'
#!/bin/sh
# the fake lock screen: -R FD writes a newline there when locked; the password arrives through the fake wtype
while [ $# -gt 0 ]; do
	case $1 in -R) fd=$2; shift ;; esac
	shift
done
echo "swaylock started" >> "$FK_MARK"
: > "$FK_LOCK_DIR/locked"
rm -f "$FK_LOCK_DIR/typed" "$FK_LOCK_DIR/return" "$FK_LOCK_DIR/drift" "$FK_LOCK_DIR/unlocked"
eval "printf '\\n' >&$fd"
trap 'echo "swaylock terminated" >> "$FK_MARK"; exit 0' TERM
while :; do
	if [ -e "$FK_LOCK_DIR/return" ]; then
		rm -f "$FK_LOCK_DIR/return"
		if [ "$(cat "$FK_LOCK_DIR/typed" 2> /dev/null)" = "$FK_PASSWORD" ]; then
			echo "swaylock unlocked" >> "$FK_MARK"
			rm -f "$FK_LOCK_DIR/locked"
			: > "$FK_LOCK_DIR/unlocked"
			[ -z "$FK_LOCK_CRASH" ] || kill -SEGV $$
			exit 0
		fi
		echo "swaylock wrong password" >> "$FK_MARK"
		echo "pam_authenticate failed: authentication error" >&2
		rm -f "$FK_LOCK_DIR/typed"
	fi
	sleep 0.2
done
EOF2
	cat > "$1/wtype" <<'EOF2'
#!/bin/sh
# the fake virtual keyboard: "-" types standard input, "-k Return" presses Return; arguments are never the password
case $1 in
-) cat > "$FK_LOCK_DIR/typed" ;;
-k) [ "$2" = Return ] && : > "$FK_LOCK_DIR/return" ;;
*) echo "wtype: the fake takes only - and -k Return" >&2; exit 1 ;;
esac
EOF2
	cat > "$1/grim" <<'EOF2'
#!/bin/sh
# the fake screen capture: an 8x8 ppm whose colour is the state of the screen
colour='1e5e8a'
[ ! -e "$FK_LOCK_DIR/locked" ] || colour='5c2e91'
[ -z "$FK_GRIM_BLACK" ] || [ ! -e "$FK_LOCK_DIR/locked" ] || colour='000000'
[ -z "$FK_GRIM_DRIFT" ] || [ ! -e "$FK_LOCK_DIR/locked" ] || [ ! -e "$FK_LOCK_DIR/switched" ] || colour='5c2e92'
[ -z "$FK_GRIM_AFTER" ] || [ ! -e "$FK_LOCK_DIR/unlocked" ] || colour='aabbcc'
python3 -I -c 'import sys
c = bytes.fromhex(sys.argv[1])
open(sys.argv[2], "wb").write(b"P6\n8 8\n255\n" + c * 64)' "$colour" "$3"
EOF2
	chmod 755 "$1/swaylock" "$1/wtype" "$1/grim"
}
