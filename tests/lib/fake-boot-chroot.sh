#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
#
# Run a builder's readback inside a fake clone using fixture rc files.
set -eu
root=$1
[ "$2" = /bin/sh ] && [ "$3" = -c ] || exit 2
shift 3
export root
# Global settings choose the startup paths. Service directories use the
# same glob order as load_rc_config in rc.subr.
rc_stub='
load_rc_config() {
	local_startup=/usr/local/etc/rc.d
	for conf in "$root/etc/rc.conf" "$root/etc/rc.conf.local"; do
		[ ! -f "$conf" ] || . "$conf"
	done
	for dir in /etc ${local_startup}; do
		conf=$root${dir%/rc.d}/rc.conf.d/$1
		if [ -f "$conf" ]; then
			. "$conf"
		elif [ -d "$conf" ]; then
			for entry in "$conf"/*; do
				[ -f "$entry" ] && . "$entry"
			done
		fi
	done
}
'
# Use the host checkyesno and fixture-specific load_rc_config.
script=$(printf '%s\n' "$1" | sed '/^[[:space:]]*\. \/etc\/rc.subr$/d')
shift
exec /bin/sh -c ". /etc/rc.subr
$rc_stub
$script" "$@"
