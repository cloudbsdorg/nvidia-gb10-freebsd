#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_drm_host_test.sh - the real-host script and the test-boot
# kit of the DRM seat check are well formed. This suite checks that every script parses,
# the probe builds with the strict flags, answers -h and a missing node the way
# its manual page says, the manual page lints, the summary reads a good run, a
# run that died and a run that skipped the host run, and the kit lists the
# files it installs.
#
# Run: sh tests/seat_drm_host_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
LIBDRM=/usr/local/include/libdrm
HOST=$TESTSDIR/seat-drm-host
KIT=$TESTSDIR/seat-drm-testboot

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-drm-host.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

for f in "$HOST/run.sh" "$HOST/checks.sh" "$HOST/sources.sh" "$KIT/seat_drm_testboot" "$KIT/make-be.sh" "$KIT/summarize.sh" "$KIT/bare-shutdown-check.sh"; do
	if sh -n "$f" 2>/dev/null; then ok "$(basename "$f") parses"; else bad "$(basename "$f") does not parse"; fi
done

# the probe, with the strict flags the run script uses
mkdir -p "$T/inc/drm"
printf '#include <drm.h>\n' > "$T/inc/drm/drm.h"
. "$HOST/sources.sh"
seat_sources "$REPO" "$WORK" "$ver" "$T/inc" 2> "$T/src.err" || bad "the sources of the probe are not found: $(cat "$T/src.err")"
if cc -Wall -Wextra -Werror -I "$T/inc" -I "$LIBDRM" -I "$SEAT_DRM_INC" -o "$T/probe" "$HOST/drm_seat_probe.c" 2> "$T/cc.err"; then
	ok "drm_seat_probe builds with -Wall -Wextra -Werror"
else
	bad "drm_seat_probe does not build: $(head -2 "$T/cc.err" | tr '\n' ' ')"
fi
if [ -x "$T/probe" ]; then
	"$T/probe" -h > "$T/help.out" 2>&1; rc=$?
	[ "$rc" -eq 0 ] && grep -q 'commands:' "$T/help.out" && ok "-h prints the commands and exits 0" || bad "-h answered exit $rc"
	for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb mmap-fb probe enumerate; do
		grep -q -- "$c" "$T/help.out" || bad "-h does not list $c"
		grep -q -- "$c" "$HOST/drm_seat_probe.8" || bad "the manual page does not list $c"
	done
	"$T/probe" -n "$T/no-such-node" setcrtc > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 3 ] && ok "a missing node exits 3" || bad "a missing node exited $rc, not 3"
	"$T/probe" -n "$T/no-such-node" set-master nonsense > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "an unknown command exits 2 before the node is opened" || bad "an unknown command exited $rc, not 2"
	"$T/probe" > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "no command exits 2" || bad "no command exited $rc, not 2"
fi
if mandoc -T lint "$HOST/drm_seat_probe.8" 2>&1 | grep -v STYLE | grep -q .; then bad "mandoc finds a warning in drm_seat_probe.8"; else ok "mandoc -T lint is clean for drm_seat_probe.8"; fi

# every command the probe has is in the schema, and the other way round
_schema=$(tr -d '\n ' < "$KIT/seat-drm-probe.schema.json")
for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb mmap-fb probe enumerate; do
	case $_schema in *"\"$c\""*) ;; *) bad "the schema does not list $c" ;; esac
done

_results=$(tr -d '\n ' < "$KIT/seat-drm-results.schema.json")
for w in '"row"' '"result"' '"detail"' '"running"' '"not-run"'; do
	case $_results in *"$w"*) ;; *) bad "the results schema lacks $w" ;; esac
done
case $(tr -d '\n ' < "$KIT/seat_drm_testboot") in *seat-drm-results.schema.json*) ok "the recorder names the results schema" ;; *) bad "the recorder does not name the results schema" ;; esac

# the summary
good=$T/good.jsonl
printf '%s\n' '{"row":"stack","result":"pass","detail":"x"}' '{"row":"host-run","result":"running","detail":"x"}' '{"row":"host-run","result":"pass","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$good"
sh "$KIT/summarize.sh" "$good" > /dev/null; [ $? -eq 0 ] && ok "a finished run with a passed host run is a PASS" || bad "a good run is not a PASS"
printf '%s\n' '{"row":"host-run","result":"running","detail":"x"}' > "$T/died.jsonl"
sh "$KIT/summarize.sh" "$T/died.jsonl" > /dev/null; [ $? -eq 1 ] && ok "a run that died in the host run is a FAIL" || bad "a dead run is not a FAIL"
printf '%s\n' '{"row":"host-run","result":"fail","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$T/fail.jsonl"
sh "$KIT/summarize.sh" "$T/fail.jsonl" > /dev/null; [ $? -eq 1 ] && ok "a failed host run is a FAIL" || bad "a failed host run is not a FAIL"
printf '%s\n' '{"row":"host-run","result":"skip","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$T/skip.jsonl"
printf '%s\n' '{"row":"host-run","result":"skip","detail":"no run.sh at X"}' '{"row":"done","result":"info","detail":"x"}' > "$T/skip.jsonl"
_o=$(sh "$KIT/summarize.sh" "$T/skip.jsonl"); _rc=$?
[ "$_rc" -eq 3 ] && ok "a skipped host run is INCOMPLETE" || bad "a skipped host run is not INCOMPLETE"
case $_o in *"no run.sh at X"*"run the test boot again"*) ok "the summary names the cause and the next step" ;; *) bad "the summary does not name the cause and the next step: $_o" ;; esac
: > "$T/empty.jsonl"
sh "$KIT/summarize.sh" "$T/empty.jsonl" > /dev/null; [ $? -eq 1 ] && ok "no rows is a FAIL" || bad "no rows is not a FAIL"

# the kit installs only files it carries, and never a bare shutdown
for f in seat_drm_testboot summarize.sh bare-shutdown-check.sh KIT-COMMIT make-be.sh; do
	[ -f "$KIT/$f" ] || bad "the kit lacks $f"
done
. "$KIT/bare-shutdown-check.sh"
if [ -z "$(bare_shutdown_lines "$KIT/seat_drm_testboot")" ]; then ok "the rc script calls shutdown only through its guarded variable"; else bad "the rc script has a bare shutdown call"; fi
# the run script names every refused command the design lists
for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb; do
	grep -q "$c" "$HOST/run.sh" || bad "run.sh does not send $c"
done
grep -q 'through DRM' "$HOST/run.sh" && ok "run.sh reads the 'through DRM' refusal line" || bad "run.sh does not read the refusal line"

# run.sh finds the sources where make.sh puts them (WORK/build/tree), and takes the seat ioctl
# definitions from the current patch series when only the extracted tarball is there
. "$REPO/tests/patch_lib.sh"
SD=$T/sources
TARSRC=$SD/tar/sources/NVIDIA-FreeBSD-x86_64-$ver/src
mkdir -p "$SD/built/build/tree/nvidia-modeset" "$SD/built/build/tree/nvidia-drm" "$TARSRC/nvidia-drm" "$SD/empty" "$SD/dest1" "$SD/dest2" "$SD/dest3"
preimage_from_diff "$REPO/patches/freebsd/display/02-modeset-os-layer.diff" "$TARSRC" > /dev/null
: > "$TARSRC/nvidia-drm/nvidia-drm-ioctl.h"
printf '#define NVKMS_IOCTL_CBSD_SEAT 1 /* built */\n' > "$SD/built/build/tree/nvidia-modeset/nvkms-ioctl.h"
: > "$SD/built/build/tree/nvidia-drm/nvidia-drm-ioctl.h"
if ( seat_sources "$REPO" "$SD/built" "$ver" "$SD/dest1" ) 2> "$SD/e1" && grep -q built "$SD/dest1/nvkms-ioctl.h"; then
	ok "run.sh takes the already patched header from the built tree (work/build/tree)"
else
	bad "run.sh does not use the built tree: $(cat "$SD/e1")"
fi
if ( seat_sources "$REPO" "$SD/tar" "$ver" "$SD/dest2" ) 2> "$SD/e2" && grep -q NVKMS_IOCTL_CBSD_SEAT "$SD/dest2/nvkms-ioctl.h"; then
	ok "run.sh patches the extracted tarball's header with the seat section of the current patch series"
else
	bad "run.sh cannot take the seat ioctl from the patch series: $(cat "$SD/e2")"
fi
if ( seat_sources "$REPO" "$SD/tar" "$ver" ); then ok "applicable seat patch"; else bad "applicable seat patch"; fi
printf "incompatible header\n" > "$TARSRC/nvidia-modeset/nvkms-ioctl.h"
if ( seat_sources "$REPO" "$SD/tar" "$ver" ) 2>"$SD/incompatible"; then
	bad "accepted incompatible seat header"
elif grep -q "does not apply" "$SD/incompatible"; then
	ok "check-only rejects incompatible seat header"
else
	bad "missing patch diagnostic"
fi
if grep -q 'patch-nvidia-modeset_nvkms-ioctl.h' "$HOST/run.sh" "$HOST/sources.sh"; then
	bad "run.sh still names the patch file that is gone since the patch series"
else
	ok "run.sh names no patch file of the old layout"
fi
if ( seat_sources "$REPO" "$SD/empty" "$ver" "$SD/dest3" ) 2> "$SD/e3"; then
	bad "run.sh found sources in an empty work tree"
else
	grep -q 'make build' "$SD/e3" && ok "run.sh says where it looked when there are no sources" || bad "run.sh refused without saying where it looked: $(cat "$SD/e3")"
fi

# run.sh's checks: send() gives its answers without a subshell side effect (set -u must not abort the run),
# and a probe that finds no display makes the check not-run, never a FAIL
mkdir -p "$SD/fakeprobe"
cat > "$SD/fakeprobe/probe" <<'FAKEPROBE'
#!/bin/sh
case $* in
*setcrtc*) [ -f "$FAKE_DISPLAY" ] || { echo "drm_seat_probe: no CRTC that shows a framebuffer on a connected connector" >&2; exit 4; } ;;
esac
echo '{"command":"set-master","ioctl":-1,"errno":1}'
exit 0
FAKEPROBE
chmod 755 "$SD/fakeprobe/probe"
cat > "$SD/checks-run.sh" <<'FAKERUN'
set -u
LOG_PERIOD=0
. "$1/checks.sh"
tmp=$2
node=/dev/null
refusals() { echo 5; }
sendv root set-master
echo "set-master: errno=$e refusals=$new_refusals rc=$probe_rc"
sendv root "set-master setcrtc"
if notrun_check; then notrun "setcrtc"; else ok "setcrtc"; fi
report_summary
echo "summary status $?"
FAKERUN
SEND_OUT=$(FAKE_DISPLAY=$SD/none sh "$SD/checks-run.sh" "$HOST" "$SD/fakeprobe" 2>&1)
case $SEND_OUT in
*"set-master: errno=1 refusals=0 rc=0"*) ok "send() hands errno, refusal count and exit status to the caller under set -u" ;;
*) bad "send() did not return its values: $SEND_OUT" ;;
esac
case $SEND_OUT in
*"not-run setcrtc: no CRTC that shows a framebuffer on a connected connector (connect and wake a display"*"0 failed, 1 not run"*"summary status 3"*) ok "with no display the check is not-run, with the reason, counted as not run and never as a FAIL (exit 3)" ;;
*) bad "no display did not report not-run: $SEND_OUT" ;;
esac
case $SEND_OUT in *FAIL*) bad "a run with no display printed a FAIL: $SEND_OUT" ;; *) ok "a run with no display prints no FAIL" ;; esac
: > "$SD/display"
SEND_OUT=$(FAKE_DISPLAY=$SD/display sh "$SD/checks-run.sh" "$HOST" "$SD/fakeprobe" 2>&1)
case $SEND_OUT in *"1 ok, 0 failed, 0 not run"*"summary status 0"*) ok "with a display the check runs (exit 0)" ;; *) bad "with a display the check did not run: $SEND_OUT" ;; esac
grep -q "sed -n 's/^not-run" "$KIT/seat_drm_testboot" && grep -q 'row check skip' "$KIT/seat_drm_testboot" && grep -q 'row host-run skip "run.sh could not run every check' "$KIT/seat_drm_testboot" \
    && ok "the test-boot recorder turns a not-run line into a skip row and a status 3 into a skipped host run" || bad "the test-boot recorder does not record not-run lines"
_ex_run=$(sed -n 's/^RUN_EXIT_INCOMPLETE=//p' "$HOST/checks.sh")
_ex_kit=$(sed -n 's/^: "${seat_drm_testboot_incomplete:=\([0-9]*\)}".*/\1/p' "$KIT/seat_drm_testboot")
[ -n "$_ex_run" ] && [ "$_ex_run" = "$_ex_kit" ] && ok "run.sh and the recorder agree on the exit status of a run with checks not run ($_ex_run)" || bad "run.sh says $_ex_run and the recorder $_ex_kit for the exit status of a run with checks not run"
mkdir -p "$SD/unpatched/build/tree/nvidia-modeset"
printf '/* no seat ioctl */\n' > "$SD/unpatched/build/tree/nvidia-modeset/nvkms-ioctl.h"
if ( seat_sources "$REPO" "$SD/unpatched" "$ver" "$SD/dest3" ) 2> "$SD/e4"; then
	bad "run.sh accepted a built header without the seat ioctl"
else
	grep -q 'has no seat ioctl' "$SD/e4" && ok "run.sh says when the built header lacks the seat ioctl" || bad "run.sh refused an unpatched built header with the wrong reason: $(cat "$SD/e4")"
fi

# Plant the headers and account database of a ready clone.
runner_inputs() {
	_input_root=$1
	_input_work=$2
	_input_ogkm=$_input_work/sources/open-gpu-kernel-modules-$ver
	mkdir -p "$_input_root/usr/local/include/libdrm" "$_input_ogkm/src/nvidia-modeset/interface" \
	    "$_input_work/build/tree/nvidia-modeset" "$_input_work/build/tree/nvidia-drm"
	for _header in drm.h drm_mode.h; do
		: > "$_input_root/usr/local/include/libdrm/$_header"
	done
	cp "$SD/built/build/tree/nvidia-modeset/nvkms-ioctl.h" "$_input_work/build/tree/nvidia-modeset/"
	: > "$_input_work/build/tree/nvidia-drm/nvidia-drm-ioctl.h"
	for _header in nvidia-modeset/interface/nvkms-api.h \
	    nvidia-modeset/interface/nvkms-api-types.h nvidia-modeset/interface/nvkms-format.h \
	    common/sdk/nvidia/inc/cpuopsys.h common/sdk/nvidia/inc/nvgputypes.h \
	    common/sdk/nvidia/inc/nvlimits.h common/sdk/nvidia/inc/nvmisc.h common/sdk/nvidia/inc/nvtypes.h \
	    common/inc/nv_mig_types.h common/unix/common/inc/nv_common_utils.h \
	    common/unix/common/inc/nv_dpy_id.h common/unix/common/inc/nv_mode_timings.h; do
		mkdir -p "$_input_ogkm/src/${_header%/*}"
		: > "$_input_ogkm/src/$_header"
	done
}

# make-be.sh puts the stack where rc's kld script reads it: a fake clone, a fake bectl, the module
# staging directory with the three modules, run with the test hooks.
mkbe() {	# mkbe <root> <rc.conf text>: a clone with the given rc.conf and a fake bectl
	rm -rf "$1"; mkdir -p "$1/clone/etc/rc.conf.d" "$1/mods/nvidia" "$1/mods/nvidia-modeset" "$1/mods/nvidia-drm" "$1/work/tmp" "$1/bin"
	printf '%s\n' "$2" > "$1/clone/etc/rc.conf"
	printf 'gpu-test:*:123:123::0:0:Test Account:/nonexistent:/bin/sh\n' > "$1/clone/etc/master.passwd"
	printf 'video:*:456:gpu-test\n' > "$1/clone/etc/group"
	runner_inputs "$1/clone" "$1/clone/usr/local/share/seat-drm/work"
	for _m in nvidia nvidia-modeset nvidia-drm; do printf 'ko %s\n' "$_m" > "$1/mods/$_m/$_m.ko"; done
	printf '#!/bin/sh\necho "$*" >> "%s/bectl.log"\nexit 0\n' "$1" > "$1/bin/bectl"; chmod 755 "$1/bin/bectl"
}
runbe() {	# runbe <root> [options]: run make-be.sh on the fake clone
	_be_root=$1; shift
	GB10_TEST_HOOKS=1 TESTBOOT_CHROOT="$REPO/tests/lib/fake-boot-chroot.sh" SEATDRM_ALLOW_DIRTY=1 GB10_WORK="$_be_root/work" BECTL="$_be_root/bin/bectl" SEATDRM_MNT="$_be_root/clone" \
	    sh "$KIT/make-be.sh" -b base -D 20990101 -m "$_be_root/mods" "$@" > "$_be_root/out" 2>&1
}
mkbe "$T/be1" 'hostname="t"
kld_list="filemon /boot/kernel/linux64.ko"
[ -f /nonexistent-seat-drm-test ] && other=1'
printf 'kld_other="kept"\n' > "$T/be1/clone/etc/rc.conf.d/kld"
if runbe "$T/be1"; then
	_kl=$(sh -c '. "$1/etc/rc.conf"; [ ! -f "$1/etc/rc.conf.d/kld" ] || . "$1/etc/rc.conf.d/kld"; printf "%s\n" "$kld_list"' sh "$T/be1/clone")
	[ "$_kl" = "filemon /boot/kernel/linux64.ko /boot/modules.nvtest/nvidia.ko /boot/modules.nvtest/nvidia-modeset.ko /boot/modules.nvtest/nvidia-drm.ko" ] \
	    && ok "make-be.sh writes the stack into kld_list where the kld rc script reads it, keeping the base's modules" \
	    || bad "make-be.sh left kld_list as [$_kl]: $(cat "$T/be1/out")"
	[ "$(sh -c '. "$1/etc/rc.conf.d/kld"; printf %s "$kld_other"' sh "$T/be1/clone")" = kept ] && ok "make-be.sh keeps what else rc.conf.d/kld sets, and a rc.conf whose last test is false is read" || bad "make-be.sh lost kld_other"
	[ ! -e "$T/be1/clone/etc/rc.conf.d/nvtest_stack" ] && ok "make-be.sh writes no file the kld script never reads" || bad "make-be.sh wrote rc.conf.d/nvtest_stack"
else
	bad "make-be.sh failed on a fake clone: $(cat "$T/be1/out")"
fi
# a later file of the read order that sets kld_list again hides the stack: refused, not booted
mkbe "$T/be2" 'hostname="t"'
mkdir -p "$T/be2/clone/usr/local/etc/rc.conf.d"
printf 'kld_list="filemon"\n' > "$T/be2/clone/usr/local/etc/rc.conf.d/kld"
if runbe "$T/be2"; then
	bad "make-be.sh accepted a clone whose kld_list the stack is not in"
else
	grep -q 'does not load' "$T/be2/out" && ok "make-be.sh refuses a clone whose effective kld_list lacks the stack, and says why" || bad "make-be.sh refused without saying why: $(cat "$T/be2/out")"
	grep -q '^destroy ' "$T/be2/bectl.log" && ok "the refused clone is removed" || bad "the refused clone was left in place"
fi

mkbe "$T/be-log" 'seat_drm_testboot_logroot="/var/log/custom seat"'
if runbe "$T/be-log" --activate &&
    grep -qF 'results land in /var/log/custom seat/seat-drm-' "$T/be-log/out" &&
    grep -q '^activate -t ' "$T/be-log/bectl.log"; then
	ok "Seat activation names the configured log root"
else
	bad "Seat activation did not report the configured log root"
fi

mkbe "$T/be-disabled" 'hostname="t"'
mkdir "$T/be-disabled/clone/etc/rc.conf.d/seat_drm_testboot"
printf 'seat_drm_testboot_enable="NO"\n' > "$T/be-disabled/clone/etc/rc.conf.d/seat_drm_testboot/settings"
if ! runbe "$T/be-disabled" --activate &&
    grep -q 'effective seat_drm_testboot_enable' "$T/be-disabled/out" &&
    ! grep -q '^activate ' "$T/be-disabled/bectl.log"; then
	ok "later Seat settings can prevent activation"
else
	bad "disabled Seat clone was accepted or gave the wrong diagnostic"
fi

cmp -s "$HOST/run.sh" "$T/be1/clone/usr/local/share/seat-drm/tests/seat-drm-host/run.sh" &&
    cmp -s "$HOST/checks.sh" "$T/be1/clone/usr/local/share/seat-drm/tests/seat-drm-host/checks.sh" &&
    ok "make-be.sh stages the runner with its dependencies" || bad "make-be.sh did not stage the runner"

for missing in account runner video headers; do
	_be=$T/missing-$missing
	mkbe "$_be" 'hostname="t"'
	case $missing in
	account) : > "$_be/clone/etc/master.passwd"; expected='test account' ;;
	runner) printf 'seat_drm_testboot_runscript=/nonexistent/seat-runner\n' > "$_be/clone/etc/rc.conf.d/seat_drm_testboot"
		expected='runner' ;;
	video) printf 'video:*:456:\n' > "$_be/clone/etc/group"; expected='video group' ;;
	headers) printf 'seat_drm_testboot_work="/missing work"\n' > "$_be/clone/etc/rc.conf.d/seat_drm_testboot"
		expected='/missing work' ;;
	esac
	if ! runbe "$_be" --activate && grep -q "$expected" "$_be/out" &&
	    ! grep -q '^activate ' "$_be/bectl.log" &&
	    ! grep -qs 'seat_drm_testboot_enable=' "$_be/clone/etc/rc.conf.d/seat_drm_testboot"; then
		ok "make-be.sh refuses a missing $missing before enabling or activating the kit"
	else
		bad "make-be.sh armed the kit or failed to diagnose the missing $missing"
	fi
done

_be=$T/configured-work
mkbe "$_be" 'seat_drm_testboot_work="/custom work"'
runner_inputs "$_be/clone" "$_be/clone/custom work"
printf 'video:*:123:\n' > "$_be/clone/etc/group"
if runbe "$_be" --activate && grep -q '^activate -t ' "$_be/bectl.log"; then
	ok "make-be.sh accepts the configured work path and primary video membership"
else
	bad "make-be.sh refuses the configured work path or primary video membership: $(cat "$_be/out")"
fi

_be=$T/alternate-startup
mkbe "$_be" 'local_startup="/usr/local/etc/rc.d /custom/etc/rc.d"'
mkdir -p "$_be/clone/custom/etc/rc.conf.d"
printf 'seat_drm_testboot_work="/missing alternate work"\n' > "$_be/clone/custom/etc/rc.conf.d/seat_drm_testboot"
if ! runbe "$_be" --activate &&
    grep -qF '/missing alternate work' "$_be/out" &&
    ! grep -q '^activate ' "$_be/bectl.log"; then
	ok "make-be.sh checks the work path selected by the clone's local_startup"
else
	bad "make-be.sh ignored the work path selected by the clone's local_startup"
fi

_be=$T/alternate-runner
mkbe "$_be" 'local_startup="/usr/local/etc/rc.d /custom/etc/rc.d"'
mkdir -p "$_be/clone/custom/etc/rc.conf.d" "$_be/clone/custom work"
printf '#!/bin/sh\nexit 0\n' > "$_be/clone/custom runner"
printf 'alternate:*:124:123::0:0:Test Account:/nonexistent:/bin/sh\n' > "$_be/clone/etc/master.passwd"
printf 'video:*:456:alternate\n' > "$_be/clone/etc/group"
cat > "$_be/clone/custom/etc/rc.conf.d/seat_drm_testboot" <<'EOF'
seat_drm_testboot_runscript="/custom runner"
seat_drm_testboot_user=alternate
seat_drm_testboot_work="/custom work"
EOF
if runbe "$_be" --activate && grep -q '^activate -t ' "$_be/bectl.log"; then
	ok "make-be.sh accepts the runner, account and work path selected by local_startup"
else
	bad "make-be.sh did not use the alternate runner and account: $(cat "$_be/out")"
fi

_be=$T/broken-config-directory
mkbe "$_be" 'hostname="t"'
rmdir "$_be/clone/etc/rc.conf.d"
ln -s missing "$_be/clone/etc/rc.conf.d"
if ! runbe "$_be" --activate &&
    grep -qF 'rc.conf.d is unavailable or resolves outside the clone' "$_be/out" &&
    ! grep -q '^activate ' "$_be/bectl.log"; then
	ok "make-be.sh checks rc.conf.d before trying to create it"
else
	bad "make-be.sh did not check rc.conf.d before trying to create it"
fi

_root=$T/be1/clone
_runner=$_root/usr/local/share/seat-drm/tests/seat-drm-host/run.sh
if env -u GB10_WORK TMPDIR="$T/no-scratch" sh "$_runner" --check-only --root "$_root" -u gpu-test; then
	ok "check-only accepts a ready clone without scratch or DRM devices"
else
	bad "check-only refused a ready clone"
fi
if ! sh "$_runner" --check-only --root "$_root" -u absent -w /absent > "$T/check.out" 2>&1 &&
    grep -q 'test account absent' "$T/check.out" &&
    grep -q 'nvkms-api.h' "$T/check.out" &&
    grep -q 'nvkms-ioctl.h' "$T/check.out" &&
    grep -q 'nvidia-drm-ioctl.h' "$T/check.out"; then
	ok "check-only reports the missing account and work headers together"
else
	bad "check-only missed prerequisites: $(cat "$T/check.out")"
fi
for _header in drm.h drm_mode.h; do
	mv "$_root/usr/local/include/libdrm/$_header" "$T/$_header"
done
if ! sh "$_runner" --check-only --root "$_root" -u gpu-test > "$T/check.out" 2>&1 &&
    grep -q '/libdrm/drm.h' "$T/check.out" && grep -q '/libdrm/drm_mode.h' "$T/check.out"; then
	ok "check-only names both missing libdrm headers in the clone"
else
	bad "check-only missed clone libdrm prerequisites: $(cat "$T/check.out")"
fi

(
	config=$T/seat-rc
	mkdir -p "$config"
	cat > "$config/rc.subr" <<'RCSTUB'
load_rc_config() {
	seat_drm_testboot_logroot=$config/new/logs
	seat_drm_testboot_log=$config/recorder.log
	seat_drm_testboot_runscript=$config/runner
	seat_drm_testboot_user=fixture
}
run_rc_command() { "$start_cmd"; }
kldstat() { printf 'nvidia-drm nvidia-modeset\n'; }
sysctl() { :; }
bectl() { :; }
dmesg() { :; }
sync() { :; }
RCSTUB
	printf '#!/bin/sh\n[ "$*" = "-u fixture" ]\n' > "$config/runner"
	sed -e 's|^\. /etc/rc.subr$|. "$config/rc.subr"|' \
	    -e 's|! -c /dev/dri/card0|! -c /dev/null|' \
	    "$KIT/seat_drm_testboot" > "$config/recorder"
	export config seat_drm_testboot_deadman=0
	export seat_drm_testboot_logroot="$config/unused" seat_drm_testboot_log="$config/unused.log"
	sh "$config/recorder" onestart > "$config/console" 2>&1
	grep -q '"row":"host-run","result":"pass"' "$config/new/logs"/seat-drm-*/results.jsonl
) && ok "seat recorder uses configured paths and creates log parents" ||
    bad "seat recorder missed the configured log root or runner"

(
	config=$T/seat-rc
	export config seat_drm_testboot_deadman=0
	# Use the default-runner branch with the real check and a missing work path.
	sed -e '/seat_drm_testboot_runscript=[$]config\/runner/d' \
	    -e 's|[$]config/new/logs|$config/check-logs|' "$config/rc.subr" > "$config/rc-check"
	sed -e 's|^[.] /etc/rc.subr$|. "$config/rc-check"|' \
	    -e "s|/usr/local/share/seat-drm/tests/seat-drm-host/run.sh|$HOST/run.sh|g" \
	    "$KIT/seat_drm_testboot" > "$config/check-recorder"
	export seat_drm_testboot_work="$config/no-work"
	sh "$config/check-recorder" onestart > "$config/check-console" 2>&1
	grep -q '"row":"host-run","result":"not-run".*no-work.*nvkms-api.h' \
	    "$config/check-logs"/seat-drm-*/results.jsonl
) && ok "seat recorder names missing prerequisites in a not-run host row" ||
    bad "seat recorder missed the missing prerequisite"

if [ "$failed" -ne 0 ]; then
	echo "seat_drm_host_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_drm_host_test.sh: PASS ($passed checks)"
