#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# One-command install contract.  A planted build avoids compilation; the
# existing gated source-fetch hooks make install-prereqs offline.  Every
# install goes into a scratch DESTDIR, as a normal user, with no root helper.
# Scratch is under the caller's GB10_WORK or this repository's work directory.

set -u
[ "$(id -u)" != 0 ] || { echo "make_install_flow_test.sh: run as a normal user" >&2; exit 2; }
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
unset MK_WORK MK_PREFIX MK_DESTDIR MK_SYSDIR MK_BSDSRCTOP MK_DRMKMODDIR \
    MK_YES MK_ASSUME_YES MK_JSON MK_JSONL MK_ACCEPT_NVIDIA_LICENSE MK_ACCEPT_ALL_LICENSES
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
base=${GB10_WORK:-$repo/work}
mkdir -p -- "$base/tmp"
S=$(mktemp -d "$base/tmp/make-install-flow.XXXXXX") || exit 1
trap 'chmod -R u+w "$S" 2>/dev/null; rm -rf -- "$S"' EXIT
fail=0
ok() { printf 'ok    %s\n' "$1"; }
bad() { printf 'FAIL  %s\n' "$1"; fail=$((fail + 1)); }

# Architecture (Track #2475).  On amd64 the DRM modules of the target system
# come from FreeBSD's drm-kmod packages and this repository does not install
# them; on aarch64 the repository ships its own drm.ko and dmabuf.ko.  Every
# expectation below is architecture aware: the amd64 cases never expect this
# repository to install drm.ko or dmabuf.ko.
arch=$(uname -p)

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

# plant_work DIR: a current planted build, a licence-bearing source tarball,
# a pinned-looking OGKM directory (checked by the gated git stub), and source
# trees which fetch-trees.sh can accept without fetching anything.
plant_work() {
	_w=$1
	_drm=$1-drm
	_t=$_w/build/tree
	_mods=$(sh "$repo/scripts/make.sh" _module-list)
	for _ko in $_mods; do
		mkdir -p -- "$_t/$(dirname -- "$_ko")"
		printf 'planted %s\n' "$_ko" > "$_t/$_ko"
	done
	_l=$_w/build/libnvrm-obj
	mkdir -p -- "$_l/lib" "$_l/info" "$_l/gpusmi" "$_w/sources/$top/doc" \
	    "$_w/sources/open-gpu-kernel-modules-$ogkm_tag/.git" \
	    "$_w/src/sys/sys" "$_w/src/include" "$_drm"
	printf 'so\n' > "$_l/lib/libnvrm.so.1"
	printf 'a\n' > "$_l/lib/libnvrm.a"
	printf 'prog\n' > "$_l/info/nvrm-info"
	printf 'prog\n' > "$_l/gpusmi/gpu-smi"
	printf 'drm\n' > "$_w/build/drm.ko"
	printf 'dmabuf\n' > "$_w/build/dmabuf.ko"
	# Our own module: the install writes it on arm64, and it refuses to
	# install a build that has not produced it.
	printf 'gb10smmu\n' > "$_w/build/gb10smmu.ko"
	printf 'vt_share\n' > "$_w/build/vt_share.ko"
	printf 'nvidia_console\n' > "$_w/build/nvidia_console.ko"
	printf 'NVIDIA Driver License Agreement (test copy)\n' > "$_w/sources/$top/doc/license.txt"
	tar -cJf "$_w/sources/$top.tar.xz" -C "$_w/sources" "$top"
	printf 'X=1\n' > "$_drm/linuxkpi_version.mk"
	printf '#define __FreeBSD_version %s\n' "$(sysctl -n kern.osreldate)" > "$_w/src/sys/sys/param.h"
	env MK_WORK="$_w" MK_SYSDIR="$_w/src/sys" MK_BSDSRCTOP="$_w/src" MK_DRMKMODDIR="$_drm" \
	    sh "$repo/scripts/make.sh" _build-stamp > "$_w/build/stamp"
}

# run_install WORK DESTDIR OUTPUT [make variables...]: the one command under
# test.  Check the staging value first so a Makefile regression can never
# turn this test into a live install.
run_install() {
	_w=$1
	_d=$2
	_o=$3
	shift 3
	_got=$(cd "$repo" && make -s -V DESTDIR DESTDIR="$_d") || return 1
	[ "$_got" = "$_d" ] || { printf 'DESTDIR check failed\n' > "$_o"; return 1; }
	# Capture stderr separately.  BSD make writes its own failure diagnostics
	# to stdout; the strict machine interface is the driver, checked below.
	(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES -u ACCEPT_EULA \
	    GB10_TEST_HOOKS=1 FETCH=/bin/false SHA256="$H/sha256" GIT="$H/git" \
	    make install WORK="$_w" DESTDIR="$_d" SYSDIR="$_w/src/sys" \
	    BSDSRCTOP="$_w/src" DRMKMODDIR="$_w-drm" "$@") > "$_o" 2> "$_o.err" < /dev/null
}

# Strict JSON is a driver contract.  Unlike GNU make, stock BSD make prints
# its own failure diagnostics on stdout after a failing recipe; no Makefile
# setting can move them.  Run the same blocked install through the driver to
# prove clean stdout and status 1, then compare its object with root make's.
run_blocked_driver_json() {
	_w=$1
	_d=$2
	_o=$3
	(cd "$repo" && env -u ACCEPT_NVIDIA_LICENSE -u ACCEPT_ALL_LICENSES -u ACCEPT_EULA \
	    GB10_TEST_HOOKS=1 FETCH=/bin/false SHA256="$H/sha256" GIT="$H/git" \
	    MK_WORK="$_w" MK_PREFIX=/usr/local MK_DESTDIR="$_d" \
	    MK_SYSDIR="$_w/src/sys" MK_BSDSRCTOP="$_w/src" MK_DRMKMODDIR="$_w-drm" \
	    MK_JSON=1 sh scripts/make.sh install) > "$_o" 2> "$_o.err" < /dev/null
}

# snap ROOT: names, modes, file hashes and link targets, sorted by name.
snap() {
	(cd "$1" && find . | sort | while IFS= read -r _p; do
		if [ -L "$_p" ]; then
			printf '%s link %s\n' "$_p" "$(readlink "$_p")"
		elif [ -f "$_p" ]; then
			printf '%s %s %s\n' "$_p" "$(stat -f '%Lp' "$_p")" "$(sha256 -q "$_p")"
		else
			printf '%s %s\n' "$_p" "$(stat -f '%Lp' "$_p")"
		fi
	done)
}

# plant_packaged_drm DESTDIR: on amd64 the DRM modules of the target system
# come from FreeBSD's drm-kmod packages, not from this repository, so the
# destination has to carry a packaged drm.ko and dmabuf.ko of its own before
# the install runs.  The stand-in satisfies the DRM policy for the cases
# which are about something else.  It is not ours: the install must leave it
# alone and must not claim it in the manifest.
drm_standin='packaged drm.ko stand-in (drm-kmod)'
dmabuf_standin='packaged dmabuf.ko stand-in (drm-kmod)'
plant_packaged_drm() {
	[ "$arch" = amd64 ] || return 0
	[ -d "$1/boot/modules" ] || return 0
	printf '%s\n' "$drm_standin" > "$1/boot/modules/drm.ko"
	printf '%s\n' "$dmabuf_standin" > "$1/boot/modules/dmabuf.ko"
}

new_dest() {
	mkdir -p -- "$1/boot/modules" "$1/usr/local/etc" "$1/etc"
	plant_packaged_drm "$1"
}

# The concerns of this suite, one file each, in the order they run.
. "$repo/tests/make_install_flow/suite/01_blocked_install.sh"
. "$repo/tests/make_install_flow/suite/02_one_command_install.sh"
. "$repo/tests/make_install_flow/suite/03_packaged_drm.sh"
. "$repo/tests/make_install_flow/suite/04_licence_fix_wording.sh"
. "$repo/tests/make_install_flow/suite/05_preflight.sh"
. "$repo/tests/make_install_flow/suite/06_licence_fix.sh"
. "$repo/tests/make_install_flow/suite/07_progress_and_next_steps.sh"
. "$repo/tests/make_install_flow/suite/08_jsonl_output.sh"
. "$repo/tests/make_install_flow/suite/09_all_licences_and_rollback.sh"
. "$repo/tests/make_install_flow/suite/10_log_blockers.sh"
. "$repo/tests/make_install_flow/suite/11_rollback_restore.sh"
. "$repo/tests/make_install_flow/suite/12_logs_questions_signals.sh"
. "$repo/tests/make_install_flow/suite/13_test_hooks_escaping.sh"
. "$repo/tests/make_install_flow/suite/14_follow_up_findings.sh"
. "$repo/tests/make_install_flow/suite/15_install_output_wording.sh"
. "$repo/tests/make_install_flow/suite/16_ladder_gate.sh"
. "$repo/tests/make_install_flow/suite/17_outcome_contract.sh"
. "$repo/tests/make_install_flow/suite/18_personal_paths.sh"
