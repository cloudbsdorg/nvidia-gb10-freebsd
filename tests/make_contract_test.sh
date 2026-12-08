#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_contract_test.sh - the root Makefile and scripts/make.sh (skill
# project-makefile-contract), run as a normal user, with a planted build so
# nothing is compiled:
#   (a) bmake and GNU make: help prints "purpose: application" first, purpose
#       prints the value, the documented targets are listed, the install
#       targets dry-run
#   (b) preflight --json parses, has the contract fields, reports
#       "no NVIDIA device" or "NVIDIA device present", and exits 1 when an
#       item is missing (an empty WORK has no sources); text preflight too
#   (c) install into a user-owned DESTDIR without YES and without a terminal:
#       the DESTDIR is the confirmation, so the staged files are installed
#   (d) install YES=1 into a DESTDIR: every staged file lands; each manifest
#       line's mode, owner and sha256 match the file on disk; the modules
#       are exactly the module list of make.sh; the created directories are
#       recorded, the ones that existed are not
#   (e) a second install over the first one is allowed (it wrote the files)
#   (f) a file the install did not write is never replaced
#   (g) a file changed since install is not replaced by a reinstall
#   (h) deinstall keeps a file changed since install (listed, exit 1), and
#       never follows a manifest path with a .. component
#   (i) an interrupted install (a read-only directory) can be rerun, and
#       deinstall then restores the DESTDIR
#   (j) a reinstall with a smaller stage removes the files it no longer has
#   (k) deinstall YES=1 leaves the DESTDIR exactly as it was before
#   (l) mutant: a manifest with a wrong sha256 is caught by check_manifest
#       (it runs right after (d))
#   (m) configure: refused without YES; applied with YES (backup, the
#       proposed lines shown); nothing to configure the second time;
#       deinstall restores both files exactly and removes the backup
#   (n) a path planted in the stage is refused before anything is copied
#   (o) preflight creates no WORK
#   (p) a WORK writable by group or other is refused and keeps its mode
#   (q) tests/install-e2e/expected.manifest equals what install writes
#   (s) someone else's drm.ko is kept, and ours is not installed
#   (t) a manifest at the place commit 23c18da used is moved; deinstall
#       then removes everything; migration never writes through a dangling
#       manifest symlink or a symlinked state parent; a refused migration
#       makes deinstall fail instead of reporting success
#   (u) every module of the module table is among the installed files
#   (v) a migrated manifest cannot make deinstall remove an arbitrary file
#   (w) deinstall undoes a configured key when its unchanged file's backup
#       is missing, and never prints a malformed backup-kept suffix
#   (x) test-install defaults --ref to checkout HEAD, with E2E_REF as override
#   (y) environment DESTDIR and PREFIX survive make; environment licence
#       acceptance never does
#   (z) the manifest records PREFIX; a different PREFIX cannot reinstall
#       over it, and deinstall with that different PREFIX uses the record
#   (r) the NVIDIA licence: YES=1 alone and no terminal both stop with the
#       explanation; ACCEPT_NVIDIA_LICENSE=1 and ACCEPT_ALL_LICENSES=1
#       accept and record it; a changed licence asks again; preflight and
#       help say so
# The DRM modules are architecture-dependent (uname -p).  On amd64 drm.ko
# and dmabuf.ko come from FreeBSD's drm-kmod packages: this repository
# does not install them, so the tests plant a packaged drm.ko and
# dmabuf.ko in DESTDIR/boot/modules the way `pkg install drm-kmod` would,
# expect the install to keep them and to leave them out of our manifest,
# and compare with the expected manifest without them.  On aarch64 this
# tree installs both and today's expectations stand.
# The MK_* switches of a calling make (make test YES=1) are cleared first.
# The planted build, source tarball and pinned-looking trees keep every
# automatic install-prereqs run offline.  Scratch files live under WORK/tmp
# (never /tmp) and are removed at the end.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
unset MK_WORK MK_PREFIX MK_DESTDIR MK_SYSDIR MK_BSDSRCTOP MK_DRMKMODDIR \
    MK_YES MK_ASSUME_YES MK_JSON MK_JSONL MK_PURPOSE MK_ACCEPT_NVIDIA_LICENSE MK_ACCEPT_ALL_LICENSES
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
base=${GB10_WORK:-$repo/work}
mkdir -p -- "$base/tmp"
S=$(mktemp -d "$base/tmp/make_contract.XXXXXX") || exit 1
trap 'if [ "${KEEP_SCRATCH:-0}" = 1 ]; then printf "scratch: %s\n" "$S"; else chmod -R u+w "$S" 2>/dev/null; rm -rf -- "$S"; fi' EXIT
fail=0
ok() { printf 'ok    %s\n' "$1"; }
bad() { printf 'FAIL  %s\n' "$1"; fail=$((fail + 1)); }

url=$(awk '$1 == "nvidia_freebsd_url" { print $2 }' "$repo/SOURCES")
want_sha=$(awk '$1 == "nvidia_freebsd_sha256" { print $2 }' "$repo/SOURCES")
ogkm_tag=$(awk '$1 == "ogkm_tag" { print $2 }' "$repo/SOURCES")
want_commit=$(awk '$1 == "ogkm_commit" { print $2 }' "$repo/SOURCES")
top=${url##*/}
top=${top%.tar.xz}
export PLANT_TAR_NAME="$top.tar.xz" PLANT_WANT_SHA="$want_sha" PLANT_WANT_COMMIT="$want_commit"
H=$S/hooks
mkdir -p -- "$H"
cat > "$H/sha256" <<'EOF'
#!/bin/sh
case "$*" in
*"$PLANT_TAR_NAME"*) printf '%s\n' "$PLANT_WANT_SHA" ;;
*) exec /sbin/sha256 "$@" ;;
esac
EOF
cat > "$H/git" <<'EOF'
#!/bin/sh
case "$*" in
*' rev-parse HEAD'*) printf '%s\n' "$PLANT_WANT_COMMIT" ;;
*' status --porcelain --untracked-files=no'*) exit 0 ;;
*' diff --quiet HEAD'*) exit 0 ;;
*) echo "planted git: unexpected command: $*" >&2; exit 1 ;;
esac
EOF
chmod 755 "$H/sha256" "$H/git"
GB10_TEST_HOOKS=1
FETCH=/bin/false
SHA256=$H/sha256
GIT=$H/git
export GB10_TEST_HOOKS FETCH SHA256 GIT

# assignments in front of a shell function are not exported to the
# commands it runs (sh(1)), so mk exports the switches itself.  Install uses
# the planted source trees and accepts the planted licence explicitly.
mk() (
	MK_ACCEPT_NVIDIA_LICENSE=0
	MK_ACCEPT_ALL_LICENSES=0
	export MK_WORK MK_DESTDIR MK_YES MK_ACCEPT_NVIDIA_LICENSE MK_ACCEPT_ALL_LICENSES
	if [ -n "${W:-}" ]; then
		MK_SYSDIR=$W/src/sys
		MK_BSDSRCTOP=$W/src
		MK_DRMKMODDIR=$S/drm-kmod
		export MK_SYSDIR MK_BSDSRCTOP MK_DRMKMODDIR
	fi
	if [ "${1:-}" = install ]; then
		MK_ACCEPT_NVIDIA_LICENSE=1
		export MK_ACCEPT_NVIDIA_LICENSE
	fi
	sh "$repo/scripts/make.sh" "$@"
)
me=$(id -un):$(id -gn)

# The DRM modules are architecture-dependent.  On amd64 drm.ko and
# dmabuf.ko come from FreeBSD's drm-kmod packages and this repository
# does not install them; on aarch64 this tree installs both, unless a
# foreign drm.ko is already in place.
arch=$(uname -p)
case "$arch" in
amd64)	drm_ours=no ;;
aarch64)	drm_ours=yes ;;
*)	drm_ours=yes
	printf 'note: unknown architecture %s, keeping the aarch64 expectations\n' "$arch" ;;
esac

# plant_packaged_drm DESTDIR: leave the DRM modules in
# DESTDIR/boot/modules the way `pkg install drm-kmod` leaves them.  On
# amd64 the install has to find a packaged DRM module there, must keep
# it and must not put it in our manifest; on aarch64 this tree installs
# its own, so nothing is planted.  A module that is already there (a
# foreign one) is left alone.
plant_packaged_drm() {
	[ "$drm_ours" = no ] || return 0
	_p=$1
	mkdir -p "$_p/boot/modules"
	for _m in drm dmabuf; do
		if [ ! -e "$_p/boot/modules/$_m.ko" ]; then
			printf 'packaged %s\n' "$_m" > "$_p/boot/modules/$_m.ko"
			chmod 555 "$_p/boot/modules/$_m.ko"
		fi
	done
	return 0
}


# The concerns of this suite, one file each, in the order they run.
. "$repo/tests/make_contract/suite/01_help_and_purpose.sh"
. "$repo/tests/make_contract/suite/02_install.sh"
. "$repo/tests/make_contract/suite/03_manifest_and_deinstall.sh"
. "$repo/tests/make_contract/suite/04_configure.sh"
. "$repo/tests/make_contract/suite/05_licence.sh"
. "$repo/tests/make_contract/suite/06_linker_gate_and_skip_rules.sh"
