#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# make-be.sh - assemble the one-shot boot environment that measures the NVIDIA card with native FreeBSD tools only: no Linuxulator, no LinuxKPI, no Linux binary.
#
# Usage: make-be.sh [-N NORMAL_BE] [-b BASE_BE] [-D YYYYMMDD] [-n SEQ] [-m STAGEDIR] [-s SHA256FILE] [-K NVKDIR] [-k KERNELDIR -H LIST] [-o COPYOUT]
#                   [-V VRAM_BYTES] [-R RESERVE_BYTES] [-S SM] [-u UVM_KO] [-t UVM_TESTS] [-d DRM_KO] [-c CHAN_STRESS]
#                   [-C CHAN_STRESS_SECONDS] [-T PROBE_TIMEOUT] [-A [-Q PROBE] [-W CREDENTIALS]] [-B BTDIR] [-w WIFIDIR]
#                   [--dry-run] [--activate]      (run as root)
#   -N NORMAL_BE  the boot environment the host returns to (default cloudbsd-current)
#   -b BASE_BE    the boot environment to clone (default NORMAL_BE)
#   -D, -n        the name is nvidia-native-tools-test-<DATE>-<SEQ> (today, 1); an existing name is refused with the
#                 next free SEQ
#   -m STAGEDIR   the staged build (default $GB10_WORK/logs/native-tools/stage): nvidia_gsp_ga10x_fw.ko,
#                 nvidia.ko, nvidia-modeset.ko, nvrm-info, libnvrm.so.1, mem_probe, chan_probe and launch_probe, built from
#                 nvidia-gb10-freebsd main
#                 The native CUDA files are optional in the stage: libcuda.so.1, cuda_mem_probe (row cuda-mem),
#                 cuda_launch_probe and nvptx-compile (row cuda-native-launch: a CUDA program compiled by our compiler,
#                 launched through our libcuda on the GPU), and cuda_stream_vmm_probe (row cuda-stream-event-vmm: two
#                 streams, an event dependency and a virtual memory mapping through our libcuda; it goes with the
#                 other three, and without it that row is not-available).  libcuda.so.1, cuda_launch_probe and nvptx-compile go
#                 together (a stage with the probe or the compiler and not all three is refused; libcuda.so.1 with
#                 cuda_mem_probe alone is the memory-only stage and is accepted), and a stage with none of them gives
#                 a boot whose cuda-native-launch row fails and names the missing files (never a skip).
#   -s FILE       the hash list (default STAGEDIR/SHA256.txt): eight lines SHA256 (name) = <64 hex>, and one more line
#                 for every optional file the stage carries
#   -K NVKDIR     a staged NVK build:
#                 lib/libvulkan_nvk_nvrm.so, lib/libnvrm.so.1, bin/nvk-nvrm-compute, bin/nvk-nvrm-probe and
#                 bin/nvk-nvrm-draw, with
#                 NVKDIR/SHA256.txt listing every file as SHA256 (relative/path) = <64 hex>.  Each file equals its
#                 hash and is a FreeBSD-branded ELF; they are installed into the new directory
#                 /boot/modules.nvnative-test/nvk, and the one-shot runs vulkaninfo --summary, the compute
#                 dispatch and the draw test with them (row nvk-nvrm-vulkan).  Without -K that row is not-available.
#   -o COPYOUT    where the one-shot copies its run (default $GB10_WORK/logs/native-tools-testboot);
#                 an absolute path on a dataset outside the boot environments
#   -k DIR -H LIST install a flat kernel directory as /boot/kernel.test, with
#                 BSD SHA256 (./kernel/file) entries for every file. Keep LIST for check-be.
#   -V, -R, -S    what the board is, for boot_nvrm_info.sh (defaults: the the Ampere Altra host board, in
#                 tests/libnvrm/board-the Ampere Altra host.env):
#                 -V the NOMINAL VRAM in bytes (0 for a unified-memory part);
#                 -R the most the driver may reserve of it, in bytes, below -V unless -V is 0 (refused otherwise,
#                 as the boot would); the reported VRAM must lie in [nominal - reserve, nominal];
#                 -S the COMPUTE CAPABILITY major.minor, compared with compute_capability_major/minor, not
#                 with the RM's own SM numbering
#   -u UVM_KO     the nvidia-uvm.ko whose dependencies decide the uvm rows; without it they are not-available.
#                 A module that depends on the Linuxulator (or LinuxKPI) is only read, never installed: its rows are
#                 needs-linux (needs-linuxkpi).  A NATIVE module (no Linux or LinuxKPI dependency, no undefined Linux
#                 symbol) is installed into /boot/modules.nvnative-test/uvm and the one-shot loads it after
#                 nvidia.ko, runs the uvm-bsd tests as the rows uvm-ioctl-suite, uvm-owner-probe and uvm-owner-race,
#                 and unloads it again; that needs -t
#   -t UVM_TESTS  the uvm-bsd test programs of the same commit, built natively (cc -I sys, tests/ioctl in
#                 nvidia-uvm-freebsd): a directory with uvm_ioctl_test, uvm_owner_probe, uvm_owner_race and
#                 SHA256.txt (SHA256 (name) = <64 hex> for each of the three).  Refused without a native -u, and a
#                 native -u is refused without it; each file is hashed and must be a FreeBSD-branded ELF
#   -d DRM_KO     the nvidia-drm.ko whose dependencies decide the PRIME row; without it that row is not-available;
#                 the module is read, never installed
#   -c N          how many semaphore releases the channel probe pushes in its stress loop (default 100000)
#   -C S          how long that stress loop may run, in seconds (default 300); the probe stops earlier when it is done
#   -T S          how long a probe row may run, in seconds (default 120); a probe that waits for a GPU that will not
#                 answer is killed when the time is up, and its row says "timed out"
#   -A            run the application compatibility step after the probe rows (off by default): the rows of
#                 tests/app-compat/matrix.tsv (a sway session and a wayfire session on nvidia-drm, a VT switch away from a locked session
#                 and back, one Xorg smoke row) run as an ungranted video-group user, as the granted session user and
#                 as root (an identity whose matrix cell says n/a is skipped), one result line each (row app-compat).  The step stops before the dead-man timer runs out.  The user is the owner of the run directory, who must be in the
#                 video group of the boot environment.  The build prints the dry run of the step, which says which
#                 packages are missing on this host.
#   -Q PROBE      with -A: the program that grants and revokes the seat (display_write_probe of
#                 tests/seat-display-write-host); it is installed in the kit.  Without it the session cells are errors
#   -W FILE       with -A: the credentials of the lock row (USER:PASSWORD lines, throwaway passwords of the test hosts, a
#                 root: line); installed in the kit, root only, mode 600, and handed to the runner (-k).  wtype, which types the
#                 password into the lock screen, is installed into the boot environment when -A is on
#   -B BTDIR      optional row bt-mt7925: the ng_ubt module(s) and BT_RAM_CODE_MT7925_1_1_hdr.bin
#                 with BTDIR/SHA256.txt (SHA256 (name) = <64 hex> for every file; the modules load in the order of the
#                 list).  Every file equals its hash and every module is a FreeBSD-native ELF (no Linux-layer dependency,
#                 no undefined Linux symbol, linked by LLD); they go to /boot/modules.nvnative-test/bt, and the module
#                 names are added to the clone's devmatch_blocklist so the stock module does not take the device first.
#                 The row runs after env-after and proves that 13d3:3630 stays unattached ( ignores it until a
#                 firmware loader exists); the firmware image is hashed, not installed.  Without -B the row is not
#                 planned: the run reads as it did without it
#   -w WIFIDIR    opt-in row wifi-mt7925, last of all: mt76_core.ko and if_mt7925.ko built against the
#                 staged kernel.test (-k), with WIFIDIR/SHA256SUMS ("<64 hex>  <name>").  Each module equals its line,
#                 and every dependency it declares (MODULE_DEPEND, read by kldxref -d -v: kernel, linuxkpi,
#                 linuxkpi_wlan, mt76_core) is exported by kernel.test (or the stage) in a version its range accepts;
#                 nothing is loaded to find out.  linuxkpi_wlan comes from kernel.test; the Wi-Fi firmware must be in the base (pkg wifi-firmware-mt76-kmod-mt7925).
#                 Needs -k.  These modules use LinuxKPI: the row loads them only after every native row and env-after.
#                 Without -w the row is not planned
#   --dry-run     build and check the boot environment, never arm it (the default)
#   --activate    finish with bectl activate -t BE
#
# What it does, in order (a failure after the clone exists removes the half-built boot environment):
#   1. the kit must be committed (tests/native-tools-testboot, tests/libnvrm, lib/libnvrm,
#      lib/cuda-native/fatbin/cn_names.h, SOURCES); what is
#      installed is git archive of that commit; the vendored gpu-detect.sh and testboot-return equal their pins in
#      VENDOR;
#   2. each staged file equals its full hash; each staged .ko has no dependency and no undefined symbol of the
#      Linuxulator or LinuxKPI (kldxref -d -v, nm -u); nvrm-info, libnvrm.so.1, mem_probe and chan_probe are
#      FreeBSD-branded ELF;
#   3. writes the evidence of the rows that cannot run natively (static-rows/): the uvm rows from UVM_KO's
#      dependencies, PRIME from DRM_KO's, the render uAPI from the commit's tree; the memory and
#      channel rows are not one of them: mem_probe and chan_probe are staged and run, so their rows are measured
#      on the card;
#   4. bectl create -e BASE BE, mounts it under a new root-owned directory of /var/run, refuses a clone with an
#      nvidia module in /boot/modules or /boot/kernel or a loader.conf that loads a Linux, LinuxKPI, drm or nvidia
#      module;
#   5. in the clone only: linux_enable="NO", kld_list without amdgpu, radeonkms, i915kms, drm, dmabuf, nvidia or any
#      name containing linux, devmatch_blocklist (rc.conf and the loader kenv) with those drivers, every other
#      *_testboot_enable="NO", every enabled rc.d service whose required_modules loads one of those drivers turned
#      off (drm_ready loads amdgpu by itself), cloudbsd_hwprobe_command="probe" (the probe loads no KMS driver), the
#      panic settings in loader.conf; a base with a devd rule that loads a driver by itself (a kldload, or the start
#      of a service that loads one) is refused: devd runs it when the device appears, and the kit cannot make it safe;
#   6. installs the staged files into the new directory /boot/modules.nvnative-test (root, 0444; nvrm-info,
#      mem_probe and chan_probe 0555), the kit into /usr/local/share/nvidia-native-tools-test, the rc one-shot and
#      testboot-return;
#   7. unmounts; with --activate arms the one-shot boot.
# The running system is not touched: nothing is loaded, unloaded or rebooted.
#
# The copy-out of the run belongs to the person who runs this script: DOAS_USER, else SUDO_USER, else the owner of
# the copy-out parent directory (root is refused there: a root-owned run directory cannot be read by the person who
# has to read it).  The name is recorded as nvidia_native_tools_testboot_owner, and the one-shot gives the run
# directory to that user.  The name must be a user of this boot environment, and must not be root in it: the one-shot
# gives the run to it with chown(8), which fails for a name the boot environment does not know.
#
# Environment: GB10_WORK (default $HOME/work/gb10).  Test hooks, honoured only with GB10_TEST_HOOKS=1 and
# when not root: NVNT_BECTL (the bectl to run), NVNT_MNT (the clone's mount point), NVNT_NOT_ROOT (no root
# ownership), NVNT_NO_GIT_CHECK (the work tree is installed), NVNT_TEST_PATH (stub tools first on PATH).

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

KITDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$KITDIR/../.." && pwd)
. "$KITDIR/guard.sh"
WORK=${GB10_WORK:-$HOME/work/gb10}
BECTL=bectl
PKG=pkg
HOOKS=0
if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ "$(id -u)" != 0 ]; then
	HOOKS=1; BECTL=${NVNT_BECTL:-bectl}; PKG=${NVNT_PKG:-pkg}
	[ -z "${NVNT_TEST_PATH:-}" ] || { PATH=$NVNT_TEST_PATH:$PATH; export PATH; }
fi
NORMAL=cloudbsd-current
BASE=
DATE=$(date -u +%Y%m%d)
SEQ=1
STAGE=$WORK/logs/native-tools/stage
STAGE_GIVEN=0
SHAFILE=
SHAFILE_GIVEN=0
COPYOUT=$WORK/logs/native-tools-testboot
COPYOUT_GIVEN=0
. "$REPO/tests/libnvrm/board-altra-rtx5060ti.env"
VRAM=$BOARD_VRAM_BYTES
RESERVE=$BOARD_VRAM_RESERVE_MAX_BYTES
SM=$BOARD_SM
CHAN_STRESS=100000
CHAN_STRESS_SECONDS=300
PROBE_TIMEOUT=120
UVMKO=
UVMTESTS=
UVMSTAGE=0
APP=0
APPPROBE=
APPCRED=
DRMKO=
ACTIVATE=0
NVKDIR=
BTDIR=
WIFIDIR=
FILES="nvidia_gsp_ga10x_fw.ko nvidia.ko nvidia-modeset.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe"
# a kld_list or devmatch entry of these names is stripped from the clone (LinuxKPI drivers, the Linux ABI, NVIDIA).
# The list is the one of guard.sh (GUARD_FORBID_RE), so the guard, this script and check-be.sh agree on it.
FORBID_RE=$GUARD_FORBID_RE
# The native CUDA library, its memory probe, the launch probe and the PTX
# compiler it drives are optional in the staged build: the memory row runs
# the memory probe when it is there.  The launch row (cuda-native-launch)
# needs libcuda.so.1, cuda_launch_probe and nvptx-compile together: a stage
# that carries one of the three without the others is refused, and a stage
# that carries none of them makes that row fail with the missing names.
# The stream row (cuda-stream-event-vmm) also needs cuda_stream_vmm_probe: a stage without it makes that row
# not-available, and a stage that carries it without the other three (libcuda.so.1, cuda_launch_probe and
# nvptx-compile) is refused: the four go together or the stream probe is left out.
# gb10smmu.ko is staged for a GB10 (the rc one-shot loads it before nvidia.ko when the PCI ids say the machine is one).
OPTIONAL="libcuda.so.1 cuda_mem_probe cuda_launch_probe cuda_stream_vmm_probe nvptx-compile gb10smmu.ko device_driver device_runtime device_ptx device_startup device_math device_occupancy device_occupancy_blocks device_directives device_sgemm device_dgemm device_cgemm device_hgemm device_grouped device_fast device_fp4 device_fp8 device_gemv device_gemv_batch device_vector_ex device_update_s device_update_d device_reduce_s device_reduce_d device_dot_s device_dot_d device_getrf_s device_getrf_d device_getrf_c device_getrs_s device_getrs_d device_getrs_c device_trsm_s device_trsm_d device_trsm_c device_trsm_batch_d device_trsm_batch_c device-cuda-rows.txt device-build.tsv compiler-build.tsv libcudart.so.13 libcublas.so.13 libcublasLt.so.13 nvptx_card_runner ptx-card.tar build-manifest.json skip-reasons.json compiler-manifest.json"
BLOCK="amdgpu radeonkms i915kms drm dmabuf linuxkpi linuxkpi_video lindebugfs linux linux64 linux_common nvidia nvidia-modeset nvidia-drm nvidia_linux nvidia_modeset_linux"

help() { awk 'NR >= 5 && /^#/ { sub(/^# ?/, ""); print; next } NR >= 5 { exit }' "$0"; exit 0; }
KDIR=
KHASH=
usage() { echo "make-be.sh: $1 (make-be.sh -h shows every option)" >&2; exit 2; }
need() { [ "$2" -ge 2 ] || usage "$1 needs a value"; }
while [ $# -gt 0 ]; do
	case $1 in
	-N) need "$1" "$#"; NORMAL=$2; shift 2 ;;
	-b) need "$1" "$#"; BASE=$2; shift 2 ;;
	-D) need "$1" "$#"; DATE=$2; shift 2 ;;
	-n) need "$1" "$#"; SEQ=$2; shift 2 ;;
	-m) need "$1" "$#"; STAGE=$2; STAGE_GIVEN=1; shift 2 ;;
	-s) need "$1" "$#"; SHAFILE=$2; SHAFILE_GIVEN=1; shift 2 ;;
	-k) need "$1" "$#"; KDIR=$2; [ -d "$KDIR" ] || usage "missing kernel directory"; shift 2 ;;
	-H) need "$1" "$#"; KHASH=$2; [ -f "$KHASH" ] || usage "missing kernel list"; shift 2 ;;
	-K) need "$1" "$#"; [ -d "$2" ] || usage "the NVK build $2 is not a directory"; NVKDIR=$2; shift 2 ;;
	-o) need "$1" "$#"; COPYOUT=$2; COPYOUT_GIVEN=1; shift 2 ;;
	-V) need "$1" "$#"; VRAM=$2; shift 2 ;;
	-R) need "$1" "$#"; RESERVE=$2; shift 2 ;;
	-S) need "$1" "$#"; SM=$2; shift 2 ;;
	-u) need "$1" "$#"; [ -f "$2" ] && [ -r "$2" ] || usage "control module $2 is missing or unreadable"; UVMKO=$2; shift 2 ;;
	-t) need "$1" "$#"; [ -d "$2" ] || usage "the uvm-bsd test directory $2 is not a directory"; UVMTESTS=$2; shift 2 ;;
	-d) need "$1" "$#"; [ -f "$2" ] && [ -r "$2" ] || usage "control module $2 is missing or unreadable"; DRMKO=$2; shift 2 ;;
	-c) need "$1" "$#"; CHAN_STRESS=$2; shift 2 ;;
	-C) need "$1" "$#"; CHAN_STRESS_SECONDS=$2; shift 2 ;;
	-T) need "$1" "$#"; PROBE_TIMEOUT=$2; shift 2 ;;
	-A) APP=1; shift ;;
	-Q) need "$1" "$#"; [ -f "$2" ] && [ -x "$2" ] || usage "-Q $2 is not an executable program"; APPPROBE=$2; shift 2 ;;
	-W) need "$1" "$#"; [ -f "$2" ] && [ -r "$2" ] || usage "-W $2 is not a readable file"; APPCRED=$2; shift 2 ;;
	-B) need "$1" "$#"; [ -d "$2" ] || usage "the Bluetooth stage $2 is not a directory"; BTDIR=$2; shift 2 ;;
	-w) need "$1" "$#"; [ -d "$2" ] || usage "the Wi-Fi stage $2 is not a directory"; WIFIDIR=$2; shift 2 ;;
	--dry-run) ACTIVATE=0; shift ;;
	--activate) ACTIVATE=1; shift ;;
	-h | --help) help ;;
	*) usage "unknown argument: $1" ;;
	esac
done
[ -z "$KDIR" ] || [ -n "$KHASH" ] || usage "-k needs -H"
[ -z "$KHASH" ] || [ -n "$KDIR" ] || usage "-H needs -k"
[ -z "$UVMTESTS" ] || [ -n "$UVMKO" ] || usage "-t needs -u: the test programs belong to a nvidia-uvm.ko"
[ -z "$APPPROBE" ] || [ "$APP" = 1 ] || usage "-Q needs -A: the probe belongs to the application compatibility step"
[ -z "$APPCRED" ] || [ "$APP" = 1 ] || usage "-W needs -A: the credentials belong to the application compatibility step"
[ -z "$WIFIDIR" ] || [ -n "$KDIR" ] || usage "-w needs -k: the Wi-Fi modules are built against the staged kernel.test (GB10TEST), not the GENERIC kernel"
_root_opts=
[ "$STAGE_GIVEN" = 1 ] || _root_opts="$_root_opts -m"
[ "$SHAFILE_GIVEN" = 1 ] || _root_opts="$_root_opts -s"
[ "$COPYOUT_GIVEN" = 1 ] || _root_opts="$_root_opts -o"
if [ -n "$_root_opts" ]; then guard_work_default "$(id -u)" make-be.sh "${_root_opts# }" || exit $?; fi
[ -n "$BASE" ] || BASE=$NORMAL
[ -n "$SHAFILE" ] || SHAFILE=$STAGE/SHA256.txt
# a date is not a number: a date from January to September starts with 0, and -D keeps it
case $DATE in [0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]) ;; *) echo "make-be.sh: -D must be YYYYMMDD" >&2; exit 2 ;; esac
# A number in this kit has no leading zero.  The shell's arithmetic reads "08" as an octal constant, "08" is not a
# valid one, and the arithmetic then ends the shell of the one-shot (and with it the return to the safe boot
# environment); "010" is a valid one but the wrong number (10 written as octal is 8).  So a value with a leading zero
# is refused here, before it is written to rc.conf.d.  "0" itself is a number and is allowed where 0 means something.
# Every refusal says what the value must be, so that the operator does not fix the leading zero and meet the next
# rule (a zero that is not allowed, a value below another one).
case $SEQ in '' | *[!0-9]*) echo "make-be.sh: -n must be a positive decimal number without a leading zero" >&2; exit 2 ;; esac
case $SEQ in 0 | 0[0-9]*) echo "make-be.sh: -n must be a positive decimal number without a leading zero" >&2; exit 2 ;; esac
case $VRAM in '' | *[!0-9]* | 0[0-9]*) echo "make-be.sh: -V must be a decimal number of bytes without a leading zero (0 for none)" >&2; exit 2 ;; esac
case $RESERVE in '' | *[!0-9]* | 0[0-9]*) echo "make-be.sh: -R must be a decimal number of bytes without a leading zero (below -V, unless -V is 0)" >&2; exit 2 ;; esac
# the rule boot_compare.py applies at boot: a reserve below the nominal VRAM, unless that is 0
[ "$VRAM" -eq 0 ] || [ "$RESERVE" -lt "$VRAM" ] || { echo "make-be.sh: -R $RESERVE must be below -V $VRAM (unless -V is 0): the boot would reject it" >&2; exit 2; }
case $SM in [0-9]*.[0-9]*) ;; *) echo "make-be.sh: -S must be major.minor" >&2; exit 2 ;; esac
case $SM in *[!0-9.]* | *.*.*) echo "make-be.sh: -S must be major.minor" >&2; exit 2 ;; esac
# each part of the pair is a number: "08.1" is 8.1 written in another way, not the compute capability 8.1
_smj=${SM%%.*}; _smn=${SM#*.}
case "$_smj:$_smn" in
*[!0-9:]* | 0[0-9]* | *:0[0-9]*) echo "make-be.sh: -S must be major.minor, each part a decimal number without a leading zero" >&2; exit 2 ;;
esac
case $CHAN_STRESS in '' | *[!0-9]* | 0[0-9]*) echo "make-be.sh: -c must be a decimal number of releases without a leading zero" >&2; exit 2 ;; esac
case $CHAN_STRESS_SECONDS in '' | *[!0-9]* | 0[0-9]*) echo "make-be.sh: -C must be a decimal number of seconds without a leading zero" >&2; exit 2 ;; esac
case $PROBE_TIMEOUT in '' | *[!0-9]* | 0[0-9]*) echo "make-be.sh: -T must be a decimal number of seconds greater than zero without a leading zero" >&2; exit 2 ;; esac
# timeout's duration zero means no limit at all: a probe row with no limit is the hang the
# deadline was made to stop, so zero is refused here rather than written to rc.conf.d
if [ "$PROBE_TIMEOUT" -lt 1 ]; then echo "make-be.sh: -T must be more than zero seconds (a decimal number of seconds without a leading zero)" >&2; exit 2; fi
_l=$(guard_plain_path "$COPYOUT") || { echo "make-be.sh: -o: ${_l#* }" >&2; exit 2; }
# The person who runs the kit is the one who has to read the results: record who that is, so the one-shot can give
# the run directory to them.  doas and sudo tell it (DOAS_USER, SUDO_USER); without them the owner of the copy-out
# parent directory is the person the results are for.  Root is refused there: a root-owned run directory cannot be
# read by the person who has to read it.
_OWNER=
if [ -n "${DOAS_USER:-}" ]; then
	_OWNER=$DOAS_USER
elif [ -n "${SUDO_USER:-}" ]; then
	_OWNER=$SUDO_USER
else
	_p=$(dirname "$COPYOUT")
	while [ ! -d "$_p" ] && [ "$_p" != / ]; do _p=$(dirname "$_p"); done
	_u=$(stat -f %u "$_p" 2> /dev/null || echo "")
	if [ -z "$_u" ]; then
		echo "make-be.sh: the owner of $_p (the parent of the copy-out) could not be read: the run directory could not be given to a user; set DOAS_USER or SUDO_USER, or put the copy-out in a directory you own (-o <dir>)" >&2
		exit 2
	fi
	if [ "$_u" = 0 ]; then
		echo "make-be.sh: the owner of $_p (the parent of the copy-out) is root and neither DOAS_USER nor SUDO_USER is set: the run directory would be root-owned and unreadable by the person who has to read it; run this with doas or sudo, set DOAS_USER or SUDO_USER, or put the copy-out in a directory you own (-o <dir>)" >&2
		exit 2
	fi
	_OWNER=$(id -un "$_u" 2> /dev/null || echo "")
	[ -n "$_OWNER" ] || { echo "make-be.sh: the owner of $_p (uid $_u) has no name: the run directory could not be given to a user" >&2; exit 2; }
fi
# the name goes to chown(8) and to the passwd of the boot environment: it must be a user name, and a name that
# starts with a dash would be read as an option
case $_OWNER in
'' | *[!A-Za-z0-9._-]*) echo "make-be.sh: unusable owner name '$_OWNER' for the run directory" >&2; exit 2 ;;
-*) echo "make-be.sh: unusable owner name '$_OWNER' for the run directory: it starts with a dash" >&2; exit 2 ;;
[0-9]*) echo "make-be.sh: unusable owner name '$_OWNER' for the run directory: a number is not a user name" >&2; exit 2 ;;
root) echo "make-be.sh: warning: the recorded owner of the run directory is root: only root can read the results" >&2 ;;
esac
for _n in "$NORMAL" "$BASE"; do
	case $_n in *[!A-Za-z0-9._-]* | -* | '') echo "make-be.sh: unusable boot environment name: $_n" >&2; exit 2 ;; esac
done
if [ "$HOOKS" = 0 ] && [ "$(id -u)" != 0 ]; then echo "make-be.sh: run as root (bectl and the root-owned installs need it)" >&2; exit 2; fi
if [ "$HOOKS" = 1 ] && [ -n "${NVNT_NOT_ROOT:-}" ]; then ROOTOWN=; else ROOTOWN="-o root -g wheel"; fi

BE=nvidia-native-tools-test-$DATE-$SEQ
[ "$BASE" != "$BE" ] && [ "$NORMAL" != "$BE" ] || { echo "make-be.sh: the base or normal boot environment is the target name" >&2; exit 2; }
_raw=$($BECTL list -H 2> /dev/null) || { echo "make-be.sh: bectl list failed: the name could not be checked" >&2; exit 2; }
_list=$(printf '%s\n' "$_raw" | awk '{print $1}')
if printf '%s\n' "$_list" | grep -qx "$BE"; then
	_free=$SEQ
	while printf '%s\n' "$_list" | grep -qx "nvidia-native-tools-test-$DATE-$_free"; do _free=$((_free + 1)); done
	echo "make-be.sh: boot environment $BE exists; run again with -n $_free (the next free number), or remove it with: bectl destroy $BE" >&2
	exit 2
fi

if [ "$HOOKS" = 1 ] && [ -n "${NVNT_MNT:-}" ]; then
	MNT=$NVNT_MNT
	MNTBASE=
else
	MNTBASE=$(mktemp -d /var/run/nvnt.XXXXXXXX)
	MNT=$MNTBASE/root
fi
SCRATCH=$(dirname "$MNT")
mkdir -p "$SCRATCH"
early_cleanup() { rm -rf "$SCRATCH/kit" "$SCRATCH/kit.tar" "$SCRATCH/static-rows" "$SCRATCH/kodep" "$SCRATCH/uvmstage"; [ -z "${MNTBASE:-}" ] || rmdir "$MNTBASE" 2> /dev/null; }
trap early_cleanup EXIT

# 1. the kit: committed; installed from git archive of the commit
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY GIT_COMMON_DIR
git_() { git -c safe.directory="$REPO" --no-optional-locks -C "$REPO" "$@"; }
PATHS="tests/native-tools-testboot tests/app-compat tests/libnvrm lib/libnvrm lib/cuda-native/fatbin/cn_names.h SOURCES"
if [ "$HOOKS" = 1 ] && [ -n "${NVNT_NO_GIT_CHECK:-}" ]; then
	COMMIT=unchecked-test-hook
	( cd "$REPO" && tar -cf "$SCRATCH/kit.tar" $PATHS )
else
	git_ rev-parse --git-dir > /dev/null 2>&1 || { echo "make-be.sh: $REPO is not a git checkout (or safe.directory refuses it)" >&2; exit 2; }
	_dirty=$(git_ status --porcelain -- $PATHS 2> /dev/null || echo unreadable)
	[ -z "$_dirty" ] || { echo "make-be.sh: the kit has uncommitted changes (commit them; the commit is what gets installed):
$_dirty" >&2; exit 2; }
	COMMIT=$(git_ rev-parse HEAD)
	git_ archive "$COMMIT" $PATHS > "$SCRATCH/kit.tar" || { echo "make-be.sh: git archive of $COMMIT failed" >&2; exit 1; }
fi
rm -rf "$SCRATCH/kit"; mkdir "$SCRATCH/kit"
tar -xf "$SCRATCH/kit.tar" -C "$SCRATCH/kit" || { echo "make-be.sh: the archive of $COMMIT does not unpack" >&2; exit 1; }
[ -z "$(find "$SCRATCH/kit" ! -type f ! -type d)" ] || { echo "make-be.sh: the commit holds a symbolic link or special file in the kit paths" >&2; exit 1; }
A=$SCRATCH/kit/tests/native-tools-testboot
for _f in nvidia_native_tools_testboot nvidia_native_deadman nvidia_native_watchdog boot-safety.sh guard.sh summarize.py gpu-detect.sh testboot-return VENDOR check-be.sh native-tools-summary.schema.json; do
	[ -f "$A/$_f" ] || { echo "make-be.sh: commit $COMMIT has no tests/native-tools-testboot/$_f" >&2; exit 1; }
done
[ "$APP" = 0 ] || for _f in run.sh summary.py matrix.tsv lib/words.sh lib/driver.sh lib/result.sh lib/judge.sh lib/cell.sh lib/plan.sh lib/host-facts.sh lib/preflight.sh lib/prepare.sh lib/xwrapper.sh lib/xorg-config.sh lib/vt.sh lib/hostlog.sh lib/credentials.sh lib/path-trust.sh lib/compositor.sh lib/usage.txt tools/vtsession.c drivers/nvidia.sh drivers/DEFAULT; do
	[ -f "$SCRATCH/kit/tests/app-compat/$_f" ] || { echo "make-be.sh: -A: commit $COMMIT has no tests/app-compat/$_f" >&2; exit 1; }
done
[ -f "$SCRATCH/kit/tests/libnvrm/boot_nvrm_info.sh" ] && [ -f "$SCRATCH/kit/tests/libnvrm/boot_compare.py" ] && [ -f "$SCRATCH/kit/tests/libnvrm/schema_validate.py" ] || { echo "make-be.sh: commit $COMMIT lacks tests/libnvrm/boot_nvrm_info.sh, boot_compare.py or schema_validate.py" >&2; exit 1; }
pin() { awk -v f="$1" '$1 == "file" && $3 == f { on = 1; next } $1 == "file" { on = 0 } on && $1 == "sha256" { print $3; exit }' "$A/VENDOR"; }
for _f in gpu-detect.sh testboot-return; do
	_w=$(pin "$_f"); _g=$(sha256 -q "$A/$_f")
	[ -n "$_w" ] && [ "$_g" = "$_w" ] || { echo "make-be.sh: $_f of commit $COMMIT is $_g, VENDOR pins ${_w:-nothing}" >&2; exit 1; }
done
. "$A/guard.sh"
if [ -n "$KDIR" ]; then
	cp "$KHASH" "$SCRATCH/kit/kernel.sha"
	/usr/local/bin/python3 -I "$A/staged-kernel.py" --source-aliases -- "$KDIR" "$SCRATCH/kit/kernel.sha"
fi

# 2. the staged build
literal() { awk -v n="($1)" '$1 == "SHA256" && $2 == n && $3 == "=" && length($4) == 64 && $4 ~ /^[0-9a-f]+$/ { print $4; c++ } END { exit (c == 1 ? 0 : 1) }' "$SHAFILE"; }
[ -f "$SHAFILE" ] || { echo "make-be.sh: no hash list $SHAFILE" >&2; exit 1; }
_want=8
for _f in $OPTIONAL; do [ -f "$STAGE/$_f" ] && _want=$((_want + 1)); done
[ "$(grep -c '^SHA256 (' "$SHAFILE")" = "$_want" ] || { echo "make-be.sh: $SHAFILE must hold exactly $_want SHA256 lines (the eight of $FILES plus the optional files of $OPTIONAL that the stage carries)" >&2; exit 1; }
for _f in $FILES; do
	_w=$(literal "$_f") || { echo "make-be.sh: $SHAFILE has no single full sha256 for $_f" >&2; exit 1; }
	[ -f "$STAGE/$_f" ] || { echo "make-be.sh: missing $STAGE/$_f" >&2; exit 1; }
	[ "$(sha256 -q "$STAGE/$_f")" = "$_w" ] || { echo "make-be.sh: $STAGE/$_f differs from the list" >&2; exit 1; }
	echo "checked $_f $_w"
done
# deps <ko>: the dependency names kldxref reads from one module (guard_kld_deps copies the file into a directory of
# its own: kldxref reads a directory)
deps() { guard_kld_deps "$SCRATCH/kodep" "$1"; }
for _k in nvidia_gsp_ga10x_fw.ko nvidia.ko nvidia-modeset.ko $([ ! -f "$STAGE/gb10smmu.ko" ] || echo gb10smmu.ko); do
	_d=$(deps "$STAGE/$_k") || { echo "make-be.sh: cannot read the dependencies of $_k" >&2; exit 1; }
	[ -n "$_d" ] || { echo "make-be.sh: kldxref reports no dependency at all for $_k (not even kernel): it could not read it" >&2; exit 1; }
	_bad=$(printf '%s\n' "$_d" | grep -iE 'linux|drm|dmabuf' | tr '\n' ' ')
	[ -z "$_bad" ] || { echo "make-be.sh: $_k depends on $_bad: not a native module; build nvidia.ko and nvidia-modeset.ko without Linux dependencies and stage them with -m" >&2; exit 1; }
	_l=$(guard_undef "$STAGE/$_k") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
	_l=$(guard_ko_linker "$STAGE/$_k") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
	echo "native $_k: depends on $(printf '%s\n' "$_d" | tr '\n' ' ')"
done
for _f in nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do
	_l=$(guard_elf "$STAGE/$_f") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
	echo "native $_f: ${_l#* }"
done
# the NVK build (-K): the hash list, every file, and the files that are needed (guard_nvk_stage)
NVKFILES=
if [ -n "$NVKDIR" ]; then
	NVKFILES=$(guard_nvk_stage "$NVKDIR") || { echo "make-be.sh: ${NVKFILES#* }" >&2; exit 1; }
	# one path per line, read as it is (a "for _f in $NVKFILES" would split a name and expand a "*")
	while IFS= read -r _f; do echo "native nvk/$_f: checked against $NVKDIR/SHA256.txt"; done <<EOF
$NVKFILES
EOF
fi
# the MT7925 stages (-B, -w): checked before the clone exists, like every staged file
BTFILES=; WIFIFILES=; _drvblk=
if [ -n "$BTDIR" ]; then
	BTFILES=$(guard_bt_stage "$BTDIR" "$SCRATCH/kodep") || { echo "make-be.sh: -B: ${BTFILES#* }" >&2; exit 1; }
	for _f in $BTFILES; do echo "native bt/$_f: checked against $BTDIR/$GUARD_BT_LIST"; case $_f in *.ko) _drvblk="$_drvblk ${_f%.ko}" ;; esac; done
fi
if [ -n "$WIFIDIR" ]; then
	WIFIFILES=$(guard_wifi_stage "$WIFIDIR" "$KDIR" "$SCRATCH/kodep") || { echo "make-be.sh: -w: ${WIFIFILES#* }" >&2; exit 1; }
	echo "wifi/: $(echo $WIFIFILES) checked against $WIFIDIR/$GUARD_WIFI_SUMS; every dependency resolves in $KDIR"
	for _f in $GUARD_WIFI_KOS; do _drvblk="$_drvblk ${_f%.ko}"; done
fi
# The optional files are checked the same way when the stage carries them.
# the launch row needs the library, the probe and the compiler together: a stage that carries some of the three and
# not all is refused here, before a boot is spent on it
# (a memory-only stage, libcuda.so.1 with or without cuda_mem_probe, is a stage of its own and is accepted)
_have=; _lack=
for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do
	if [ -f "$STAGE/$_f" ]; then _have="$_have $_f"; else _lack="$_lack $_f"; fi
done
if [ -f "$STAGE/cuda_launch_probe" ] || [ -f "$STAGE/nvptx-compile" ] || [ -f "$STAGE/cuda_stream_vmm_probe" ]; then
	[ -z "$_lack" ] || { echo "make-be.sh: the stage $STAGE carries${_have}$([ ! -f "$STAGE/cuda_stream_vmm_probe" ] || echo " cuda_stream_vmm_probe") but not${_lack}: the row cuda-native-launch needs libcuda.so.1, cuda_launch_probe and nvptx-compile together, and the row cuda-stream-event-vmm needs the same three and cuda_stream_vmm_probe" >&2; exit 1; }
fi
[ -f "$STAGE/build-manifest.json" ] || echo "make-be.sh: note: the stage has no build-manifest.json: the run will end as failed (row build-manifest) and cannot become a card record"
[ ! -f "$STAGE/skip-reasons.json" ] || [ -f "$STAGE/build-manifest.json" ] || { echo "make-be.sh: skip-reasons.json without build-manifest.json" >&2; exit 1; }
# the card programs of the PTX compiler (row ptx-card) are the runner and the tar together, and need the library and the compiler
if [ -f "$STAGE/nvptx_card_runner" ] || [ -f "$STAGE/ptx-card.tar" ]; then
	for _f in nvptx_card_runner ptx-card.tar compiler-manifest.json libcuda.so.1 libnvrm.so.1 nvptx-compile; do
		[ -f "$STAGE/$_f" ] || { echo "make-be.sh: the stage carries part of the card programs (nvptx_card_runner, ptx-card.tar) but not $_f: the row ptx-card-result needs nvptx_card_runner, ptx-card.tar and compiler-manifest.json together with libcuda.so.1, libnvrm.so.1 and nvptx-compile" >&2; exit 1; }
	done
fi
[ ! -f "$STAGE/cuda_mem_probe" ] || [ -f "$STAGE/libcuda.so.1" ] || { echo "make-be.sh: the stage $STAGE carries cuda_mem_probe but not libcuda.so.1: the row cuda-mem needs the library" >&2; exit 1; }
for _f in $OPTIONAL; do
	[ -f "$STAGE/$_f" ] || continue
	_w=$(literal "$_f") || { echo "make-be.sh: $SHAFILE has no single full sha256 for $_f" >&2; exit 1; }
	[ "$(sha256 -q "$STAGE/$_f")" = "$_w" ] || { echo "make-be.sh: $STAGE/$_f differs from the list" >&2; exit 1; }
	# a kernel module carries no FreeBSD brand (OS/ABI is System V, as nvidia.ko's): it is checked by its
	# dependencies and undefined symbols in the loop above, not by guard_elf
	case $_f in *.ko) echo "native $_f: a kernel module, checked by its dependencies above"; continue ;; esac
	if [ "$_f" = build-manifest.json ] || [ "$_f" = compiler-manifest.json ] || [ "$_f" = skip-reasons.json ]; then
		echo "native $_f: the builder's evidence for the card record, checked by its hash (the run compares the staged files with it)"
		continue
	fi
	if [ "$_f" = ptx-card.tar ]; then
		echo "native ptx-card.tar: the card programs of the PTX compiler, checked by its hash"
		continue
	fi
	if [ "$_f" = device-cuda-rows.txt ]; then
		_l=$(guard_device_manifest "$STAGE" "$OPTIONAL") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
		continue
	fi
	if [ "$_f" = compiler-build.tsv ]; then
		_l=$(guard_compiler_record "$STAGE" "$KITDIR/compiler-pin.tsv") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
		echo "native $_f: ${_l#* }"
		continue
	fi
	if [ "$_f" = device-build.tsv ]; then
		_l=$(guard_device_build "$STAGE" "$KITDIR/compiler-pin.tsv") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
		echo "native $_f: ${_l#* }"
		continue
	fi
	_l=$(guard_elf "$STAGE/$_f") || { echo "make-be.sh: ${_l#* }" >&2; exit 1; }
	echo "native $_f: ${_l#* }"
done

# 3. the rows that cannot run natively, with their evidence: first line the status, then the detail
SR=$SCRATCH/static-rows
rm -rf "$SR"; mkdir "$SR"
classify() {	# classify <ko> <what it is for>: needs-linux, needs-linuxkpi or not-available (not inspectable), or native (the kit stages and loads it), with the evidence
	if [ -z "$1" ]; then printf 'not-available\nno control module was supplied for %s\n' "$2"; return; fi
	[ -r "$1" ] || { echo "make-be.sh: control module $1 is missing or unreadable" >&2; return 2; }
	_d=$(deps "$1") || { printf 'not-available\nkldxref could not read %s\n' "$1"; return; }
	if [ -z "$_d" ]; then printf 'not-available\nkldxref reports no dependency for %s: it could not read it\n' "$1"; return; fi
	_us=0; _ul=$(guard_undef "$1") || _us=$?
	case $_us in 0) _u= ;; 1) _u=${_ul##*symbols: } ;; *) printf 'not-available\n%s\n' "${_ul#* }"; return ;; esac
	_lx=$(printf '%s\n' "$_d" | grep -i linux | grep -vi linuxkpi | tr '\n' ' ')
	_kp=$(printf '%s\n' "$_d" | grep -iE 'linuxkpi|^drmn?$|dmabuf' | tr '\n' ' ')
	if ! _h=$(sha256 -q "$1" 2> /dev/null); then echo "make-be.sh: sha256 failed for control module $1" >&2; return 1; fi
	[ -n "$_h" ] || { echo "make-be.sh: sha256 printed nothing for control module $1" >&2; return 1; }
	if [ -n "$_lx" ]; then
		printf 'needs-linux\n%s (%s, sha256 %s) depends on the Linuxulator: %sundefined symbols: %s\n' "$(basename "$1")" "$2" "$_h" "$_lx" "${_u:-none}"
	elif [ -n "$_kp" ]; then
		printf 'needs-linuxkpi\n%s (%s, sha256 %s) depends on LinuxKPI or drm-kmod: %sundefined symbols: %s\n' "$(basename "$1")" "$2" "$_h" "$_kp" "${_u:-none}"
	else
		printf 'native\n%s (%s, sha256 %s) has no Linux or LinuxKPI dependency; undefined symbols: %s\n' "$(basename "$1")" "$2" "$_h" "${_u:-none}"
	fi
}
_uvm=$(classify "$UVMKO" "uvm-bsd nvidia-uvm.ko")
_uvm1=$(printf '%s\n' "$_uvm" | head -1)
if [ "$_uvm1" = native ]; then
	# a native module: the one-shot loads it and runs the three rows; it needs the test programs, and the module and
	# the programs are staged as a directory of their own (uvm/) with a hash list made here
	if [ -z "$UVMTESTS" ]; then
		echo "make-be.sh: $UVMKO is a native nvidia-uvm.ko, so its rows run at boot, and they need the uvm-bsd test programs: pass -t DIR (uvm_ioctl_test, uvm_owner_probe, uvm_owner_race and SHA256.txt, built from the same nvidia-uvm-freebsd commit)" >&2
		exit 1
	fi
	UVMSTAGE=1
	UVMST=$SCRATCH/uvmstage
	rm -rf "$UVMST"; mkdir "$UVMST"
	cp "$UVMKO" "$UVMST/nvidia-uvm.ko"
	_ul=$(sha256 -q "$UVMST/nvidia-uvm.ko") || { echo "make-be.sh: sha256 failed for $UVMKO" >&2; exit 1; }
	printf 'SHA256 (nvidia-uvm.ko) = %s\n' "$_ul" > "$UVMST/SHA256.txt"
	for _f in uvm_ioctl_test uvm_owner_probe uvm_owner_race; do
		[ -f "$UVMTESTS/$_f" ] || { echo "make-be.sh: the uvm-bsd test program $UVMTESTS/$_f is missing: the row for it would have nothing to run" >&2; exit 1; }
		_w=$(awk -v n="($_f)" '$1 == "SHA256" && $2 == n && $3 == "=" && length($4) == 64 && $4 ~ /^[0-9a-f]+$/ { print $4; c++ } END { exit (c == 1 ? 0 : 1) }' "$UVMTESTS/SHA256.txt" 2> /dev/null) || { echo "make-be.sh: $UVMTESTS/SHA256.txt has no single full sha256 for $_f" >&2; exit 1; }
		[ "$(sha256 -q "$UVMTESTS/$_f")" = "$_w" ] || { echo "make-be.sh: $UVMTESTS/$_f differs from its hash in $UVMTESTS/SHA256.txt" >&2; exit 1; }
		cp "$UVMTESTS/$_f" "$UVMST/$_f"
		printf 'SHA256 (%s) = %s\n' "$_f" "$_w" >> "$UVMST/SHA256.txt"
	done
	_ul=$(guard_uvm_stage "$UVMST") || { echo "make-be.sh: ${_ul#* }" >&2; exit 1; }
	echo "native uvm/: nvidia-uvm.ko (sha256 $(sha256 -q "$UVMST/nvidia-uvm.ko")) and the three uvm-bsd test programs, each checked against its hash"
else
	if [ -n "$UVMTESTS" ]; then
		echo "make-be.sh: -t is for a native nvidia-uvm.ko, and $UVMKO is $_uvm1 ($(printf '%s\n' "$_uvm" | sed -n 2p | cut -c1-200)): drop -t to record the uvm rows as $_uvm1, or pass a native nvidia-uvm.ko" >&2
		exit 1
	fi
	for _r in uvm-ioctl-suite uvm-owner-probe uvm-owner-race; do
		{ printf '%s\n' "$_uvm1"; printf 'the uvm-bsd tests open /dev/nvidia-uvm, which only nvidia-uvm.ko provides. '; printf '%s\n' "$_uvm" | sed -n '2,$p'; } > "$SR/$_r"
	done
fi
{ _p=$(classify "$DRMKO" "nvidia-drm.ko, the NVIDIA side of PRIME import")
  case $(printf '%s\n' "$_p" | head -1) in native) _p=$(printf 'not-available\nnative, but this kit has no PRIME row that loads it; nothing was installed (%s)\n' "$(printf '%s\n' "$_p" | sed -n 2p | cut -c1-120)") ;; esac
  printf '%s\n' "$_p" | head -1
  printf 'PRIME import needs nvidia-drm.ko and the AMD amdgpu driver (drm-kmod, LinuxKPI) on the other side. '; printf '%s\n' "$_p" | sed -n '2,$p'; } > "$SR/prime-import"
if [ "$COMMIT" != unchecked-test-hook ] && git_ ls-tree -r --name-only "$COMMIT" -- driver/core/render-uapi | grep -q '\.c$'; then
	printf 'not-available\nthe commit has a render uAPI implementation under driver/core/render-uapi, but this kit has no row for it yet\n' > "$SR/render-uapi"
else
	printf 'not-available\nthe render uAPI is a header and documents only (driver/core/render-uapi/nvidia-drm-render.h, docs/RENDER-UAPI.md) at commit %s: no kernel module serves it yet\n' "$COMMIT" > "$SR/render-uapi"
fi
# the memory row is not a static row: the kit stages mem_probe and the one-shot runs it (row nvrm-s2-memory)
for _p in "$SR"/*; do echo "static row ${_p##*/}: $(head -1 "$_p")"; done
[ "$UVMSTAGE" = 0 ] || echo "uvm rows: uvm-ioctl-suite, uvm-owner-probe and uvm-owner-race run at boot (no static row)"

run() { echo "+ $*"; "$@"; }
BE_MADE=0
BE_DONE=0
cleanup() {
	_rc=$?
	trap '' INT TERM HUP
	if [ "$BE_MADE" -eq 1 ] && [ "$BE_DONE" -eq 0 ]; then
		echo "make-be.sh: failed (exit $_rc); removing the half-built boot environment $BE" >&2
		echo "make-be.sh: if no 'make-be.sh: ...' reason precedes this line, a command ended the script under set -e; run it again as 'sh -x make-be.sh ...' and read the last command of the trace" >&2
		$BECTL umount -f "$BE" > /dev/null 2>&1 || true
		$BECTL destroy -F "$BE" > /dev/null 2>&1 && echo "make-be.sh: $BE is removed" >&2 || echo "make-be.sh: COULD NOT remove $BE: remove it with bectl destroy" >&2
	fi
	rm -rf "$SCRATCH/kit" "$SCRATCH/kit.tar" "$SR" "$SCRATCH/kodep" "$SCRATCH/lkmod" "$SCRATCH/uvmstage"
	# set -e is on inside this trap: bectl umount has already removed $MNT, so a bare rmdir of it failed, ended the
	# trap with exit 1 and left $MNTBASE (with the two scratch lists) behind in /var/run after every good run
	[ -z "${MNTBASE:-}" ] || {
		rm -f "$SCRATCH/rc-offenders.txt" "$SCRATCH/devd-loaders.txt"
		rmdir "$MNT" 2> /dev/null || true
		rmdir "$MNTBASE" 2> /dev/null || true
	}
	exit "$_rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

# 4. clone and refuse a base that would load what this kit must not have
run $BECTL create -e "$BASE" "$BE"
BE_MADE=1
run mkdir -p "$MNT"
[ ! -L "$MNT" ] || { echo "make-be.sh: the mount point is a symbolic link" >&2; exit 1; }
run $BECTL mount "$BE" "$MNT"
for _d in boot/modules boot/kernel; do
	if ls "$MNT/$_d"/nvidia*.ko > /dev/null 2>&1; then echo "make-be.sh: $_d of $BASE holds an nvidia module" >&2; exit 1; fi
done
# the modules of the clone that depend on the Linux layer: devmatch loads a driver of its own when it sees the device
# of it (a Wi-Fi card in the host brings a LinuxKPI driver with it), so every one of them is blocked below
BOOT_KERNEL=kernel
if [ -n "$KDIR" ]; then
	BOOT_KERNEL=kernel.test
	[ ! -L "$MNT/boot" ] || { echo "unsafe clone boot link" >&2; exit 1; }
	_dest=$MNT/boot/$BOOT_KERNEL
	/usr/local/bin/python3 -I "$A/staged-kernel.py" --source-aliases -- "$KDIR" "$SCRATCH/kit/kernel.sha" "$_dest"
	/usr/local/bin/python3 -I "$A/staged-kernel.py" "$_dest" "$SCRATCH/kit/kernel.sha"
fi
_lkm=$(guard_linux_modules "$SCRATCH/lkmod" "$MNT/boot/$BOOT_KERNEL" "$MNT/boot/modules")
_lf=
for _f in boot/loader.conf boot/loader.conf.local; do [ -f "$MNT/$_f" ] && _lf="$_lf $MNT/$_f"; done
[ -d "$MNT/boot/loader.conf.d" ] && _lf="$_lf $(find "$MNT/boot/loader.conf.d" -type f | tr '\n' ' ')"
for _f in $_lf; do
	# gb10smmu.ko and the in-kernel IOMMU program the same SMMU: a stage with the first and a clone that boots the second is refused
	if [ -f "$STAGE/gb10smmu.ko" ]; then
		# status 1 is the good answer ("no conflict"): an assignment that ends in it would end the script under set -e
		# with no message, so the status is taken in the same list
		_is=0; _why=$(guard_loader_iommu "$_f") || _is=$?
		[ "$_is" = 1 ] || { echo "make-be.sh: the stage carries gb10smmu.ko and $BASE is not known to be free of the in-kernel IOMMU ($_why): use the GENERIC kernel for the driver, or take gb10smmu.ko out of the stage" >&2; exit 1; }
	fi
	if sed -e :a -e '/\\$/N; s/\\\n//; ta' "$_f" | grep -Eiq '^[[:space:]]*[A-Za-z0-9_-]*(linux|amdgpu|radeonkms|i915kms|drm|dmabuf|nvidia)[A-Za-z0-9_-]*_load[[:space:]]*=[[:space:]]*"?[Yy]'; then
		echo "make-be.sh: $_f of $BASE loads a Linux, LinuxKPI, drm or nvidia module from the loader: use a base without it" >&2; exit 1
	fi
done
# the Wi-Fi row reads the firmware the base carries (pkg wifi-firmware-mt76-kmod-mt7925)
if [ -n "$WIFIDIR" ]; then
	for _f in $GUARD_WIFI_FW_FILES; do
		[ -s "$MNT$GUARD_WIFI_FW_DIR/$_f" ] || { echo "make-be.sh: -w: no $GUARD_WIFI_FW_DIR/$_f in $BASE: install pkg wifi-firmware-mt76-kmod-mt7925 in the base" >&2; exit 1; }
	done
fi
# rc.conf.d files of the services this kit configures must not override what it writes into rc.conf
for _s in linux kld devmatch; do
	for _d in etc/rc.conf.d usr/local/etc/rc.conf.d; do
		_l=
		[ -e "$MNT/$_d/$_s" ] || continue
		# a kld file that only appends allowed modules to the kit's list (nmdm on an Altra host) does not override anything
		if [ "$_s" = kld ] && _l=$(guard_kld_fragment "$MNT/$_d/$_s"); then echo "${_l#* }"; continue; fi
		echo "make-be.sh: $BASE has $_d/$_s, which would override the settings this kit writes into rc.conf${_l:+ (${_l#* })}" >&2; exit 1
	done
done

# 5. the clone's configuration: no Linux ABI, no LinuxKPI driver, nothing that loads nvidia by itself
RCC=$MNT/etc/rc.conf
# the owner of the run directory must be a user of this boot environment, and must not be root in it: the one-shot
# gives the run to it, and root would leave the results unreadable by the person who has to read them
_owu=$(awk -F: -v n="$_OWNER" '$1 == n { print $3 }' "$MNT/etc/master.passwd" 2> /dev/null)
if [ -z "$_owu" ]; then
	echo "make-be.sh: the owner of the run directory ($_OWNER) is not a user of this boot environment: the one-shot could not give the results to it; create the user in the boot environment, or name another one (DOAS_USER or SUDO_USER)" >&2
	exit 1
fi
if [ "$_owu" = 0 ]; then
	echo "make-be.sh: the owner of the run directory ($_OWNER) is root in this boot environment: the results would be root-owned and unreadable by the person who has to read them; name another user (DOAS_USER or SUDO_USER)" >&2
	exit 1
fi
# the application compatibility step runs its programs as the owner: that user must be in the video group of the clone
if [ "$APP" = 1 ]; then
	_vg=$(awk -F: '$1 == "video" { print $4 }' "$MNT/etc/group" 2> /dev/null)
	case ",$_vg," in
	*",$_OWNER,"*) ;;
	*) echo "make-be.sh: -A: the owner of the run directory ($_OWNER) is not in the video group of this boot environment: the compatibility step runs its programs as that user; add the user to the video group of the base boot environment"; exit 1 ;;
	esac
fi
_kl=$(sysrc -f "$RCC" -n kld_list 2> /dev/null || :)
_keep=
for _k in $_kl; do
	_b=${_k##*/}; _b=${_b%.ko}
	if printf '%s\n' "$_b" | grep -Eiq "$FORBID_RE"; then echo "stripped $_k from kld_list"; else _keep="$_keep $_k"; fi
done
run sysrc -f "$RCC" linux_enable=NO
run sysrc -f "$RCC" kld_list="${_keep# }"
# the blocklist of the clone: what the kit blocks, what the base blocked and every module of the clone that depends
# on the Linux layer (devmatch would load such a module by itself)
_prev=$(sysrc -f "$RCC" -n devmatch_blocklist 2> /dev/null || :)
_blk=
for _b in $_prev $BLOCK $_lkm $_drvblk; do
	case " $_blk " in *" $_b "*) continue ;; esac
	_blk="$_blk $_b"
done
run sysrc -f "$RCC" devmatch_blocklist="${_blk# }"
for _m in $_lkm; do echo "blocked $_m: it depends on the Linux layer"; done
for _f in etc/rc.conf.local usr/local/etc/rc.conf usr/local/etc/rc.conf.local; do
	[ -f "$MNT/$_f" ] || continue
	if grep -Eq '^[[:space:]]*(linux_enable|kld_list|devmatch_blocklist)[[:space:]]*=' "$MNT/$_f"; then
		echo "make-be.sh: $_f of $BASE sets linux_enable, kld_list or devmatch_blocklist after rc.conf: use a base without it" >&2; exit 1
	fi
done
[ "$(sysrc -f "$RCC" -n linux_enable)" = NO ] || { echo "make-be.sh: linux_enable of the clone is not NO after the change" >&2; exit 1; }
_kl=$(sysrc -f "$RCC" -n kld_list 2> /dev/null || :)
for _k in $_kl; do _b=${_k##*/}; _b=${_b%.ko}; if printf '%s\n' "$_b" | grep -Eiq "$FORBID_RE"; then echo "make-be.sh: kld_list of the clone still has $_k" >&2; exit 1; fi; done
turn_off() {
	_f=$1
	[ -f "$_f" ] && [ ! -L "$_f" ] || return 0
	grep -Eq '^[[:space:]]*[A-Za-z0-9_]+_testboot_enable=' "$_f" || return 0
	sed -E -e '/^[[:space:]]*nvidia_native_tools_testboot_enable=/b' \
	    -e 's/^([[:space:]]*[A-Za-z0-9_]+_testboot_enable)=.*/\1="NO"/' "$_f" > "$_f.nvnt-new" || { rm -f "$_f.nvnt-new"; return 1; }
	if cmp -s "$_f" "$_f.nvnt-new"; then rm -f "$_f.nvnt-new"; else cat "$_f.nvnt-new" > "$_f" && rm -f "$_f.nvnt-new"; echo "turned off the other test-boot kits in $_f"; fi
}
for _n in etc/rc.conf etc/rc.conf.local usr/local/etc/rc.conf usr/local/etc/rc.conf.local; do turn_off "$MNT/$_n"; done
for _n in etc/rc.conf.d usr/local/etc/rc.conf.d; do
	[ -d "$MNT/$_n" ] || continue
	find "$MNT/$_n" -type f | while IFS= read -r _g; do turn_off "$_g"; done
done
# An enabled rc.d service that loads a forbidden module by itself must not run in the clone: rc(8) loads the module of
# its required_modules entry after kld_list was stripped (drm_ready loads amdgpu).  The rule is generic: every rc
# script of the clone is read, and the modules its required_modules names are expanded with the rc.conf variables it
# uses (drm_ready_modules for drm_ready).  A service whose modules cannot be read is refused, not ignored: a service
# that is not read is a service that is not known.  A service whose enable state cannot be read (its script has no
# rcvar: devd starts it per device) cannot be turned off, so it is refused only when the modules it loads are
# forbidden.  Only cloudbsd_hwprobe is named: its loading is not through a required_modules entry, but through the
# probe it runs.
# rc_refuse <service> <modules>: the reason the service cannot be turned off safely, on standard error
rc_refuse()
{
	case $2 in
	unknown-enable\|*)
		echo "make-be.sh: the rc.d service $1 has an enable state that cannot be read and its required_modules loads ${2#unknown-enable|}: it cannot be turned off safely; use a base without it" >&2
		;;
	*)
		echo "make-be.sh: the rc.d service $1 has a required_modules entry that could not be read ($2): it cannot be turned off safely; use a base without it" >&2
		;;
	esac
}
guard_rc_offenders "$MNT" "$FORBID_RE" > "$SCRATCH/rc-offenders.txt"
while IFS='|' read -r _svc _rcvar _mods; do
	if [ "$_rcvar" = '?' ]; then
		rc_refuse "$_svc" "$_mods"
		exit 1
	fi
	run sysrc -f "$RCC" "$_rcvar=NO"
	echo "disabled $_svc: loads $_mods"
done < "$SCRATCH/rc-offenders.txt"
# the service must really be off now: another rc.conf file of the base may set it again
guard_rc_offenders "$MNT" "$FORBID_RE" > "$SCRATCH/rc-offenders.txt"
while IFS='|' read -r _svc _rcvar _mods; do
	if [ "$_rcvar" = '?' ]; then
		rc_refuse "$_svc" "$_mods"
		exit 1
	fi
	echo "make-be.sh: $_svc ($_rcvar) is still enabled and its required_modules loads $_mods: another rc.conf file of the base sets it; use a base without it" >&2
	exit 1
done < "$SCRATCH/rc-offenders.txt"
# the hwprobe service loads the KMS driver of the card it finds, unless its command is "probe" (the Server command).
# Its loading is not through a required_modules entry, but through the probe it runs.
if [ -f "$MNT/usr/local/etc/rc.d/cloudbsd_hwprobe" ]; then
	run sysrc -f "$RCC" cloudbsd_hwprobe_command=probe
	# the value must really be probe: another rc.conf file of the base may set it again (it is read after rc.conf)
	_hpc=$(guard_rc_values "$MNT" cloudbsd_hwprobe | guard_rcconf_value cloudbsd_hwprobe_command)
	if [ "$_hpc" != probe ]; then
		echo "make-be.sh: cloudbsd_hwprobe_command is '$_hpc' after it was set to probe: another rc.conf file of the base sets it; use a base without it" >&2
		exit 1
	fi
	echo "cloudbsd_hwprobe: command=probe (no KMS load)"
fi
# a devd rule that loads a driver by itself must not be in the clone: devd runs it when the device appears, and the
# kit cannot make such a rule safe (a rule that starts a service loads the driver of its required_modules entry even
# when the service is off in the rc.conf)
guard_devd_loaders "$MNT" "$FORBID_RE" > "$SCRATCH/devd-loaders.txt"
while IFS='|' read -r _f _w; do
	[ -n "$_f" ] || continue
	echo "make-be.sh: the devd rule $_f $_w loads a driver by itself: it cannot be made safe in the clone; use a base without it" >&2
	exit 1
done < "$SCRATCH/devd-loaders.txt"
# The loader.conf copy of the blocklist is a kenv string and the kernel ignores one longer than 127 bytes, so it holds
# the leading words that fit (the kit's own words first); the rc.conf blocklist above is not limited and is the one
# devmatch always reads (rc.d/devmatch joins both).
_kblk=$(guard_kenv_fit "$GUARD_KENV_VALUE_MAX" $BLOCK $_lkm)
_full=${_blk# }; echo "loader.conf devmatch_blocklist: ${#_kblk} bytes of the ${#_full} of the full list (the rest is in rc.conf)"
. "$A/boot-safety.sh"
for _rel in etc etc/rc.d etc/sysctl.conf etc/rc.d/nvidia_native_deadman etc/rc.d/nvidia_native_watchdog boot/loader.conf; do
	[ ! -L "$MNT/$_rel" ] || { echo "unsafe clone link: $_rel" >&2; exit 1; }
done
# Keep the native boot independent of compatibility modules and mountpoints.
_fstab=$MNT/etc/fstab
[ -f "$_fstab" ] && [ ! -L "$_fstab" ] || { echo "unsafe clone fstab" >&2; exit 1; }
awk -f "$A/native-fstab.awk" "$_fstab" > "$SCRATCH/kit/native.fstab"
if ! cmp -s "$_fstab" "$SCRATCH/kit/native.fstab"; then
	run install $ROOTOWN -m 0644 "$SCRATCH/kit/native.fstab" "$_fstab"
fi
_dump=$(boot_dump_device "$MNT")
[ -n "$_dump" ] || { echo "make-be.sh: need a plain swap device in the clone's fstab for early dumps" >&2; exit 1; }
run sysrc -f "$RCC" watchdogd_enable=NO dumpdev="$_dump"
printf '\n# Native test boot recovery\n' >> "$MNT/etc/sysctl.conf"
printf '%s\n' $PANIC_SETTINGS "$SBSA_PANIC" >> "$MNT/etc/sysctl.conf"
printf '\n# Native test boot recovery\ndevmatch_blocklist="%s"\n' "$_kblk" >> "$MNT/boot/loader.conf"
# init(8) runs this supervisor even if rc fails before its first service.
[ ! -L "$MNT/etc/rc.native-test" ] || { echo "unsafe clone rc supervisor link" >&2; exit 1; }
run install $ROOTOWN -m 0555 "$A/rc.native-test" "$MNT/etc/rc.native-test"
printf 'init_rc="/etc/rc.native-test"\n' >> "$MNT/boot/loader.conf"
if [ -n "$KDIR" ]; then
	# the base selects its own kernel (kernel="kernel.rx7600" on an Altra host); check-be.sh wants kernel.test exactly once
	guard_drop_kernel_lines $_lf | while read -r _f; do echo "removed the base's kernel= line from $_f"; done
	printf 'kernel="%s"\n' "$BOOT_KERNEL" >> "$MNT/boot/loader.conf"
fi
boot_loader_settings "$_dump" >> "$MNT/boot/loader.conf"
# a GB10 stage: gb10smmu.ko refuses to attach without its mode (gb10smmu(4): identity is the mode the GB10 needs)
if [ -f "$STAGE/gb10smmu.ko" ]; then
	printf '\n# gb10smmu.ko (the GB10 stage): the identity mode, which gb10smmu(4) names as the mode the GB10 needs\ngb10smmu.mode="%s"\n' "$GUARD_GB10SMMU_MODE_IDENTITY" >> "$MNT/boot/loader.conf"
	echo "gb10smmu.mode=$GUARD_GB10SMMU_MODE_IDENTITY written to loader.conf"
fi

# 6. the staged files and the kit
MODS=$MNT/boot/modules.nvnative-test
[ ! -e "$MODS" ] || { echo "make-be.sh: $MODS already exists in the clone" >&2; exit 1; }
run install -d $ROOTOWN -m 0755 "$MODS"
for _f in $FILES; do
	case $_f in nvrm-info | mem_probe | chan_probe | launch_probe) _m=0555 ;; *) _m=0444 ;; esac
	run install $ROOTOWN -m "$_m" "$STAGE/$_f" "$MODS/$_f"
	[ "$(sha256 -q "$MODS/$_f")" = "$(literal "$_f")" ] || { echo "make-be.sh: $_f differs after the copy" >&2; exit 1; }
done
if [ -n "$NVKDIR" ]; then
	run install -d $ROOTOWN -m 0755 "$MODS/nvk"
	while IFS= read -r _f; do
		run install -d $ROOTOWN -m 0755 "$MODS/nvk/$(dirname "$_f")"
		run install $ROOTOWN -m 0555 "$NVKDIR/$_f" "$MODS/nvk/$_f"
		_w=$(awk -v n="($_f)" '$1 == "SHA256" && $2 == n && $3 == "=" { print $4 }' "$NVKDIR/SHA256.txt")
		[ "$(sha256 -q "$MODS/nvk/$_f")" = "$_w" ] || { echo "make-be.sh: nvk/$_f differs after the copy" >&2; exit 1; }
	done <<EOF
$NVKFILES
EOF
	run install $ROOTOWN -m 0444 "$NVKDIR/SHA256.txt" "$MODS/nvk/SHA256.txt"
fi
if [ "$UVMSTAGE" = 1 ]; then
	run install -d $ROOTOWN -m 0755 "$MODS/uvm"
	for _f in nvidia-uvm.ko uvm_ioctl_test uvm_owner_probe uvm_owner_race; do
		case $_f in nvidia-uvm.ko) _m=0444 ;; *) _m=0555 ;; esac
		run install $ROOTOWN -m "$_m" "$UVMST/$_f" "$MODS/uvm/$_f"
		_w=$(awk -v n="($_f)" '$1 == "SHA256" && $2 == n && $3 == "=" { print $4 }' "$UVMST/SHA256.txt")
		[ "$(sha256 -q "$MODS/uvm/$_f")" = "$_w" ] || { echo "make-be.sh: uvm/$_f differs after the copy" >&2; exit 1; }
	done
	run install $ROOTOWN -m 0444 "$UVMST/SHA256.txt" "$MODS/uvm/SHA256.txt"
fi
# the MT7925 stages: bt/ and wifi/, every file 0444, checked again where they now lie
if [ -n "$BTDIR" ]; then
	run install -d $ROOTOWN -m 0755 "$MODS/bt"
	for _f in $BTFILES $GUARD_BT_LIST; do run install $ROOTOWN -m 0444 "$BTDIR/$_f" "$MODS/bt/$_f"; done
	_l=$(guard_bt_stage "$MODS/bt" "$SCRATCH/kodep") || { echo "make-be.sh: bt/ after the copy: ${_l#* }" >&2; exit 1; }
fi
if [ -n "$WIFIDIR" ]; then
	run install -d $ROOTOWN -m 0755 "$MODS/wifi"
	for _f in $WIFIFILES $GUARD_WIFI_SUMS; do run install $ROOTOWN -m 0444 "$WIFIDIR/$_f" "$MODS/wifi/$_f"; done
	_l=$(guard_wifi_stage "$MODS/wifi" "$MNT/boot/$BOOT_KERNEL" "$SCRATCH/kodep") || { echo "make-be.sh: wifi/ after the copy, against the clone's $BOOT_KERNEL: ${_l#* }" >&2; exit 1; }
fi
# The optional files are installed when the stage carries them.
for _f in $OPTIONAL; do
	[ -f "$STAGE/$_f" ] || continue
	case $_f in cuda_mem_probe | cuda_launch_probe | cuda_stream_vmm_probe | nvptx-compile | nvptx_card_runner | device_*) _m=0555 ;; *) _m=0444 ;; esac
	run install $ROOTOWN -m "$_m" "$STAGE/$_f" "$MODS/$_f"
	[ "$(sha256 -q "$MODS/$_f")" = "$(literal "$_f")" ] || { echo "make-be.sh: $_f differs after the copy" >&2; exit 1; }
done
KROOT=$MNT/usr/local/share/nvidia-native-tools-test
[ ! -e "$KROOT" ] || { echo "make-be.sh: $KROOT already exists in the clone" >&2; exit 1; }
run install -d $ROOTOWN -m 0755 "$KROOT" "$KROOT/repo" "$KROOT/static-rows" "$MNT/usr/local/sbin" "$MNT/usr/local/etc/rc.d" "$MNT/etc/rc.conf.d" "$MNT/var/db"
tar -xf "$SCRATCH/kit.tar" -C "$KROOT/repo" || { echo "make-be.sh: the kit does not unpack into the clone" >&2; exit 1; }
for _f in boot-safety.sh guard.sh summarize.py gpu-detect.sh native-tools-summary.schema.json; do run install $ROOTOWN -m 0444 "$A/$_f" "$KROOT/$_f"; done
# the pin of the compiler: the kit row compares the staged compiler with it (and with what the binary says), never with a file of the stage
[ ! -f "$A/compiler-pin.tsv" ] || run install $ROOTOWN -m 0444 "$A/compiler-pin.tsv" "$KROOT/compiler-pin.tsv"
run install $ROOTOWN -m 0444 "$SHAFILE" "$KROOT/SHA256.txt"
for _r in "$SR"/*; do install $ROOTOWN -m 0444 "$_r" "$KROOT/static-rows/"; done
[ -z "$ROOTOWN" ] || chown -R root:wheel "$KROOT"
chmod -R go-w "$KROOT"
run install $ROOTOWN -m 0555 "$A/testboot-return" "$MNT/usr/local/sbin/testboot-return"
run install $ROOTOWN -m 0555 "$A/nvidia_native_watchdog" "$MNT/etc/rc.d/nvidia_native_watchdog"
run install $ROOTOWN -m 0555 "$A/nvidia_native_deadman" "$MNT/etc/rc.d/nvidia_native_deadman"
run install $ROOTOWN -m 0555 "$A/nvidia_native_tools_testboot" "$MNT/usr/local/etc/rc.d/nvidia_native_tools_testboot"
printf '%s\n' "$COMMIT" > "$MNT/usr/local/etc/nvidia_native_tools_testboot.version"
printf '%s\n' "$BE" > "$MNT/usr/local/etc/nvidia_native_tools_testboot.marker"
chmod 0444 "$MNT/usr/local/etc/nvidia_native_tools_testboot.marker"
printf 'nvidia_native_tools_testboot_enable="YES"\nnvidia_native_tools_testboot_normal_be="%s"\nnvidia_native_tools_testboot_copyout="%s"\nnvidia_native_tools_testboot_owner="%s"\nnvidia_native_tools_testboot_vram="%s"\nnvidia_native_tools_testboot_vram_reserve="%s"\nnvidia_native_tools_testboot_sm="%s"\nnvidia_native_tools_testboot_chan_stress="%s"\nnvidia_native_tools_testboot_chan_stress_seconds="%s"\nnvidia_native_tools_testboot_probe_timeout="%s"\n' \
    "$NORMAL" "$COPYOUT" "$_OWNER" "$VRAM" "$RESERVE" "$SM" "$CHAN_STRESS" "$CHAN_STRESS_SECONDS" "$PROBE_TIMEOUT" > "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"

printf 'nvidia_native_tools_testboot_deadman="%s"\n' "$DEADMAN_MINUTES" >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
# the optional MT7925 rows are planned and run only with their switch
[ -z "$BTDIR" ] || printf 'nvidia_native_tools_testboot_bt="YES"\n' >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
[ ! -f "$STAGE/nvptx_card_runner" ] || printf 'nvidia_native_tools_testboot_ptx_card="YES"\n' >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
[ -z "$WIFIDIR" ] || printf 'nvidia_native_tools_testboot_wifi="YES"\n' >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"

# the opt-in application compatibility step: its switch, its user and its probe, and the dry run of it on this host
if [ "$APP" = 1 ]; then
	printf 'nvidia_native_tools_testboot_app_compat="YES"\nnvidia_native_tools_testboot_app_compat_user="%s"\n' "$_OWNER" >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
	if [ -n "$APPPROBE" ]; then
		run install $ROOTOWN -m 0555 "$APPPROBE" "$KROOT/display_write_probe"
		printf 'nvidia_native_tools_testboot_app_compat_probe="/usr/local/share/nvidia-native-tools-test/display_write_probe"\n' >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
	fi
	if [ -n "$APPCRED" ]; then
		run install $ROOTOWN -m 0600 "$APPCRED" "$KROOT/credentials"
		printf 'nvidia_native_tools_testboot_app_compat_credentials="/usr/local/share/nvidia-native-tools-test/credentials"\n' >> "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot"
	fi
	# the lock row types the password with wtype: it has to be in the boot environment
	$PKG -r "$MNT" info -e wtype > /dev/null 2>&1 || run $PKG -r "$MNT" install -y wtype || { echo "make-be.sh: -A: wtype could not be installed into the boot environment" >&2; exit 1; }
	echo "make-be.sh: the application compatibility step is on; its plan on this host (dry run, nothing is run):"
	sh "$SCRATCH/kit/tests/app-compat/run.sh" -n -S "$STAGE" || { echo "make-be.sh: -A: the dry run of the application compatibility step failed" >&2; exit 1; }
fi

# 7. done
run $BECTL umount "$BE"
BE_DONE=1
if [ "$ACTIVATE" -eq 1 ]; then
	# never arm a boot environment check-be.sh has not passed
	set -- -s "$SHAFILE" -c "$COMMIT"
	[ -z "$KHASH" ] || set -- "$@" -H "$KHASH"
	if ! sh "$KITDIR/check-be.sh" "$@" "$BE"; then
		echo "make-be.sh: check-be.sh failed: $BE is built but NOT armed; see its FAIL lines" >&2
		exit 1
	fi
	run $BECTL activate -t "$BE" || { echo "make-be.sh: $BE is built but NOT armed (bectl activate failed)" >&2; exit 1; }
	echo "armed: $BE boots once and returns to $NORMAL by itself; results in $COPYOUT/<stamp>/summary.json and summary.txt"
else
	echo "built, NOT armed (dry run): $BE (commit $COMMIT); the base is $BASE, the host returns to $NORMAL"
	echo "check it with: sh $KITDIR/check-be.sh -s $SHAFILE -c $COMMIT ${KHASH:+-H $KHASH }$BE"
	echo "arm it with: bectl activate -t $BE   (only after check-be.sh passed and when no Fable agent runs on this host)"
	echo "the test boot then starts at the next reboot (shutdown -r now); it returns to $NORMAL by itself"
fi
