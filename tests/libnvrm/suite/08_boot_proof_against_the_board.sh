#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 8 of 13: boot proof against the board
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- the boot proof compares with the board, not with itself --------------------
# Stand-ins (honoured only under BOOT_ALLOW_FAKE): a pciconf -lvb whose BARs
# match the fake discrete GPU (16 GiB BAR1), a sysctl that has no compat.linux,
# one that has it, and kldstat lists.  The fake discrete GPU has 16 GiB of VRAM
# and SM 12.0.
printf 'vgapci0@pci0:13:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n    bar   [10] = type Memory, range 32, base 0x40000000, size 16777216, enabled\n    bar   [14] = type Prefetchable Memory, range 64, base 0x300000000000, size 17179869184, enabled\n    bar   [20] = type I/O Port, range 32, base 0x4fffe000, size 128, enabled\n' >"$W/pciconf-good.txt"
printf 'vgapci0@pci0:13:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n    bar   [10] = type Memory, range 32, base 0x40000000, size 16777216, enabled\n    bar   [14] = type Prefetchable Memory, range 64, base 0x300000000000, size 268435456, enabled\n    bar   [20] = type I/O Port, range 32, base 0x4fffe000, size 17179869184, enabled\n' >"$W/pciconf-badbar.txt"
printf '#!/bin/sh\ncat "%s"\n' "$W/pciconf-good.txt" >"$W/pciconf-good.sh"
printf '#!/bin/sh\ncat "%s"\n' "$W/pciconf-badbar.txt" >"$W/pciconf-badbar.sh"
# a sysctl with no compat.linux (the real one says "unknown oid", exit 1), a marker
# line for the hw.nvidia.gpus read, and the real sysctl for everything else
# The fake discrete GPU is at 0000:0d:00.0; the stand-in numbers its device unit
# 0 (the real board is unit 1).  The RM version comes from STUB_TAG.
# STUB_DEV_UUID, STUB_HW_UUID, STUB_BUS_ID and STUB_VERSION_AVAILABLE change
# what the OS layer says.  Every call is appended to STUB_LOG when set; the two
# nodes the script may read, hw.nvidia and dev.nvidia, each leave their own mark.
cat >"$W/sysctl-none.sh" <<'EOS'
#!/bin/sh
FAKE_UUID=GPU-00000000-0000-4000-8000-0000000000a1
MAJ=$(echo "$STUB_TAG" | awk -F. '{print $1 + 0}')
MIN=$(echo "$STUB_TAG" | awk -F. '{print $2 + 0}')
PAT=$(echo "$STUB_TAG" | awk -F. '{print $3 + 0}')
banner() { echo "hw.nvidia.version: NVIDIA UNIX Open Kernel Module for aarch64  $STUB_TAG  Release Build"; }
versions() {
	echo "hw.nvidia.version_string: $STUB_TAG"
	echo "hw.nvidia.version_major: $MAJ"
	echo "hw.nvidia.version_minor: $MIN"
	echo "hw.nvidia.version_patch: $PAT"
	echo "hw.nvidia.version_suffix: "
	echo "hw.nvidia.version_available: ${STUB_VERSION_AVAILABLE:-1}"
}
gpus() { echo "hw.nvidia.gpus.0.uuid: ${STUB_HW_UUID:-$FAKE_UUID}"; echo "hw.nvidia.gpus.0.model: SYSCTLMARK-HW"; }
dev() {
	echo "dev.nvidia.0.uuid: ${STUB_DEV_UUID:-$FAKE_UUID}"
	echo "dev.nvidia.0.pci_bus_id: ${STUB_BUS_ID:-0000:0d:00.0}"
	echo "dev.nvidia.0.%location: slot=0 function=0 dbsf=pci0:13:0:0"
	echo "dev.nvidia.0.%desc: SYSCTLMARK-DEV"
}
[ -z "$STUB_LOG" ] || echo "$*" >>"$STUB_LOG"
case "$*" in
*compat.linux.osrelease*) echo "sysctl: unknown oid 'compat.linux.osrelease'" >&2; exit 1 ;;
"hw.nvidia") banner; versions; gpus; exit 0 ;;
"dev.nvidia") dev; exit 0 ;;
esac
exec /sbin/sysctl "$@"
EOS
printf '#!/bin/sh\necho 5.15.0\n' >"$W/sysctl-linux.sh"
printf '#!/bin/sh\necho "sysctl: permission denied" >&2\nexit 1\n' >"$W/sysctl-broken.sh"
printf '#!/bin/sh\nexit 1\n' >"$W/sysctl-silent.sh"
# kldstat that shows a Linux module only from its second call on (loaded in between)
cat >"$W/kld-late.sh" <<EOF
#!/bin/sh
n=\$(cat "$W/kld-count" 2>/dev/null || echo 0); n=\$((n + 1)); echo \$n >"$W/kld-count"
echo "Id Refs Address Size Name"; echo " 1 40 0x0 0x0 kernel"; echo " 4 2 0x0 0x0 nvidia.ko"
[ \$n -ge 2 ] && echo " 5 1 0x0 0x0 linux64.ko"
exit 0
EOF
# kldstat that never names the kernel
printf '#!/bin/sh\necho "Id Refs Address Size Name"\necho " 4 2 0x0 0x0 nvidia.ko"\n' >"$W/kld-nokernel.sh"
# pciconf: BAR0 as large as the reported BAR1; and a device that is not the GPU
printf 'vgapci0@pci0:13:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n    bar   [10] = type Memory, range 32, base 0x40000000, size 17179869184, enabled\n    bar   [14] = type Prefetchable Memory, range 64, base 0x300000000000, size 268435456, enabled\n' >"$W/pciconf-bar0.txt"
printf 'vgapci0@pci0:13:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x9999 subvendor=0x1462 subdevice=0x5351\n    bar   [14] = type Prefetchable Memory, range 64, base 0x300000000000, size 17179869184, enabled\n' >"$W/pciconf-other.txt"
printf 'vgapci0@pci0:13:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351\n    bar   [10] = type Memory, range 32, base 0x40000000, size 16777216, enabled\n' >"$W/pciconf-nobar1.txt"
for n in bar0 other nobar1; do printf '#!/bin/sh\ncat "%s"\n' "$W/pciconf-$n.txt" >"$W/pciconf-$n.sh"; done
printf '#!/bin/sh\necho "Id Refs Address Size Name"\necho " 1 40 0x0 0x0 kernel"\necho " 2 1 0x0 0x0 linuxkpi.ko"\necho " 3 1 0x0 0x0 linuxkpi_video.ko"\necho " 4 2 0x0 0x0 nvidia.ko"\n' >"$W/kld-lkpi.sh"
for m in linux.ko linux64.ko linux_common.ko; do
	printf '#!/bin/sh\necho "Id Refs Address Size Name"\necho " 1 40 0x0 0x0 kernel"\necho " 2 1 0x0 0x0 %s"\necho " 4 2 0x0 0x0 nvidia.ko"\n' "$m" >"$W/kld-$m.sh"
done
# a nvrm-info whose JSON says VRAM 1 byte, SM and compute capability 99.7 and BAR1 3 bytes
cat >"$W/doctor.py" <<'PY'
import json, sys
fixed = 0
def fix(d):
    global fixed
    d["memory"]["vram_size"]["value"] = 1
    d["memory"]["bar1_size"]["value"] = 3
    d["gpu"]["sm_version_major"]["value"] = 99
    d["gpu"]["sm_version_minor"]["value"] = 7
    d["gpu"]["compute_capability_major"]["value"] = 99
    d["gpu"]["compute_capability_minor"]["value"] = 7
    fixed += 1
for line in sys.stdin:
    o = json.loads(line)
    for d in o.get("devices", []):
        fix(d)
    if o.get("kind") == "device":
        fix(o["device"])
    sys.stdout.write(json.dumps(o, separators=(",", ":")) + "\n")
sys.exit(0 if fixed else 3)
PY
cat >"$W/nvrm-info-doctored" <<EOF
#!/bin/sh
case "\$*" in
*--json*)
	"$INFO" "\$@" >"$W/doctor.in"; rc=\$?
	python3 -I "$W/doctor.py" <"$W/doctor.in" || exit 99
	exit \$rc ;;
*) exec "$INFO" "\$@" ;;
esac
EOF
chmod +x "$W/nvrm-info-doctored"
# bootrun DIR INFO [VAR=value ...]: the script under the fake backend and stand-ins
bootrun() {
	_d=$1; _i=$2; shift 2
	mkdir -p "$_d"
	env STUB_TAG="$TAG" BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake BOOT_PCICONF="sh $W/pciconf-good.sh" BOOT_SYSCTL="sh $W/sysctl-none.sh" "$@" \
	    sh "$T/boot_nvrm_info.sh" "$_d" "$_i" "$SCHEMA" >/dev/null 2>&1
}
line() { grep -q "$2" "$1/results.txt"; }
# BOOT_EXPECT_SM is the compute capability (12.0), not the RM numbering (10.4).
. "$T/board-amp001.env"
EXP="BOOT_EXPECT_VRAM_BYTES=$BOARD_VRAM_BYTES BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=$BOARD_VRAM_RESERVE_MAX_BYTES BOOT_EXPECT_SM=$BOARD_SM"
# the true values: each of VRAM, SM and BAR1 has a PASS and no FAIL
bootrun "$W/ba" "$INFO" $EXP STUB_LOG="$W/ba.calls"
line "$W/ba" '^PASS GPU 0 vram_size '; rc=$?
expect_rc "boot script, true values: VRAM is compared with the board and passes" $rc 0
line "$W/ba" '^PASS GPU 0 compute capability '; rc=$?
expect_rc "boot script, true values: the compute capability is compared with the board and passes" $rc 0
line "$W/ba" '^PASS GPU 0 bar1_size '; rc=$?
expect_rc "boot script, true values: BAR1 is compared with pciconf -lvb and passes" $rc 0
! grep -E '^FAIL GPU 0 (vram_size|compute capability|bar1_size|uuid)|^FAIL BOOT_EXPECT' "$W/ba/results.txt" >/dev/null; rc=$?
expect_rc "boot script, true values: no VRAM, SM, BAR1 or expectation FAIL" $rc 0
# a doctored report (VRAM 1, SM 99.7, BAR1 3) must FAIL each of the three
bootrun "$W/bb" "$W/nvrm-info-doctored" $EXP
python3 -I -c 'import json,sys
d=json.load(open(sys.argv[1]+"/nvrm-info.json"))["devices"][0]
assert d["memory"]["vram_size"]["value"]==1 and d["gpu"]["compute_capability_major"]["value"]==99 and d["memory"]["bar1_size"]["value"]==3' "$W/bb"; rc=$?
expect_rc "boot script, doctored report: the record says VRAM 1, SM and compute capability 99.7, BAR1 3 (parsed)" $rc 0
line "$W/bb" '^FAIL GPU 0 vram_size '; rc=$?
expect_rc "boot script, doctored report: wrong VRAM is a FAIL" $rc 0
line "$W/bb" '^FAIL GPU 0 compute capability '; rc=$?
expect_rc "boot script, doctored report: wrong compute capability is a FAIL" $rc 0
line "$W/bb" '^FAIL GPU 0 bar1_size '; rc=$?
expect_rc "boot script, doctored report: BAR1 unlike every pciconf BAR is a FAIL" $rc 0
# expectations missing or malformed: FAIL, never skipped
bootrun "$W/bc" "$INFO"
line "$W/bc" '^FAIL BOOT_EXPECT_VRAM_BYTES' && line "$W/bc" '^FAIL BOOT_EXPECT_SM' && line "$W/bc" '^FAIL GPU 0 vram_size ' && line "$W/bc" '^FAIL GPU 0 compute capability '; rc=$?
expect_rc "boot script: without BOOT_EXPECT_* the run FAILs (nothing is skipped)" $rc 0
line "$W/bc" '^FAIL BOOT_EXPECT_VRAM_BYTES must be the board.s nominal VRAM in bytes (e.g. 17179869184' && line "$W/bc" '^FAIL BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES must be the most the driver may reserve, in bytes, below the nominal VRAM (e.g. 268435456' && line "$W/bc" '^FAIL BOOT_EXPECT_SM must be the board.s compute capability as major.minor (e.g. 12.0)'; rc=$?
expect_rc "boot script: a missing expectation FAILs with a sentence that says what to set, with an example" $rc 0
bootrun "$W/bc2" "$INFO" BOOT_EXPECT_VRAM_BYTES=16G BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=256M BOOT_EXPECT_SM=12
line "$W/bc2" '^FAIL BOOT_EXPECT_VRAM_BYTES' && line "$W/bc2" '^FAIL BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES' && line "$W/bc2" '^FAIL BOOT_EXPECT_SM' && line "$W/bc2" "got '16G'" && line "$W/bc2" "got '256M'"; rc=$?
expect_rc "boot script: malformed BOOT_EXPECT_* values FAIL and are quoted back" $rc 0
line "$W/bc" '^FAIL BOOT_EXPECT_VRAM_BYTES .*make-be.sh -V' && line "$W/bc" '^FAIL BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES .*make-be.sh -R .*nvidia_native_tools_testboot_vram_reserve' && line "$W/bc" '^FAIL BOOT_EXPECT_SM .*make-be.sh -S'; rc=$?
expect_rc "boot script: each expectation FAIL names the make-be.sh option and the rc.conf variable that sets it" $rc 0
bootrun "$W/bc3" "$INFO" BOOT_EXPECT_VRAM_BYTES=$BOARD_VRAM_BYTES BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=$BOARD_VRAM_BYTES BOOT_EXPECT_SM=$BOARD_SM
line "$W/bc3" '^FAIL BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES must be .*below the nominal VRAM'; rc=$?
expect_rc "boot script: a reserve that is not below the nominal VRAM is a FAIL" $rc 0
bootrun "$W/bc4" "$INFO" BOOT_EXPECT_VRAM_BYTES=0 BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=$BOARD_VRAM_RESERVE_MAX_BYTES BOOT_EXPECT_SM=$BOARD_SM
line "$W/bc4" '^PASS BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES is '; rc=$?
expect_rc "boot script: any reserve is accepted when the nominal VRAM is 0" $rc 0
sh "$T/boot_nvrm_info.sh" 2>&1 | grep -q 'usage: BOOT_EXPECT_VRAM_BYTES=N BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=R BOOT_EXPECT_SM=M.m'; rc=$?
expect_rc "boot script: the usage line names the three required variables" $rc 0
grep -q SYSCTLMARK-HW "$W/ba/sysctl.txt" && grep -q SYSCTLMARK-DEV "$W/ba/sysctl.txt"; rc=$?
expect_rc "boot script: the hw.nvidia and the dev.nvidia reads both go through the stand-in" $rc 0
grep -qx 'hw.nvidia' "$W/ba.calls" && grep -qx 'dev.nvidia' "$W/ba.calls" && ! grep -E '^hw\.nvidia\.' "$W/ba.calls" >/dev/null; rc=$?
expect_rc "boot script: one read of hw.nvidia and one of dev.nvidia, no narrower hw.nvidia.* call (they are in the node)" $rc 0
line "$W/ba" '^PASS GPU 0 uuid .*unit 0 found by pci_bus_id 0000:0d:00.0'; rc=$?
expect_rc "boot script, true values: the uuid is found through dev.nvidia.<unit>.pci_bus_id and passes" $rc 0
line "$W/ba" '^PASS versions.driver ' && line "$W/ba" '^PASS nvrm-info running_rm_version is available and equals versions.driver.string'; rc=$?
expect_rc "boot script, true values: the driver version integers and the running RM version pass" $rc 0
grep -q '^dev.nvidia.0.pci_bus_id: ' "$W/ba/sysctl.txt" && grep -q '^hw.nvidia.version_major: ' "$W/ba/sysctl.txt"; rc=$?
expect_rc "boot script: sysctl.txt captures the hw.nvidia and dev.nvidia nodes" $rc 0
bootrun "$W/bu1" "$INFO" $EXP STUB_DEV_UUID=GPU-00000000-0000-4000-8000-0000000000a2
line "$W/bu1" '^FAIL GPU 0 uuid '; rc=$?
expect_rc "boot script: a different dev.nvidia.<unit>.uuid is a FAIL" $rc 0
bootrun "$W/bu2" "$INFO" $EXP STUB_HW_UUID=GPU-00000000-0000-4000-8000-0000000000a2
line "$W/bu2" '^FAIL GPU 0 uuid '; rc=$?
expect_rc "boot script: a different hw.nvidia.gpus.<unit>.uuid is a FAIL" $rc 0
bootrun "$W/bu3" "$INFO" $EXP STUB_BUS_ID=0000:0e:00.0
line "$W/bu3" '^FAIL GPU 0 uuid: no dev.nvidia.<unit> is at 0000:0d:00.0'; rc=$?
expect_rc "boot script: no sysctl unit at the device location is a FAIL naming the location" $rc 0
bootrun "$W/bu4" "$INFO" $EXP STUB_VERSION_AVAILABLE=0
line "$W/bu4" '^FAIL versions.driver '; rc=$?
expect_rc "boot script: hw.nvidia.version_available 0 is a FAIL" $rc 0
bootrun "$W/bu5" "$INFO" BOOT_EXPECT_VRAM_BYTES=17179869184 BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=1 BOOT_EXPECT_SM=12.0
line "$W/bu5" '^PASS GPU 0 vram_size '; rc=$?
expect_rc "boot script: VRAM equal to the nominal size passes with a reserve of 1" $rc 0
bootrun "$W/bu6" "$INFO" BOOT_EXPECT_VRAM_BYTES=17179869183 BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=1 BOOT_EXPECT_SM=12.0
line "$W/bu6" '^FAIL GPU 0 vram_size '; rc=$?
expect_rc "boot script: VRAM above the nominal size is a FAIL" $rc 0
bootrun "$W/bu7" "$INFO" BOOT_EXPECT_VRAM_BYTES=17179869186 BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES=1 BOOT_EXPECT_SM=12.0
line "$W/bu7" '^FAIL GPU 0 vram_size nvrm-info=17179869184 expected 17179869185\.\.17179869186 '; rc=$?
expect_rc "boot script: VRAM below nominal minus the largest reserve is a FAIL" $rc 0
# BAR1 is the BAR at config offset 0x14, and nothing else counts
bootrun "$W/bd" "$INFO" $EXP BOOT_PCICONF="sh $W/pciconf-badbar.sh"
line "$W/bd" '^FAIL GPU 0 bar1_size .*BAR1 (config offset 0x14)'; rc=$?
expect_rc "boot script: BAR1 unlike the BAR at 0x14 (an I/O window of that size does not count) FAILs" $rc 0
bootrun "$W/bd2" "$INFO" $EXP BOOT_PCICONF="sh $W/pciconf-bar0.sh"
line "$W/bd2" '^FAIL GPU 0 bar1_size .*BAR1 (config offset 0x14)'; rc=$?
expect_rc "boot script: a bar1_size equal to BAR0 (the registers) but not to BAR1 FAILs" $rc 0
bootrun "$W/bd3" "$INFO" $EXP BOOT_PCICONF="sh $W/pciconf-other.sh"
line "$W/bd3" '^FAIL GPU 0 bar1_size cannot be checked: no pciconf -lvb line has' && ! line "$W/bd3" 'BAR1 (config offset'; rc=$?
expect_rc "boot script: a GPU missing from pciconf says so, not 'mismatch'" $rc 0
bootrun "$W/bd4" "$INFO" $EXP BOOT_PCICONF="sh $W/pciconf-nobar1.sh"
line "$W/bd4" '^FAIL GPU 0 bar1_size cannot be checked: .*no memory BAR at config offset 0x14'; rc=$?
expect_rc "boot script: a device with no BAR at 0x14 says so" $rc 0
# no GPU on a board that has one
bootrun "$W/be" "$INFO" $EXP NVRM_FAKE_FAIL=nogpu
line "$W/be" '^FAIL nvrm-info reports at least one GPU: none reported; check hw.nvidia.gpus in sysctl.txt and dmesg-nvrm.txt'; rc=$?
expect_rc "boot script: zero GPUs on the test board is a FAIL" $rc 0
# the Linux layer: exact module names plus compat.linux, never linuxkpi
bootrun "$W/bk" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-lkpi.sh"
grep -q 'linuxkpi\.ko' "$W/bk/kldstat.txt" && ! grep -q 'linux64\.ko' "$W/bk/kldstat.txt"; rc=$?
expect_rc "boot script, linuxkpi case: the stub kldstat was used" $rc 0
line "$W/bk" '^PASS no Linux ABI kmod loaded' && ! line "$W/bk" '^FAIL a Linux ABI kmod'; rc=$?
expect_rc "boot script: linuxkpi.ko and linuxkpi_video.ko are not a Linux layer (no FAIL)" $rc 0
line "$W/bk" '^PASS compat.linux.osrelease does not answer'; rc=$?
expect_rc "boot script: an absent compat.linux.osrelease (unknown oid) is a PASS" $rc 0
for m in linux.ko linux64.ko linux_common.ko; do
	bootrun "$W/bk-$m" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-$m.sh"
	line "$W/bk-$m" "^FAIL a Linux ABI kmod ($m) is loaded .*linux_enable=NO.*kld_list"; rc=$?
	expect_rc "boot script: $m loaded is a FAIL that names it and says how to fix the test BE" $rc 0
done
bootrun "$W/bl" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-lkpi.sh" BOOT_SYSCTL="sh $W/sysctl-linux.sh"
line "$W/bl" '^FAIL compat.linux.osrelease answers (5.15.0) .*built in (COMPAT_LINUX); boot a kernel without it' && line "$W/bl" '^PASS no Linux ABI kmod loaded' && ! line "$W/bl" 'linux_enable'; rc=$?
expect_rc "boot script: an answering compat.linux.osrelease with no Linux kmod says the ABI is built in (linux_enable would not help)" $rc 0
# a probe that could not look is not "absent": a broken or silent sysctl FAILs
for b in broken silent; do
	bootrun "$W/bm-$b" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-lkpi.sh" BOOT_SYSCTL="sh $W/sysctl-$b.sh"
	line "$W/bm-$b" '^FAIL compat.linux.osrelease could not be read.*run as root and read' && ! line "$W/bm-$b" '^PASS compat.linux.osrelease does not answer'; rc=$?
	expect_rc "boot script: a $b sysctl is a FAIL (the probe proves nothing), never a PASS" $rc 0
done
# a module loaded between the first look and the end of the run is seen
rm -f "$W/kld-count"
bootrun "$W/bn" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-late.sh"
line "$W/bn" '^PASS no Linux ABI kmod loaded before nvrm-info runs' && line "$W/bn" '^FAIL a Linux ABI kmod (linux64.ko) is loaded after nvrm-info ran'; rc=$?
expect_rc "boot script: a Linux module that appears while nvrm-info runs is a FAIL (before PASS, after FAIL)" $rc 0
# a module list that cannot be read is not an empty one
bootrun "$W/bo" "$INFO" $EXP BOOT_KLDSTAT="sh $W/kld-nokernel.sh"
line "$W/bo" '^FAIL kldstat output before nvrm-info runs does not name the kernel.*run as root and check kldstat' && ! line "$W/bo" '^PASS no Linux ABI kmod'; rc=$?
expect_rc "boot script: a kldstat that does not name the kernel is a FAIL, not 'no Linux module'" $rc 0
grep -q 'linux_enable' "$T/boot_nvrm_info.sh"; rc=$?
expect_rc "boot script: documents that the test BE must disable linux_enable" $rc 0

