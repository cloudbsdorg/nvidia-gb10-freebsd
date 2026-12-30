#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# check-be.sh - the mount check of a native-tools test boot environment: looks into a built boot
# environment and says whether it will do what the kit says.  Run it on every built boot environment before arming
# it.  It reads only (bectl mounts read-write, so atime may change): nothing is loaded, booted or written.
#
# Usage: check-be.sh [-s SHA256FILE] [-H KERNEL_LIST] [-c COMMIT] [-U] [-m MOUNTED_ROOT | BE]
#   BE         a boot environment to mount with bectl (run as root)
#   -m ROOT    check the tree already mounted at ROOT instead
#   -s FILE    the hash list it was built from (default $GB10_WORK/logs/native-tools/stage/SHA256.txt,
#              GB10_WORK defaulting to $HOME/work/gb10)
#   -c COMMIT  the commit the kit must record (default HEAD of this repository)
#   -U         do not check root ownership (the host test installs without root; only with -m)
# Environment: with GB10_TEST_HOOKS=1, not root and NVNT_NO_GIT_CHECK=1, an archive without git metadata is still
# checked; the commit comparisons fail, as the host test already expects, instead of hiding every later check.
# NVNT_TEST_PATH names a directory of stub tools that come first on PATH (the hook make-be.sh has): the host test
# uses it to give the kit a kldxref that reads the name of the file it is given.
#
# Checks, each printed "ok" or "FAIL"; exit 0 when all are ok, 1 when one failed, 2 on a usage error:
#   - staged files: the eight files of the list (and the optional native CUDA files libcuda.so.1, cuda_mem_probe,
#     cuda_launch_probe, cuda_stream_vmm_probe and nvptx-compile when the clone has them, all or none of
#     libcuda.so.1, cuda_launch_probe and nvptx-compile, and cuda_stream_vmm_probe only with those three) equal their
#     full hashes, are root-owned (0444, nvrm-info, mem_probe, chan_probe, launch_probe, cuda_mem_probe,
#     cuda_launch_probe, cuda_stream_vmm_probe and nvptx-compile 0555), are
#     not symbolic links; no other file is in /boot/modules.nvnative-test; each .ko has no Linuxulator, LinuxKPI or drm
#     dependency (kldxref -d -v) and no undefined linux_, lkpi_ or linuxkpi_ symbol; nvrm-info, libnvrm.so.1,
#     mem_probe, chan_probe and launch_probe are FreeBSD-branded;
#   - no Linux: rc.conf has linux_enable="NO", kld_list holds no amdgpu, radeonkms, i915kms, drm, dmabuf, nvidia or
#     linux module, devmatch_blocklist (rc.conf and loader.conf) names amdgpu and linuxkpi; no later rc.conf file and
#     no rc.conf.d file for linux, kld or devmatch overrides them; no loader.conf loads such a module; no nvidia
#     module in /boot/modules or /boot/kernel; no enabled rc.d service loads such a module by itself (a
#     required_modules entry: drm_ready loads amdgpu), and cloudbsd_hwprobe, when it is enabled, has the command
#     "probe" (it loads no KMS driver);
#   - the kit: the version file holds the commit; the rc script, guard.sh, summarize.py, gpu-detect.sh, the schema,
#     testboot-return and this script are the commit's; gpu-detect.sh and testboot-return equal their VENDOR pins;
#     every static row has a known status;
#   - dead-man (static): the rc script arms the timer before its first kldload and gates the loads on it, the default
#     matches the kit minutes. rcorder places the early script before kld, devmatch and LOGIN.
#     The clone takes over SBSA before fsck, has all four panic settings in loader.conf and
#     sysctl.conf, and names a swap dump device. Require KDB_UNATTENDED, SW_WATCHDOG and sbsa_wdt.
#     The marker holds the test BE name, the shutdown call
#     uses only nvidia_native_tools_testboot_shutdown, and shutdown(8) is in the clone; loader.conf has the panic settings;
#   - order: the firmware module is loaded before nvidia.ko, the GPU is opened as root before nvrm-info runs; the
#     MT7925 rows come after env-after, Bluetooth first, Wi-Fi (LinuxKPI) last before done;
#   - the MT7925 stages: bt/ holds exactly its SHA256.txt and the files it lists, each
#     its hash, every module FreeBSD-native; wifi/ holds exactly its SHA256SUMS and the files it lists, each its hash,
#     and every dependency the modules declare is exported by the clone's kernel.test (or the stage) in a version
#     their range accepts, and the clone carries the Wi-Fi firmware; files root-owned 0444, directories 0755;
#     rc.conf.d switches a row on (_bt, _wifi = "YES") exactly
#     when its directory is staged.  Without them nothing of either is required;
#   - the one-shot is enabled, every other *_testboot_enable is NO, the owner of the run directory is recorded, and
#     the copy-out directory is absolute and not on a boot environment dataset (zfs list of its nearest existing
#     parent, on this host).

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
# the stub tools of the host test come first (the same hook make-be.sh has: NVNT_TEST_PATH is a directory of stub
# tools, and the kit reads the dependencies of a module with kldxref)
[ -z "${NVNT_TEST_PATH:-}" ] || { PATH=$NVNT_TEST_PATH:$PATH; export PATH; }
KITDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$KITDIR/../.." && pwd)
. "$KITDIR/guard.sh"
. "$KITDIR/boot-safety.sh"
WORK=${GB10_WORK:-$HOME/work/gb10}
SHAFILE=$WORK/logs/native-tools/stage/SHA256.txt
SHAFILE_GIVEN=0
COMMIT=
MNT=
NOOWNER=0
help() { awk 'NR >= 5 && /^#/ { sub(/^# ?/, ""); print; next } NR >= 5 { exit }' "$0"; exit 0; }
KHASH=
usage() { echo "check-be.sh: ${1:-give a boot environment or -m ROOT} (check-be.sh -h shows every option)" >&2; exit 2; }
while [ $# -gt 0 ]; do
	case $1 in
	-H) [ $# -ge 2 ] || usage "-H needs a value"; KHASH=$2; [ -n "$KHASH" ] || usage "empty kernel list"; shift 2 ;;
	-s) [ $# -ge 2 ] || usage "-s needs a value"; SHAFILE=$2; SHAFILE_GIVEN=1; shift 2 ;;
	-c) [ $# -ge 2 ] || usage "-c needs a value"; COMMIT=$2; shift 2 ;;
	-m) [ $# -ge 2 ] || usage "-m needs a value"; MNT=$2; shift 2 ;;
	-U) NOOWNER=1; shift ;;
	-h | --help) help ;;
	-*) usage "unknown argument: $1" ;;
	*) break ;;
	esac
done
BE=${1:-}
[ -n "$MNT" ] || [ -n "$BE" ] || usage
[ -z "$MNT" ] || [ -z "$BE" ] || { echo "check-be.sh: give a boot environment or -m ROOT, not both" >&2; exit 2; }
[ "$NOOWNER" = 0 ] || [ -n "$MNT" ] || { echo "check-be.sh: -U is only for a tree given with -m" >&2; exit 2; }
if [ "$SHAFILE_GIVEN" = 0 ]; then guard_work_default "$(id -u)" check-be.sh -s || exit $?; fi
[ -f "$SHAFILE" ] || { echo "check-be.sh: no hash list $SHAFILE (give -s FILE)" >&2; exit 2; }
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY GIT_COMMON_DIR
git_() { git -c safe.directory="$REPO" --no-optional-locks -C "$REPO" "$@"; }
case ${COMMIT:-HEAD} in -*) echo "check-be.sh: the commit must not start with a dash" >&2; exit 2 ;; esac
NO_GIT=0
# A tree with no history to compare with: an archive (no git directory) or a repository that has no commit yet.
NO_HISTORY=0
git_ rev-parse --git-dir > /dev/null 2>&1 && git_ rev-parse --verify --quiet "HEAD^{commit}" > /dev/null 2>&1 || NO_HISTORY=1
if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ "$(id -u)" != 0 ] && [ "${NVNT_NO_GIT_CHECK:-0}" = 1 ] && [ "$NO_HISTORY" = 1 ]; then
	# An archive has no commit id: keep COMMIT empty and use NO_GIT to record the deliberate rev-parse bypass.
	NO_GIT=1; COMMIT=${COMMIT:-}
else
	if [ "$NO_HISTORY" = 1 ] && [ -z "$COMMIT" ]; then
		echo "check-be.sh: $REPO has no commit to compare with (give -c, or run it from a repository that has history)" >&2
		exit 2
	fi
	COMMIT=$(git_ rev-parse --verify --end-of-options "${COMMIT:-HEAD}^{commit}" 2> /dev/null) || { echo "check-be.sh: -c names no commit of $REPO" >&2; exit 2; }
fi

MOUNTED=0
MNTBASE=
SCR=
cleanup() {
	[ "$MOUNTED" = 0 ] || bectl umount "$BE" > /dev/null 2>&1
	[ -z "$MNTBASE" ] || { rmdir "$MNT" 2> /dev/null; rmdir "$MNTBASE" 2> /dev/null; }
	[ -z "$SCR" ] || rm -rf "$SCR"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
if [ -z "$MNT" ]; then
	[ "$(id -u)" = 0 ] || { echo "check-be.sh: run as root to mount $BE (or use -m ROOT)" >&2; exit 2; }
	MNTBASE=$(mktemp -d /var/run/nvnt-check.XXXXXXXX) || exit 2
	MNT=$MNTBASE/root
	mkdir "$MNT" || exit 2
	MOUNTED=1
	bectl mount "$BE" "$MNT" > /dev/null || { MOUNTED=0; echo "check-be.sh: cannot mount $BE" >&2; exit 2; }
fi
SCR=$(mktemp -d "${TMPDIR:-/var/run}/nvnt-check-scr.XXXXXXXX") || exit 2

# the one bare-shutdown detector (shared with tests/native_tools_kit_test.sh)
. "$(dirname "$0")/bare-shutdown-check.sh" || { echo "check-be.sh: cannot read bare-shutdown-check.sh" >&2; exit 2; }

rc=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; rc=1; }
MODS=$MNT/boot/modules.nvnative-test
KROOT=$MNT/usr/local/share/nvidia-native-tools-test
RCS=$MNT/usr/local/etc/rc.d/nvidia_native_tools_testboot
RCC=$MNT/etc/rc.conf
FILES="nvidia_gsp_ga10x_fw.ko nvidia.ko nvidia-modeset.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe"
# the native CUDA files are optional (make-be.sh): the ones that are in the clone are checked like the others
OPTIONAL="libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile gb10smmu.ko device_driver device_runtime device_ptx device_startup device_math device_occupancy device_occupancy_blocks device_directives device_sgemm device_dgemm device_cgemm device_hgemm device_grouped device_fast device_fp4 device_fp8 device_gemv device_gemv_batch device_vector_ex device_update_s device_update_d device_reduce_s device_reduce_d device_dot_s device_dot_d device_getrf_s device_getrf_d device_getrf_c device_getrs_s device_getrs_d device_getrs_c device_trsm_s device_trsm_d device_trsm_c device_trsm_batch_d device_trsm_batch_c device-cuda-rows.txt device-build.tsv compiler-build.tsv libcudart.so.13 libcublas.so.13 libcublasLt.so.13 nvptx_card_runner ptx-card.tar build-manifest.json skip-reasons.json compiler-manifest.json"
_opt=
for _f in $OPTIONAL; do [ -f "$MODS/$_f" ] && _opt="$_opt $_f"; done
# the modules a kld_list, a loader.conf or an rc.d service must not load.  The list is the one of guard.sh
# (GUARD_FORBID_RE), so the guard, make-be.sh and this script agree on it.
FORBID_RE=$GUARD_FORBID_RE
echo "check-be.sh: ${BE:-$MNT}, commit ${COMMIT:-none}, list $SHAFILE"
[ "$NO_GIT" = 0 ] || echo "check-be.sh: no git metadata; the commit comparisons below are expected to FAIL"

linked() { _acc=$MNT; for _c in $(echo "$1" | tr / ' '); do _acc=$_acc/$_c; [ ! -L "$_acc" ] || return 0; done; return 1; }
for _rel in etc/rc.d/nvidia_native_watchdog usr/sbin/watchdog usr/local/share/nvidia-native-tools-test/boot-safety.sh etc/rc.d/nvidia_native_deadman etc/sysctl.conf boot/loader.conf boot/modules.nvnative-test usr/local/share/nvidia-native-tools-test usr/local/etc/rc.d/nvidia_native_tools_testboot usr/local/etc/nvidia_native_tools_testboot.version usr/local/etc/nvidia_native_tools_testboot.marker usr/local/sbin/testboot-return etc/rc.conf etc/rc.conf.d/nvidia_native_tools_testboot sbin/shutdown; do
	if linked "$_rel"; then bad "$_rel is, or lies below, a symbolic link of the clone"; fi
done
[ -z "$(find "$MODS" "$KROOT" -type l 2> /dev/null)" ] || bad "a symbolic link lies in the staged or kit directory of the clone"

if linked etc/fstab || [ ! -f "$MNT/etc/fstab" ] ||
    ! awk -f "$KITDIR/native-fstab.awk" "$MNT/etc/fstab" > "$SCR/native.fstab" ||
    ! cmp -s "$SCR/native.fstab" "$MNT/etc/fstab"; then
	bad "unsafe compatibility mount or unreadable fstab, rebuild the native clone"
fi
# staged files
literal() { awk -v n="($1)" '$1 == "SHA256" && $2 == n && $3 == "=" && length($4) == 64 && $4 ~ /^[0-9a-f]+$/ { print $4; c++ } END { exit (c == 1 ? 0 : 1) }' "$SHAFILE"; }
_nwant=$((8 + $(printf '%s\n' $_opt | grep -c .)))
if [ -z "$_opt" ]; then _ewant="eight"; _ok="the list holds eight entries"; else _ewant="$_nwant (eight and$_opt)"; _ok="the list holds $_nwant entries (eight and the optional files:$_opt)"; fi
[ "$(grep -c '^SHA256 (' "$SHAFILE")" = "$_nwant" ] && ok "$_ok" || bad "the list $SHAFILE does not hold exactly $_ewant SHA256 entries"
# the launch row needs the library, the probe and the compiler together (libcuda.so.1 alone, with or without
# cuda_mem_probe, is the memory-only stage); cuda_mem_probe needs the library
_lack=; for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do [ -f "$MODS/$_f" ] || _lack="$_lack $_f"; done
if [ -f "$MODS/cuda_launch_probe" ] || [ -f "$MODS/nvptx-compile" ] || [ -f "$MODS/cuda_stream_vmm_probe" ]; then
	[ -z "$_lack" ] && ok "the native CUDA launch files are all staged or none is" || bad "the native CUDA launch files are staged in part: missing$_lack"
elif [ -f "$MODS/cuda_mem_probe" ] && [ ! -f "$MODS/libcuda.so.1" ]; then
	bad "cuda_mem_probe is staged without libcuda.so.1"
else
	ok "the native CUDA launch files are all staged or none is"
fi
for _f in $FILES$_opt; do
	_w=$(literal "$_f") || { bad "the list has no single full entry for $_f"; continue; }
	[ -f "$MODS/$_f" ] || { bad "$_f is not in /boot/modules.nvnative-test"; continue; }
	_g=$(sha256 -q "$MODS/$_f")
	[ "$_g" = "$_w" ] && ok "$_f is $_g" || bad "$_f is $_g, the list says $_w"
	case $_f in nvrm-info | mem_probe | chan_probe | launch_probe | cuda_mem_probe | cuda_launch_probe | cuda_stream_vmm_probe | nvptx-compile | nvptx_card_runner | device_*) _wm=555 ;; *) _wm=444 ;; esac
	_m=$(stat -f %Lp "$MODS/$_f"); _o=$(stat -f %u "$MODS/$_f")
	if [ "$NOOWNER" = 1 ]; then [ "$_m" = "$_wm" ] && ok "$_f is mode 0$_m (owner not checked: -U)" || bad "$_f is mode $_m, not 0$_wm"
	else [ "$_m $_o" = "$_wm 0" ] && ok "$_f is root-owned, mode 0$_m" || bad "$_f is mode $_m owner uid $_o: root-owned 0$_wm wanted"; fi
done
# nvk is allowed only as a real directory (make-be.sh -K); it is checked below, and any other nvk is an extra file
_nvk=
[ -d "$MODS/nvk" ] && [ ! -L "$MODS/nvk" ] && _nvk='|nvk'
# uvm is allowed only as a real directory (make-be.sh -u native, -t): checked below
_uvmd=0; _uvmx=
[ -d "$MODS/uvm" ] && [ ! -L "$MODS/uvm" ] && { _uvmd=1; _uvmx='|uvm'; }
# bt and wifi are allowed only as real directories (make-be.sh -B, -w): checked below
_drvx=
for _d in bt wifi; do [ -d "$MODS/$_d" ] && [ ! -L "$MODS/$_d" ] && _drvx="$_drvx|$_d"; done
_extra=$(ls "$MODS" 2> /dev/null | grep -vxE "nvidia_gsp_ga10x_fw\\.ko|nvidia\\.ko|nvidia-modeset\\.ko|nvrm-info|libnvrm\\.so\\.1|mem_probe|chan_probe|launch_probe|libcuda\\.so\\.1|cuda_mem_probe|cuda_launch_probe|cuda_stream_vmm_probe|nvptx-compile|nvptx_card_runner|ptx-card\\.tar|build-manifest\\.json|compiler-manifest\\.json|skip-reasons\\.json|device_driver|device_runtime|device_ptx|device_startup|device_math|device_occupancy|device_occupancy_blocks|device_directives|device_sgemm|device_dgemm|device_cgemm|device_hgemm|device_grouped|device_fast|device_fp4|device_fp8|device_gemv|device_gemv_batch|device_vector_ex|device_update_s|device_update_d|device_reduce_s|device_reduce_d|device_dot_s|device_dot_d|device_getrf_s|device_getrf_d|device_getrf_c|device_getrs_s|device_getrs_d|device_getrs_c|device_trsm_s|device_trsm_d|device_trsm_c|device_trsm_batch_d|device_trsm_batch_c|device-cuda-rows[.]txt|device-build[.]tsv|compiler-build[.]tsv|libcudart[.]so[.]13|libcublas[.]so[.]13|libcublasLt[.]so[.]13|gb10smmu\\.ko$_nvk$_uvmx$_drvx" | tr '\n' ' ')
[ -z "$_extra" ] && ok "no other file is staged (no nvidia-drm.ko, no Linux bridge)" || bad "other files are staged: $_extra"
# the staged NVK build (make-be.sh -K): the contents of nvk/ are exactly the files of nvk/SHA256.txt (the rules of
# guard_nvk_stage: relative paths, every hash, FreeBSD-branded ELF, the needed files) and the directories they need,
# nothing else; files root-owned 0555, the list 0444, directories root-owned 0755.  Names are read line by line, so a
# name with a blank or a glob character is checked like any other.
if [ -n "$_nvk" ]; then
	_nl=$(guard_nvk_stage "$MODS/nvk") && ok "nvk/: every file of the list equals its hash, is a FreeBSD-branded ELF, and the needed files are listed" || { bad "nvk/: ${_nl#error }"; _nl=; }
	(cd "$MODS/nvk" && find . -mindepth 1 ! -type d | sed 's|^\./||' | sort) > "$SCR/nvk-files"
	(cd "$MODS/nvk" && find . -mindepth 1 -type d | sed 's|^\./||' | sort) > "$SCR/nvk-dirs"
	if [ -n "$_nl" ]; then
		printf '%s\nSHA256.txt\n' "$_nl" | sort > "$SCR/nvk-want"
		# every ancestor directory of a listed file, and no other directory
		printf '%s\n' "$_nl" | while IFS= read -r _p; do
			_d=$(dirname "$_p"); while [ "$_d" != . ]; do echo "$_d"; _d=$(dirname "$_d"); done
		done | sort -u > "$SCR/nvk-wantdirs"
		if cmp -s "$SCR/nvk-want" "$SCR/nvk-files" && cmp -s "$SCR/nvk-wantdirs" "$SCR/nvk-dirs"; then ok "nvk/ holds the files of its list, the list and the directories they need, nothing else"
		else bad "nvk/ does not hold exactly the files of its SHA256.txt and their directories: $(cat "$SCR/nvk-files" "$SCR/nvk-dirs" | tr '\n' ' ')"; fi
	fi
	[ -z "$(find "$MODS/nvk" -type l 2> /dev/null)" ] || bad "nvk/ holds a symbolic link"
	_nbad=
	while IFS= read -r _p; do
		printf '%s\n' "${_p##*/}" "$_p" | grep -Eiq "$FORBID_RE" && _nbad="$_nbad $_p"
	done < "$SCR/nvk-files"
	[ -z "$_nbad" ] && ok "nvk/ holds no Linux, LinuxKPI, drm or nvidia name" || bad "nvk/ holds a forbidden name:$_nbad"
	_nm=
	nvk_mode() {	# nvk_mode <path under nvk/> <wanted mode>: appends to _nm when the mode or the owner is not the wanted one
		_nmo=$(stat -f %Lp "$MODS/nvk/$1"); _nuid=$(stat -f %u "$MODS/nvk/$1")
		if [ "$NOOWNER" = 1 ]; then [ "$_nmo" = "$2" ] || _nm="$_nm nvk/$1:mode-$_nmo"
		else [ "$_nmo $_nuid" = "$2 0" ] || _nm="$_nm nvk/$1:mode-$_nmo-uid-$_nuid"; fi
	}
	while IFS= read -r _p; do
		[ -L "$MODS/nvk/$_p" ] && continue
		if [ "$_p" = SHA256.txt ]; then nvk_mode "$_p" 444; else nvk_mode "$_p" 555; fi
	done < "$SCR/nvk-files"
	nvk_mode . 755
	while IFS= read -r _p; do [ -L "$MODS/nvk/$_p" ] || nvk_mode "$_p" 755; done < "$SCR/nvk-dirs"
	[ -z "$_nm" ] && ok "nvk/: the files are 0555, the list 0444, the directories 0755 (owner root unless -U)" || bad "nvk/: wrong mode or owner (0555 root files, 0444 root list, 0755 root directories wanted):$_nm"
fi
# the staged uvm-bsd files (make-be.sh -u native and -t): uvm/ holds exactly the module, the three test programs and the
# list; every hash equals, the programs are FreeBSD-branded ELF, the module has no Linux or LinuxKPI dependency; root-owned
# 0444 (module, list) and 0555 (programs); no symbolic link
if [ "$_uvmd" = 1 ]; then
	_ul=$(guard_uvm_stage "$MODS/uvm") && ok "uvm/: every file of the list equals its hash, the programs are FreeBSD-branded ELF, and the module and the three programs are listed" || { bad "uvm/: ${_ul#error }"; _ul=; }
	(cd "$MODS/uvm" && find . -mindepth 1 | sed 's|^\./||' | sort | tr '\n' ' ') > "$SCR/uvm-files"
	[ "$(cat "$SCR/uvm-files")" = "SHA256.txt nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race " ] && ok "uvm/ holds the module, the three programs and the list, nothing else" || bad "uvm/ does not hold exactly the module, the three programs and the list: $(cat "$SCR/uvm-files")"
	[ -z "$(find "$MODS/uvm" -type l 2> /dev/null)" ] || bad "uvm/ holds a symbolic link"
	_um=
	for _p in . SHA256.txt nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race; do
		[ -e "$MODS/uvm/$_p" ] || continue
		case $_p in .) _w=755 ;; SHA256.txt | nvidia-uvm.ko) _w=444 ;; *) _w=555 ;; esac
		_mo=$(stat -f %Lp "$MODS/uvm/$_p"); _uid=$(stat -f %u "$MODS/uvm/$_p")
		if [ "$NOOWNER" = 1 ]; then [ "$_mo" = "$_w" ] || _um="$_um uvm/$_p:mode-$_mo"
		else [ "$_mo $_uid" = "$_w 0" ] || _um="$_um uvm/$_p:mode-$_mo-uid-$_uid"; fi
	done
	[ -z "$_um" ] && ok "uvm/: the module and the list are 0444, the programs 0555, the directory 0755 (owner root unless -U)" || bad "uvm/: wrong mode or owner:$_um"
	if [ -f "$MODS/uvm/nvidia-uvm.ko" ]; then
		_d=$(guard_kld_deps "$SCR/kd" "$MODS/uvm/nvidia-uvm.ko" | tr '\n' ' ')
		if [ -z "$_d" ]; then bad "kldxref reports no dependency for uvm/nvidia-uvm.ko: it could not read it"
		elif printf '%s\n' $_d | grep -Eiq 'linux|drm|dmabuf'; then bad "uvm/nvidia-uvm.ko depends on $_d: not native, and a Linux-dependent module is never staged to be loaded"
		else ok "uvm/nvidia-uvm.ko depends only on $_d"; fi
		_l=$(guard_undef "$MODS/uvm/nvidia-uvm.ko") && ok "uvm/nvidia-uvm.ko: ${_l#* }" || bad "uvm/nvidia-uvm.ko: ${_l#* }"
	fi
fi
# drv_modes <dir>: the directory is 0755 and every file 0444 (root unless -U); prints what is not
drv_modes()
{
	_dmx=
	for _p in . $(ls "$1"); do
		case $_p in .) _w=755 ;; *) _w=444 ;; esac
		_mo=$(stat -f %Lp "$1/$_p"); _uid=$(stat -f %u "$1/$_p")
		if [ "$NOOWNER" = 1 ]; then [ "$_mo" = "$_w" ] || _dmx="$_dmx $_p:mode-$_mo"
		else [ "$_mo $_uid" = "$_w 0" ] || _dmx="$_dmx $_p:mode-$_mo-uid-$_uid"; fi
	done
	printf '%s' "$_dmx"
}
# the MT7925 Bluetooth stage (make-be.sh -B)
if [ -d "$MODS/bt" ] && [ ! -L "$MODS/bt" ]; then
	if _bl=$(guard_bt_stage "$MODS/bt" "$SCR/kd"); then
		ok "bt/: every file of $GUARD_BT_LIST equals its hash and every module is FreeBSD-native ($(echo $_bl))"
		[ "$(ls "$MODS/bt" | sort | tr '\n' ' ')" = "$(printf '%s\n' $_bl "$GUARD_BT_LIST" | sort | tr '\n' ' ')" ] && ok "bt/ holds its list and the files it lists, nothing else" || bad "bt/ does not hold exactly its list and the files it lists: $(ls "$MODS/bt" | tr '\n' ' ')"
	else
		bad "bt/: ${_bl#* }"
	fi
	[ -z "$(find "$MODS/bt" -mindepth 1 \( -type l -o -type d \) 2> /dev/null)" ] || bad "bt/ holds a symbolic link or a directory"
	_dmx=$(drv_modes "$MODS/bt"); [ -z "$_dmx" ] && ok "bt/: the files are 0444, the directory 0755 (owner root unless -U)" || bad "bt/: wrong mode or owner:$_dmx"
else
	ok "bt/ is not staged: the row bt-mt7925 is not planned (make-be.sh -B)"
fi
# drv_switch <row> <dir> <variable>: the rc.conf.d switch is YES exactly when the stage is there
drv_switch()
{
	_sv=$(sed -n "s/^$3=\"\(.*\)\"\$/\1/p" "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null | tail -1)
	if [ -d "$MODS/$2" ]; then
		[ "$_sv" = YES ] && ok "$2: $3 is YES: the row $1 is planned" || bad "$2: $2/ is staged but $3 is '${_sv:-unset}', not YES: the row $1 would not run"
	else
		[ -z "$_sv" ] || [ "$_sv" = NO ] && ok "$2: $3 is ${_sv:-unset}: the row $1 is not planned" || bad "$2: $3 is '$_sv' and $2/ is not staged: the row $1 would fail"
	fi
}
drv_switch bt-mt7925 bt nvidia_native_tools_testboot_bt
# the compiler's card programs (row ptx-card-result, directory ptx-card) run exactly when the runner, its tar and its manifest are staged
_sv=$(sed -n 's/^nvidia_native_tools_testboot_ptx_card="\(.*\)"$/\1/p' "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null | tail -1)
if [ -f "$MODS/nvptx_card_runner" ] && [ -f "$MODS/ptx-card.tar" ] && [ -f "$MODS/compiler-manifest.json" ]; then
	[ "$_sv" = YES ] && ok "ptx_card: the switch is YES: the compiler's card programs run" || bad "ptx_card: the card programs are staged but the switch is '${_sv:-unset}', not YES: they would not run"
elif [ -f "$MODS/nvptx_card_runner" ] || [ -f "$MODS/ptx-card.tar" ] || [ -f "$MODS/compiler-manifest.json" ]; then
	bad "ptx_card: nvptx_card_runner, ptx-card.tar and compiler-manifest.json go together and only part is staged"
else
	[ -z "$_sv" ] || [ "$_sv" = NO ] && ok "ptx_card: not staged, the compiler's card programs do not run" || bad "ptx_card: the switch is '$_sv' and nothing is staged: the step would fail"
fi
# the MT7925 Wi-Fi stage (make-be.sh -w): its dependencies must resolve in the clone's kernel.test
if [ -d "$MODS/wifi" ] && [ ! -L "$MODS/wifi" ]; then
	if [ ! -f "$MNT/boot/kernel.test/kernel" ]; then
		bad "wifi/: the clone has no kernel.test: the Wi-Fi modules are built against kernel.test, not the GENERIC kernel"
	elif _wl=$(guard_wifi_stage "$MODS/wifi" "$MNT/boot/kernel.test" "$SCR/kd"); then
		ok "wifi/: every file of $GUARD_WIFI_SUMS equals its hash and every dependency of the modules is exported by the clone's kernel.test in a version their range accepts"
		[ "$(ls "$MODS/wifi" | sort | tr '\n' ' ')" = "$(printf '%s\n' $_wl "$GUARD_WIFI_SUMS" | sort | tr '\n' ' ')" ] && ok "wifi/ holds its list and the files it lists, nothing else" || bad "wifi/ does not hold exactly its list and the files it lists: $(ls "$MODS/wifi" | tr '\n' ' ')"
	else
		bad "wifi/: ${_wl#* }"
	fi
	[ -z "$(find "$MODS/wifi" -mindepth 1 \( -type l -o -type d \) 2> /dev/null)" ] || bad "wifi/ holds a symbolic link or a directory"
	_dmx=$(drv_modes "$MODS/wifi"); [ -z "$_dmx" ] && ok "wifi/: the files are 0444, the directory 0755 (owner root unless -U)" || bad "wifi/: wrong mode or owner:$_dmx"
	_fwm=; for _f in $GUARD_WIFI_FW_FILES; do [ -s "$MNT$GUARD_WIFI_FW_DIR/$_f" ] || _fwm="$_fwm $_f"; done
	[ -z "$_fwm" ] && ok "wifi: the clone carries the Wi-Fi firmware in $GUARD_WIFI_FW_DIR" || bad "wifi: the clone lacks the Wi-Fi firmware in $GUARD_WIFI_FW_DIR:$_fwm (pkg wifi-firmware-mt76-kmod-mt7925)"
else
	ok "wifi/ is not staged: the row wifi-mt7925 is not planned (make-be.sh -w)"
fi
drv_switch wifi-mt7925 wifi nvidia_native_tools_testboot_wifi
for _k in nvidia_gsp_ga10x_fw.ko nvidia.ko nvidia-modeset.ko gb10smmu.ko; do
	[ -f "$MODS/$_k" ] || continue
	_d=$(guard_kld_deps "$SCR/kd" "$MODS/$_k" | tr '\n' ' ')
	if [ -z "$_d" ]; then bad "kldxref reports no dependency for $_k: it could not read it"
	elif printf '%s\n' $_d | grep -Eiq 'linux|drm|dmabuf'; then bad "$_k depends on $_d: not native"
	else ok "$_k depends only on $_d"; fi
	_l=$(guard_undef "$MODS/$_k") && ok "${_l#* }" || bad "${_l#* }"
	_l=$(guard_ko_linker "$MODS/$_k") && ok "${_l#* }" || bad "${_l#* }"
done
for _f in nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe $_opt; do
	[ -f "$MODS/$_f" ] || continue
	case $_f in *.ko) continue ;; esac	# a kernel module has no FreeBSD brand; its dependencies are checked above
	if [ "$_f" = build-manifest.json ] || [ "$_f" = compiler-manifest.json ] || [ "$_f" = skip-reasons.json ]; then
		ok "$_f: the builder's evidence, checked by its hash"
		continue
	fi
	if [ "$_f" = ptx-card.tar ]; then
		ok "ptx-card.tar: the card programs, checked by its hash"
		continue
	fi
	if [ "$_f" = device-cuda-rows.txt ]; then
		_l=$(guard_device_manifest "$MODS" "$OPTIONAL") && ok "${_l#* }" || bad "${_l#* }"
		continue
	fi
	if [ "$_f" = compiler-build.tsv ]; then
		_l=$(guard_compiler_record "$MODS" "$KITDIR/compiler-pin.tsv") && ok "compiler-build.tsv: ${_l#* }" || bad "${_l#* }"
		continue
	fi
	if [ "$_f" = device-build.tsv ]; then
		_l=$(guard_device_build "$MODS" "$KITDIR/compiler-pin.tsv") && ok "${_l#* }" || bad "${_l#* }"
		continue
	fi
	_l=$(guard_elf "$MODS/$_f") && ok "${_l#* }" || bad "${_l#* }"
done
if [ -f "$KROOT/SHA256.txt" ] && cmp -s "$SHAFILE" "$KROOT/SHA256.txt"; then ok "the installed hash list is the given one"; else bad "the installed hash list is missing or differs from $SHAFILE"; fi

# no Linux layer, no LinuxKPI driver
_v() { sysrc -f "$RCC" -n "$1" 2> /dev/null; }
[ "$(_v linux_enable)" = NO ] && ok "rc.conf: linux_enable=\"NO\"" || bad "rc.conf: linux_enable is '$(_v linux_enable)', not NO"
_badk=
for _k in $(_v kld_list); do _b=${_k##*/}; _b=${_b%.ko}; printf '%s\n' "$_b" | grep -Eiq "$FORBID_RE" && _badk="$_badk $_k"; done
[ -z "$_badk" ] && ok "rc.conf: kld_list is '$(_v kld_list)': no Linux, LinuxKPI, drm or nvidia module" || bad "rc.conf: kld_list loads$_badk"
_bl=" $(_v devmatch_blocklist) "
case $_bl in *" amdgpu "*" linuxkpi "*) ok "rc.conf: devmatch_blocklist names amdgpu and linuxkpi" ;; *) bad "rc.conf: devmatch_blocklist does not name amdgpu and linuxkpi: '$_bl'" ;; esac
grep -Eq '^devmatch_blocklist="(.* )?amdgpu .*linuxkpi.*"' "$MNT/boot/loader.conf" 2> /dev/null && ok "loader.conf: devmatch_blocklist kenv names amdgpu and linuxkpi" || bad "loader.conf: no devmatch_blocklist kenv naming amdgpu and linuxkpi"
# every module of the clone that depends on the Linux layer must be blocked: devmatch loads a driver of its own when
# it sees the device of it
BOOT_KERNEL=kernel
if [ -n "$KHASH" ] || [ -e "$MNT/boot/kernel.test" ] || [ -L "$MNT/boot/kernel.test" ]; then
	BOOT_KERNEL=kernel.test
	if [ -z "$KHASH" ]; then
		bad "kernel.test needs -H"
	elif linked boot/kernel.test || [ ! -f "$KHASH" ]; then
		bad "unsafe kernel.test path or missing kernel list"
	elif _result=$(/usr/local/bin/python3 -I "$KITDIR/staged-kernel.py" -- "$MNT/boot/kernel.test" "$KHASH" 2>&1); then
		ok "kernel.test manifest matches every file"
	else
		bad "kernel manifest mismatch: $_result"
	fi
fi
_lkm=$(guard_linux_modules "$SCR/lkmod" "$MNT/boot/$BOOT_KERNEL" "$MNT/boot/modules")
# the loader.conf copy of the list is a kenv string: it holds the leading words that fit (make-be.sh), the rc.conf list
# holds every module; a loader.conf value longer than a kenv string is ignored by the kernel with a warning, so no
# value of a loader file may be longer than that
_lfl="$MNT/boot/loader.conf"
for _f in boot/loader.conf.local; do [ -f "$MNT/$_f" ] && _lfl="$_lfl $MNT/$_f"; done
[ -d "$MNT/boot/loader.conf.d" ] && _lfl="$_lfl $(find "$MNT/boot/loader.conf.d" -type f | tr '\n' ' ')"
_kl=$(guard_kenv_toolong $_lfl); _ks=$?
if [ "$_ks" = 1 ]; then ok "loader files: no value is longer than $GUARD_KENV_VALUE_MAX bytes (the kernel ignores a longer kenv string)"
else bad "loader files: the kernel ignores a kenv string longer than $GUARD_KENV_VALUE_MAX bytes: $(printf '%s' "$_kl" | tr '\n' ';')"; fi
# gb10smmu.ko refuses to attach without its mode (gb10smmu(4)): a clone that carries it sets the identity mode
if [ -f "$MODS/gb10smmu.ko" ]; then
	_gm=$(sed -n 's/^gb10smmu\.mode="\{0,1\}\([^"]*\)"\{0,1\}[[:space:]]*$/\1/p' "$MNT/boot/loader.conf" 2> /dev/null | tail -1)
	[ "$_gm" = "$GUARD_GB10SMMU_MODE_IDENTITY" ] && ok "loader.conf: gb10smmu.mode is $_gm (identity), gb10smmu.ko carries it" || bad "loader.conf: gb10smmu.mode is '${_gm:-unset}', not $GUARD_GB10SMMU_MODE_IDENTITY: gb10smmu.ko refuses to attach without its mode"
fi
_lkmiss=
for _m in $_lkm; do
	case "$_bl" in *" $_m "*) ;; *) _lkmiss="$_lkmiss $_m" ;; esac
done
[ -z "$_lkmiss" ] && ok "rc.conf: devmatch_blocklist names every module that depends on the Linux layer (${_lkm:-none})" || bad "rc.conf: devmatch_blocklist does not name$_lkmiss: devmatch would load them"
_ov=0
for _f in etc/rc.conf.local usr/local/etc/rc.conf usr/local/etc/rc.conf.local; do
	[ -f "$MNT/$_f" ] || continue
	if grep -Eq '^[[:space:]]*(linux_enable|kld_list|devmatch_blocklist)[[:space:]]*=' "$MNT/$_f"; then bad "$_f overrides linux_enable, kld_list or devmatch_blocklist"; _ov=1; fi
done
for _s in linux kld devmatch; do for _d in etc/rc.conf.d usr/local/etc/rc.conf.d; do
	_l=
	[ -e "$MNT/$_d/$_s" ] || continue
	if [ "$_s" = kld ] && _l=$(guard_kld_fragment "$MNT/$_d/$_s"); then ok "${_l#* }"; continue; fi
	bad "$_d/$_s exists and would override rc.conf${_l:+ (${_l#* })}"; _ov=1
done; done
[ "$_ov" = 1 ] || ok "no later rc.conf file or rc.conf.d file overrides those settings"
_lf=
for _f in boot/loader.conf boot/loader.conf.local; do [ -f "$MNT/$_f" ] && _lf="$_lf $MNT/$_f"; done
[ -d "$MNT/boot/loader.conf.d" ] && _lf="$_lf $(find "$MNT/boot/loader.conf.d" -type f | tr '\n' ' ')"
_hit=
for _f in $_lf; do
	sed -e :a -e '/\\$/N; s/\\\n//; ta' "$_f" | grep -Eiq '^[[:space:]]*[A-Za-z0-9_-]*(linux|amdgpu|radeonkms|i915kms|drm|dmabuf|nvidia)[A-Za-z0-9_-]*_load[[:space:]]*=[[:space:]]*"?[Yy]' && _hit="$_hit $_f"
done
[ -z "$_hit" ] && ok "no loader.conf loads a Linux, LinuxKPI, drm or nvidia module" || bad "these loader files load such a module:$_hit"
_pk=$(ls "$MNT"/boot/modules/nvidia*.ko "$MNT"/boot/kernel/nvidia*.ko 2> /dev/null)
[ -z "$_pk" ] && ok "no nvidia module in /boot/modules or /boot/kernel" || bad "nvidia modules outside the staged directory: $_pk"
# an enabled rc.d service that loads a forbidden module by itself: rc(8) loads the module of its required_modules
# entry after kld_list was stripped (drm_ready loads amdgpu).  The rule is generic: every rc script of the clone is
# read, and the modules its required_modules names are expanded with the rc.conf variables it uses.  A service whose
# modules cannot be read is a FAIL too: a service that is not read is a service that is not known.  A service whose
# enable state cannot be read (its script has no rcvar: devd starts it per device) cannot be turned off, so it is a
# FAIL only when the modules it loads are forbidden.
# rc_refuse <service> <modules>: the reason the service cannot be known to load nothing, as a FAIL
rc_refuse()
{
	case $2 in
	unknown-enable\|*)
		bad "the rc.d service $1 has an enable state that cannot be read and its required_modules loads ${2#unknown-enable|}: rc(8) loads it by itself"
		;;
	*)
		bad "the rc.d service $1 has a required_modules entry that could not be read ($2): it cannot be known to load nothing"
		;;
	esac
}
guard_rc_offenders "$MNT" "$FORBID_RE" > "$SCR/rc-offenders.txt"
while IFS='|' read -r _svc _rcvar _mods; do
	if [ "$_rcvar" = '?' ]; then
		rc_refuse "$_svc" "$_mods"
		continue
	fi
	bad "the rc.d service $_svc ($_rcvar) is enabled and its required_modules loads $_mods: rc(8) loads it by itself"
done < "$SCR/rc-offenders.txt"
# the hwprobe service loads the KMS driver of the card it finds, unless its command is "probe" (Server).  Its loading
# is not through a required_modules entry, but through the probe it runs.
if guard_hwprobe_loads "$MNT" > "$SCR/hwprobe.txt" 2> /dev/null; then
	_hpc=$(cut -d'|' -f2 "$SCR/hwprobe.txt")
	bad "cloudbsd_hwprobe is enabled with command='$_hpc': it loads the KMS driver of the card it finds; set cloudbsd_hwprobe_command=\"probe\""
else
	ok "cloudbsd_hwprobe loads no KMS driver (it is off, or its command is probe)"
fi
# a devd rule that loads a driver by itself (kldload, or the hwprobe when it applies the driver)
while IFS='|' read -r _f _w; do
	[ -n "$_f" ] || continue
	bad "the devd rule $_f $_w: it loads a driver by itself"
done <<EOF
$(guard_devd_loaders "$MNT" "$FORBID_RE")
EOF

# the kit
_ver=$(cat "$MNT/usr/local/etc/nvidia_native_tools_testboot.version" 2> /dev/null || echo none)
[ "$_ver" = "$COMMIT" ] && ok "the clone records commit $_ver" || bad "the clone records '$_ver', not $COMMIT"
_marker=$MNT/usr/local/etc/nvidia_native_tools_testboot.marker
_marked_be=$(sed -n '1p' "$_marker" 2> /dev/null)
if [ ! -f "$_marker" ]; then
	bad "the test boot environment marker is not installed"
elif [ -n "$BE" ]; then
	[ "$_marked_be" = "$BE" ] && ok "the marker holds the test boot environment name $BE" || bad "the marker holds '$_marked_be', not $BE"
elif printf '%s\n' "$_marked_be" | grep -Eq '^nvidia-native-tools-test-[0-9]{8}-[1-9][0-9]*$'; then
	ok "the marker holds a native-tools test boot environment name ($_marked_be)"
else
	bad "the marker holds '$_marked_be', not a native-tools test boot environment name"
fi
for _p in boot-safety.sh:"$KROOT/boot-safety.sh" nvidia_native_watchdog:"$MNT/etc/rc.d/nvidia_native_watchdog" nvidia_native_deadman:"$MNT/etc/rc.d/nvidia_native_deadman" nvidia_native_tools_testboot:"$RCS" guard.sh:"$KROOT/guard.sh" summarize.py:"$KROOT/summarize.py" gpu-detect.sh:"$KROOT/gpu-detect.sh" native-tools-summary.schema.json:"$KROOT/native-tools-summary.schema.json" testboot-return:"$MNT/usr/local/sbin/testboot-return" check-be.sh:"$KROOT/repo/tests/native-tools-testboot/check-be.sh"; do
	_n=${_p%%:*}; _dst=${_p#*:}
	[ -f "$_dst" ] || { bad "$_n is not installed ($_dst)"; continue; }
	git_ show "$COMMIT:tests/native-tools-testboot/$_n" 2> /dev/null | cmp -s - "$_dst" && ok "$_n is the one of commit $COMMIT" || bad "$_n differs from the one of commit $COMMIT"
done
# the pin of the compiler (when the commit has one) is installed with the kit and is the commit's: the kit row compares the staged compiler with it
if git_ show "$COMMIT:tests/native-tools-testboot/compiler-pin.tsv" > /dev/null 2>&1; then
	git_ show "$COMMIT:tests/native-tools-testboot/compiler-pin.tsv" 2> /dev/null | cmp -s - "$KROOT/compiler-pin.tsv" && ok "compiler-pin.tsv is the one of commit $COMMIT" || bad "compiler-pin.tsv is not installed with the kit, or differs from the one of commit $COMMIT"
fi
pin() { git_ show "$COMMIT:tests/native-tools-testboot/VENDOR" 2> /dev/null | awk -v f="$1" '$1 == "file" && $3 == f { on = 1; next } $1 == "file" { on = 0 } on && $1 == "sha256" { print $3; exit }'; }
for _p in gpu-detect.sh:"$KROOT/gpu-detect.sh" testboot-return:"$MNT/usr/local/sbin/testboot-return"; do
	_n=${_p%%:*}; _w=$(pin "$_n")
	[ -n "$_w" ] && [ "$(sha256 -q "${_p#*:}" 2> /dev/null)" = "$_w" ] && ok "$_n equals its VENDOR pin" || bad "$_n does not equal its VENDOR pin ${_w:-none}"
done
for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race prime-import render-uapi; do
	case $_r in uvm-*)
		if [ "$_uvmd" = 1 ]; then
			[ ! -e "$KROOT/static-rows/$_r" ] && ok "row $_r runs at boot (a native nvidia-uvm.ko is staged): no static row" || bad "row $_r has a static row although a native nvidia-uvm.ko is staged"
			continue
		fi ;;
	esac
	_s=$(head -1 "$KROOT/static-rows/$_r" 2> /dev/null)
	case $_s in needs-linux | needs-linuxkpi | not-available) ok "static row $_r: $_s" ;; *) bad "static row $_r has status '${_s:-none}'" ;; esac
done

# dead-man and order (static)
lineof() { grep -n "$1" "$RCS" 2> /dev/null | grep -v '^[0-9]*:[[:space:]]*#' | head -1 | cut -d: -f1; }
# markof <name>: the line of the "# check-be: <name>" marker the rc script puts on (or just before) each step checked here
markof() { grep -n "# check-be: $1\( \|$\)" "$RCS" 2> /dev/null | head -1 | cut -d: -f1; }
if [ -f "$RCS" ]; then
	_arm=$(markof deadman-arm); _first=$(lineof 'kldload ')
	_gate=$(markof deadman-gate)
	_lrc=$(lineof '^load_rc_config \$name'); _def1=$(lineof '^: "\${nvidia_native_tools_testboot_')
	[ -n "$_lrc" ] && [ -n "$_def1" ] && [ "$_lrc" -lt "$_def1" ] && ok "rc.conf.d is read (line $_lrc) before the defaults (line $_def1)" || bad "load_rc_config (line ${_lrc:-none}) is not before the defaults (line ${_def1:-none}): settings of rc.conf.d would be ignored"
	[ -n "$_arm" ] && [ -n "$_first" ] && [ "$_arm" -lt "$_first" ] && ok "dead-man: checked (line $_arm) before the first kldload (line $_first)" || bad "dead-man: not checked before the first kldload (arm ${_arm:-none}, kldload ${_first:-none})"
	[ -n "$_gate" ] && [ -n "$_first" ] && [ "$_gate" -lt "$_first" ] && ok "dead-man: a timer that is not pending loads nothing (line $_gate)" || bad "dead-man: no gate on the timer before the first kldload"
	grep -q '"\$nvidia_native_tools_testboot_shutdown" -r "+\$nvidia_native_tools_testboot_deadman"' "$RCS" && ok "dead-man: the timer is shutdown -r +N through nvidia_native_tools_testboot_shutdown" || bad "dead-man: no variable-only shutdown -r request"
	grep -q 'nvidia_native_tools_testboot_shutdown' "$RCS" && ok "dead-man: the installed rc script has the shutdown override" || bad "dead-man: the installed rc script has no shutdown override"
	# the one bare-call detector, shared with the host test: bare-shutdown-check.sh (bare_shutdown_lines prints offending lines)
	_bare=$(bare_shutdown_lines "$RCS")
	[ -z "$_bare" ] && ok "dead-man: the installed rc script contains no bare shutdown call" || bad "dead-man: the installed rc script contains a bare shutdown call: $_bare"
	_ovr=$(cat "$RCC" "$MNT"/etc/rc.conf.local "$MNT"/usr/local/etc/rc.conf "$MNT"/usr/local/etc/rc.conf.local 2> /dev/null; find "$MNT/etc/rc.conf.d" "$MNT/usr/local/etc/rc.conf.d" -type f -exec cat {} + 2> /dev/null)
	printf '%s\n' "$_ovr" | grep -Eq '^[[:space:]]*nvidia_native_tools_testboot_(shutdown|marker|bectl)[[:space:]]*=' && bad "dead-man: an rc.conf file of the clone sets nvidia_native_tools_testboot_shutdown, _marker or _bectl" || ok "dead-man: no rc.conf file of the clone overrides the shutdown, marker or bectl variable"
	_def=$(sed -n 's/^: "\${nvidia_native_tools_testboot_deadman:=\([0-9]*\)}"$/\1/p' "$RCS")
	[ -x "$MNT/sbin/shutdown" ] && ok "dead-man: shutdown(8) is in the clone" || bad "dead-man: no shutdown(8) in the clone"
	_lo=$(markof load-order)
	grep -q 'for _k in nvidia_gsp_ga10x_fw nvidia nvidia-modeset; do' "$RCS" || _lo=
	[ -n "$_lo" ] && ok "order: the firmware module is loaded first, then nvidia.ko and nvidia-modeset.ko (line $_lo)" || bad "order: no load loop with the firmware first"
	_ro=$(markof root-open); _ni=$(markof nvrm-info)
	[ -n "$_ro" ] && [ -n "$_ni" ] && [ "$_ro" -lt "$_ni" ] && ok "order: root opens the GPU (line $_ro) before nvrm-info runs (line $_ni)" || bad "order: the root open is not before nvrm-info"
	_ea=$(markof env-after); _ed=$(markof env-after-delta); _bt=$(markof bt-row); _wf=$(markof wifi-row); _dn=$(markof done)
	[ -n "$_ea" ] && [ -n "$_ed" ] && [ -n "$_bt" ] && [ -n "$_wf" ] && [ -n "$_dn" ] && [ "$_ea" -lt "$_ed" ] && [ "$_ed" -lt "$_bt" ] && [ "$_bt" -lt "$_wf" ] && [ "$_wf" -lt "$_dn" ] \
	    && ok "order: env-after (line $_ea) and its delta (line $_ed) before bt-mt7925 (line $_bt) before wifi-mt7925 (line $_wf) before done (line $_dn)" \
	    || bad "order: the MT7925 rows are not after env-after and its delta with Wi-Fi last (env-after ${_ea:-none}, delta ${_ed:-none}, bt ${_bt:-none}, wifi ${_wf:-none}, done ${_dn:-none})"
	# drv_load is called by bt_row and wifi_row only (the rows after env-after and its delta): a call from any other function
	# could load a LinuxKPI module before the native rows, which no literal-name grep can see
	_dlo=$(guard_drv_load_sites "$RCS" 2>&1)
	[ "$_dlo" = clean ] && ok "drv_load is called only in bt_row and wifi_row" || bad "drv_load layout or call outside bt_row and wifi_row (line, what): $_dlo"
	grep -v '^[[:space:]]*#' "$RCS" | grep -vxE '[[:space:]]*if timeout -k 5 "\$_ut" kldunload nvidia-uvm > "\$OUT/nvidia-uvm-unload\.txt" 2>&1; then[[:space:]]*' | grep -vxE '[[:space:]]*timeout -k 5 "\$PT" kldunload -n "\$2" > "\$OUT/\$1\.unload-\$2\.txt" 2>&1	# check-be: driver-unload[[:space:]]*' | grep -Eq 'kldload[^"]*linux|kldunload|bectl activate' && bad "the rc script loads a linux module by a literal name, unloads other than through the nvidia-uvm line and drv_unload, or activates a BE" || ok "the rc script loads no linux module by a literal name (LinuxKPI only in wifi-mt7925, after env-after), unloads only nvidia-uvm and the MT7925 modules it loaded, activates no BE"
else
	bad "the rc script is not installed"
fi
[ ! -f "$RCS" ] || boot_safety_check

if [ "$BOOT_KERNEL" = kernel.test ]; then
	if ! grep -qx 'kernel="kernel.test"' "$MNT/boot/loader.conf" ||
	    [ "$(awk '/^[[:space:]]*kernel[[:space:]]*=/ {print}' $_lfl)" != 'kernel="kernel.test"' ]; then
		bad "loader must select kernel.test exactly once"
	else
		ok "loader selects kernel.test"
	fi
fi
# A conflicting loader fragment could bypass the supervisor altogether.
if ! grep -qx 'init_rc="/etc/rc.native-test"' "$MNT/boot/loader.conf" ||
    [ "$(awk '/^[[:space:]]*init_rc[[:space:]]*=/ {print}' $_lfl)" != 'init_rc="/etc/rc.native-test"' ]; then
	bad "init_rc must name /etc/rc.native-test exactly once"
fi
if linked etc/rc.native-test || [ ! -x "$MNT/etc/rc.native-test" ] ||
    ! cmp -s "$KITDIR/rc.native-test" "$MNT/etc/rc.native-test"; then
	bad "init_rc supervisor missing or changed"
fi
if linked sbin/init || [ ! -x "$MNT/sbin/init" ] || ! grep -aqw init_rc "$MNT/sbin/init" ||
    linked sbin/reboot || [ ! -x "$MNT/sbin/reboot" ]; then
	bad "init_rc needs a supporting /sbin/init and executable /sbin/reboot"
fi
for _script in "$RCC" "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot" "$RCS" \
    "$MNT/etc/rc.native-test" "$MNT"/etc/rc.d/nvidia_native_*; do
	/bin/sh -n "$_script" || bad "invalid startup shell syntax in $_script"
done

# the one-shot, the other kits, the copy-out directory
_rcd=$MNT/etc/rc.conf.d/nvidia_native_tools_testboot
grep -q '^nvidia_native_tools_testboot_enable="YES"$' "$_rcd" 2> /dev/null && ok "the one-shot is enabled" || bad "the one-shot is not enabled"
_ow=$(sed -n 's/^nvidia_native_tools_testboot_owner="\(.*\)"$/\1/p' "$_rcd" 2> /dev/null)
if [ -z "$_ow" ]; then
	bad "the owner of the run directory is not recorded in $_rcd (nvidia_native_tools_testboot_owner): the one-shot cannot give the results to the person who has to read them"
else
	# the owner must be a user of this boot environment, and must not be root in it: the one-shot gives the run
	# to it with chown(8), which fails for a name the boot environment does not know
	_owu=$(awk -F: -v n="$_ow" '$1 == n { print $3 }' "$MNT/etc/master.passwd" 2> /dev/null)
	if [ -z "$_owu" ]; then
		bad "the owner of the run directory ($_ow) is not a user of this boot environment: the one-shot cannot give the results to it"
	elif [ "$_owu" = 0 ]; then
		bad "the owner of the run directory ($_ow) is root in this boot environment: the results would be root-owned and unreadable by the person who has to read them"
	else
		ok "the owner of the run directory is recorded ($_ow)"
	fi
fi
_on=$(cat "$RCC" "$MNT"/etc/rc.conf.local "$MNT"/usr/local/etc/rc.conf "$MNT"/usr/local/etc/rc.conf.local 2> /dev/null; find "$MNT/etc/rc.conf.d" "$MNT/usr/local/etc/rc.conf.d" -type f -exec cat {} + 2> /dev/null)
_others=$(printf '%s\n' "$_on" | grep -E '^[[:space:]]*[A-Za-z0-9_]+_testboot_enable="?[Yy]' | grep -v '^nvidia_native_tools_testboot_enable=' | tr '\n' ' ')
[ -z "$_others" ] && ok "no other test-boot kit is enabled" || bad "other test-boot kits are enabled: $_others"
_co=$(sed -n 's/^nvidia_native_tools_testboot_copyout="\(.*\)"$/\1/p' "$_rcd" 2> /dev/null)
case $_co in
/*)
	_p=$_co; while [ ! -e "$_p" ] && [ "$_p" != / ]; do _p=$(dirname "$_p"); done
	_ds=$(zfs list -H -o name "$_p" 2> /dev/null)
	_bfs=$(zpool get -H -o value bootfs 2> /dev/null | tr '\n' ' ')
	# the boot environment's own dataset names its root, whatever bootfs says (known when bectl mounted it here)
	_own=; [ "$MOUNTED" = 0 ] || _own=$(zfs list -H -o name "$MNT" 2> /dev/null)
	_l=$(guard_copyout_dataset "$_co" "$_ds" $_bfs $_own) && ok "${_l#* }" || bad "${_l#* }"
	# the one-shot refuses a copy-out with a symbolic link in its path, and one not in plain form: say so now
	if _l=$(guard_plain_path "$_co"); then
		_acc=; _lk=
		set -f
		for _c in $(echo "$_co" | tr / ' '); do _acc=$_acc/$_c; [ ! -L "$_acc" ] || _lk=$_acc; done
		set +f
		[ -z "$_lk" ] && ok "copy-out $_co has no symbolic link in its path" || bad "copy-out $_co: $_lk is a symbolic link, and the one-shot refuses to copy through one: rebuild with make-be.sh -o and the physical path (realpath $_co)"
	else
		bad "copy-out: ${_l#* }: the one-shot would refuse the copy; rebuild with make-be.sh -o and a plain path"
	fi ;;
*) bad "copy-out '$_co' is not an absolute path" ;;
esac
# the opt-in application compatibility step: when it is on, its files are the commit's, its user is in the video group
# of the clone and its probe is installed; when it is off nothing of it is required
if grep -q '^nvidia_native_tools_testboot_app_compat="YES"$' "$_rcd" 2> /dev/null; then
	for _n in run.sh summary.py baseline.py matrix.tsv lib/words.sh lib/driver.sh lib/result.sh lib/judge.sh lib/cell.sh lib/plan.sh lib/host-facts.sh lib/preflight.sh lib/prepare.sh lib/xwrapper.sh lib/xorg-config.sh lib/vt.sh lib/hostlog.sh lib/credentials.sh lib/path-trust.sh lib/compositor.sh lib/usage.txt tools/vtsession.c drivers/nvidia.sh drivers/DEFAULT steps/with-xorg.sh steps/with-sway.sh steps/with-wayfire.sh steps/vt-return.sh steps/find-drm-node.sh; do
		_dst=$KROOT/repo/tests/app-compat/$_n
		[ -f "$_dst" ] || { bad "app-compat: tests/app-compat/$_n is not installed ($_dst)"; continue; }
		git_ show "$COMMIT:tests/app-compat/$_n" 2> /dev/null | cmp -s - "$_dst" && ok "app-compat: $_n is the one of commit $COMMIT" || bad "app-compat: $_n differs from the one of commit $COMMIT"
	done
	_au=$(sed -n 's/^nvidia_native_tools_testboot_app_compat_user="\(.*\)"$/\1/p' "$_rcd" 2> /dev/null)
	_vg=$(awk -F: '$1 == "video" { print $4 }' "$MNT/etc/group" 2> /dev/null)
	case ",$_vg," in
	*",$_au,"*) [ -n "$_au" ] && ok "app-compat: $_au is in the video group of the clone" || bad "app-compat: no user is recorded" ;;
	*) bad "app-compat: the user '$_au' is not in the video group of the clone: the programs run as that user" ;;
	esac
	_ap=$(sed -n 's/^nvidia_native_tools_testboot_app_compat_probe="\(.*\)"$/\1/p' "$_rcd" 2> /dev/null)
	if [ -z "$_ap" ]; then
		ok "app-compat: no seat probe is recorded: the session cells will be errors (make-be.sh -Q)"
	elif [ -f "$MNT$_ap" ] && [ -x "$MNT$_ap" ]; then
		ok "app-compat: the seat probe is installed ($_ap)"
	else
		bad "app-compat: the seat probe $_ap is not an installed program"
	fi
	_ac=$(sed -n 's/^nvidia_native_tools_testboot_app_compat_credentials="\(.*\)"$/\1/p' "$_rcd" 2> /dev/null)
	if [ -z "$_ac" ]; then
		ok "app-compat: no credentials are recorded: the lock row cells will be missing (make-be.sh -W)"
	elif [ -f "$MNT$_ac" ] && [ "$(stat -f '%Lp %u' "$MNT$_ac" 2> /dev/null)" = "600 0" ]; then
		ok "app-compat: the credentials are installed, root only, mode 600 ($_ac)"
	else
		bad "app-compat: the credentials $_ac are not an installed file owned by root with mode 600"
	fi
	[ -x "$MNT/usr/local/bin/wtype" ] && ok "app-compat: wtype is in the clone (the lock row types the password with it)" || bad "app-compat: no /usr/local/bin/wtype in the clone: the lock row cannot type the password"
else
	ok "app-compat: the step is off (the default): nothing of it is required"
fi
[ -x "$MNT/usr/local/bin/python3" ] && ok "python3 is in the clone (summarize.py needs it)" || bad "no /usr/local/bin/python3 in the clone: summary.json would not be written"
grep -Eq '^nvidia_native_tools_testboot_vram="[0-9]+"$' "$_rcd" 2> /dev/null && grep -Eq '^nvidia_native_tools_testboot_vram_reserve="[0-9]+"$' "$_rcd" 2> /dev/null && grep -Eq '^nvidia_native_tools_testboot_sm="[0-9]+\.[0-9]+"$' "$_rcd" 2> /dev/null && ok "the board's nominal VRAM, the largest VRAM reserve and the compute capability are set: $(grep -E '_(vram|vram_reserve|sm)=' "$_rcd" | tr '\n' ' ')" || bad "the board's nominal VRAM, VRAM reserve (make-be.sh -R) or compute capability is not set in $_rcd"

if [ "$rc" = 0 ]; then echo "check-be.sh: all checks passed"; else echo "check-be.sh: FAILED: do not arm this boot environment; fix what failed above, or remove it (bectl destroy ${BE:-BE}) and build a new one with make-be.sh -n N"; fi
exit $rc
