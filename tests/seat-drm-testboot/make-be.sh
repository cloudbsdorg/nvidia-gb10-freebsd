#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make-be.sh - assemble the one-shot test boot environment for the
# seat check on the DRM path (nvidia(4) "The DRM path").
#
# Usage: make-be.sh -b BASE_BE [-D YYYYMMDD] [-n SEQ] [-m MODDIR] [-u UVM_KO]
#                   [-V COMMIT] [--dry-run] [--activate]
#   -b BASE_BE  the boot environment to clone (required).  The clone's kld_list
#               (what rc's kld script loads) gets the three modules of the
#               stack appended, by their path under /boot/modules.nvtest;
#               whatever the base loads stays.
#   -D DATE     UTC date for the name (default: today)
#   -n SEQ      sequence number for the name (default 1)
#   -m MODDIR   directory holding the built nvidia.ko, nvidia-modeset.ko and
#               nvidia-drm.ko (default $GB10_WORK/testboot-seat-drm/mods, each in
#               its own subdirectory: the staging directory, not a build tree)
#   -u UVM_KO   a nvidia-uvm.ko to put in the BE for the CUDA smoke row
#   -V COMMIT   at least 7 hex digits of the commit this kit comes from.  A kit that boots is built
#               from `git archive COMMIT` extracted into a fresh directory (its KIT-COMMIT file then
#               carries the commit) or from a clean git work tree (its HEAD).  -V is optional and is
#               checked against that commit: a different one is refused.  A kit with neither is
#               refused.  The commit is recorded in the BE and in the run's results (row kit-version).
#   --dry-run   print every command and change nothing
#   --activate  finish with `bectl activate -t`.  Without it the BE is left
#               unactivated until the operator arms it.
#
# The BE is named nvidia-seat-drm-test-<date>-<n>.  Everything that
# differs from the base BE goes into the clone only; the running system is
# not touched.  No module is loaded or unloaded and nothing is rebooted.
# The clone must contain the configured local seat_drm_testboot_user (default
# gpu-test), an unprivileged member of video. The in-tree runner and its
# dependencies are staged under /usr/local/share/seat-drm. Set
# seat_drm_testboot_work to a work directory visible in the clone with prepared
# headers (or extracted sources). A custom seat_drm_testboot_runscript must
# already be present in the clone.
#
# Environment: GB10_WORK (default $HOME/work/gb10), BECTL (default bectl), SEATDRM_MNT (the mount point of
# the clone, default $GB10_WORK/tmp/<BE name>.mnt).  Test hooks, honoured only with GB10_TEST_HOOKS=1:
# TESTBOOT_CHROOT (replaces chroot) and SEATDRM_ALLOW_DIRTY=1 (skips the committed-kit checks).

set -eu

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

KITDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$KITDIR/../.." && pwd)
KIT_FILES="tests/seat-drm-testboot/make-be.sh tests/seat-drm-testboot/seat_drm_testboot
tests/seat-drm-testboot/summarize.sh tests/seat-drm-testboot/bare-shutdown-check.sh tests/seat-drm-testboot/KIT-COMMIT"
RUNNER_ROOT=/usr/local/share/seat-drm
DEFAULT_RUNNER=$RUNNER_ROOT/tests/seat-drm-host/run.sh
RUNNER_FILES="SOURCES scripts/lib.sh tests/patch_lib.sh
patches/freebsd/display/02-modeset-os-layer.diff tests/seat-display-write-host/display_write_probe.c
tests/seat-drm-host/run.sh tests/seat-drm-host/checks.sh tests/seat-drm-host/sources.sh tests/seat-drm-host/drm_seat_probe.c"
WORK=${GB10_WORK:-$HOME/work/gb10}
BECTL=${BECTL:-bectl}
BASE=
DATE=$(date -u +%Y%m%d)
SEQ=1
MODDIR=$WORK/testboot-seat-drm/mods
UVMKO=
COMMIT=
DRY=0
ACTIVATE=0

need() {
	[ "$2" -ge 2 ] || { echo "make-be.sh: $1 needs a value" >&2; usage; }
}

usage() {
	sed -n '5,/^# Environment/p' "$0" | sed 's/^# \{0,1\}//' >&2
	exit 2
}

while [ $# -gt 0 ]; do
	case $1 in
	-b) need "$1" "$#"; BASE=$2; shift 2 ;;
	-D) need "$1" "$#"; DATE=$2; shift 2 ;;
	-n) need "$1" "$#"; SEQ=$2; shift 2 ;;
	-m) need "$1" "$#"; MODDIR=$2; shift 2 ;;
	-u) need "$1" "$#"; UVMKO=$2; shift 2 ;;
	-V) need "$1" "$#"; COMMIT=$2; shift 2 ;;
	--dry-run) DRY=1; shift ;;
	--activate) ACTIVATE=1; shift ;;
	-h | --help) usage ;;
	*) echo "make-be.sh: unknown argument: $1" >&2; usage ;;
	esac
done

[ -n "$BASE" ] || { echo "make-be.sh: -b BASE_BE is required" >&2; usage; }
COMMIT=$(printf '%s' "$COMMIT" | tr 'A-F' 'a-f')
case $COMMIT in
'') ;;
*[!0-9a-f]*) echo "make-be.sh: -V takes a hex commit id" >&2; exit 2 ;;
*) [ ${#COMMIT} -ge 7 ] || { echo "make-be.sh: -V needs at least 7 hex digits of the commit" >&2; exit 2; } ;;
esac
# The kit must come from a committed state: a clean git work tree (its HEAD), or the extraction of
# `git archive <commit>` (its KIT-COMMIT file carries the commit through export-subst).  -V, when given,
# must agree with the commit that is found (HEAD, or the one KIT-COMMIT names: KIT-COMMIT is a record, not a proof of content).
ARCHIVE_SHA=
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY GIT_COMMON_DIR	# git must look at the kit, not at a repository the environment names
if [ -f "$KITDIR/KIT-COMMIT" ]; then
	_k=$(tr -d ' \n' < "$KITDIR/KIT-COMMIT")
	case $_k in *[!0-9a-f]* | '') ;; *) [ ${#_k} -eq 40 ] && ARCHIVE_SHA=$_k ;; esac
fi
same_commit() {	# same_commit PREFIX FULL
	case $2 in "$1"*) return 0 ;; esac
	return 1
}
if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ "${SEATDRM_ALLOW_DIRTY:-0}" = 1 ]; then
	# a test hook: whatever -V says, the value is marked, so the row never looks like a checked build
	COMMIT=unchecked-${COMMIT:-dirty-allowed}
else
	# Where is the kit?  A repository around it is found by looking for .git upward (not by asking git, which
	# also answers "no" for a repository it will not read), and make-be.sh itself must be tracked by it: a kit whose
	# make-be.sh a work tree tracks is a work tree kit, whatever its KIT-COMMIT says.
	_repo=0; _d=$KITDIR
	while :; do
		[ -e "$_d/.git" ] && { _repo=1; break; }
		[ "$_d" = / ] && break
		_d=$(dirname -- "$_d")
	done
	_trk=none
	if [ "$_repo" -eq 1 ]; then
		git -C "$KITDIR" rev-parse --git-dir > /dev/null 2>&1 || {
			echo "make-be.sh: the kit is inside a git repository that git cannot read here (ownership? run as the owner); build from git archive of the reviewed commit" >&2
			exit 2
		}
		_rc=0; git -C "$KITDIR" ls-files --error-unmatch -- make-be.sh > /dev/null 2>&1 || _rc=$?
		case $_rc in
		0) _trk=yes ;;
		1) _trk=no ;;
		*) echo "make-be.sh: git could not say whether make-be.sh is tracked (exit $_rc)" >&2; exit 2 ;;
		esac
	fi
	if [ "$_trk" != yes ] && [ -n "$ARCHIVE_SHA" ]; then
		# an extraction of git archive (its KIT-COMMIT is expanded), also inside some other work tree
		if [ -n "$COMMIT" ] && ! same_commit "$COMMIT" "$ARCHIVE_SHA"; then
			echo "make-be.sh: -V $COMMIT is not the commit this kit was archived from ($ARCHIVE_SHA)" >&2
			exit 2
		fi
		COMMIT=$ARCHIVE_SHA
	elif [ "$_repo" -eq 1 ]; then
		# every file of the kit that is installed must be tracked: an untracked or ignored kit inside somebody
		# else's repository is not a committed kit
		for _kf in $KIT_FILES $RUNNER_FILES; do
			git -C "$REPO" ls-files --error-unmatch -- "$_kf" > /dev/null 2>&1 || {
				echo "make-be.sh: $_kf is not tracked by the git repository around it; build from git archive of the reviewed commit" >&2
				exit 2
			}
		done
		# the content of each installed file is compared with the committed one: assume-unchanged, skip-worktree, ignore
		# rules and status settings cannot hide a difference from git hash-object
		for _kf in $KIT_FILES $RUNNER_FILES; do
			[ "$(git -C "$REPO" hash-object -- "$_kf" 2>/dev/null)" = "$(git -C "$REPO" rev-parse "HEAD:$_kf" 2>/dev/null)" ] || {
				echo "make-be.sh: $_kf differs from the committed one (uncommitted changes); build from git archive of the reviewed commit extracted into a fresh directory" >&2
				exit 2
			}
		done
		if [ -n "$(git -C "$KITDIR" status --porcelain 2>/dev/null)" ]; then
			echo "make-be.sh: the work tree of this kit has uncommitted changes; build from git archive of the reviewed commit extracted into a fresh directory" >&2
			exit 2
		fi
		_head=$(git -C "$KITDIR" rev-parse HEAD)
		if [ -n "$COMMIT" ] && ! same_commit "$COMMIT" "$_head"; then
			echo "make-be.sh: -V $COMMIT is not the commit of this work tree ($_head)" >&2
			exit 2
		fi
		COMMIT=$_head
	else
		echo "make-be.sh: this kit is neither in a git work tree nor from git archive (no expanded KIT-COMMIT), so its commit cannot be checked: run git archive <commit> | tar -x -C <new directory> and use the make-be.sh there" >&2
		exit 2
	fi
fi
case $DATE in
[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]) ;;
*) echo "make-be.sh: -D must be YYYYMMDD" >&2; exit 2 ;;
esac
case $SEQ in
'' | *[!0-9]*) echo "make-be.sh: -n must be a number" >&2; exit 2 ;;
esac
case $BASE in
*[!A-Za-z0-9._-]* | -*) echo "make-be.sh: unusable base BE name" >&2; exit 2 ;;
esac

BE=nvidia-seat-drm-test-$DATE-$SEQ
[ "$BASE" != "$BE" ] || { echo "make-be.sh: the base boot environment is the target name: $BE would be cloned onto itself and a failure would remove the base" >&2; exit 2; }
MNT=${SEATDRM_MNT:-$WORK/tmp/$BE.mnt}

run() {
	echo "+ $*"
	[ "$DRY" -eq 1 ] || "$@"
}

modules="nvidia/nvidia.ko nvidia-modeset/nvidia-modeset.ko nvidia-drm/nvidia-drm.ko"
for m in $modules; do
	[ "$DRY" -eq 1 ] || [ -f "$MODDIR/$m" ] || { echo "make-be.sh: missing $MODDIR/$m" >&2; exit 1; }
done
for f in seat_drm_testboot; do
	[ -f "$KITDIR/$f" ] || { echo "make-be.sh: missing $KITDIR/$f" >&2; exit 1; }
done

for f in $RUNNER_FILES; do
	[ -r "$REPO/$f" ] || { echo "make-be.sh: missing runner file $REPO/$f; extract the full repository archive" >&2; exit 1; }
done

# The module set: the three modules the DRM seat check lives in.  The probe the rc script runs is built by
# tests/seat-drm-host/run.sh on the host, from the sources.
KO_SHA=

# Any failure after the clone exists removes the half-built boot environment
# (unmounted first): a failed run must not leave an unfinished BE that looks like a built one.
BE_MADE=0
BE_DONE=0
cleanup() {
	_rc=$?
	trap '' INT TERM HUP
	if [ "$BE_MADE" -eq 1 ] && [ "$BE_DONE" -eq 0 ] && [ "$DRY" -eq 0 ]; then
		echo "make-be.sh: failed (exit $_rc); removing the half-built boot environment $BE" >&2
		"$BECTL" umount -f "$BE" > /dev/null 2>&1 || true
		if "$BECTL" destroy -F "$BE" > /dev/null 2>&1; then
			echo "make-be.sh: the half-built boot environment $BE is removed (the snapshot it was cloned from stays on the base boot environment: bectl list -s shows it; remove it with bectl(8) if you do not need it)" >&2
		else
			echo "make-be.sh: COULD NOT remove the half-built boot environment $BE: remove it by hand with bectl(8) before using the name again" >&2
		fi
	fi
	exit "$_rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

run "$BECTL" create -e "$BASE" "$BE"
BE_MADE=1
run mkdir -p "$MNT"
run "$BECTL" mount "$BE" "$MNT"

# Check the parent shared by the service settings and kld_list before
# creating it or writing either file.
if [ "$DRY" -eq 0 ]; then
	_root=$(realpath "$MNT")
	case $(realpath "$MNT/etc" 2>/dev/null) in
	"$_root"/*) ;;
	*) echo "make-be.sh: the clone's etc directory is unavailable or resolves outside the clone" >&2; exit 1 ;;
	esac
	_rc_dir=$MNT/etc/rc.conf.d
	if [ -e "$_rc_dir" ] || [ -L "$_rc_dir" ]; then
		case $(realpath "$_rc_dir" 2>/dev/null) in
		"$_root"/*) ;;
		*) echo "make-be.sh: $_rc_dir is unavailable or resolves outside the clone" >&2; exit 1 ;;
		esac
	fi
fi

validate_seat_setup() (
	_seat_runner=$1 _seat_user=$2 _seat_work=$3
	if [ "$_seat_runner" = "$DEFAULT_RUNNER" ]; then
		for _seat_file in $RUNNER_FILES; do
			_dest=$MNT$RUNNER_ROOT/$_seat_file
			run install -d "$(dirname "$_dest")"
			run install -m 0444 "$REPO/$_seat_file" "$_dest"
		done
		# The recorder also leaves the default work path to the staged runner.
		unset GB10_WORK
		set -- --check-only --root "$MNT" -u "$_seat_user"
		if [ -n "$_seat_work" ]; then
			set -- "$@" -w "$_seat_work"
		fi
		sh "$MNT$_seat_runner" "$@"
	else
		sh "$REPO/tests/seat-drm-host/run.sh" --check-only --root "$MNT" --account-only -u "$_seat_user" || exit 1
		_seat_path=$(realpath "$MNT$_seat_runner" 2>/dev/null) || _seat_path=
		case $_seat_runner:$_seat_path in
		/*:"$_root"/*)
			if [ -f "$_seat_path" ] && [ -r "$_seat_path" ]; then
				[ -n "$_seat_work" ] || exit 0
				_work_path=$(realpath "$MNT$_seat_work" 2>/dev/null) || _work_path=
				case $_seat_work:$_work_path in
				/*:"$_root"|/*:"$_root"/*)
					[ ! -d "$_work_path" ] || exit 0 ;;
				esac
				echo "make-be.sh: missing work directory $_seat_work in the boot environment" >&2
				exit 1
			fi
			;;
		esac
		echo "make-be.sh: missing runner $_seat_runner in the boot environment" >&2
		exit 1
	fi
)

# The clone inherits the base BE's rc.conf and module directory, and this boot
# must run the kit alone.  Any other *_testboot_enable in it is turned off
# (a second kit would load other modules, run other probes and reboot on its
# own), and an nvidia-uvm.ko the base left behind is removed unless -u gives
# one: the kit tests the three modules it was built with, nothing else.
# the files and directories of the clone that can arm a kit (relative to its root)
RC_FILES="etc/rc.conf etc/rc.conf.local usr/local/etc/rc.conf usr/local/etc/rc.conf.local"
RC_DIRS="etc/rc.conf.d usr/local/etc/rc.conf.d"

# turn_off FILE: turn off every other kit in one file of the clone.  A missing file is nothing to do;
# a symbolic link, or a path that resolves outside the clone, is never written through.
turn_off() {
	_f=$1
	[ -f "$_f" ] || return 0
	if [ -L "$_f" ]; then echo "make-be.sh: $_f is a symbolic link; it is not rewritten (it could point outside the clone)" >&2; return 0; fi
	case $(realpath "$_f" 2>/dev/null) in "$(realpath "$MNT")"/*) ;; *) echo "make-be.sh: $_f resolves outside the clone (a symbolic link in its path); it is not rewritten" >&2; return 0 ;; esac
	grep -Eq '^[[:space:]]*[A-Za-z0-9_]+_testboot_enable=' "$_f" || return 0
	sed -E -e '/^[[:space:]]*seat_drm_testboot_enable=/b' \
	    -e 's/^([[:space:]]*[A-Za-z0-9_]+_testboot_enable)=.*/\1="NO"/' "$_f" > "$_f.seatdrm-new" \
	    || { rm -f "$_f.seatdrm-new"; echo "make-be.sh: cannot rewrite $_f" >&2; exit 1; }
	if cmp -s "$_f" "$_f.seatdrm-new"; then
		rm -f "$_f.seatdrm-new"
	else
		cat "$_f.seatdrm-new" > "$_f" && rm -f "$_f.seatdrm-new" \
		    || { echo "make-be.sh: cannot write $_f" >&2; exit 1; }
		echo "turned off the other test-boot kits in $_f"
	fi
}

if [ "$DRY" -eq 1 ]; then
	echo "+ turn off every other *_testboot_enable in the clone's $RC_FILES and in every regular file under $RC_DIRS"
else
	for _n in $RC_FILES; do
		turn_off "$MNT/$_n"
	done
	for _n in $RC_DIRS; do
		[ -d "$MNT/$_n" ] || continue
		find "$MNT/$_n" -type f > "$WORK/tmp/make-be-files.$$" 2>/dev/null || :
		# one file name per line (a name with a newline in it is not supported)
		while IFS= read -r _g; do
			turn_off "$_g"
		done < "$WORK/tmp/make-be-files.$$"
		rm -f "$WORK/tmp/make-be-files.$$"
	done
fi
run mkdir -p "$MNT/boot/modules.nvtest"
if [ -z "$UVMKO" ]; then
	run rm -f "$MNT"/boot/modules.nvtest/nvidia-uvm.ko "$MNT"/boot/modules.nvtest/nvidia-uvm.ko.*
fi
for m in $modules; do
	b=$(basename "$m")
	run cp "$MODDIR/$m" "$MNT/boot/modules.nvtest/$b"
	if [ "$DRY" -eq 0 ]; then
		want=$(sha256 -q "$MODDIR/$m")
		got=$(sha256 -q "$MNT/boot/modules.nvtest/$b")
		if [ "$want" != "$got" ]; then
			echo "make-be.sh: $b differs after the copy ($want, $got); the half-built BE is removed" >&2
			exit 1
		fi
		echo "$b $got"
	else
		echo "+ sha256 $MODDIR/$m == $MNT/boot/modules.nvtest/$b"
	fi
done
if [ -n "$UVMKO" ]; then
	run cp "$UVMKO" "$MNT/boot/modules.nvtest/nvidia-uvm.ko"
fi

# The stack loads through kld_list, and the one place rc's kld script reads it is rc.conf and
# rc.conf.d/kld (rc.subr load_rc_config: /etc/rc.conf, /etc/rc.conf.local, then
# /etc/rc.conf.d/kld, then /usr/local/etc/rc.conf.d/kld).  A file of another name in rc.conf.d is
# never read by it.  The list the clone ends up with is read back the way the script reads it, and a
# clone whose list does not name the three modules is refused (and removed).
KLD_DIR=/boot/modules.nvtest
KLD_FILE=etc/rc.conf.d/kld
KLD_READ_ORDER="etc/rc.conf etc/rc.conf.local etc/rc.conf.d/kld usr/local/etc/rc.conf.d/kld"

# effective_kld_list ROOT: the kld_list the rc kld script sees in the tree ROOT.  The files are shell
# and are sourced by a host shell, as rc does in the clone: the base BE is trusted.
effective_kld_list() {
	_ek_cmd=
	for _ek_f in $KLD_READ_ORDER; do
		# the status of a sourced file is not looked at: rc.subr does not look at it either
		_ek_cmd="$_ek_cmd if [ -f \"$1/$_ek_f\" ]; then . \"$1/$_ek_f\"; fi;"
	done
	sh -c "$_ek_cmd"' printf "%s\n" "${kld_list-}"'
}

# the entries of a list, one per line, without the ones that name one of the stack's modules
kld_keep() {
	for _kk_e in $1; do
		case $(basename -- "$_kk_e" .ko) in
		nvidia | nvidia-modeset | nvidia-drm) ;;
		*) printf '%s\n' "$_kk_e" ;;
		esac
	done
}

if [ "$DRY" -eq 1 ]; then
	echo "+ write $MNT/$KLD_FILE: kld_list = the clone's own list, then $KLD_DIR/nvidia.ko, nvidia-modeset.ko, nvidia-drm.ko"
else
	_kl=$(effective_kld_list "$MNT") || { echo "make-be.sh: cannot read kld_list from the clone's rc.conf files" >&2; exit 1; }
	_nkl=$(kld_keep "$_kl" | tr '\n' ' ')
	for m in $modules; do
		_nkl="$_nkl$KLD_DIR/$(basename "$m") "
	done
	_nkl=${_nkl% }
	mkdir -p "$MNT/etc/rc.conf.d"
	# appended: whatever else the file sets stays, and the last assignment is the one that counts
	printf 'kld_list="%s"\n' "$_nkl" >> "$MNT/$KLD_FILE"
	echo "kld_list of the clone: [$_kl] -> [$_nkl]"
	_got=$(effective_kld_list "$MNT") || { echo "make-be.sh: cannot read kld_list back from the clone" >&2; exit 1; }
	for m in $modules; do
		case " $_got " in
		*" $KLD_DIR/$(basename "$m") "*) ;;
		*) echo "make-be.sh: the clone's kld_list [$_got] does not load $KLD_DIR/$(basename "$m"): another rc.conf file sets it after $KLD_FILE" >&2; exit 1 ;;
		esac
	done
	echo "the stack loads at boot: $_got"
fi

run install -d "$MNT/usr/local/etc/rc.d"
run install -m 0555 "$KITDIR/seat_drm_testboot" "$MNT/usr/local/etc/rc.d/seat_drm_testboot"
if [ "$DRY" -eq 1 ]; then
	echo "+ stage $DEFAULT_RUNNER and check its prerequisites in the clone, or validate the configured custom runner"
	echo "+ enable seat_drm_testboot in the clone and check its effective rc settings"
else
	# Append so existing service settings survive in either rc.conf.d form.
	_config=$_rc_dir/seat_drm_testboot
	if [ -d "$_config" ]; then
		_config=$_config/enable
	fi
	case $(realpath "${_config%/*}") in
	"$_root"/*) ;;
	*) echo "make-be.sh: $_config resolves outside the clone" >&2; exit 1 ;;
	esac
	if [ -L "$_config" ]; then
		echo "make-be.sh: $_config is a symbolic link" >&2
		exit 1
	fi

	# Use the clone's rc.subr and configuration from a clean environment.
	readback() (
		_chroot=/usr/sbin/chroot
		if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ -n "${TESTBOOT_CHROOT:-}" ]; then
			_chroot=$TESTBOOT_CHROOT
		elif [ ! -c "$MNT/dev/null" ]; then
			# A mounted BE may have an empty /dev. rc.subr uses /dev/null.
			[ "$(realpath "$MNT/dev")" = "$_root/dev" ] || exit 1
			mount -t devfs devfs "$MNT/dev" || exit 1
			trap 'umount "$MNT/dev" || exit 1' EXIT
		fi
		_default_logroot=$(sed -n 's/^: "${seat_drm_testboot_logroot:=\(.*\)}"$/\1/p' "$KITDIR/seat_drm_testboot")
		_localbase=$(sysctl -n user.localbase 2>/dev/null) || _localbase=/usr/local
		env -i HOME=/ PATH=/sbin:/bin:/usr/sbin:/usr/bin "$_chroot" "$MNT" /bin/sh -c '
			_log_default=$1
			_localbase=$2
			_runner_default=$3
			_mode=$4
			_expected_work=${5-}
			_expected_user=${6-}
			_expected_runner=${7-}
			_boot=faststart
			set -- "$_boot"
			autoboot=yes
			rc_fast=yes
			. /etc/rc.subr
			name=seat_drm_testboot
			rcvar=seat_drm_testboot_enable
			load_rc_config "$name" >&2
			_runner=${seat_drm_testboot_runscript:-$_runner_default}
			_user=${seat_drm_testboot_user:-gpu-test}
			_work=${seat_drm_testboot_work:-}
			if [ "$_mode" = inputs ]; then
				_newline="
"
				case $_work$_user$_runner in
				*"$_newline"*) exit 1 ;;
				esac
				printf "%s\n" "$_work" "$_user" "$_runner"
			else
				checkyesno "$rcvar" || exit 1
				if [ "$_work" != "$_expected_work" ] || [ "$_user" != "$_expected_user" ] ||
				    [ "$_runner" != "$_expected_runner" ]; then
					echo "make-be.sh: the clone changed the Seat runner settings after enablement" >&2
					exit 1
				fi
				printf "%s\n" "${seat_drm_testboot_logroot:-$_log_default}"
			fi
		' sh "$_default_logroot" "$_localbase" "$DEFAULT_RUNNER" "$@"
	)
	if ! _inputs=$(readback inputs); then
		echo "make-be.sh: cannot read the Seat runner settings from the clone" >&2
		exit 1
	fi
	{
		IFS= read -r _work
		IFS= read -r _user
		IFS= read -r _runner
	} <<EOF
$_inputs
EOF
	validate_seat_setup "$_runner" "$_user" "$_work"

	printf '\nseat_drm_testboot_enable="YES"\n' >> "$_config"

	printf '%s\n' "$COMMIT" > "$MNT/usr/local/etc/seat_drm_testboot.version"
	printf '%s\n' "$BE" > "$MNT/usr/local/etc/seat_drm_testboot.marker"
	chmod 0444 "$MNT/usr/local/etc/seat_drm_testboot.marker"

	if ! LOGROOT=$(readback enabled "$_work" "$_user" "$_runner") || [ -z "$LOGROOT" ]; then
		echo "make-be.sh: cannot verify effective seat_drm_testboot_enable and log root in the clone" >&2
		exit 1
	fi
fi

run "$BECTL" umount "$BE"
BE_DONE=1
if [ "$ACTIVATE" -eq 1 ]; then
	run "$BECTL" activate -t "$BE"
	if [ "$DRY" -eq 1 ]; then
		echo "would arm: $BE boots once; results use the clone's configured log root"
	else
		echo "armed: $BE boots once; results land in $LOGROOT/seat-drm-<stamp>/"
	fi
else
	echo "built: $BE (not armed; arm it with a one-shot boot environment activation)"
fi
