#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# install-payload.sh - register the llama-native test-boot payload with the testboot kit.
#
# Usage: install-payload.sh [--kit DIR] [--source DIR]
#   --kit DIR     the kit root (default /usr/local/libexec/testboot); the payload is registered as
#                 DIR/payloads/llama-native
#   --source DIR  the payload directory to register (default: llama-native beside this script)
#
# The kit's payload root is root-owned, so the usual call is
#   doas tests/llama-native-testboot/install-payload.sh
#
# Exactly payload.conf, run.sh and prefetch.sh are copied, into DIR/payloads under a scratch name.
# That copy is what the kit's own validator looks at, and only then is it renamed into place, so
# the registered payload is the one that was validated.  A directory that this script did not write
# is never replaced: what it registers carries the marker file .installed-by-install-payload.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

usage() {
	echo "usage: $0 [--kit DIR] [--source DIR]" >&2
	exit 2
}

die() { echo "install-payload.sh: $1" >&2; exit 1; }
# the rename command; a test replaces it only when the kit's test hooks are on
MV=mv
[ "${GB10_TEST_HOOKS:-}" = 1 ] && [ -n "${INSTALL_PAYLOAD_TEST_MV:-}" ] && MV=$INSTALL_PAYLOAD_TEST_MV

KIT=/usr/local/libexec/testboot
SRC=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)/llama-native
while [ $# -gt 0 ]; do
	case $1 in
	--kit) [ $# -ge 2 ] || usage; KIT=$2; shift 2 ;;
	--source) [ $# -ge 2 ] || usage; SRC=$2; shift 2 ;;
	-h | --help) usage ;;
	*)
		echo "$0: unknown option $1; the destination is the kit root: --kit DIR" >&2
		usage
		;;
	esac
done

[ -d "$KIT" ] || die "$KIT is not a directory"
KIT=$(CDPATH= cd -- "$KIT" && pwd -P)
DEST=$KIT/payloads
[ -d "$DEST" ] || die "$DEST is not a directory"

# trusted DIR: DIR, and every directory from DIR up to the kit root, is a real directory that only
# root or the caller owns and that neither its group nor anyone else can write.  A kit root that
# fails this could hand the validator, or the payload, to somebody else.
trusted() {
	_t=$1
	while :; do
		[ -d "$_t" ] && [ ! -L "$_t" ] || return 1
		_st=$(/usr/bin/stat -f '%u %Lp' "$_t" 2> /dev/null) || return 1
		_uid=${_st%% *}
		_mode=${_st#* }
		[ "$_uid" = 0 ] || [ "$_uid" = "$(/usr/bin/id -u)" ] || return 1
		case $_mode in
		*[2367][0-7]) return 1 ;;
		esac
		case $_mode in
		*[2367]) return 1 ;;
		esac
		[ "$_t" != "$KIT" ] || return 0
		_t=${_t%/*}
	done
}
trusted "$KIT" || die "$KIT is not a directory only root or you can write: refusing to install into it"
trusted "$DEST" || die "$DEST is not a directory only root or you can write: refusing to install into it"
[ -w "$DEST" ] || die "$DEST cannot be written by $(/usr/bin/id -un): run it with doas"
[ -f "$KIT/tools/lib/valid.sh" ] && [ -f "$KIT/tools/lib/registry.sh" ] ||
    die "$KIT/tools/lib/valid.sh or $KIT/tools/lib/registry.sh is not there: $KIT is not a testboot kit"

[ -d "$SRC" ] || die "$SRC is not a directory"
SRC=$(CDPATH= cd -- "$SRC" && pwd -P)
TARGET=$DEST/llama-native
[ "$SRC" != "$TARGET" ] || die "the source is the installed copy itself: nothing to install"
if [ -L "$TARGET" ]; then
	die "$TARGET is a symbolic link: refusing to install through it"
fi
if [ -e "$TARGET" ]; then
	[ -d "$TARGET" ] || die "$TARGET is not a directory"
	[ -f "$TARGET/.installed-by-install-payload" ] ||
	    die "$TARGET does not carry the marker file .installed-by-install-payload: refusing to replace what somebody else put there"
fi

STAGE=$(mktemp -d "$DEST/.llama-native.XXXXXXXX") || die "cannot make a scratch directory in $DEST"
trap 'rm -rf "$STAGE"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir "$STAGE/llama-native" || die "cannot make $STAGE/llama-native"
for f in payload.conf run.sh prefetch.sh; do
	[ -f "$SRC/$f" ] || die "$SRC/$f is not there: the source is not the llama-native payload"
	cp "$SRC/$f" "$STAGE/llama-native/$f" || die "cannot copy $SRC/$f"
done
chmod 755 "$STAGE/llama-native/run.sh" "$STAGE/llama-native/prefetch.sh"
chmod 644 "$STAGE/llama-native/payload.conf"
printf 'installed by install-payload.sh\n' > "$STAGE/llama-native/.installed-by-install-payload"

# the kit's own validator, on the copy that will be registered
if ! (
	TB_ROOT=$KIT
	export TB_ROOT
	. "$KIT/tools/lib/valid.sh" || exit 97
	. "$KIT/tools/lib/registry.sh" || exit 97
	reg_valid "$STAGE/llama-native"
); then
	die "the kit's validator rejects this payload (its message is above): nothing was installed"
fi

if [ -e "$TARGET" ]; then
	OLD=$(mktemp -d "$DEST/.llama-native.old.XXXXXXXX") || die "cannot make a scratch directory in $DEST"
	if ! "$MV" "$TARGET" "$OLD/llama-native"; then
		rmdir "$OLD" 2> /dev/null || :
		die "cannot move the installed $TARGET aside: nothing was changed"
	fi
	if "$MV" "$STAGE/llama-native" "$TARGET"; then
		rm -rf "$OLD"
	elif "$MV" "$OLD/llama-native" "$TARGET"; then
		rmdir "$OLD" 2> /dev/null || :
		die "cannot put the new payload in $TARGET; the old one is back"
	else
		die "cannot put the new payload in $TARGET and cannot move the old one back: the old one is kept at $OLD/llama-native"
	fi
else
	"$MV" "$STAGE/llama-native" "$TARGET" || die "cannot put the payload in $TARGET"
fi
echo "llama-native is registered in $DEST"
