#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# host-facts.sh - what tests/app-compat/run.sh knows about the host: the driver version, its packages,
# whether it has the seat policy, whether the DRM module is loaded, and whether a baseline is of this driver series.
# Sourced by run.sh (which defines the named values, pkg_cmd, die and the options); not a command.

# ---- the host: which driver, which packages, which policy, the DRM module ----------------
# The driver version is read from the integer sysctls of our driver when it has them, else from the version
# string of the stock driver (SYSCTL_VERSION), else it is unknown.  Every result line records these facts.
is_num() { # TEXT: whether TEXT is made of digits only
	case $1 in '' | *[!0-9]*) return "$STATUS_FALSE" ;; esac
	return 0
}
dec() { # TEXT: the decimal value of a number without leading zeros (08 is 8, 0 is 0); expr exits 1 for a zero, so its status is not read
	expr "$1" + 0 || :
}
host_facts() {
	driver_version=$UNKNOWN_VERSION
	driver_major=0
	driver_minor=0
	driver_patch=0
	driver_available=0
	_ma=$(sysctl -n "$SYSCTL_VERSION_MAJOR" 2> /dev/null)
	_mi=$(sysctl -n "$SYSCTL_VERSION_MINOR" 2> /dev/null)
	_pa=$(sysctl -n "$SYSCTL_VERSION_PATCH" 2> /dev/null)
	if is_num "$_ma" && is_num "$_mi" && is_num "$_pa"; then
		driver_major=$(dec "$_ma")
		driver_minor=$(dec "$_mi")
		driver_patch=$(dec "$_pa")
		driver_version=$driver_major.$driver_minor.$driver_patch
		driver_available=1
	else
		_v=$(sysctl -n "$SYSCTL_VERSION" 2> /dev/null | grep -o -E '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -n 1)
		if [ -n "$_v" ]; then
			driver_version=$_v
			driver_major=$(dec "$(echo "$_v" | cut -d. -f1)")
			driver_minor=$(dec "$(echo "$_v" | cut -d. -f2)")
			_p=$(echo "$_v" | cut -d. -f3)
			driver_patch=0
			[ -z "$_p" ] || driver_patch=$(dec "$_p")
			driver_available=1
		fi
	fi
	driver_packages=
	if command -v "$pkg_cmd" > /dev/null 2>&1; then
		driver_packages=$("$pkg_cmd" query -g '%n-%v' "$DRIVER_PACKAGE_GLOB" 2> /dev/null | tr '\n' ' ' | sed 's/ *$//')
	fi
	seat_policy=$SEAT_ABSENT
	sysctl -n "$SYSCTL_GRANTED" > /dev/null 2>&1 && seat_policy=$SEAT_PRESENT
	# the file name has a hyphen (DRM_FILE), the kernel's module name an underscore (DRM_MODULE): either one says loaded
	drm_loaded=false
	if kldstat -q -n "$DRM_FILE" > /dev/null 2>&1 || kldstat -q -m "$DRM_MODULE" > /dev/null 2>&1; then
		drm_loaded=true
	fi
}

# baseline_series_check: sets baseline_file from -g (a file, or a store looked up by host and driver major) and refuses,
# before anything is run, a baseline of another driver major or of another DRM module state.
baseline_series_check() {
host_name=$(hostname -s 2> /dev/null || echo unknown-host)
baseline_file=$golden
if [ -n "$golden" ] && [ -d "$golden" ]; then
	baseline_file=$golden/$host_name/$driver_major/baseline.jsonl
	[ -f "$baseline_file" ] || die "no baseline for host $host_name and driver major $driver_major in $golden (record one with -B -D $golden on the stock driver)"
fi
if [ -n "$baseline_file" ]; then
	_first=$(head -n 1 "$baseline_file")
	_bm=$(printf '%s' "$_first" | sed -n 's/.*"driver_version_major":\([0-9]*\).*/\1/p')
	_bd=$(printf '%s' "$_first" | sed -n "s/.*\"$RESULT_DRM_KEY\":\([a-z]*\).*/\1/p")
	[ "$driver_major" != "$DRIVER_MAJOR_UNKNOWN" ] || die "the driver version of this host is unreadable (major $DRIVER_MAJOR_UNKNOWN): an unreadable version cannot show that this host is of the series of the baseline $baseline_file, so nothing is compared"
	[ "$_bm" = "$driver_major" ] || die "driver major ${_bm:-unknown} (the baseline $baseline_file) is not driver major $driver_major (this host): a baseline compares only inside one driver series"
	[ "$_bd" = "$drm_loaded" ] || die "$DRM_FILE loaded ${_bd:-unknown} (the baseline $baseline_file) is not $DRM_FILE loaded $drm_loaded (this host): a baseline compares only with the same $DRM_FILE state"
fi
}
