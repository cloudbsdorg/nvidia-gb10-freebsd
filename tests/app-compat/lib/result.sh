#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# result.sh - one result line of tests/app-compat/run.sh (schema/app-compat-result-3.schema.json): the text escape and
# the printer.  Sourced by run.sh (which defines the named values, the host facts and results); not a command.

json_text() { # TEXT: printable, escaped, clipped to DETAIL_CHARS, for a JSON string
	printf '%s' "$1" | tr -c '[:print:]' ' ' | cut -c "1-$DETAIL_CHARS" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g'
}

emit() { # APP IDENTITY OUTCOME STATUS SIGNAL SECONDS SIGNAL-VALUE DETAIL CONSOLE [REFUSED-BY]
	printf '{"schema":"%s","schema_version":"%s","schema_version_major":%d,"schema_version_minor":%d,"schema_version_patch":%d,"app":"%s","identity":"%s","user":"%s","outcome":"%s","exit":%d,"signal":%d,"seconds":%d,"timeout_seconds":%d,"signal_value":"%s","detail":"%s","console":"%s","driver_version":"%s","driver_version_major":%d,"driver_version_minor":%d,"driver_version_patch":%d,"driver_version_available":%d,"driver_packages":"%s","seat_policy":"%s","refused_by":"%s","%s":%s}\n' \
	    "$RESULT_SCHEMA" "$SCHEMA_VERSION" "$SCHEMA_MAJOR" "$SCHEMA_MINOR" "$SCHEMA_PATCH" "$1" "$2" \
	    "$(json_text "$cell_user")" "$3" "$4" "$5" "$6" "$timeout_s" "$(json_text "$7")" "$(json_text "$8")" "$9" "$(json_text "$driver_version")" "$driver_major" "$driver_minor" \
	    "$driver_patch" "$driver_available" "$(json_text "$driver_packages")" "$seat_policy" "${10:-$REFUSED_BY_NONE}" "$RESULT_DRM_KEY" "$drm_loaded" >> "$results"
}
