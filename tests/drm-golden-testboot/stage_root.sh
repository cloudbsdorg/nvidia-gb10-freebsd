#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# stage_root.sh - the one root step before arming the golden test-boot kit
# (Track #2381, phase 0): copy the three modules into a root-owned staging
# directory and write the digest list the kit checks them against.
#
# usage: stage_root.sh MODULES COMMIT [DEST]
#   MODULES  the directory that holds nvidia/nvidia.ko, nvidia-modeset/nvidia-modeset.ko
#            and nvidia-drm/nvidia-drm.ko (regular files, not symlinks)
#   COMMIT   the full hash (40 or 64 lowercase hex digits) of the commit the kit builds
#            drm-golden and the seat tool from; arm the kit with the same hash
#            (--sysrc drm_golden_testboot_commit=COMMIT)
#   DEST     default /var/db/drm-golden-testboot: needs root.  Another DEST is for a
#            dry run and is owned by whoever runs this.
# It writes DEST/mods/<module>/<module>.ko (0555, copied, then hashed: the digest is
# the copy's) and DEST/digests (0644): "SHA256 (<module>/<module>.ko) = <hex>" per
# module and "COMMIT = <hash>".  Run it again to replace both.  The kit refuses to
# load anything that is not owned by root, is writable by anyone else, or does not
# match the list.
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin
LC_ALL=C
export PATH LC_ALL

KMODS="nvidia nvidia-modeset nvidia-drm"
DEFAULT_DEST=/var/db/drm-golden-testboot
ROOT_UID=0
SHA1_DIGITS=40
SHA256_DIGITS=64
MODE_UNSAFE=022	# group or other write bit
MODE_DIR=0755
MODE_KO=0555
MODE_LIST=0644
EX_USAGE=2
EX_REFUSED=1

usage()
{
	echo "usage: stage_root.sh MODULES COMMIT [DEST]" >&2
	echo "  MODULES  directory with nvidia/nvidia.ko, nvidia-modeset/nvidia-modeset.ko, nvidia-drm/nvidia-drm.ko" >&2
	echo "  COMMIT   full hash of the commit the kit builds from ($SHA1_DIGITS or $SHA256_DIGITS lowercase hex digits)" >&2
	echo "  DEST     default $DEFAULT_DEST (needs root)" >&2
}

refuse() { echo "stage_root.sh: $1" >&2; exit $EX_REFUSED; }

# has_symlink PATH: some component of PATH that exists is a symlink (trailing slashes go first).
has_symlink()
{
	_hs=$1
	while [ "${_hs%/}" != "$_hs" ]; do _hs=${_hs%/}; done
	[ -n "$_hs" ] || _hs=/
	while [ "$_hs" != / ] && [ "$_hs" != . ] && [ -n "$_hs" ]; do
		[ -L "$_hs" ] && return 0
		_hs=$(dirname "$_hs")
	done
	return 1
}

case ${1:-} in -h | --help) usage; exit 0 ;; esac
[ $# -eq 2 ] || [ $# -eq 3 ] || { usage; exit $EX_USAGE; }
src=$1
commit=$2
dest=${3:-$DEFAULT_DEST}

if [ "$dest" = "$DEFAULT_DEST" ] && [ "$(id -u)" -ne "$ROOT_UID" ]; then
	refuse "the default destination $DEFAULT_DEST must run as root: doas sh $0 $src $commit"
fi
case $commit in
*[!0-9a-f]*) refuse "'$commit' is not a full commit hash ($SHA1_DIGITS or $SHA256_DIGITS lowercase hex digits)" ;;
esac
[ ${#commit} -eq $SHA1_DIGITS ] || [ ${#commit} -eq $SHA256_DIGITS ] \
    || refuse "'$commit' is not a full commit hash ($SHA1_DIGITS or $SHA256_DIGITS lowercase hex digits)"
[ -d "$src" ] || refuse "no module directory $src"
for m in $KMODS; do
	[ ! -L "$src/$m" ] && [ ! -L "$src/$m/$m.ko" ] && [ -f "$src/$m/$m.ko" ] \
	    || refuse "$src/$m/$m.ko is missing, is not a regular file or is a symlink: nothing was staged"
done
has_symlink "$dest" && refuse "$dest has a symlink in its path: nothing was staged"
if [ -e "$dest" ]; then
	set -- $(stat -f '%u %Lp' "$dest")
	[ -d "$dest" ] && [ "$1" = "$(id -u)" ] && [ $(( 0$2 & MODE_UNSAFE )) -eq 0 ] \
	    || refuse "$dest exists and is not a directory owned by uid $(id -u) that nobody else can write: nothing was staged"
fi

umask 022
new=$dest/mods.new
install -d -m $MODE_DIR "$dest" || refuse "cannot create $dest"
rm -rf "$new" "$dest/digests.new"
install -d -m $MODE_DIR "$new" || refuse "cannot create $new"
for m in $KMODS; do
	install -d -m $MODE_DIR "$new/$m" && install -m $MODE_KO "$src/$m/$m.ko" "$new/$m/$m.ko" \
	    || { rm -rf "$new"; refuse "cannot copy $src/$m/$m.ko into $new: nothing was staged"; }
done
{
	for m in $KMODS; do
		printf 'SHA256 (%s/%s.ko) = %s\n' "$m" "$m" "$(sha256 -q "$new/$m/$m.ko")"
	done
	printf 'COMMIT = %s\n' "$commit"
} > "$dest/digests.new" && chmod $MODE_LIST "$dest/digests.new" \
    || { rm -rf "$new" "$dest/digests.new"; refuse "cannot write $dest/digests.new: nothing was staged"; }
rm -rf "$dest/mods.old"
if [ -e "$dest/mods" ]; then
	mv "$dest/mods" "$dest/mods.old" || refuse "cannot move the old staging aside in $dest: the old staging is untouched"
fi
mv "$new" "$dest/mods" && mv "$dest/digests.new" "$dest/digests" \
    || { rm -rf "$dest/mods"; [ ! -e "$dest/mods.old" ] || mv "$dest/mods.old" "$dest/mods"; refuse "cannot move the new staging into place in $dest: the old mods were put back, the digest list may be old or new, run stage_root.sh again"; }
rm -rf "$dest/mods.old"
echo "staged: $dest/mods and $dest/digests for commit $commit"
echo "arm the kit with --sysrc drm_golden_testboot_commit=$commit"
