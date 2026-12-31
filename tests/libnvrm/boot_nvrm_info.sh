#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# boot_nvrm_info.sh - the hardware test for libnvrm, meant to run
# once in a one-shot test boot environment where the NVIDIA driver is loaded
# (rc one-shot, self-recording).  It runs nvrm-info in all its modes against the
# real driver and compares what libnvrm reports with what the loaded driver
# says by itself: the hw.nvidia.* sysctls, pciconf and the kernel log.  It
# does not use nvidia-smi or any Linux layer, and it never loads or unloads a
# module.
#
# What the board is, stated by the kit and not read back from the library
# (a value compared with itself proves nothing); all three are required, a
# missing or malformed one is a FAIL with an example, and each applies to every
# GPU the run reports (the test boards have one):
#   BOOT_EXPECT_VRAM_BYTES  the NOMINAL video memory of the board, in bytes
#                           (0 for a unified-memory part)
#   BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES
#                           the most the driver may reserve of it, in bytes,
#                           below the nominal size (the RM reports the usable
#                           size); the reported vram_size must be nominal
#                           minus reserve or more and at most nominal; nominal
#                           0 wants exactly 0
#   BOOT_EXPECT_SM          the board's COMPUTE CAPABILITY, major.minor,
#                           compared with the integers
#                           compute_capability_major/minor; the RM's own SM
#                           numbering (sm_version_*) and the raw rm_sm_version
#                           are printed as INFO only.  A JSON without
#                           compute_capability_* is a FAIL
# The values of the Ampere Altra test server board (RTX 5060 Ti) are in board-altra-rtx5060ti.env next to
# this script; boot_compare.py describes the comparison.
# The comparison is boot_compare.py (python3 -I, arguments OUTDIR and the repo
# root).  What it checks beside the expectations, each from a source that does
# not go through libnvrm:
#   - GPU uuid: the sysctl unit is the one whose dev.nvidia.<unit>.pci_bus_id
#     (dddd:bb:ss.f, lowercase hex, e.g. 000d:01:00.0 on the Ampere Altra test server; a present but
#     malformed one is its own FAIL and the dbsf of dev.nvidia.<unit>.%location
#     is tried) equals the device's domain/bus/slot/function (function 0, said
#     in the line, when nvrm-info has it unavailable); hw.nvidia.gpus.<unit>
#     is numbered by device unit, not by nvrm-info's index.  A unit found
#     through pci_bus_id (a module with the new sysctls) PASSes only when both
#     hw.nvidia.gpus.<unit>.uuid and dev.nvidia.<unit>.uuid equal the nvrm-info
#     uuid; a unit found only through %location (an older module) needs only
#     hw.nvidia.gpus.<unit>.uuid (dev.nvidia.<unit>.uuid, if present, must
#     still equal); no unit at that location is a FAIL
#   - versions.driver is available, its integers major/minor/patch equal
#     hw.nvidia.version_major/_minor/_patch, hw.nvidia.version_available is 1,
#     and its string equals the SOURCES ogkm_tag; running_rm_version is
#     available and equals versions.driver.string; the banner
#     hw.nvidia.version carries the tag as a whole version
#   - bar1_size is compared with BAR1 of the same device in `pciconf -lvb`:
#     BAR1 is the memory BAR at config offset 0x14 (BAR0, the registers, is at
#     0x10; BAR3 at 0x1c)
# sysctl.txt holds the whole hw.nvidia and dev.nvidia nodes.  The kernel log of
# FreeBSD does not report VRAM, so there is no log line to compare it with.  No
# GPU at all is a FAIL here: the board has one.
#
# The proof is that nvrm-info needs no Linux layer, so the test BE must not
# have one: set linux_enable="NO" in the test BE's rc.conf and keep the Linux
# modules out of kld_list (the Linux ABI modules linux.ko, linux64.ko and
# linux_common.ko must not be loaded, and the sysctl compat.linux.osrelease
# must not answer).  The check runs twice, before the first and after the last
# nvrm-info run, so a module loaded in between is seen; a sysctl that cannot
# be read is a FAIL, never "absent".  Modules of LinuxKPI (linuxkpi.ko,
# linuxkpi_video.ko, ...) are not a Linux layer and do not fail this check:
# another GPU's driver may be loaded.
#
# Memory: BOOT_MEM_PROBE names the kit's mem_probe binary
# (tests/libnvrm/mem_probe.c, linked to the libnvrm under test; default: a
# mem_probe next to this script).  It runs on
# every GPU the library finds, between the nvrm-info runs and the second Linux
# check: client open with CPU mapping, VA reservation, video and system memory,
# GPU and CPU mappings, a pattern written and read back, export and import into
# a second client, and nothing left after the frees.  Its PASS and FAIL lines
# join results.txt, and its whole output is OUTDIR/mem_probe.txt.  A missing
# probe is a FAIL; only BOOT_S1_ONLY=1 (a discovery-only kit) turns that into
# an INFO line, and the run records that it was set.
#
# Channels: BOOT_CHAN_PROBE names the kit's chan_probe binary
# (tests/libnvrm/chan_probe.c, linked to the libnvrm under test; default: a
# chan_probe next to this script).  It runs after the memory probe, on every
# GPU the library finds: a compute GPFIFO channel, a semaphore release the GPU
# writes into a memory object of the probe (the payload is read back), the
# latency of a thousand releases, a stress loop, a bad push that kills one
# channel while the other one keeps working, and the cleanup.  Its PASS, FAIL
# and INFO lines join results.txt, its whole output is OUTDIR/chan_probe.txt
# and its --json document is OUTDIR/chan_probe.json.  BOOT_CHAN_STRESS is how
# many releases the stress loop pushes (default: 100000) and
# BOOT_CHAN_STRESS_SECONDS how long it may run (default: 300); the probe
# stops early when the time is up.  A missing probe is a FAIL; only
# BOOT_S1_ONLY=1 (a discovery-only kit) turns that into an INFO line, and the
# run records that it was set.
#
# Launches: BOOT_LAUNCH_PROBE names the kit's launch_probe binary
# (tests/libnvrm/launch_probe.c, linked to the libnvrm under test; default: a
# launch_probe next to this script).  It runs after the channel probe, on every
# GPU the library finds: a compute channel and a compute context, a kernel
# (SASS that NAK compiled: one thread stores a constant to a global address)
# launched with its program in system memory and again in video memory, a grid of
# several blocks, a thousand launches in a row, a launch at an unmapped program
# address that kills one channel while the other one keeps launching, and the
# cleanup.  Its PASS, FAIL and INFO lines join results.txt, its whole output is
# OUTDIR/launch_probe.txt and its --json document is OUTDIR/launch_probe.json.
# A missing probe is a FAIL; only BOOT_S1_ONLY=1 turns that into an INFO line.
#
# NVK: BOOT_NVK_DIR names a staged NVK build (Mesa NVK on libnvrm,
# the fork's cloudbsd/make.sh build): lib/libvulkan_nvk_nvrm.so with its libnvrm,
# bin/nvk-nvrm-compute, bin/nvk-nvrm-probe and bin/nvk-nvrm-draw.  It runs after the channel probe,
# against the driver: "vulkaninfo --summary" through that ICD (the loader and
# vulkaninfo are the system's), then the compute dispatch: a Vulkan compute
# shader writes a buffer, the fence completes and the buffer is read back, and
# the draw test: a triangle, a full-screen quad and a depth test, each through a
# render pass and through dynamic rendering, into an offscreen image whose
# pixels are checked exactly (inside, outside, either side of an edge).
# Their PASS and FAIL lines join results.txt; the whole outputs are
# OUTDIR/nvk_vulkaninfo.txt, OUTDIR/nvk_compute.jsonl, OUTDIR/nvk_probe.jsonl and OUTDIR/nvk_draw.jsonl.
# A FAIL line holds the full reason: the step that failed, its VkResult and
# the reason the probe gave, then the driver's own log lines (MESA: ...), which
# name the libnvrm call and the RM status.  Without BOOT_NVK_DIR the run says
# so in an INFO line and the kit's row is not-available.  BOOT_NVK_VULKANINFO
# names another vulkaninfo (the tests use a stand-in).
#
# usage: BOOT_EXPECT_VRAM_BYTES=N BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=R \
#            BOOT_EXPECT_SM=M.m [BOOT_MEM_PROBE=path] [BOOT_CHAN_PROBE=path] \
#            [BOOT_LAUNCH_PROBE=path] \
#            [BOOT_CHAN_STRESS=N] [BOOT_CHAN_STRESS_SECONDS=S] [BOOT_NVK_DIR=dir] \
#            [BOOT_PROBE_TIMEOUT=S] \
#            boot_nvrm_info.sh OUTDIR [NVRM_INFO [SCHEMA]]
# BOOT_PROBE_TIMEOUT is the number of seconds a probe may run (default: 120): a probe that waits
# for a GPU that will not answer is killed when the time is up, and its row says "timed out".
# It must be a number of seconds greater than zero: timeout's duration zero means no limit at all,
# and a probe with no limit is the hang this deadline was made to stop, so a value that is not a
# positive number is refused and the rows that run a probe fail instead of running without one.
# Writes OUTDIR/results.txt (one PASS/FAIL/INFO line per check, last line
# "== done rc=N"), OUTDIR/nvrm-info.json, nvrm-info.jsonl, sysctl.txt,
# pciconf.txt, dmesg-nvrm.txt, kldstat.txt, kldstat-after.txt.  Exit status:
# number of FAILs.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
# The proof is of the real driver: the environment must not select the fake
# backend (only the suite's own test of this script sets BOOT_ALLOW_FAKE).
ALLOW_FAKE_NOTE=
[ -n "$BOOT_ALLOW_FAKE" ] || unset NVRM_BACKEND NVRM_FAKE_PROFILE NVRM_FAKE_FAIL BOOT_KLDSTAT BOOT_PCICONF BOOT_SYSCTL
[ -z "$BOOT_ALLOW_FAKE" ] || ALLOW_FAKE_NOTE=1

# the kernel messages of THIS boot: the buffer keeps the boots before it (see guard_boot_dmesg in the kit's guard.sh)
boot_dmesg()
{
	dmesg | awk '/^---<<BOOT>>---/ { n = NR } { l[NR] = $0 } END { for (i = n; i <= NR; i++) if (i > 0) print l[i] }'
}
OUT=${1:?usage: BOOT_EXPECT_VRAM_BYTES=N BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=R BOOT_EXPECT_SM=M.m boot_nvrm_info.sh OUTDIR [NVRM_INFO [SCHEMA]]}
INFO=${2:-nvrm-info}
SCHEMA=${3:-}
mkdir -p "$OUT" || exit 99
R=$OUT/results.txt
HERE=$(dirname "$0")
: >"$R"
pass() { printf 'PASS %s\n' "$1" >>"$R"; }
fail() { printf 'FAIL %s\n' "$1" >>"$R"; }
info() { printf 'INFO %s\n' "$1" >>"$R"; }

# a test may stand a stub in for each of these (honoured only with BOOT_ALLOW_FAKE)
KLD=${BOOT_KLDSTAT:-kldstat}
PCICONF=${BOOT_PCICONF:-pciconf}
SYSCTL=${BOOT_SYSCTL:-sysctl}
[ -z "$ALLOW_FAKE_NOTE" ] || fail "BOOT_ALLOW_FAKE is set: this run is not a proof of the real driver"
info "start $(date -u +%Y-%m-%dT%H:%M:%SZ) host $(hostname) kernel $($SYSCTL -n kern.bootfile 2>&1)"
$KLD >"$OUT/kldstat.txt" 2>&1
grep -qE ' nvidia\.ko' "$OUT/kldstat.txt" && pass "nvidia.ko is loaded" || fail "nvidia.ko is not loaded"

# The claim to prove: nvrm-info needs no Linux layer.  linux.ko, linux64.ko or
# linux_common.ko (exactly these names: never linuxkpi*) or an answering
# compat.linux.osrelease (a Linux ABI built into the kernel) mean this boot
# proves nothing about it: that is a FAIL.  Run before the first and after the
# last nvrm-info run: linux_check WHEN KLDSTAT-FILE.  A kldstat that does not
# even name the kernel, or a sysctl that fails for any reason but "unknown
# oid", is a FAIL: a probe that could not look has not found nothing.
linux_check() {
	_when=$1; _f=$2
	_mods=$(awk '{print $5}' "$_f" | grep -E '^(linux|linux64|linux_common)\.ko$' | tr '\n' ' ')
	if [ -n "$_mods" ]; then
		fail "a Linux ABI kmod (${_mods% }) is loaded $_when: this boot cannot prove nvrm-info runs without one; set linux_enable=NO in the test BE's rc.conf and take it out of kld_list"
	elif awk '{print $5}' "$_f" | grep -qx kernel; then
		pass "no Linux ABI kmod loaded $_when"
	else
		fail "kldstat output $_when does not name the kernel: the module list could not be read; run as root and check kldstat on the BE"
	fi
	_abi=$($SYSCTL -n compat.linux.osrelease 2>"$OUT/linux-sysctl.err"); _st=$?
	if [ $_st -eq 0 ] && [ -n "$_abi" ]; then
		if [ -n "$_mods" ]; then
			fail "compat.linux.osrelease answers ($_abi) $_when: the Linux ABI is present"
		else
			fail "compat.linux.osrelease answers ($_abi) $_when but no Linux kmod is loaded: the kernel has the Linux ABI built in (COMPAT_LINUX); boot a kernel without it"
		fi
	elif [ $_st -ne 0 ] && grep -q 'unknown oid' "$OUT/linux-sysctl.err"; then
		pass "compat.linux.osrelease does not answer $_when: no Linux ABI"
	else
		fail "compat.linux.osrelease could not be read $_when (exit $_st: $(head -c 200 "$OUT/linux-sysctl.err")): the probe proves nothing; run as root and read $OUT/linux-sysctl.err"
	fi
}
linux_check "before nvrm-info runs" "$OUT/kldstat.txt"
info "linuxkpi modules loaded (not a Linux layer): $(awk '{print $5}' "$OUT/kldstat.txt" | grep -ciE 'linuxkpi|lkpi|drm|dmabuf')"
[ -c /dev/nvidiactl ] && pass "/dev/nvidiactl exists" || fail "/dev/nvidiactl missing"

# what the driver says by itself
{
	$SYSCTL hw.nvidia
	$SYSCTL dev.nvidia
} >"$OUT/sysctl.txt" 2>&1
$PCICONF -lvb >"$OUT/pciconf.txt" 2>&1
boot_dmesg | grep -iE 'nvrm|nvidia' >"$OUT/dmesg-nvrm-before.txt" 2>&1

# nvrm-info, every mode
"$INFO" --json >"$OUT/nvrm-info.json" 2>"$OUT/nvrm-info.json.err"
rc=$?
[ $rc -eq 0 ] && pass "nvrm-info --json exits 0" || fail "nvrm-info --json exit $rc: $(cat "$OUT/nvrm-info.json.err") $(head -c 300 "$OUT/nvrm-info.json")"
"$INFO" --jsonl >"$OUT/nvrm-info.jsonl" 2>"$OUT/nvrm-info.jsonl.err"
rc=$?
[ $rc -eq 0 ] && pass "nvrm-info --jsonl exits 0" || fail "nvrm-info --jsonl exit $rc"
"$INFO" >"$OUT/nvrm-info.txt" 2>&1
rc=$?
[ $rc -eq 0 ] && pass "nvrm-info (text) exits 0" || fail "nvrm-info (text) exit $rc"

# the schema: the argument if given, else the one nvrm-info itself prints (the
# binary under test, tied to the checked-in file by the build); a proof that
# could not validate the output is a FAIL, not a skip
if [ -n "$SCHEMA" ] && [ ! -f "$SCHEMA" ]; then
	fail "schema $SCHEMA does not exist: the output was not validated"
	SCHEMA=
elif [ -z "$SCHEMA" ]; then
	if "$INFO" --schema >"$OUT/schema.json" 2>/dev/null && [ -s "$OUT/schema.json" ]; then
		SCHEMA=$OUT/schema.json
	else
		fail "no schema given and $INFO --schema printed none: the output was not validated"
	fi
fi
if [ -n "$SCHEMA" ] && [ -f "$SCHEMA" ]; then
	V=$HERE/schema_validate.py
	python3 -I "$V" "$SCHEMA" "$OUT/nvrm-info.json" >>"$R" 2>&1 && pass "--json validates against the schema" || fail "--json does not validate"
	python3 -I "$V" "$SCHEMA" "$OUT/nvrm-info.jsonl" >>"$R" 2>&1 && pass "--jsonl validates against the schema" || fail "--jsonl does not validate"
fi

# the memory calls on the real driver
# Every probe runs under a deadline: a probe that waits for a GPU that will
# not answer must not hold the boot open.  BOOT_PROBE_TIMEOUT is the number
# of seconds a probe may run (default: 120); the probe is killed when the
# time is up and the row says "timed out".
BOOT_PROBE_TIMEOUT=${BOOT_PROBE_TIMEOUT:-120}
# The deadline must be a number of seconds greater than zero.  timeout's
# duration zero means no limit at all, and a probe with no limit is exactly
# the hang this deadline was made to stop: so a value that is not a
# positive number is refused here, and the rows that run a probe fail
# instead of running a probe without a deadline.  A number here has no
# leading zero either: the shell's arithmetic reads "08" as an octal
# constant (and "08" is not a valid one), and "010" is the wrong number
# (10 written as octal is 8).  "0" itself is refused by the test below.
_probe_deadline=
case $BOOT_PROBE_TIMEOUT in
'' | *[!0-9]*)
	fail "BOOT_PROBE_TIMEOUT='$BOOT_PROBE_TIMEOUT' is not a number of seconds greater than zero: the probe rows have no deadline and are refused"
	;;
0[0-9]*)
	fail "BOOT_PROBE_TIMEOUT='$BOOT_PROBE_TIMEOUT' has a leading zero: write the seconds as a decimal number greater than zero without a leading zero: the probe rows have no deadline and are refused"
	;;
*)
	if [ "$BOOT_PROBE_TIMEOUT" -gt 0 ]; then
		_probe_deadline=$BOOT_PROBE_TIMEOUT
	else
		fail "BOOT_PROBE_TIMEOUT='$BOOT_PROBE_TIMEOUT' is not a number of seconds greater than zero: the probe rows have no deadline and are refused"
	fi
	;;
esac
PROBE=${BOOT_MEM_PROBE:-$HERE/mem_probe}
if [ -x "$PROBE" ]; then
	if [ -n "$_probe_deadline" ]; then
		timeout -k 5 "$_probe_deadline" "$PROBE" >"$OUT/mem_probe.txt" 2>&1
		rc=$?
		grep -E '^(PASS|FAIL|INFO) ' "$OUT/mem_probe.txt" >>"$R"
		if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
			# the note goes into the probe's own output after the
			# grep, so that the row below is the only copy of it in
			# results.txt: one failure is one failure
			echo "FAIL mem_probe: timed out after $_probe_deadline s" >>"$OUT/mem_probe.txt"
			fail "mem_probe: timed out after $_probe_deadline s"
		elif [ $rc -eq 0 ]; then
			pass "mem_probe: every memory step passed on every GPU"
		else
			fail "mem_probe exited $rc ($OUT/mem_probe.txt)"
		fi
	else
		fail "mem_probe not run: the row has no deadline (see the BOOT_PROBE_TIMEOUT row)"
	fi
elif [ "${BOOT_S1_ONLY:-}" = 1 ]; then
	info "memory probe not run: BOOT_S1_ONLY=1 (a discovery-only kit)"
else
	fail "memory probe missing: $PROBE is not an executable (set BOOT_MEM_PROBE, or BOOT_S1_ONLY=1 for a discovery-only kit)"
fi

# the channel calls on the real driver
BOOT_CHAN_STRESS=${BOOT_CHAN_STRESS:-100000}
BOOT_CHAN_STRESS_SECONDS=${BOOT_CHAN_STRESS_SECONDS:-300}
# A number here has no leading zero: the probe reads these as decimal numbers, and the shell's arithmetic reads a
# value with a leading zero as an octal one, so "010" is not the same number in every reader of the kit.  A value with
# a leading zero is refused here, before the channel row is run, and the row says so.  It is refused and not left to
# the probe, which would quietly fall back to its own default.
_chan_bad=
case $BOOT_CHAN_STRESS in
'' | *[!0-9]*) _chan_bad="BOOT_CHAN_STRESS='$BOOT_CHAN_STRESS' is not a number: write it as a decimal number of releases without a leading zero" ;;
0[0-9]*) _chan_bad="BOOT_CHAN_STRESS='$BOOT_CHAN_STRESS' has a leading zero: write it without a leading zero, as a decimal number of releases" ;;
esac
case $BOOT_CHAN_STRESS_SECONDS in
'' | *[!0-9]*) _chan_bad="${_chan_bad:+$_chan_bad; }BOOT_CHAN_STRESS_SECONDS='$BOOT_CHAN_STRESS_SECONDS' is not a number: write it as a decimal number of seconds without a leading zero" ;;
0[0-9]*) _chan_bad="${_chan_bad:+$_chan_bad; }BOOT_CHAN_STRESS_SECONDS='$BOOT_CHAN_STRESS_SECONDS' has a leading zero: write it without a leading zero, as a decimal number of seconds" ;;
esac
if [ -z "$_chan_bad" ]; then
	export BOOT_CHAN_STRESS BOOT_CHAN_STRESS_SECONDS
fi
CPROBE=${BOOT_CHAN_PROBE:-$HERE/chan_probe}
if [ -n "$_chan_bad" ]; then
	# the value is refused whether the probe is there or not: a bad value that is only refused when the probe
	# happens to exist is a value the kit accepts on a kit without the probe
	fail "chan_probe not run: $_chan_bad: the channel stress is not run"
elif [ -x "$CPROBE" ]; then
	if [ -n "$_probe_deadline" ]; then
		timeout -k 5 "$_probe_deadline" "$CPROBE" >"$OUT/chan_probe.txt" 2>&1
		rc=$?
		grep -E '^(PASS|FAIL|INFO) ' "$OUT/chan_probe.txt" >>"$R"
		if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
			echo "FAIL chan_probe: timed out after $_probe_deadline s" >>"$OUT/chan_probe.txt"
			fail "chan_probe: timed out after $_probe_deadline s"
			# the json run would wait another whole deadline for a
			# probe that has already hung: it is not run
			echo "NOTE chan_probe: the json run is skipped: the probe had already timed out" >>"$OUT/chan_probe.txt"
		else
			timeout -k 5 "$_probe_deadline" "$CPROBE" --json >"$OUT/chan_probe.json" 2>&1
			jrc=$?
			if [ $jrc -eq 124 ] || [ $jrc -eq 137 ]; then
				fail "chan_probe --json: timed out after $_probe_deadline s"
			elif [ $rc -eq 0 ] && [ $jrc -eq 0 ]; then
				pass "chan_probe: every channel step passed on every GPU"
			else
				[ $rc -eq 0 ] || fail "chan_probe exited $rc ($OUT/chan_probe.txt)"
				[ $jrc -eq 0 ] || fail "chan_probe --json exited $jrc ($OUT/chan_probe.json)"
			fi
		fi
	else
		fail "chan_probe not run: the row has no deadline (see the BOOT_PROBE_TIMEOUT row)"
	fi
elif [ "${BOOT_S1_ONLY:-}" = 1 ]; then
	info "channel probe not run: BOOT_S1_ONLY=1 (a discovery-only kit)"
else
	fail "channel probe missing: $CPROBE is not an executable (set BOOT_CHAN_PROBE, or BOOT_S1_ONLY=1 for a discovery-only kit)"
fi
# The copy engine alone (chan_probe --copy): a channel with no compute engine, the class bound, copies of three
# sizes through system and video memory, the launch words of NVK and of basalt.  Its own row, nvrm-s3-copy.
if [ -z "$_chan_bad" ] && [ -x "$CPROBE" ] && [ -n "$_probe_deadline" ] && [ "${BOOT_S1_ONLY:-}" != 1 ]; then
	timeout -k 5 "$_probe_deadline" "$CPROBE" --copy >"$OUT/chan_probe_copy.txt" 2>&1
	rc=$?
	grep -E '^(PASS|FAIL|INFO) ' "$OUT/chan_probe_copy.txt" >>"$R"
	if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
		echo "FAIL chan_probe --copy: timed out after $_probe_deadline s" >>"$OUT/chan_probe_copy.txt"
		fail "chan_probe --copy: timed out after $_probe_deadline s"
	else
		timeout -k 5 "$_probe_deadline" "$CPROBE" --copy --json >"$OUT/chan_probe_copy.json" 2>&1
		jrc=$?
		if [ $rc -eq 0 ] && [ $jrc -eq 0 ]; then
			pass "chan_probe --copy: every copy channel step passed on every GPU"
		else
			[ $rc -eq 0 ] || fail "chan_probe --copy exited $rc ($OUT/chan_probe_copy.txt)"
			[ $jrc -eq 0 ] || fail "chan_probe --copy --json exited $jrc ($OUT/chan_probe_copy.json)"
		fi
	fi
else
	info "copy channel probe not run: no channel probe, no deadline or a discovery-only kit"
fi

# the launch calls on the real driver
LPROBE=${BOOT_LAUNCH_PROBE:-$HERE/launch_probe}
if [ -x "$LPROBE" ]; then
	if [ -n "$_probe_deadline" ]; then
		timeout -k 5 "$_probe_deadline" "$LPROBE" >"$OUT/launch_probe.txt" 2>&1
		rc=$?
		grep -E '^(PASS|FAIL|INFO) ' "$OUT/launch_probe.txt" >>"$R"
		if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
			echo "FAIL launch_probe: timed out after $_probe_deadline s" >>"$OUT/launch_probe.txt"
			fail "launch_probe: timed out after $_probe_deadline s"
			echo "NOTE launch_probe: the json run is skipped: the probe had already timed out" >>"$OUT/launch_probe.txt"
		else
			# the JSON document is the second run of the same probe: a failure of
			# either is a failure of the row (no PASS summary over a failed run)
			timeout -k 5 "$_probe_deadline" "$LPROBE" --json >"$OUT/launch_probe.json" 2>&1
			jrc=$?
			if [ $jrc -eq 124 ] || [ $jrc -eq 137 ]; then
				fail "launch_probe --json: timed out after $_probe_deadline s"
			elif [ $rc -eq 0 ] && [ $jrc -eq 0 ]; then
				pass "launch_probe: every launch step passed on every GPU"
			else
				[ $rc -eq 0 ] || fail "launch_probe exited $rc ($OUT/launch_probe.txt)"
				[ $jrc -eq 0 ] || fail "launch_probe --json exited $jrc ($OUT/launch_probe.json)"
			fi
		fi
	else
		fail "launch_probe not run: the row has no deadline (see the BOOT_PROBE_TIMEOUT row)"
	fi
elif [ "${BOOT_S1_ONLY:-}" = 1 ]; then
	info "launch probe not run: BOOT_S1_ONLY=1 (a discovery-only kit)"
else
	fail "launch probe missing: $LPROBE is not an executable (set BOOT_LAUNCH_PROBE, or BOOT_S1_ONLY=1 for a discovery-only kit)"
fi

# NVK on libnvrm against the real driver.  nvk_reason prints the
# failure of a JSON Lines run of nvk-nvrm-compute or nvk-nvrm-draw in one line: the first step
# that did not return VK_SUCCESS, with its result and reason, then up to three
# of the driver's own log lines.
nvk_reason()
{
	_nj=$1; _ne=$2
	_nr=$(grep -v '"result":"VK_SUCCESS"' "$_nj" 2>/dev/null | grep '"step"' | head -1 | \
	    sed -n 's/.*"step":"\([^"]*\)","result":"\([^"]*\)","code":\(-*[0-9]*\),"reason":"\([^"]*\)".*/step \1 returned \2 (\3): \4/p')
	_nm=$(grep -E '"mismatch"' "$_nj" 2>/dev/null | head -2 | tr '\n' ' ')
	_nl=$(grep -E 'MESA: (error|warning)|nvk-nvrm|Assertion|panic' "$_ne" 2>/dev/null | head -3 | tr '\n' ';')
	printf '%s%s%s' "${_nr:-no failing step in the output}" "${_nm:+ $_nm}" "${_nl:+ driver log: $_nl}"
}

nvk_run()
{
	_nd=$BOOT_NVK_DIR
	_miss=
	for _f in lib/libvulkan_nvk_nvrm.so lib/libnvrm.so.1 bin/nvk-nvrm-compute bin/nvk-nvrm-probe bin/nvk-nvrm-draw; do
		[ -f "$_nd/$_f" ] || _miss="$_miss $_f"
	done
	if [ -n "$_miss" ]; then
		fail "nvk: the staged build $_nd lacks:$_miss (restage it: make-be.sh -K <build dir> lists SHA256.txt; the evidence of the run is $OUT)"
		return
	fi
	if [ -z "$_probe_deadline" ]; then
		fail "nvk not run: the rows have no deadline (see the BOOT_PROBE_TIMEOUT row)"
		return
	fi
	printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/lib/libvulkan_nvk_nvrm.so","api_version":"1.4.0"}}\n' \
	    "$_nd" >"$OUT/nvk_icd.json"
	# the real driver: no fake backend, only this ICD.  Each assignment is one
	# argument, so a directory name with a blank or a "=" in it stays one value.
	nvk_env()
	{
		env "VK_ICD_FILENAMES=$OUT/nvk_icd.json" "LD_LIBRARY_PATH=$_nd/lib:/usr/local/lib" \
		    NVK_I_WANT_A_BROKEN_VULKAN_DRIVER=1 "TMPDIR=$OUT" "$@"
	}
	# vulkaninfo creates a device before it prints: this row proves the
	# device, the memory, the VA and the first submits
	nvk_env timeout -k 5 "$_probe_deadline" "${BOOT_NVK_VULKANINFO:-vulkaninfo}" --summary >"$OUT/nvk_vulkaninfo.txt" 2>"$OUT/nvk_vulkaninfo.err"
	rc=$?
	cat "$OUT/nvk_vulkaninfo.err" >>"$OUT/nvk_vulkaninfo.txt"
	if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
		fail "nvk: vulkaninfo --summary timed out after $_probe_deadline s"
	elif [ $rc -ne 0 ]; then
		fail "nvk: vulkaninfo --summary exited $rc: $(grep -E 'ERROR|MESA: (error|warning)|nvk-nvrm' "$OUT/nvk_vulkaninfo.txt" | head -4 | tr '\n' ';')"
	elif ! grep -q 'driverName *= NVK' "$OUT/nvk_vulkaninfo.txt"; then
		fail "nvk: vulkaninfo --summary ran but lists no NVK device: $(grep -E 'deviceName|driverName' "$OUT/nvk_vulkaninfo.txt" | head -3 | tr '\n' ';')"
	else
		pass "nvk: vulkaninfo --summary lists $(sed -n 's/^[[:space:]]*deviceName *= *//p' "$OUT/nvk_vulkaninfo.txt" | head -1)"
	fi
	# the device probe: what the loader and NVK report, and the VkResult of the
	# device creation
	# (the probe is one of the staged files nvk_run requires above)
	if [ ! -x "$_nd/bin/nvk-nvrm-probe" ]; then
		fail "nvk: bin/nvk-nvrm-probe is not executable: the device probe could not run"
	else
		nvk_env timeout -k 5 "$_probe_deadline" "$_nd/bin/nvk-nvrm-probe" >"$OUT/nvk_probe.jsonl" 2>"$OUT/nvk_probe.err"
		rc=$?
		if [ $rc -eq 0 ] && grep -q '"createDevice":"VK_SUCCESS"' "$OUT/nvk_probe.jsonl"; then
			pass "nvk: the device probe made a device"
		else
			fail "nvk: the device probe exited $rc: $(grep -o '"createDevice":"[A-Z_]*"' "$OUT/nvk_probe.jsonl" | head -1) $(grep -E 'MESA: (error|warning)|nvk-nvrm' "$OUT/nvk_probe.err" | head -3 | tr '\n' ';')"
		fi
	fi
	# the compute dispatch
	nvk_env timeout -k 5 "$_probe_deadline" "$_nd/bin/nvk-nvrm-compute" >"$OUT/nvk_compute.jsonl" 2>"$OUT/nvk_compute.err"
	rc=$?
	if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
		fail "nvk: the compute dispatch timed out after $_probe_deadline s: $(tail -1 "$OUT/nvk_compute.jsonl" | cut -c1-200)"
	elif [ $rc -eq 0 ]; then
		# an exit status of 0 is not the proof: the run must have said
		# VK_SUCCESS for its steps, and no step may have failed and no
		# element may have differed (the "mismatch" lines)
		_nok=$(grep -c '"result":"VK_SUCCESS"' "$OUT/nvk_compute.jsonl" 2>/dev/null)
		_nbad=$(grep '"step"' "$OUT/nvk_compute.jsonl" 2>/dev/null | grep -vc '"result":"VK_SUCCESS"')
		_nmm=$(grep -c '"mismatch"' "$OUT/nvk_compute.jsonl" 2>/dev/null)
		if [ "${_nok:-0}" -gt 0 ] && [ "${_nbad:-0}" -eq 0 ] && [ "${_nmm:-0}" -eq 0 ]; then
			pass "nvk: the compute dispatch wrote the buffer ($_nok steps)"
		else
			fail "nvk: the compute dispatch exited 0 but its output does not show the buffer written ($_nok steps passed, ${_nbad:-0} failed, ${_nmm:-0} mismatches): $(nvk_reason "$OUT/nvk_compute.jsonl" "$OUT/nvk_compute.err")"
		fi
	else
		fail "nvk: the compute dispatch exited $rc: $(nvk_reason "$OUT/nvk_compute.jsonl" "$OUT/nvk_compute.err")"
	fi
	nvk_draw
}

# the draw test (nvk-nvrm-draw): its exit status is 0 only when every draw
# completed and every image is right, and its output must show it: steps that
# said VK_SUCCESS, no failed step, no mismatch line, and a verdict that is ok
nvk_draw()
{
	nvk_env timeout -k 5 "$_probe_deadline" "$_nd/bin/nvk-nvrm-draw" >"$OUT/nvk_draw.jsonl" 2>"$OUT/nvk_draw.err"
	rc=$?
	if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then
		fail "nvk: the draw test timed out after $_probe_deadline s: $(tail -1 "$OUT/nvk_draw.jsonl" | cut -c1-200)"
	elif [ $rc -eq 0 ]; then
		_nok=$(grep -c '"result":"VK_SUCCESS"' "$OUT/nvk_draw.jsonl" 2>/dev/null)
		_nbad=$(grep '"step"' "$OUT/nvk_draw.jsonl" 2>/dev/null | grep -vc '"result":"VK_SUCCESS"')
		_nmm=$(grep -c '"mismatch"' "$OUT/nvk_draw.jsonl" 2>/dev/null)
		_nvd=$(grep -c '"verdict":.*"ok":true' "$OUT/nvk_draw.jsonl" 2>/dev/null)
		# every one of the runs (3 cases x 2 paths) must have verified its image, and no verdict may be false
		_nvr=$(grep -c '"step":"verify","result":"VK_SUCCESS"' "$OUT/nvk_draw.jsonl" 2>/dev/null)
		_nfv=$(grep -c '"verdict":.*"ok":false' "$OUT/nvk_draw.jsonl" 2>/dev/null)
		if [ "${_nvr:-0}" -eq 6 ] && [ "${_nfv:-0}" -eq 0 ] && [ "${_nok:-0}" -gt 0 ] && [ "${_nbad:-0}" -eq 0 ] && [ "${_nmm:-0}" -eq 0 ] && [ "${_nvd:-0}" -eq 1 ]; then
			pass "nvk: the draw test drew every case into the right pixels ($_nok steps)"
		else
			fail "nvk: the draw test exited 0 but its output does not show the images right ($_nok steps passed, ${_nbad:-0} failed, ${_nmm:-0} mismatches, ${_nvd:-0} ok verdicts, ${_nvr:-0} of 6 runs verified, ${_nfv:-0} false verdicts): $(nvk_reason "$OUT/nvk_draw.jsonl" "$OUT/nvk_draw.err")"
		fi
	else
		fail "nvk: the draw test exited $rc: $(nvk_reason "$OUT/nvk_draw.jsonl" "$OUT/nvk_draw.err")"
	fi
}

if [ -n "${BOOT_NVK_DIR:-}" ]; then
	nvk_run
else
	info "nvk not run: BOOT_NVK_DIR is not set (no NVK build staged)"
fi

# the Linux layer again, after the last nvrm-info run (and the memory probe)
$KLD >"$OUT/kldstat-after.txt" 2>&1
linux_check "after nvrm-info ran" "$OUT/kldstat-after.txt"

# the kernel log of the whole run, the probes included: what the driver and
# the RM said about the channel is in it (the reason a refusal gave is in
# the lines the driver printed when it refused)
boot_dmesg | grep -iE 'nvrm|nvidia' >"$OUT/dmesg-nvrm.txt" 2>&1

# compare with the driver, GPU by GPU (boot_compare.py)
python3 -I "$HERE/boot_compare.py" "$OUT" "$HERE/../.." >>"$R" 2>&1
rc=$?
[ $rc -eq 0 ] || fail "the comparison script exited $rc"
FAILS=$(grep -c '^FAIL' "$R")
info "== done rc=$FAILS"
printf '== done rc=%d\n' "$FAILS" >>"$R"
exit "$FAILS"
