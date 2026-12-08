#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# transaction.sh - what install wrote, recorded and rolled back, and the root side of the install.

# migrate_manifest DESTDIR PREFIX [user|root]: commit 23c18da kept the
# manifest in PREFIX/share/nvidia-gb10-freebsd; it is moved to STATEDIR (its
# paths are absolute, only its own line changes), so deinstall and a reinstall
# still know the files that install wrote.  A root migration trusts only a
# root-owned manifest below root-owned, non-link directories, and every mode
# copies only paths install could have written.
migrate_manifest() {
	_d=$1
	_mp=${2:-/usr/local}
	_mode=${3:-root}
	_old=$_d$_mp/share/$name/installed.manifest
	_man=$_d$STATEDIR/installed.manifest
	[ -f "$_old" ] && [ ! -L "$_old" ] || return 0
	[ ! -e "$_man" ] && [ ! -L "$_man" ] || return 0
	if ! safe_parents "$_d" "$STATEDIR/installed.manifest" "$_mode"; then
		note "not migrating $_old: a destination directory is a symbolic link or not root's"
		return 1
	fi
	if [ "$_mode" = root ]; then
		if ! safe_parents "$_d" "$_mp/share/$name/installed.manifest" root \
		    || [ "$(stat -f '%u' "$_old")" != 0 ]; then
			note "not migrating $_old: not root's"
			return 1
		fi
	fi
	mkdir -p -- "$_d$STATEDIR"
	: > "$_man"
	printf '@prefix %s\n' "$_mp" >> "$_man"
	while read -r _f _rest; do
		[ -n "$_f" ] || continue
		case $_f in @*) continue ;; esac
		if [ "$_f" = "$_mp/share/$name/installed.manifest" ] || [ "$_f" = "$STATEDIR/installed.manifest" ]; then
			printf '%s%s%s\n' "$STATEDIR/installed.manifest" "${_rest:+ }" "$_rest" >> "$_man"
		elif [ "$_rest" = dir ]; then
			# Recreate only the directory records needed below; never copy
			# a directory path from an untrusted manifest verbatim.
			continue
		elif allowed_path "$_f" "$_mp"; then
			printf '%s%s%s\n' "$_f" "${_rest:+ }" "$_rest" >> "$_man"
		else
			note "refusing manifest path $_f: not a file make install writes"
		fi
	done < "$_old"
	# Preserve cleanup of directories an earlier install created, but only
	# when they are parents of an authorized path retained above.
	awk '$1 !~ /^@/ && $2 != "dir" { print $1 }' "$_man" | while read -r _f; do
		_dir=$(dirname -- "$_f")
		while [ "$_dir" != / ]; do
			if awk -v d="$_dir" '$1 == d && $2 == "dir" { found = 1 } END { exit !found }' "$_old"; then
				printf '%s dir\n' "$_dir"
			fi
			_dir=$(dirname -- "$_dir")
		done
	done | awk '!seen[$0]++' >> "$_man"
	printf '%s dir\n' "$STATEDIR" >> "$_man"
	rm -f -- "$_old"
	rmdir -- "$(dirname -- "$_old")" 2>/dev/null || true
	note "moved the manifest of an earlier install from $_old to $_man"
}

# Transaction backups hold the original bytes, modes and link targets of
# every path this install can replace or remove.  The manifest and an old-place
# manifest are included, as is linker.hints (kldxref rewrites it last).
txn_backup() {
	_tb_path=$1
	if awk -v p="$_tb_path" '$3 == p { found = 1 } END { exit !found }' "$_txn_records"; then
		return 0
	fi
	_tb_dest=$_txn_root$_tb_path
	_tb_kind=absent
	if [ -L "$_tb_dest" ]; then
		_tb_kind=link
		readlink "$_tb_dest" > "$_txn_dir/$_txn_n.target" || die "cannot save the link at $_tb_dest"
	elif [ -e "$_tb_dest" ]; then
		[ -f "$_tb_dest" ] || die "refusing to replace $_tb_dest: not a file or symbolic link"
		_tb_kind=file
		cp -p -- "$_tb_dest" "$_txn_dir/$_txn_n.file" || die "cannot back up $_tb_dest"
	fi
	printf '%s %s %s\n' "$_txn_n" "$_tb_kind" "$_tb_path" >> "$_txn_records"
	_txn_n=$((_txn_n + 1))
}

# txn_state PATH: what PATH holds now, as one line: "A" nothing, "F:SHA256" a
# file, "L:TARGET" a symbolic link, "O" anything else, "U" unknown.  A failed
# read is never an empty hash or target: unknown must not compare as a match.
txn_state() {
	_ts=
	if [ -L "$1" ]; then
		if _ts=$(readlink "$1") && [ -n "$_ts" ]; then
			printf 'L:%s\n' "$_ts"
		else
			printf 'U\n'
		fi
	elif [ -f "$1" ]; then
		if _ts=$(sha256 -q "$1") && [ -n "$_ts" ]; then
			printf 'F:%s\n' "$_ts"
		else
			printf 'U\n'
		fi
	elif [ -e "$1" ]; then
		printf 'O\n'
	else
		printf 'A\n'
	fi
}

# txn_intend PATH STATE: record, before it is written, what this install is
# about to leave at PATH.  The rollback touches a path only when it holds
# its original state or one of these; anything else was changed by another
# process and is left alone and reported.
txn_intend() {
	printf '%s %s\n' "$1" "$2" >> "$_txn_intents"
}

# txn_orig_state N KIND: the state txn_backup saved as backup N, or U when
# the saved bytes or target cannot be read.  Only the explicit absent kind is A.
txn_orig_state() {
	_tos=
	case $2 in
	file)
		if _tos=$(sha256 -q "$_txn_dir/$1.file") && [ -n "$_tos" ]; then
			printf 'F:%s\n' "$_tos"
		else
			printf 'U\n'
		fi
		;;
	link)
		if _tos=$(cat "$_txn_dir/$1.target") && [ -n "$_tos" ]; then
			printf 'L:%s\n' "$_tos"
		else
			printf 'U\n'
		fi
		;;
	absent) printf 'A\n' ;;
	*) printf 'U\n' ;;
	esac
}

# txn_signal NUMBER: a signal during the install.  The exit status (128 plus
# the number) is how make install learns it was interrupted; the EXIT trap
# then rolls back.
txn_signal() {
	# While a temporary name is being created and recorded (_txn_defer=1) the
	# signal is only noted; the install step acts on it once the record is
	# written, so a rollback always knows the file this run created.
	if [ "${_txn_defer:-0}" = 1 ]; then
		_txn_pending=$((128 + $1))
		return 0
	fi
	exit $((128 + $1))
}

# txn_created PATH: record PATH as a path this run has just created (backup
# kind "absent"), without looking at it: txn_backup would see the file this
# run made and save it as an original.  Called only after the exclusive create
# of PATH succeeded.
txn_created() {
	printf '%s absent %s\n' "$_txn_n" "$1" >> "$_txn_records"
	_txn_n=$((_txn_n + 1))
}

# txn_rollback_fail PATH WHY [HINT]: a path the rollback left as it found it.
# The reason is never replaced: under a DESTDIR the kldxref advice for
# linker.hints names the staged boot/modules (_txn_root is empty for a live
# install), and is added to the real cause.
txn_rollback_fail() {
	_trf_why=$2
	if [ "$1" = /boot/modules/linker.hints ] && [ "${_txn_hints:-0}" = 1 ]; then
		_trf_why="$_trf_why; kldxref $_txn_root/boot/modules needs to run"
	fi
	[ -z "${3:-}" ] || _trf_why="$_trf_why; $3"
	printf 'rollback-failed %s: %s\n' "$1" "$_trf_why"
	_txn_failed=1
}

# sh_quote WORD: WORD as one single-quoted shell word, whatever it holds.
sh_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# txn_keep_hint N KIND DEST: where the original of backup N is kept and how to
# put it back by hand; every path is quoted so the command can be pasted.
# Nothing for a path that did not exist.
txn_keep_hint() {
	_kh_q=$(sh_quote "$_txn_dir/$1.file")
	_kh_t=$(sh_quote "$_txn_dir/$1.target")
	_kh_d=$(sh_quote "$3")
	case $2 in
	file) printf 'the original is kept at %s; restore it by hand with: cp -p %s %s' "$_kh_q" "$_kh_q" "$_kh_d" ;;
	link) printf 'the original link target is kept in %s; restore it by hand with: ln -sfh "$(cat %s)" %s' "$_kh_t" "$_kh_t" "$_kh_d" ;;
	esac
}

# txn_put_back N KIND ORIG DEST: put the original of backup N at DEST without
# following a link at DEST and without touching DEST until the private copy of
# the original has been verified.  Prints the reason and fails when it cannot;
# a private restore file it cannot remove is named in that reason.
txn_put_back() {
	_tpb_n=$1
	_tpb_kind=$2
	_tpb_orig=$3
	_tpb_dest=$4
	if [ -d "$_tpb_dest" ] && [ ! -L "$_tpb_dest" ]; then
		printf 'the path is a directory now'
		return 1
	fi
	_tpb_tmp=$(mktemp "$_tpb_dest.rollback.XXXXXX" 2>/dev/null) || {
		printf 'could not create a private restore file'
		return 1
	}
	case $_tpb_kind in
	file) cp -p -- "$_txn_dir/$_tpb_n.file" "$_tpb_tmp" 2>/dev/null ;;
	link)
		_tpb_target=$(cat "$_txn_dir/$_tpb_n.target" 2>/dev/null) && [ -n "$_tpb_target" ] \
		    && ln -sf -- "$_tpb_target" "$_tpb_tmp" 2>/dev/null
		;;
	esac
	_tpb_rc=$?
	if [ "$_tpb_rc" != 0 ] || [ "$(txn_state "$_tpb_tmp")" != "$_tpb_orig" ]; then
		printf 'the private copy of the original did not verify'
		txn_put_back_clean
		return 1
	fi
	# -h: a link at DEST is replaced, never followed into its target.
	if ! mv -f -h -- "$_tpb_tmp" "$_tpb_dest" 2>/dev/null; then
		printf 'could not put the original back'
		txn_put_back_clean
		return 1
	fi
}
# txn_put_back_clean: remove the private restore file; say so when it stays.
txn_put_back_clean() {
	rm -f -- "$_tpb_tmp" 2>/dev/null && [ ! -e "$_tpb_tmp" ] && [ ! -L "$_tpb_tmp" ] \
	    || printf '; the private restore file %s is left' "$_tpb_tmp"
}

# EXIT is deliberate: die, an interrupted copy, a failed install(1), and a
# failed kldxref all take the same restoration path.  Restoration is best
# effort after an I/O error, but every path is attempted and the original
# failure status is retained.  A path is removed or restored only while it
# still holds what this run wrote (or its original, or a partial write of one
# of this run's own temporary files); otherwise it is left and printed as
# "rollback-failed PATH: WHY".  An original or its backup is never deleted
# before its restore is verified: when any path fails, the backups are kept,
# named, and the way to restore by hand is printed.  The last line says
# "rollback: restored" only when every path was put back.
txn_exit() {
	_txn_rc=$?
	trap '' HUP INT TERM
	trap - EXIT
	if [ "${_txn_active:-0}" = 1 ]; then
		[ "$_txn_rc" != 0 ] || _txn_rc=1
		_txn_failed=0
		note "install: failed; restoring every replaced file and removing new files"
		if [ -n "$_txn_records" ] && [ -f "$_txn_records" ]; then
			while read -r _tb_n _tb_kind _tb_path; do
				[ -n "$_tb_path" ] || continue
				_tb_dest=$_txn_root$_tb_path
				_tb_hint=$(txn_keep_hint "$_tb_n" "$_tb_kind" "$_tb_dest")
				case $_tb_kind in
				file|link|absent) ;;
				*)
					txn_rollback_fail "$_tb_path" "not restored: the backup record has an unknown kind: $_tb_kind"
					continue
					;;
				esac
				_tb_cur=$(txn_state "$_tb_dest")
				_tb_orig=$(txn_orig_state "$_tb_n" "$_tb_kind")
				if [ "$_tb_cur" = U ] || [ "$_tb_orig" = U ]; then
					txn_rollback_fail "$_tb_path" "not restored: its current or original state is unknown" "$_tb_hint"
					continue
				fi
				if [ "$_tb_cur" = "$_tb_orig" ]; then
					continue
				fi
				# Only a state this run recorded as its own write is ours.  An
				# unknown or unrecorded state, including a missing link, is
				# another process's change: never restored over.
				_tb_may_restore=0
				if grep -qxF -- "$_tb_path $_tb_cur" "$_txn_intents" 2>/dev/null; then
					_tb_may_restore=1
				elif [ "$_tb_kind" = absent ] && [ "${_tb_cur%%:*}" = F ] \
				    && grep -qxF -- "$_tb_path W" "$_txn_intents" 2>/dev/null; then
					# A temporary file this run created; an interrupted or failed
					# install(1) left it partly written.
					_tb_may_restore=1
				fi
				if [ "$_tb_may_restore" = 0 ]; then
					txn_rollback_fail "$_tb_path" "not restored: changed by another process since this install wrote it" "$_tb_hint"
					continue
				fi
				_tb_why=
				case $_tb_kind in
				absent)
					rm -f -- "$_tb_dest" 2>/dev/null || _tb_why="could not remove it"
					;;
				*)
					_tb_why=$(txn_put_back "$_tb_n" "$_tb_kind" "$_tb_orig" "$_tb_dest") || :
					;;
				esac
				if [ -n "$_tb_why" ]; then
					txn_rollback_fail "$_tb_path" "not restored: $_tb_why" "$_tb_hint"
					continue
				fi
				_tb_after=$(txn_state "$_tb_dest")
				if [ "$_tb_after" = U ]; then
					txn_rollback_fail "$_tb_path" "not restored: its state is unknown after the restore" "$_tb_hint"
				elif [ "$_tb_after" != "$_tb_orig" ]; then
					txn_rollback_fail "$_tb_path" "not restored: verification after the restore failed" "$_tb_hint"
				fi
			done < "$_txn_records"
		fi
		# The transaction lives below STATEDIR.  Remove it after the backups
		# have been used but before the new directories, or STATEDIR and its
		# new parents cannot be empty when their turn comes.  When any path
		# was not restored the backups are the only copy of its original:
		# keep them.  A failed removal is reported, never hidden by "restored".
		_txn_kept=0
		if [ "$_txn_failed" = 1 ]; then
			[ -z "$_w" ] || _txn_kept=1
			[ -z "$_w" ] || printf 'rollback: the original copies are kept in %s (one per path above); nothing in it is deleted\n' "$_txn_dir"
		elif [ -n "$_w" ] && { [ -e "$_w" ] || [ -L "$_w" ]; }; then
			if ! rm -rf -- "$_w" 2>/dev/null || [ -e "$_w" ] || [ -L "$_w" ]; then
				txn_rollback_fail "$_w" "could not remove the private transaction directory"
			fi
		fi
		_sorted_dirs=$(printf '%s\n' "$_newdirs" | awk 'NF' | sort -ru)
		while read -r _dir; do
			[ -n "$_dir" ] || continue
			[ -e "$_txn_root$_dir" ] || [ -L "$_txn_root$_dir" ] || continue
			# a directory holding the kept backups stays
			if [ "$_txn_kept" = 1 ]; then
				case $_w/ in
				"$_txn_root$_dir"/*) continue ;;
				esac
			fi
			rmdir -- "$_txn_root$_dir" 2>/dev/null \
			    || txn_rollback_fail "$_dir" "not removed: could not remove the directory this install created"
		done <<EOF
$_sorted_dirs
EOF
		[ "$_txn_failed" = 1 ] || printf 'rollback: restored\n'
	fi
	exit "$_txn_rc"
}

# install_stage STAGE DESTDIR PREFIX [user]
# Copy STAGE onto DESTDIR.  The stage (owned by the building user) is first
# copied with tar(1), which never follows a symbolic link, into a private
# directory created here, and everything is read from that copy, so the
# user cannot swap a file between the checks and the copy.  Every staged
# path must be in the fixed set allowed_path names, and every directory on
# the way must be a real directory (root-owned for a root install).  A file
# is replaced only when the manifest lists it AND it still holds what was
# written.  The manifest gets pending lines (with the sha256 about to be
# written) before the copy, so an interrupted install or upgrade can be
# rerun and deinstalled; at the end it is rewritten from the files on disk,
# and files of the previous install that this stage no longer has are
# removed when they are still ours.  With "user" (a non-root DESTDIR run)
# the files keep this user as owner.
install_stage() {
	_installing=1
	_src=$1
	_d=$2
	_pfx=$3
	_mode=${4:-root}
	# The allow-list reads the DESTDIR to know whether somebody else's
	# drm.ko is in the way, so it has to be the one being installed into.
	DESTDIR=$_d
	_own="-o root -g wheel"
	[ "$_mode" = user ] && _own=
	_man=$_d$STATEDIR/installed.manifest
	if [ "$_mode" = root ] && [ -n "$_d" ]; then
		[ "$(stat -f '%u' "$_d")" = 0 ] || die "refusing DESTDIR $_d as root: not owned by root"
	fi
	safe_parents "$_d" "$STATEDIR/x" "$_mode" || die "refusing $_d$STATEDIR: a directory on the way is a symbolic link or not root's"
	_manifest_pfx=$_pfx
	if [ -e "$_man" ] || [ -L "$_man" ]; then
		[ ! -L "$_man" ] || die "refusing $_man: symbolic link"
		_recorded=$(awk '$1 == "@prefix" { print $2; exit }' "$_man")
		[ -z "$_recorded" ] || _manifest_pfx=$_recorded
		[ "$_manifest_pfx" = "$_pfx" ] \
		    || die "install: PREFIX $_pfx differs from the recorded $_manifest_pfx; make deinstall PREFIX=$_manifest_pfx first"
	fi
	_newdirs=
	_dir=$STATEDIR
	while [ "$_dir" != / ] && [ ! -d "$_d$_dir" ]; do
		_newdirs="$_dir
$_newdirs"
		_dir=$(dirname -- "$_dir")
	done
	# The rollback is armed before anything is created, so a failure at any
	# later point (including making the private directory) cannot leak it.
	_w=
	_txn_root=$_d
	_txn_dir=
	_txn_records=
	_txn_intents=
	_txn_hints=0
	_txn_defer=0
	_txn_pending=0
	_txn_n=0
	_txn_active=1
	trap txn_exit EXIT
	trap 'txn_signal 1' HUP
	trap 'txn_signal 2' INT
	trap 'txn_signal 15' TERM
	mkdir -p -- "$_d$STATEDIR"
	_w=$(mktemp -d "$_d$STATEDIR/.install.XXXXXX") || die "cannot create a private directory in $_d$STATEDIR"
	_txn_dir=$_w/backups
	_txn_records=$_w/backup.list
	_txn_intents=$_w/intents
	mkdir -- "$_txn_dir"
	: > "$_txn_records"
	: > "$_txn_intents"
	# Save manifests before migration, which is itself rolled back if any
	# later validation or copy fails.
	txn_backup "$STATEDIR/installed.manifest"
	_old_manifest=$_pfx/share/$name/installed.manifest
	if [ -f "$_d$_old_manifest" ] && [ ! -L "$_d$_old_manifest" ]; then
		txn_backup "$_old_manifest"
	fi
	txn_backup /boot/modules/linker.hints
	migrate_manifest "$_d" "$_pfx" "$_mode" \
	    || die "install: migration refused; remove the planted file or check its owner"
	# migration wrote the new manifest and removed the old-place one
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man")"
	txn_intend "$_old_manifest" "$(txn_state "$_d$_old_manifest")"
	_s=$_w/stage
	mkdir -- "$_s"
	tar -C "$_src" -cf - . | tar -C "$_s" -xpf - || die "cannot copy the stage"
	stage_files "$_s" > "$_w/list"
	[ -s "$_w/list" ] || die "the stage $_src is empty"
	_prev=$_w/prev
	: > "$_prev"
	if [ -f "$_man" ]; then
		[ ! -L "$_man" ] || die "refusing $_man: symbolic link"
		cp -- "$_man" "$_prev"
	fi
	while read -r _f; do
		path_ok "$_f" && allowed_path "$_f" "$_pfx" || die "refusing staged path $_f: not a file make install writes"
		if [ -L "$_s$_f" ]; then
			case $(readlink "$_s$_f") in
			''|*/*|*[!A-Za-z0-9._-]*) die "refusing staged link $_f -> $(readlink "$_s$_f")" ;;
			esac
		fi
		safe_parents "$_d" "$_f" "$_mode" || die "refusing $_d$_f: a directory on the way is a symbolic link or not root's"
		if [ -e "$_d$_f" ] || [ -L "$_d$_f" ]; then
			awk -v p="$_f" '$1 == p' "$_prev" | grep -q . || die "refusing to replace $_d$_f: make install did not write it"
			still_ours "$_d" "$_prev" "$_f" || die "refusing to replace $_d$_f: it changed since make install wrote it"
		fi
		txn_backup "$_f"
	done < "$_w/list"
	# Save files which a smaller stage would remove before creating anything.
	_stale=$(awk '$1 !~ /^@/ && $2 != "dir" { print $1 }' "$_prev" | sort -u)
	while read -r _f; do
		[ -n "$_f" ] || continue
		[ "$_f" = "$STATEDIR/installed.manifest" ] && continue
		grep -qxF -- "$_f" "$_w/list" && continue
		path_ok "$_f" && allowed_path "$_f" "$_manifest_pfx" && safe_parents "$_d" "$_f" "$_mode" || continue
		txn_backup "$_f"
	done <<EOF
$_stale
EOF
	# Directories this install creates are recorded ("path dir").
	while read -r _f; do
		_dir=$(dirname -- "$_f")
		while [ "$_dir" != / ] && [ ! -d "$_d$_dir" ]; do
			_newdirs="$_newdirs
$_dir"
			_dir=$(dirname -- "$_dir")
		done
		mkdir -p -- "$(dirname -- "$_d$_f")"
	done < "$_w/list"
	# Pending manifest: the previous lines plus a pending line (with the
	# sha256 or link target about to be written) for every staged path.
	{
		printf '@prefix %s\n' "$_pfx"
		cat "$_prev"
		while read -r _f; do
			pending_line "$_s" "$_f"
		done < "$_w/list"
		printf '%s\n' "$_newdirs" | awk 'NF { print $0 " dir" }'
	} | awk '!seen[$0]++' > "$_man.new"
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man.new")"
	mv -f -- "$_man.new" "$_man"
	_install=$(mk_hook GB10_TEST_INSTALL /usr/bin/install "$_d") || die "install: refused the install test hook"
	_ln=$(mk_hook GB10_TEST_LN /bin/ln "$_d") || die "install: refused the ln test hook"
	_mktemp=$(mk_hook GB10_TEST_MKTEMP /usr/bin/mktemp "$_d") || die "install: refused the mktemp test hook"
	while read -r _f; do
		# Every file is written to a temporary neighbour and moved into place,
		# so the path itself is replaced atomically and is never absent.  The
		# name is chosen first (mktemp -u, which creates nothing), then
		# created exclusively (set -C for a file, ln -s for a link).  Only
		# after this run's own create succeeded is the neighbour recorded as
		# this run's write: "W" (any content found there at rollback is this
		# run's partial write) for a file, the exact link state for a link.
		# A create that fails because another file holds the name leaves that
		# file untouched, unrecorded, and another name is tried.  A signal
		# between the create and the record is held until the record is
		# written (txn_signal).
		_tries=0
		_tmp=
		_lt=
		[ ! -L "$_s$_f" ] || _lt=$(readlink "$_s$_f")
		while [ -z "$_tmp" ]; do
			_tries=$((_tries + 1))
			[ "$_tries" -le 10 ] || die "install: no free temporary name next to $_d$_f after 10 tries"
			_cand=$("$_mktemp" -u "$_d$_f.new.XXXXXX") || die "install: cannot choose a temporary name next to $_d$_f"
			_txn_defer=1
			if [ -n "$_lt" ]; then
				"$_ln" -s -- "$_lt" "$_cand" 2>/dev/null && _created=1 || _created=0
			else
				( set -C; : > "$_cand" ) 2>/dev/null && _created=1 || _created=0
			fi
			if [ "$_created" = 1 ]; then
				txn_created "${_cand#"$_d"}"
				if [ -n "$_lt" ]; then
					txn_intend "${_cand#"$_d"}" "L:$_lt"
				else
					txn_intend "${_cand#"$_d"}" W
				fi
				_tmp=$_cand
			fi
			_txn_defer=0
			[ "$_txn_pending" = 0 ] || exit "$_txn_pending"
			if [ "$_created" = 0 ]; then
				# a taken name is tried again; any other failure is final
				[ -e "$_cand" ] || [ -L "$_cand" ] \
				    || die "install: cannot create a temporary file next to $_d$_f"
			fi
		done
		if [ -z "$_lt" ]; then
			# shellcheck disable=SC2086
			"$_install" $_own -m "$(stat -f '%Lp' "$_s$_f")" -- "$_s$_f" "$_tmp" \
			    || die "install: cannot write $_d$_f"
		fi
		txn_intend "$_f" "$(txn_state "$_s$_f")"
		mv -f -h -- "$_tmp" "$_d$_f" || die "install: cannot replace $_d$_f"
	done < "$_w/list"
	# Files of the previous install that this stage no longer has.
	while read -r _f; do
		[ -n "$_f" ] || continue
		[ "$_f" = "$STATEDIR/installed.manifest" ] && continue
		grep -qxF -- "$_f" "$_w/list" && continue
		if ! path_ok "$_f"; then
			note "install: refusing manifest path $_f"
			continue
		fi
		if ! allowed_path "$_f" "$_manifest_pfx"; then
			note "install: refusing manifest path $_f: not a file make install writes"
			continue
		fi
		safe_parents "$_d" "$_f" "$_mode" || continue
		if still_ours "$_d" "$_prev" "$_f"; then
			txn_intend "$_f" A
			rm -f -- "$_d$_f" || die "install: cannot remove the obsolete $_d$_f"
		fi
	done <<EOF
$_stale
EOF
	{
		printf '@prefix %s\n' "$_pfx"
		while read -r _f; do
			manifest_line "$_d" "$_f"
		done < "$_w/list"
		printf '%s 444 %s -\n' "$STATEDIR/installed.manifest" "$(stat -f '%Su:%Sg' "$_d$STATEDIR")"
		awk '$2 == "dir"' "$_prev"
		printf '%s\n' "$_newdirs" | awk 'NF { print $0 " dir" }'
	} | awk '!seen[$0]++' > "$_man.new"
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man.new")"
	mv -f -- "$_man.new" "$_man"
	chmod 444 "$_man"
	# kldxref refreshes linker.hints; in a DESTDIR its failure (for example
	# a staging tree without other modules) is reported, not fatal.  A live
	# kldxref failure is an install failure and therefore rolls back too.
	_kldxref=$(mk_hook GB10_TEST_KLDXREF /usr/sbin/kldxref "$_d") || die "install: refused the kldxref test hook"
	_txn_hints=1
	if [ -z "$_d" ]; then
		if "$_kldxref" /boot/modules; then
			# Only a state observed after a successful kldxref is a write of
			# this run.  A failure or interrupt never adopts whatever it finds.
			txn_intend /boot/modules/linker.hints "$(txn_state "$_d/boot/modules/linker.hints")"
		else
			die "install: kldxref /boot/modules failed"
		fi
	else
		if "$_kldxref" "$_d/boot/modules"; then
			txn_intend /boot/modules/linker.hints "$(txn_state "$_d/boot/modules/linker.hints")"
		else
			note "kldxref $_d/boot/modules failed (DESTDIR staging)"
		fi
	fi
	_txn_hints=0
	_txn_active=0
	trap - EXIT HUP INT TERM
	rm -rf -- "$_w"
}
