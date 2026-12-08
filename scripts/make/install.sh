#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# install.sh - make install: the blockers, the question asked once, the phases and the summary.

install_add_blocker() {
	install_blockers="$install_blockers$(blk_esc "$1")|$(blk_esc "$2")|$(blk_esc "$3")
"
}

# install_collect_blockers [remaining]: before prerequisites run, only items
# that install-prereqs cannot fix are blockers.  Afterwards every missing item
# is a blocker.  A licence without an accepting setting is immediately
# unfixable when there is no terminal on which to show and accept it.
install_collect_blockers() {
	_remaining=${1:-initial}
	_install_items=$items
	# stdin of the loop below is its here-document: look at it out here
	_have_tty=0
	[ ! -t 0 ] || _have_tty=1
	while IFS='|' read -r _n _s _r _f; do
		[ "$_s" = missing ] || continue
		if [ "$_remaining" != remaining ]; then
			case $_n in
			tool:git|tool:gmake|sources|sysdir|bsdsrctop|drmkmoddir) continue ;;
			licence)
				if [ -n "$(licence_setting)" ] || { ! yes_set && [ "$_have_tty" = 1 ]; }; then
					continue
				fi
				;;
			esac
		fi
		install_add_blocker "$_n" "$_r" "$_f"
	done <<EOF
$_install_items
EOF
}

# install_schema_version: the version of the machine-readable install
# contract this build emits.  It is the version of the schema that describes
# it (schema/make-install-2.schema.json), so a consumer that dispatches on
# schema_version finds the contract it has.  Version 2.1 adds the summary
# record's own discriminator (kind: summary) and the resume command of an
# interrupted install (resume); 2.0 is the same contract without them.
install_schema_version=2.1

# install_schema_fields: the JSON fields that name the install contract's
# version: the string and its parts as integers, so no consumer has to parse
# the string to compare it (skill versions-as-numbers).  One parser feeds
# both, so the string and the numbers cannot disagree.
install_schema_fields() {
	_isv=$install_schema_version
	case $_isv in
	''|*[!0-9.]*)
		printf '"schema_version":"%s","schema_version_major":0,"schema_version_minor":0' "$_isv"
		return 0
		;;
	esac
	_ismaj=${_isv%%.*}
	_ismin=${_isv#*.}
	[ "$_ismin" = "$_isv" ] && _ismin=0
	printf '"schema_version":"%s","schema_version_major":%s,"schema_version_minor":%s' \
	    "$_isv" "$_ismaj" "$_ismin"
}

# install_phase_word PHASE: the word a progress line carries.  A progress
# line always names its phase, so it never looks like the outcome line
# ("install: installed", "install: blocked").  Only the English line uses
# this word: the JSONL phase keeps the machine value it always had.
install_phase_word() {
	case $1 in
	prereqs) echo prerequisites ;;
	build) echo build ;;
	stage) echo staging ;;
	install) echo copying ;;
	*) echo "$1" ;;
	esac
}

install_progress() {
	if [ "${MK_JSONL:-0}" = 1 ]; then
		# The phase of a progress record is a machine value and it never
		# changes: a consumer that filters on phase == "install" keeps
		# seeing the copy phase.  The clearer word is for the English
		# line only.
		printf '{%s,"tool":"install","kind":"progress","phase":"%s","message":"%s"}\n' \
		    "$(install_schema_fields)" "$(json_str "$1")" "$(json_str "$2")"
	elif [ "${MK_JSON:-0}" != 1 ]; then
		printf 'install: %s %s\n' "$(install_phase_word "$1")" "$2"
	fi
}

install_outcome=blocked
install_logdir=
install_signalled=0
# install_next_records: the next steps as records, one per line: the label
# of the step, the command to run, whether the command needs a root shell
# and whether the boot-time load replaces it.  The command list, the
# indexes of the steps that need a root shell and the prose of the boot-load
# note all come from these records.
# install_next_cmds: the next steps of a good install, one command per line,
# each one fit to paste.  Empty for a staged install: the files are only
# staged there, so there is no step to run on this system.
# install_next_load: the steps the boot-load note replaces (empty when the
# install only staged files).
# install_next_staged: where the files are, when the install only staged
# them (the explanation is prose, it belongs in the note).
# install_next_root: the indexes of install_next_cmds that need a root
# shell: with no root tool those commands are printed bare.
# install_root_tool: the way this user becomes root, read once for a
# summary; "none" means this user has no root tool at all.
install_next_records=
install_next_cmds=
install_next_load=
install_next_staged=
install_next_root=
install_root_tool=none

# install_failure_blockers RC LOG: the blockers of a failed install step, and
# the outcome.  A status above 128 (a signal) or a signal the parent saw is
# "interrupted"; every other failure is "blocked".  What the rollback did is
# read from the step's own log ("rollback: restored", or one
# "rollback-failed PATH: WHY" line per path left alone), never assumed.
install_failure_blockers() {
	_ifr=$1
	_ifl=$2
	_what="install failed with exit $_ifr"
	install_outcome=blocked
	if [ "$_ifr" -gt 128 ] || [ "$install_signalled" = 1 ]; then
		install_outcome=interrupted
		_what="install interrupted (exit $_ifr)"
	fi
	_failed=$(sed -n 's/^rollback-failed //p' "$_ifl")
	if [ -n "$_failed" ]; then
		install_add_blocker install "$_what; the previous state was NOT fully restored (the paths are listed next); full output: $_ifl" "check the listed paths by hand, then rerun make install"
		while read -r _fl; do
			[ -n "$_fl" ] || continue
			install_add_blocker rollback "$_fl" "inspect it and restore or remove it by hand"
		done <<EOT
$_failed
EOT
	elif grep -q '^rollback: restored$' "$_ifl"; then
		install_add_blocker install "$_what; every replaced file and new file was restored; full output: $_ifl" "rerun make install"
	else
		install_add_blocker install "$_what; the rollback did not report, so the destination state is unknown; full output: $_ifl" "check the destination, run make deinstall, then rerun make install"
	fi
}

# install_root_method: the way this user becomes root, as one word.  Every
# value that is not a known tool means the same thing: this user has no root
# tool, so the commands are printed bare and the note says they run as root.
# One answer per summary, so the commands and the note cannot disagree.
install_root_method() {
	_irm=$(root_method)
	case $_irm in
	root|doas|sudo|su) printf '%s\n' "$_irm" ;;
	*) printf 'none\n' ;;
	esac
}

# root_cmd METHOD COMMAND: COMMAND as the root tool METHOD names would run
# it: bare as root, behind doas or sudo, inside su root -c.  With no root
# tool at all the command is printed bare as well: install_next_root_note
# says, on a line of its own, that root is who runs it.
root_cmd() {
	case $1 in
	root) printf '%s\n' "$2" ;;
	doas) printf 'doas %s\n' "$2" ;;
	sudo) printf 'sudo %s\n' "$2" ;;
	su) printf 'su root -c %s\n' "$(su_quote "$2")" ;;
	*) printf '%s\n' "$2" ;;
	esac
}

# su_quote COMMAND: COMMAND as the single-quoted word of su root -c '...'.
# Every single quote in it is escaped, so a command that holds one cannot
# break out of the quotes.
su_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# install_nvrm_command: the command that reads the installed driver back.
# With a PREFIX the tool is not on PATH unless the prefix is the default
# one, so the command names the installed path.  The path is one quoted
# word: a prefix with a space or a shell metacharacter in it names the
# tool that was installed and cannot become another command.
install_nvrm_command() {
	_inp=${PREFIX:-/usr/local}
	if [ "$_inp" != /usr/local ]; then
		printf '%s --json\n' "$(sh_quote "$_inp/sbin/nvrm-info")"
	else
		printf 'nvrm-info --json\n'
	fi
}

# install_next_add LABEL COMMAND ROOT-SHELL LOAD: one record of the next
# steps: what the step does (the label), the command to run, whether the
# command needs a root shell, and whether the boot-time load replaces it.
# The command list, the indexes of the steps that need a root shell and the
# prose of the boot-load note all come from these records, so none of them
# can disagree with the others.
install_next_add() {
	install_next_records="$install_next_records$1|$(blk_esc "$2")|$3|$4
"
}

# install_next_list OUTCOME: the next steps of a good install, one command per
# line, each one fit to paste, in install_next_cmds.  install_next_load names
# the steps the boot-load note replaces: it is empty when the install only
# staged files, because nothing was loaded then.  With a DESTDIR the files
# are only staged: nothing is loaded from there, and the checks of this
# system say nothing about that tree, so there is no next step and the
# explanation goes into the note.  Otherwise the firmware setting comes
# first, then the module is loaded, both with the root tool this user has.
# Only an installed install has next steps: a blocked install names its
# blocker and its fix, and an interrupted one names how to resume, so this
# function clears the next-step state for every other outcome and says so.
install_next_list() {
	_inl_outcome=$1
	install_next_records=
	install_next_cmds=
	install_next_load=
	install_next_staged=
	install_next_root=
	if [ "$_inl_outcome" != installed ]; then
		return 0
	fi
	install_root_tool=$(install_root_method)
	if [ -n "$DESTDIR" ]; then
		install_next_staged="the files are staged under $DESTDIR; nothing was loaded: install that tree on the target system to use it."
		return 0
	fi
	# With no root tool the two privileged commands are printed bare, so
	# the user has to run them in a root shell of their own.
	if [ "$install_root_tool" = none ]; then
		_inl_rs=root
	else
		_inl_rs=
	fi
	install_next_add 'the firmware setting' "$(root_cmd "$install_root_tool" 'kenv hw.nvidia.registry.EnableGpuFirmware=1')" "$_inl_rs" load
	install_next_add 'the module load' "$(root_cmd "$install_root_tool" 'kldload nvidia-drm')" "$_inl_rs" load
	install_next_add 'the module list' 'kldstat' '' ''
	install_next_add 'the driver report' "$(install_nvrm_command)" '' ''
	install_next_render
}

# install_next_render: the command list, the indexes of the steps that need
# a root shell and the prose of the boot-load note, all from the records.
# The index of a step is its place in the list, so a step that comes before
# the privileged ones moves them.
# The records are read as data: they are printed into a pipe and read back
# from it, never expanded by the shell.  A record holds a path the user
# typed (a PREFIX), and a path is not a command: a substitution in it has
# to reach the output as text, never to run.
install_next_render() {
	install_next_cmds=$(install_next_parse cmds)
	install_next_root=$(install_next_parse root)
	install_next_load=$(install_next_parse load)
}

# install_next_parse WHAT: one part of the next steps, read from the
# records: the commands (cmds), the indexes of the steps that need a root
# shell (root) or the labels of the steps the boot-time load replaces
# (load).  The records are printed into a pipe and read from it, so the
# shell never expands what they hold; the group after the pipe is the
# subshell that reads them, and it prints what it read.
install_next_parse() {
	printf '%s\n' "$install_next_records" | {
		_inp_cmds=
		_inp_root=
		_inp_lbls=
		_inp_i=0
		while IFS='|' read -r _inp_lbl _inp_cmd _inp_rs _inp_load; do
			[ -n "$_inp_lbl" ] || continue
			_inp_cmd=$(blk_unesc "$_inp_cmd")
			case $1 in
			cmds)
				if [ -z "$_inp_cmds" ]; then
					_inp_cmds=$_inp_cmd
				else
					_inp_cmds="$_inp_cmds
$_inp_cmd"
				fi
				;;
			root)
				if [ "$_inp_rs" = root ]; then
					if [ -z "$_inp_root" ]; then
						_inp_root=$_inp_i
					else
						_inp_root="$_inp_root
$_inp_i"
					fi
				fi
				;;
			load)
				if [ "$_inp_load" = load ]; then
					if [ -z "$_inp_lbls" ]; then
						_inp_lbls=$_inp_lbl
					else
						_inp_lbls="$_inp_lbls and $_inp_lbl"
					fi
				fi
				;;
			esac
			_inp_i=$((_inp_i + 1))
		done
		case $1 in
		cmds) printf '%s' "$_inp_cmds" ;;
		root) printf '%s' "$_inp_root" ;;
		load) printf '%s' "$_inp_lbls" ;;
		esac
	}
}

# install_next_steps: the next steps, one command per line.
install_next_steps() {
	install_next_list installed
	[ -n "$install_next_cmds" ] || return 0
	printf '%s\n' "$install_next_cmds"
}

# install_resume_command: the command that resumes an interrupted install:
# the same command, with the settings that change where the install goes, so
# the resumed install goes where the interrupted one was going.  One command,
# fit to paste.
install_resume_command() {
	_irc='make install'
	if [ -n "${DESTDIR:-}" ]; then
		_irc="$_irc DESTDIR=$(sh_quote "$DESTDIR")"
	fi
	if [ -n "${PREFIX:-}" ] && [ "$PREFIX" != /usr/local ]; then
		_irc="$_irc PREFIX=$(sh_quote "$PREFIX")"
	fi
	printf '%s' "$_irc"
}

# install_next_root_note: one English line before the next steps when this
# user has no root tool: the commands are printed bare, and this line says
# that root is who runs them, and how to become root.  It names a way the
# user can actually take: there is no root tool on this system, so opening a
# root shell is the administrator's job or the console's.
install_next_root_note() {
	[ -n "$install_next_load" ] || return 0
	[ "$install_root_tool" = none ] || return 0
	printf '%s run as root (this user has no doas, sudo or su): ask an administrator to run them as root, or open a root shell on the console and run them there.\n' "$install_next_load"
}

# install_next_note: one English line, printed after the next steps of a live
# install: the boot-time alternative to the steps install_next_load names.
install_next_note() {
	[ -n "$install_next_load" ] || return 0
	printf 'To load the driver at boot instead of %s, run make configure YES=1 once.\n' "$install_next_load"
}

# install_next_staged_note: one English line about a staged install: where
# the files are, and that nothing was loaded from them.
install_next_staged_note() {
	[ -n "$install_next_staged" ] || return 0
	printf '%s\n' "$install_next_staged"
}

# install_next_notes: the notes about the next steps, as one English string.
install_next_notes() {
	if [ -n "$install_next_staged" ]; then
		printf '%s' "$install_next_staged"
		return 0
	fi
	_n1=$(install_next_root_note)
	_n2=$(install_next_note)
	if [ -n "$_n1" ] && [ -n "$_n2" ]; then
		printf '%s %s' "$_n1" "$_n2"
	elif [ -n "$_n1" ]; then
		printf '%s' "$_n1"
	else
		printf '%s' "$_n2"
	fi
}

# install_root_plan PACKAGES: the steps this install runs as root, one per
# line, on stdout and nothing else; nothing when it needs no root at all.
# PACKAGES is the answer of a package query that worked (pkgs_needed_list);
# the caller asks first and stops on a failed query, so this cannot fail.
install_root_plan() {
	_pn=$1
	[ -z "$_pn" ] || printf 'install these packages with pkg(8): %s\n' "$_pn"
	if ! destdir_user_owned; then
		printf 'install the driver, libraries and tools into %s as root (owner root:wheel)\n' "${DESTDIR:-/}"
	fi
}

# install_confirm PLAN: the one question, asked before any root step.
install_confirm() {
	_q="These steps run as root, in this order:
$(printf '%s\n' "$1" | awk '{ printf "  %d. %s\n", NR, $0 }')
Go ahead? [y/N] "
	if [ "${MK_JSON:-0}" = 1 ] || [ "${MK_JSONL:-0}" = 1 ]; then
		printf '%s' "$_q" >&2
	else
		printf '%s' "$_q"
	fi
	read -r _ans || return 1
	case $_ans in
	y|Y|yes|YES|Yes) return 0 ;;
	esac
	return 1
}

# Run a phase in a new sh so its set -e and die paths stay active even though
# the parent captures its status.  Machine modes keep the log out of stdout;
# English shows exactly the same phase output after the phase ends.
install_run_phase() {
	_phase=$1
	_fix=$2
	shift 2
	# the log lives in this run's own private directory (install_logdir)
	_log=$install_logdir/$_phase.log
	install_progress "$_phase" started
	_rc=0
	# fd 3 and 4 keep the real standard output and error for a question that
	# must reach the terminal (the licence); the phase itself is captured.
	# The subshell traps the termination signals (a trap is not inherited by
	# the command it starts) so it waits for the phase, which rolls back.
	( trap : HUP INT TERM; "$@" ) 3>&1 4>&2 > "$_log" 2>&1 || _rc=$?
	if [ "${MK_JSON:-0}" != 1 ] && [ "${MK_JSONL:-0}" != 1 ]; then
		if [ "$_rc" = 0 ]; then cat "$_log"; else cat "$_log" >&2; fi
	fi
	if [ "$_rc" != 0 ]; then
		if [ "$_phase" = install ]; then
			install_failure_blockers "$_rc" "$_log"
		else
			install_add_blocker "$_phase" "$_phase failed with exit $_rc; full output: $_log" "$_fix"
		fi
		return 1
	fi
	install_progress "$_phase" done
}

install_collect_records() {
	install_records=
	_stage_list=$(stage_files "$STAGE")
	while read -r _f; do
		[ -n "$_f" ] || continue
		if [ -L "$STAGE$_f" ]; then _mode=link; else _mode=$(stat -f '%Lp' "$STAGE$_f"); fi
		install_records="$install_records$_f|$_mode
"
	done <<EOF
$_stage_list
EOF
}

install_summary() {
	_outcome=$1
	# The next steps and the notes about them come from one list, so the
	# note never depends on where a step sits in it.  Only an installed
	# install has next steps: a blocked install names its blocker and its
	# fix, and an interrupted one names how to resume it.
	install_next_list "$_outcome"
	if [ "${MK_JSON:-0}" = 1 ] || [ "${MK_JSONL:-0}" = 1 ]; then
		printf '{%s,"tool":"install","kind":"summary","outcome":"%s","blockers":[' "$(install_schema_fields)" "$_outcome"
		_i=0
		printf '%s' "$install_blockers" | while IFS='|' read -r _n _r _f; do
			_n=$(blk_unesc "$_n"); _r=$(blk_unesc "$_r"); _f=$(blk_unesc "$_f")
			[ "$_i" = 0 ] || printf ','
			printf '{"index":%s,"name":"%s","reason":"%s","fix":"%s"}' \
			    "$_i" "$(json_str "$_n")" "$(json_str "$_r")" "$(json_str "$_f")"
			_i=$((_i + 1))
		done
		printf '],"installed":['
		_i=0
		printf '%s' "$install_records" | while IFS='|' read -r _p _m; do
			[ -n "$_p" ] || continue
			[ "$_i" = 0 ] || printf ','
			printf '{"path":"%s","mode":"%s"}' "$(json_str "$_p")" "$(json_str "$_m")"
			_i=$((_i + 1))
		done
		printf '],"next":['
		if [ "$_outcome" = installed ]; then
			_i=0
			if [ -n "$install_next_cmds" ]; then
				printf '%s\n' "$install_next_cmds" | while read -r _ns; do
					[ "$_i" = 0 ] || printf ','
					printf '"%s"' "$(json_str "$_ns")"
					_i=$((_i + 1))
				done
			fi
			printf ']'
			# the steps that need a root shell: with no root tool they
			# are printed bare, so the user has to run them as root
			printf ',"requires_root_shell":['
			_i=0
			printf '%s\n' "$install_next_root" | while read -r _rx; do
				[ -n "$_rx" ] || continue
				[ "$_i" = 0 ] || printf ','
				printf '%s' "$_rx"
				_i=$((_i + 1))
			done
			printf ']'
			# the notes are English prose: they never go into "next",
			# whose entries are commands to run
			_note=$(install_next_notes)
			if [ -n "$_note" ]; then
				printf ',"note":"%s"' "$(json_str "$_note")"
			fi
			printf '}\n'
			return 0
		fi
		printf ']'
		# An interrupted install says how to resume it: one command, fit
		# to paste.  A blocked install has nothing to resume: its
		# blockers name their own fixes.
		if [ "$_outcome" = interrupted ]; then
			printf ',"resume":"%s"' "$(json_str "$(install_resume_command)")"
		fi
		printf '}\n'
		return 0
	fi
	printf '%s' "$install_blockers" | while IFS='|' read -r _n _r _f; do
		_n=$(blk_unesc "$_n"); _r=$(blk_unesc "$_r"); _f=$(blk_unesc "$_f")
		printf 'blocked %s: %s\n' "$_n" "$_r"
		[ -z "$_f" ] || printf 'fix: %s\n' "$_f"
	done
	if [ "$_outcome" = installed ]; then
		printf '%s' "$install_records" | while IFS='|' read -r _p _m; do
			[ -n "$_p" ] && printf 'installed %s %s\n' "$_p" "$_m"
		done
		install_next_root_note
		if [ -n "$install_next_cmds" ]; then
			printf '%s\n' "$install_next_cmds" | while read -r _ns; do
				printf 'next: %s\n' "$_ns"
			done
		fi
		install_next_note
		install_next_staged_note
	elif [ "$_outcome" = interrupted ]; then
		# An interrupted install says how to resume it: one command, fit
		# to paste.  A blocked install has nothing to resume: its
		# blockers name their own fixes.
		printf 'resume: %s\n' "$(install_resume_command)"
	fi
	printf 'install: %s\n' "$_outcome"
}

do_install() {
	_installing=1
	licence_run='make install'
	licence_settings=$(install_settings)
	install_blockers=
	install_records=
	install_outcome=blocked
	if [ "${MK_JSON:-0}" = 1 ] && [ "${MK_JSONL:-0}" = 1 ]; then
		printf 'make.sh: JSON=1 is ignored: JSONL=1 wins (one object per line)\n' >&2
		MK_JSON=0
	fi
	# Collection performs no writes.  In particular, an unaccepted licence or
	# an unusable platform cannot create WORK, STATEDIR or a destination file.
	collect_preflight
	install_collect_blockers
	if [ -n "$install_blockers" ]; then
		install_summary blocked
		return 1
	fi
	# One question, before any privileged step: everything that runs as root,
	# in order.  YES=1 answers it; without a terminal and without YES=1 it
	# is a blocker and nothing has been done.
	if ! _plan_pkgs=$(pkgs_needed_list); then
		install_add_blocker "$pkg_blocker_name" "$(pkg_blocker_reason "$_plan_pkgs")" "$pkg_blocker_fix"
		install_summary blocked
		return 1
	fi
	_plan=$(install_root_plan "$_plan_pkgs")
	if [ -n "$_plan" ] && ! yes_set; then
		if [ ! -t 0 ]; then
			install_add_blocker confirm "this install runs steps as root ($(printf '%s' "$_plan" | tr '\n' ';')) and there is no terminal to ask on" "run with YES=1 or on a terminal"
			install_summary blocked
			return 1
		fi
		if ! install_confirm "$_plan"; then
			install_add_blocker confirm "the root steps were not confirmed; nothing was done" "rerun on a terminal and answer yes, or add YES=1"
			install_summary blocked
			return 1
		fi
	fi
	ensure_work
	# Phase logs go in a fresh private directory made here, so a name planted
	# beforehand (a symbolic link, say) is never written through.
	for _lp in "$WORK/logs" "$WORK/logs/make-install"; do
		if [ -L "$_lp" ]; then
			install_add_blocker logs "$_lp is a symbolic link; refusing to write the phase logs through it" "remove the symbolic link"
			install_summary blocked
			return 1
		fi
		if [ ! -d "$_lp" ] && ! mkdir -m 755 -- "$_lp" 2>/dev/null; then
			install_add_blocker logs "cannot create the log directory $_lp" "make $WORK/logs writable by you"
			install_summary blocked
			return 1
		fi
	done
	if ! install_logdir=$(mktemp -d "$WORK/logs/make-install/run.XXXXXX" 2>/dev/null); then
		install_logdir=
		install_add_blocker logs "cannot create a private log directory in $WORK/logs/make-install" "make $WORK/logs writable by you"
		install_summary blocked
		return 1
	fi
	if ! install_run_phase prereqs "rerun make install after correcting the prerequisite error" \
	    sh "$repo/scripts/make.sh" _install-prereqs-auto; then
		install_summary blocked
		return 1
	fi
	collect_preflight
	install_collect_blockers remaining
	if [ -n "$install_blockers" ]; then
		install_summary blocked
		return 1
	fi
	_ok=1
	for _ko in $(module_list); do
		[ -f "$TREE/$_ko" ] || _ok=0
	done
	for _pl in $PLATFORMS; do ${_pl}_platform_built || _ok=0; done
	for _ko in vt_share nvidia_console; do
		[ -s "$WORK/build/$_ko.ko" ] || _ok=0
	done
	[ -f "$LIBOBJ/info/nvrm-info" ] || _ok=0
	[ -f "$LIBOBJ/gpusmi/gpu-smi" ] || _ok=0
	if [ "$_ok" = 1 ] && [ -f "$WORK/build/stamp" ] && [ "$(build_stamp)" = "$(cat "$WORK/build/stamp")" ]; then
		install_progress build "is current"
	else
		if ! install_run_phase build "rerun make install after correcting the build error" \
		    sh "$repo/scripts/make.sh" build; then
			install_summary blocked
			return 1
		fi
	fi
	if ! install_run_phase stage "rerun make install after correcting the staging error" \
	    sh "$repo/scripts/make.sh" _stage; then
		install_summary blocked
		return 1
	fi
	_n=$(stage_files "$STAGE" | wc -l | tr -d ' ')
	install_progress install "$_n files: modules to $DESTDIR/boot/modules, the rest under $DESTDIR$PREFIX"
	# The install step is the only one that may be cut short by a signal: this
	# process notes it, the step rolls itself back, and the outcome follows
	# what the step reports, never what was planned.
	install_signalled=0
	trap 'install_signalled=1' HUP INT TERM
	_irc=0
	if destdir_user_owned; then
		install_run_phase install "" \
		    sh "$repo/scripts/make.sh" _install-stage "$STAGE" "$DESTDIR" "$PREFIX" || _irc=1
	else
		install_run_phase install "" \
		    as_root sh "$repo/scripts/make.sh" _install-stage "$STAGE" "$DESTDIR" "$PREFIX" || _irc=1
	fi
	trap - HUP INT TERM
	if [ "$_irc" != 0 ]; then
		install_summary "$install_outcome"
		return 1
	fi
	install_collect_records
	install_summary installed
}
