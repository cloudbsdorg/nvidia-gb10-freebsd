#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# driver.sh - loads the driver's own words (drivers/<name>.sh): the file APPC_DRIVER names, or the word in
# drivers/DEFAULT.  Sourced by lib/words.sh and lib/xorg-config.sh (the callers set HERE, the kit directory);
# not a command.

[ -z "${DRIVER_NAME:-}" ] || return 0
DRIVER_SETUP_STATUS=2	# the exit status of a setup problem (the runner's EXIT_SETUP)
DRIVER_SOURCE=APPC_DRIVER
DRIVER_NAME=${APPC_DRIVER:-}
if [ -z "$DRIVER_NAME" ]; then
	DRIVER_SOURCE=$HERE/drivers/DEFAULT
	DRIVER_NAME=$(head -n 1 "$DRIVER_SOURCE" 2> /dev/null)
fi
case $DRIVER_NAME in
'' | *[!A-Za-z0-9_-]*) echo "app-compat: the driver name '$DRIVER_NAME' (from $DRIVER_SOURCE) is not a name: letters, digits, hyphen and underscore only; the files are: $(ls "$HERE/drivers" 2> /dev/null | tr '\n' ' ')" >&2; exit "$DRIVER_SETUP_STATUS" ;;
esac
[ -f "$HERE/drivers/$DRIVER_NAME.sh" ] || { echo "app-compat: no driver file $HERE/drivers/$DRIVER_NAME.sh (the name '$DRIVER_NAME' is from $DRIVER_SOURCE); the files are: $(ls "$HERE/drivers" | tr '\n' ' ')" >&2; exit "$DRIVER_SETUP_STATUS"; }
. "$HERE/drivers/$DRIVER_NAME.sh"
