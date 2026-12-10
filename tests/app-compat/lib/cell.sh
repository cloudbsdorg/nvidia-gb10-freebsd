#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cell.sh - one cell of tests/app-compat/run.sh: one row as one identity, judged by its exit status, its pass signal
# and the driver's refusal count.  Sourced by run.sh (which defines the named values, the options, emit and the checks);
# not a command.

# ---- one cell ----------------------------------------------------------------------------------
console_state=
restore_console() {
	if [ "$console_explicit" = 1 ]; then
		# -C: the operator's command (an empty one does nothing)
		if [ -z "$console_cmd" ]; then console_state=$CONSOLE_NONE
		elif sh -c "$console_cmd" < /dev/null >> "$out/console.log" 2>&1; then console_state=$CONSOLE_RESTORED
		else console_state=$CONSOLE_FAILED; fi
	elif [ "$vt_in_use" = 1 ]; then
		if vt_switch_wait "$kit_vt_window" >> "$out/console.log" 2>&1; then console_state=$CONSOLE_RESTORED; else console_state=$CONSOLE_FAILED; fi
	else
		console_state=$CONSOLE_NONE
	fi
}

cell_user=

run_cell() { # APP IDENTITY KIND ARG COMMAND PROGRAMS PACKAGES REFUSAL
	_app=$1
	_ident=$2
	_kind=$3
	_arg=$4
	_cmd=$5
	_progs=$6
	_pkgs=$7
	_refusal=${8:-$REFUSAL_DRIVER}
	if [ $(($(date +%s) - run_start + timeout_s)) -gt "$budget_s" ]; then
		emit "$_app" "$_ident" "$OUTCOME_MISSING" -1 0 0 "" "the total budget of $budget_s seconds is used: the cell was not started (a cell may take $timeout_s seconds)" "$CONSOLE_NONE"
		return 0
	fi
	for _g in $(echo "$_progs" | tr , ' '); do
		if ! have_program "$_g"; then
			emit "$_app" "$_ident" "$OUTCOME_MISSING" -1 0 0 "" "program $_g is not on this host (packages: $_pkgs)" "$CONSOLE_NONE"
			return 0
		fi
	done
	_dir=$out/$_app.$_ident
	mkdir -p "$_dir/work" "$_dir/run" || { emit "$_app" "$_ident" "$OUTCOME_ERROR" -1 0 0 "" "cannot make $_dir" "$CONSOLE_NONE"; return 0; }
	chmod "$RUN_DIR_MODE" "$_dir"
	chmod "$CELL_PRIVATE_MODE" "$_dir/run"
	printf '%s\n' "$_cmd" > "$_dir/cmd.sh"
	[ "$_ident" = "$IDENTITY_ROOT" ] || [ "$hooks" = 1 ] || chown -R "$user" "$_dir/work" "$_dir/run"
	# the lock row types a password: the identity gets its own line of the credentials file as a file in its run directory
	APPC_CREDENTIAL_FILE=
	case ",$_progs," in *",$CREDENTIAL_PROGRAM,"*)
		[ -n "${credentials_bad+x}" ] || credentials_bad=$(credentials_problem "$credentials_file")
		_cu=$user
		[ "$_ident" != "$IDENTITY_ROOT" ] || _cu=root
		_cl=
		[ -n "$credentials_bad" ] || _cl=$(credential_for "$_cu" "$credentials_file")
		if [ -z "$_cl" ] || ! credential_place "$_dir/run" "$_cl" "$_cu"; then
			emit "$_app" "$_ident" "$OUTCOME_MISSING" -1 0 0 "" "no credential for $_cu: ${credentials_bad:-no line $_cu:PASSWORD in $credentials_file} (the kit types the password of the test user into the lock screen; run.sh -p prints how to make the file, run.sh -k names it)" "$CONSOLE_NONE"
			return 0
		fi
		APPC_CREDENTIAL_FILE=$_dir/run/$CREDENTIAL_NAME
		;;
	esac
	# the setuid wrapper accepts only a relative -config; the helper places the file for this cell.
	# The matrix declares the need in the row's program column, so a step name in an argument or a
	# comment does not make a row an X server row.
	_xorg_rel=
	_needs_xorg=0
	case ",$_progs," in *",$XORG_CONFIG_PROGRAM,"*) _needs_xorg=1 ;; esac
	xorg_config_for_cell "$_app" "$_ident" "$_needs_xorg" "$IDENTITY_ROOT"
	case $? in
	"$XORG_CONFIG_PLACED") _xorg_rel=$xorg_config_rel; [ -z "$_xorg_rel" ] || xorg_config_pending="$xorg_config_pending$_xorg_rel
" ;;
	"$XORG_CONFIG_FALLBACK") echo "run.sh: the Xorg configuration was not placed for $_ident: $xorg_config_error (the step uses its absolute path)" >&2 ;;
	*) emit "$_app" "$_ident" "$OUTCOME_ERROR" -1 0 0 "" "harness-error: the Xorg configuration could not be placed: $xorg_config_error; run sh tests/app-compat/run.sh -p for the recipe" "$CONSOLE_NONE"; return 0 ;;
	esac
	APPC_XORG_CONF_REL=$_xorg_rel
	APPC_DIR=$HERE APPC_OUT=$_dir/work APPC_STAGE=$stage APPC_DRM_NODE=$drm_node APPC_IDENTITY=$_ident \
	    XDG_RUNTIME_DIR=$_dir/run
	APPC_HOME_VT=$home_vt_window APPC_KIT_VT=$kit_vt_window
	export APPC_DIR APPC_OUT APPC_STAGE APPC_DRM_NODE APPC_IDENTITY XDG_RUNTIME_DIR APPC_XORG_CONF_REL APPC_CREDENTIAL_FILE APPC_HOME_VT APPC_KIT_VT
	# a console session on the kit VT when there is one: a new session whose controlling terminal and standard input is that VT
	# a row whose refusal is a host rule runs its ungranted cell as a user who is not at the console: no session, no VT
	_no_console=0
	case $_refusal:$_ident in "$REFUSAL_HOST_PREFIX"*:"$IDENTITY_UNGRANTED") _no_console=1 ;; esac
	if [ "$vt_in_use" = 1 ] && [ "$_no_console" = 0 ]; then set -- "$vt_session_bin" "$VT_DEV_DIR/$(vt_name "$kit_vt_window")"; else set --; fi
	host_log_mark
	_before=$(refusal_count) || _before=
	_t0=$(date +%s)
	if [ "$_ident" = "$IDENTITY_ROOT" ] || [ "$hooks" = 1 ]; then
		"$@" timeout -k "$KILL_GRACE_SECONDS" "$timeout_s" sh "$_dir/cmd.sh" < /dev/null > "$_dir/output.txt" 2>&1
	else
		# su(1) leaves the environment unmodified (it sets only USER, HOME and SHELL), so the
		# exported APPC_* values and XDG_RUNTIME_DIR reach the step without an env prefix
		"$@" su "$user" -c "exec timeout -k $KILL_GRACE_SECONDS $timeout_s sh '$_dir/cmd.sh'" < /dev/null > "$_dir/output.txt" 2>&1
	fi
	_rc=$?
	if [ -n "$_xorg_rel" ]; then
		if xorg_config_remove "$_xorg_rel"; then
			xorg_config_pending=$(printf '%s\n' "$xorg_config_pending" | grep -v -F -x "$_xorg_rel")
		else
			echo "run.sh: the Xorg configuration $_xorg_rel could not be removed; the exit cleanup will try again" >&2
		fi
	fi
	unset APPC_XORG_CONF_REL 2> /dev/null || :
	rm -f "$_dir/run/$CREDENTIAL_NAME"
	_secs=$(($(date +%s) - _t0))
	_sig=0
	_detail=
	signal_value=
	_refused_by=$REFUSED_BY_NONE
	if [ "$_rc" -eq "$STATUS_TIMED_OUT" ] || { [ "$_rc" -eq "$STATUS_KILLED" ] && [ "$_secs" -ge "$timeout_s" ]; }; then
		_outcome=$OUTCOME_HANG
		_detail="no answer within $timeout_s s: stopped"
	elif [ "$_rc" -eq "$STATUS_NOT_FOUND" ]; then
		_outcome=$OUTCOME_MISSING
		_detail="a command of the row was not found (exit $STATUS_NOT_FOUND)"
	elif [ "$_rc" -gt "$STATUS_SIGNAL_BASE" ]; then
		_outcome=$OUTCOME_CRASH
		_sig=$((_rc - STATUS_SIGNAL_BASE))
		_detail="ended by signal $_sig"
	elif [ "$_rc" -eq 0 ]; then
		if signal_ok "$_kind" "$_arg" "$_dir/output.txt" "$_dir/work"; then
			_outcome=$OUTCOME_WORKS
			_detail=$signal_value
		else
			_outcome=$OUTCOME_NOSIGNAL
			_detail="exit 0 but the pass signal ($_kind $_arg) was not seen"
		fi
	else
		# a non-zero exit: a refusal only when the driver logged one during the cell, else a harness error
		_after=$(refusal_count) || _after=
		_last=$(tail -n 1 "$_dir/output.txt" 2> /dev/null)
		if [ -z "$_before" ] || [ -z "$_after" ]; then
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: the refusal log could not be read (-L), so exit $_rc cannot be told from a refusal: $_last"
		elif [ "$_after" -gt "$_before" ]; then
			_outcome=$OUTCOME_REFUSED
			_refused_by=$REFUSED_BY_DRIVER
			_detail="the driver refused: $((_after - _before)) refusal line(s) in its log during the cell, exit $_rc: $_last"
		elif case $_refusal:$_ident in "$REFUSAL_HOST_PREFIX"*:"$IDENTITY_UNGRANTED") grep -E -q -e "${_refusal#"$REFUSAL_HOST_PREFIX"}" "$_dir/output.txt" ;; *) false ;; esac; then
			_outcome=$OUTCOME_REFUSED
			_refused_by=$REFUSED_BY_HOST
			_detail="the host refused by the rule of the row (the driver logged nothing), exit $_rc: $_last"
		else
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: exit $_rc and the driver logged no refusal: $_last"
		fi
	fi
	host_log_window "$_dir/host.log"
	if [ "$_outcome" = "$OUTCOME_WORKS" ] && host_log_enabled; then
		_hl_line=$(host_log_problem "$_dir/host.log" "$_progs")
		if [ -n "$host_log_blind" ]; then
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: the host log was not read, so a cell that looked fine cannot be trusted: $host_log_blind"
		elif [ -n "$_hl_line" ]; then
			_outcome=$OUTCOME_ERROR
			_detail="harness-error: the cell looked fine but the host logged (see $_app.$_ident/host.log): $_hl_line"
		fi
	fi
	restore_console
	emit "$_app" "$_ident" "$_outcome" "$_rc" "$_sig" "$_secs" "$signal_value" "$_detail" "$console_state" "$_refused_by"
}
