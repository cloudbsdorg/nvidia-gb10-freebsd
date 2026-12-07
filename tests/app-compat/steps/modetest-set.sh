#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# modetest-set.sh - set the preferred mode of the first connected connector with modetest(1) of
# libdrm.  A step of tests/app-compat (the row modetest-modeset names it); not a user command.
#
# Usage: modetest-set.sh
# Environment: APPC_DRM_NODE, the DRM node (default /dev/dri/card0).
# Output: "modeset-done connector=ID mode=NAME" when modetest set the mode.
# Exit: 0 the mode was set; 1 modetest refused it or answered nothing usable (its message is
#   printed); 2 no connected connector was found.

set -u
LC_ALL=C
export LC_ALL

HOLD_SECONDS=2		# how long the mode stays set before the step ends
EXIT_REFUSED=1
EXIT_NO_CONNECTOR=2
node=${APPC_DRM_NODE:-/dev/dri/card0}

listing=$(modetest -D "$node" -c 2>&1) || { printf '%s\n' "$listing"; exit "$EXIT_REFUSED"; }
# the first connected connector and the first (preferred) mode line after it
found=$(printf '%s\n' "$listing" | awk '
	$3 == "connected" && !conn { conn = $1; next }
	conn && !mode && $1 ~ /^#0$/ { mode = $2 }
	END { if (conn && mode) print conn, mode }')
[ -n "$found" ] || { echo "modetest-set.sh: no connected connector with a mode in the listing of $node"; exit "$EXIT_NO_CONNECTOR"; }
connector=${found% *}
mode=${found#* }
# the empty line ends modetest's wait; the sleep is how long the mode is held
if { sleep "$HOLD_SECONDS"; echo; } | modetest -D "$node" -s "$connector:$mode"; then
	echo "modeset-done connector=$connector mode=$mode"
else
	exit "$EXIT_REFUSED"
fi
