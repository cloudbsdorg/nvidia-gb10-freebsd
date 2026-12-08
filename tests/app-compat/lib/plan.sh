#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# plan.sh - the dry run of tests/app-compat/run.sh: what the matrix asks for, which packages and
# programs are there, and what the run would do.  Sourced by run.sh (which defines the named values,
# pkg_state, have_program, the rows and the options); not a command.

dry_run() {
	_missing_pkgs=
	_missing_progs=
	_count=0
	echo "app-compat plan (dry run, nothing is run): $matrix"
	printf '%-18s %-26s %-30s %s\n' application packages programs "session/ungranted/root"
	while IFS=$TAB read -r name pkgs progs _ex _cmd _kind _arg es eu er _refusal _note; do
		_count=$((_count + 1))
		_ps=
		for _p in $(echo "$pkgs" | tr , ' '); do
			_s=$(pkg_state "$_p")
			_ps="$_ps$_p:$_s "
			[ "$_s" != MISSING ] || case " $_missing_pkgs " in *" $_p "*) ;; *) _missing_pkgs="$_missing_pkgs $_p" ;; esac
		done
		_gs=
		for _g in $(echo "$progs" | tr , ' '); do
			if have_program "$_g"; then _gs="$_g:found "; else _gs="$_g:MISSING "; _missing_progs="$_missing_progs $name/$_g"; fi
		done
		printf '%-18s %-26s %-30s %s/%s/%s\n' "$name" "${_ps% }" "${_gs% }" "$es" "$eu" "$er"
	done << EOF
$rows
EOF
	echo "applications: $_count; hard timeout $timeout_s s per program (kill after $KILL_GRACE_SECONDS s more)"
	echo "total budget $budget_s s (a cell is not started when it could not finish inside what is left)"
	echo "driver: $driver_version ($driver_major $driver_minor $driver_patch)"
	echo "driver packages: ${driver_packages:-none}"
	echo "seat policy: $seat_policy"
	if [ "$drm_loaded" = true ]; then echo "$DRM_FILE loaded: yes"; else echo "$DRM_FILE loaded: no"; fi
	echo "identities: $IDENTITY_UNGRANTED, then $IDENTITY_SESSION (the seat is granted through PROBE and revoked), then $IDENTITY_ROOT"
	echo "missing packages:${_missing_pkgs:- none}"
	echo "missing programs:${_missing_progs:- none}"
	return 0
}
