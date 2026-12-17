#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_gb10smmu_test.sh - the native-tools test-boot kit stages and loads gb10smmu.ko on a GB10 and only
# there (Track #2576):
#   (a) guard_is_gb10 reads the PCI ids of the machine (vendor 0x10de, device 0x2e12) from pciconf -l: a GB10 passes,
#       an RTX 5060 Ti (0x2d04) and a machine with no NVIDIA card do not, and a pciconf that fails is "not a GB10"
#       (the answer is read at run time; there is no flag that makes a machine a GB10);
#   (b) guard_iommu_conflict refuses the in-kernel IOMMU: hw.iommu.dma=1, or a kernel booted from a directory named
#       kernel.iommu; gb10smmu.ko and the in-kernel SMMU driver would both program the same SMMU;
#   (c) guard_loader_iommu reads a loader.conf of a clone: kernel="kernel.iommu" or hw.iommu.dma="1" is a conflict,
#       comments and other values are not;
#   (d) the rc one-shot loads gb10smmu.ko before nvidia.ko, only when guard_is_gb10 says so, and refuses a GB10 whose
#       stage has no gb10smmu.ko or whose boot uses the in-kernel IOMMU; make-be.sh stages gb10smmu.ko as an optional
#       file and refuses a clone whose loader.conf selects the in-kernel IOMMU when it stages it.
# Fake programs and fake files only: no module, no root, no reboot.
#
# Usage: sh tests/native_tools_gb10smmu_test.sh      Exit status: the number of failed checks.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
KIT=$HERE/native-tools-testboot
T=${TMPDIR:-$HERE/../tmp}/gb10smmu-test.$$
mkdir -p "$T/stubs" || { echo "cannot make $T" >&2; exit 99; }
trap 'rm -rf "$T"' EXIT
fails=0
ok() { echo "ok - $1"; }
no() { echo "FAIL - $1"; fails=$((fails + 1)); }

# pciconf -l and sysctl, as stubs: the lines they print come from files the test writes
cat > "$T/stubs/pciconf" <<EOF
#!/bin/sh
[ -f "$T/pciconf.fail" ] && exit 1
[ "\$*" = "-l" ] && cat "$T/pciconf.out"
exit 0
EOF
cat > "$T/stubs/sysctl" <<EOF
#!/bin/sh
case "\$*" in
"-n hw.iommu.dma") [ -f "$T/iommu.dma" ] && cat "$T/iommu.dma" || { echo "sysctl: unknown oid 'hw.iommu.dma'" >&2; exit 1; } ;;
*) exit 0 ;;
esac
EOF
chmod 0755 "$T/stubs/pciconf" "$T/stubs/sysctl"
PATH=$T/stubs:$PATH
export PATH

GB10='vgapci0@pci15:1:0:0:	class=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2e12 subvendor=0x10de subdevice=0x21ec'
RTX='vgapci1@pci13:1:0:0:	class=0x030000 rev=0xa1 hdr=0x00 vendor=0x10de device=0x2d04 subvendor=0x1462 subdevice=0x5351'
AMD='vgapci0@pci12:3:0:0:	class=0x030000 rev=0xc7 hdr=0x00 vendor=0x1002 device=0x7480 subvendor=0x1849 subdevice=0x5313'

[ -r "$KIT/guard.sh" ] && . "$KIT/guard.sh"

# (a)
printf '%s\n' "$AMD" "$GB10" > "$T/pciconf.out"
if type guard_is_gb10 > /dev/null 2>&1 && guard_is_gb10; then ok "guard_is_gb10: a GB10 among other cards is found"; else no "guard_is_gb10: a GB10 among other cards is not found"; fi
printf '%s\n' "$AMD" "$RTX" > "$T/pciconf.out"
if type guard_is_gb10 > /dev/null 2>&1 && ! guard_is_gb10; then ok "guard_is_gb10: an RTX 5060 Ti (0x2d04) is not a GB10"; else no "guard_is_gb10: an RTX 5060 Ti counts as a GB10 or the function is missing"; fi
printf '%s\n' "$AMD" > "$T/pciconf.out"
if type guard_is_gb10 > /dev/null 2>&1 && ! guard_is_gb10; then ok "guard_is_gb10: no NVIDIA card is not a GB10"; else no "guard_is_gb10: no NVIDIA card counts as a GB10 or the function is missing"; fi
printf '%s\n' "$GB10" > "$T/pciconf.out"; : > "$T/pciconf.fail"
_r=$(guard_is_gb10); _s=$?; if [ "$_s" = 2 ] && [ -n "$_r" ]; then ok "guard_is_gb10: a pciconf that fails is status 2 with a reason, not an answer"; else no "guard_is_gb10: a failing pciconf gave status $_s '$_r'"; fi
rm -f "$T/pciconf.fail"
: > "$T/pciconf.out"
_r=$(guard_is_gb10); _s=$?; if [ "$_s" = 2 ] && [ -n "$_r" ]; then ok "guard_is_gb10: an empty device list is status 2 with a reason"; else no "guard_is_gb10: an empty device list gave status $_s '$_r'"; fi
printf '%s\n' 'vgapci0@pci15:1:0:0:	class=0x030000 vendor=0x10de device=0x2e120 subvendor=0x10de' > "$T/pciconf.out"
if type guard_is_gb10 > /dev/null 2>&1 && ! guard_is_gb10; then ok "guard_is_gb10: device 0x2e120 is not 0x2e12"; else no "guard_is_gb10: a longer device id matches"; fi

# (b)
rm -f "$T/iommu.dma"
if type guard_iommu_conflict > /dev/null 2>&1 && ! guard_iommu_conflict /boot/kernel/kernel > /dev/null; then ok "guard_iommu_conflict: stock kernel, no hw.iommu.dma: no conflict"; else no "guard_iommu_conflict: a stock kernel conflicts or the function is missing"; fi
echo 0 > "$T/iommu.dma"
if type guard_iommu_conflict > /dev/null 2>&1 && ! guard_iommu_conflict /boot/kernel/kernel > /dev/null; then ok "guard_iommu_conflict: hw.iommu.dma=0: no conflict"; else no "guard_iommu_conflict: hw.iommu.dma=0 conflicts or the function is missing"; fi
echo 1 > "$T/iommu.dma"
_r=$(guard_iommu_conflict /boot/kernel/kernel 2> /dev/null); _s=$?
if [ "$_s" = 0 ] && printf '%s' "$_r" | grep -q 'hw.iommu.dma'; then ok "guard_iommu_conflict: hw.iommu.dma=1 conflicts and says why"; else no "guard_iommu_conflict: hw.iommu.dma=1 gave status $_s '$_r'"; fi
rm -f "$T/iommu.dma"
_r=$(guard_iommu_conflict /boot/kernel.iommu/kernel 2> /dev/null); _s=$?
if [ "$_s" = 0 ] && printf '%s' "$_r" | grep -q 'kernel.iommu'; then ok "guard_iommu_conflict: a kernel booted from kernel.iommu conflicts and says why"; else no "guard_iommu_conflict: kernel.iommu gave status $_s '$_r'"; fi
if ! guard_iommu_conflict /boot/kernel.iommu.old/kernel > /dev/null 2>&1; then ok "guard_iommu_conflict: a directory that only starts with kernel.iommu is not the IOMMU kernel"; else no "guard_iommu_conflict: kernel.iommu.old conflicts"; fi

_r=$(guard_iommu_conflict ""); _s=$?
if [ "$_s" = 2 ] && [ -n "$_r" ]; then ok "guard_iommu_conflict: an empty kern.bootfile is status 2 with a reason"; else no "guard_iommu_conflict: an empty bootfile gave status $_s '$_r'"; fi
cat > "$T/stubs/sysctl" <<EOF
#!/bin/sh
case "\$*" in
"-n hw.iommu.dma") echo "sysctl: some other failure" >&2; exit 3 ;;
*) exit 0 ;;
esac
EOF
_r=$(guard_iommu_conflict /boot/kernel/kernel); _s=$?
if [ "$_s" = 2 ] && printf '%s' "$_r" | grep -q 'hw.iommu.dma'; then ok "guard_iommu_conflict: a sysctl that fails for another reason than unknown oid is status 2"; else no "guard_iommu_conflict: a failing sysctl gave status $_s '$_r'"; fi
cat > "$T/stubs/sysctl" <<EOF
#!/bin/sh
case "\$*" in
"-n hw.iommu.dma") [ -f "$T/iommu.dma" ] && cat "$T/iommu.dma" || { echo "sysctl: unknown oid 'hw.iommu.dma'" >&2; exit 1; } ;;
*) exit 0 ;;
esac
EOF

# (c)
printf '%s\n' '# kernel="kernel.iommu"' 'kernel="kernel"' 'hw.iommu.dma="0"' > "$T/l1"
if type guard_loader_iommu > /dev/null 2>&1 && ! guard_loader_iommu "$T/l1" > /dev/null; then ok "guard_loader_iommu: a comment and other values are no conflict"; else no "guard_loader_iommu: a clean loader.conf conflicts or the function is missing"; fi
printf '%s\n' 'kernel="kernel.iommu"' > "$T/l2"
if type guard_loader_iommu > /dev/null 2>&1 && guard_loader_iommu "$T/l2" > /dev/null; then ok "guard_loader_iommu: kernel=\"kernel.iommu\" conflicts"; else no "guard_loader_iommu: kernel=\"kernel.iommu\" is not found"; fi
printf '%s\n' 'kernel="/boot/kernel.iommu/kernel"' > "$T/l5"
if guard_loader_iommu "$T/l5" > /dev/null; then ok "guard_loader_iommu: kernel=\"/boot/kernel.iommu/kernel\" conflicts"; else no "guard_loader_iommu: the full path of the IOMMU kernel is not found"; fi
printf '%s\n' 'kernel="kernelXiommu"' > "$T/l6"
if ! guard_loader_iommu "$T/l6" > /dev/null; then ok "guard_loader_iommu: the dot of kernel.iommu is a dot, not a wildcard"; else no "guard_loader_iommu: kernelXiommu conflicts"; fi
_r=$(guard_loader_iommu "$T/nosuchfile"); _s=$?
if [ "$_s" = 2 ] && [ -n "$_r" ]; then ok "guard_loader_iommu: an unreadable file is status 2 with a reason"; else no "guard_loader_iommu: an unreadable file gave status $_s '$_r'"; fi
printf '%s\n' 'hw.iommu.dma="1"' > "$T/l3"
if type guard_loader_iommu > /dev/null 2>&1 && guard_loader_iommu "$T/l3" > /dev/null; then ok "guard_loader_iommu: hw.iommu.dma=\"1\" conflicts"; else no "guard_loader_iommu: hw.iommu.dma=\"1\" is not found"; fi
printf '%s\n' 'hw.iommu.dma=1' > "$T/l4"
if type guard_loader_iommu > /dev/null 2>&1 && guard_loader_iommu "$T/l4" > /dev/null; then ok "guard_loader_iommu: hw.iommu.dma=1 without quotes conflicts"; else no "guard_loader_iommu: hw.iommu.dma=1 is not found"; fi

# (d) the scripts
RC=$KIT/nvidia_native_tools_testboot
MB=$KIT/make-be.sh
grep -q 'guard_is_gb10' "$RC" && ok "rc: the GB10 is decided by guard_is_gb10" || no "rc: no guard_is_gb10 call"
_a=$(grep -n 'kldload "\$MODS/gb10smmu.ko"' "$RC" | head -1 | cut -d: -f1)
_b=$(grep -n 'for _k in nvidia_gsp_ga10x_fw nvidia nvidia-modeset; do' "$RC" | head -1 | cut -d: -f1)
if [ -n "$_a" ] && [ -n "$_b" ] && [ "$_a" -lt "$_b" ]; then ok "rc: gb10smmu.ko is loaded (line $_a) before the loop that loads nvidia.ko (line $_b)"; else no "rc: gb10smmu.ko is not loaded before nvidia.ko (${_a:-none}, ${_b:-none})"; fi
grep -q 'guard_iommu_conflict' "$RC" && ok "rc: the in-kernel IOMMU is refused with guard_iommu_conflict" || no "rc: no guard_iommu_conflict call"
grep -q 'gb10smmu-missing' "$RC" && ok "rc: a GB10 whose stage has no gb10smmu.ko is a failed row" || no "rc: no gb10smmu-missing row"
grep -q '^OPTIONAL=.*gb10smmu\.ko' "$MB" && ok "make-be.sh: gb10smmu.ko is an optional staged file" || no "make-be.sh: gb10smmu.ko is not in OPTIONAL"
grep -q 'guard_loader_iommu' "$MB" && ok "make-be.sh: the loader.conf of the clone is checked for the in-kernel IOMMU" || no "make-be.sh: no guard_loader_iommu call"
grep -q 'gb10smmu' "$KIT/check-be.sh" && ok "check-be.sh: knows gb10smmu.ko" || no "check-be.sh: does not know gb10smmu.ko"

# (e) a kernel module has no FreeBSD brand (OS/ABI System V), so the brand check must not be applied to gb10smmu.ko
# (the dry run of 2026-12-17 on dgx004 stopped on "is an ELF of brand 'SVR4', not FreeBSD")
KMOD=$(ls /boot/kernel/if_*.ko 2> /dev/null | head -1)
if [ -n "$KMOD" ]; then
	_r=$(guard_brand "$KMOD"); _s=$?
	if [ "$_s" = 1 ] && printf '%s' "$_r" | grep -q SVR4; then ok "a real kernel module ($KMOD) is brand SVR4: guard_brand refuses every .ko"; else no "guard_brand on $KMOD gave status $_s '$_r'"; fi
fi
_n=$(awk '/^for _f in \$OPTIONAL; do/ { inopt = 1 } inopt && /case \$_f in \*\.ko\)/ { c++ } /^done/ { inopt = 0 } END { print c + 0 }' "$MB")
[ "$_n" -ge 1 ] && ok "make-be.sh: the optional loop does not brand-check a .ko" || no "make-be.sh: the optional loop brand-checks a .ko"
grep -q 'case \$_f in \*\.ko) continue' "$KIT/check-be.sh" && ok "check-be.sh: the optional loop does not brand-check a .ko" || no "check-be.sh: the optional loop brand-checks a .ko"

# (f) the kernel-module checks of a staged .ko: the LLD linker stamp, on a real module, a copy without the stamp
# (what a GNU ld module lacks) and a file that is not an ELF
if [ -n "$KMOD" ]; then
	if type guard_ko_linker > /dev/null 2>&1 && _r=$(guard_ko_linker "$KMOD") && printf '%s' "$_r" | grep -q '^pass'; then ok "guard_ko_linker: the real module $KMOD is linked by LLD"; else no "guard_ko_linker: the real module gave '$_r' or the function is missing"; fi
	if objcopy --remove-section .comment "$KMOD" "$T/nostamp.ko" 2> /dev/null && ! readelf -p .comment "$T/nostamp.ko" 2> /dev/null | grep -q LLD; then
		_r=$(guard_ko_linker "$T/nostamp.ko" 2> /dev/null); _s=$?
		if [ "$_s" != 0 ] && [ -n "$_r" ]; then ok "guard_ko_linker: a module without the linker stamp is refused (status $_s)"; else no "guard_ko_linker: a module without the stamp passed or the function is missing"; fi
	else
		no "the fixture without the linker stamp could not be made from $KMOD"
	fi
fi
printf 'not an elf\n' > "$T/text.ko"
_r=$(guard_ko_linker "$T/text.ko" 2> /dev/null); _s=$?
if [ "$_s" != 0 ] && [ -n "$_r" ]; then ok "guard_ko_linker: a file that is not an ELF is refused"; else no "guard_ko_linker: a text file passed or the function is missing"; fi
grep -q 'guard_ko_linker' "$MB" && grep -q 'guard_ko_linker' "$KIT/check-be.sh" && ok "make-be.sh and check-be.sh run guard_ko_linker on the staged modules" || no "make-be.sh or check-be.sh does not run guard_ko_linker"

# (g) loader.conf values are kenv strings: longer than 127 bytes the kernel ignores them
_w=$(printf 'a%.0s' $(seq 1 60))
_r=$(guard_kenv_fit 127 $_w $_w $_w 2> /dev/null)
if [ "${#_r}" = 121 ] && [ "${_r%% *}" = "$_w" ]; then ok "guard_kenv_fit: two 60-byte words fit in 127 bytes, the third does not (121 bytes)"; else no "guard_kenv_fit gave ${#_r} bytes '$_r'"; fi
_r=$(guard_kenv_fit 127 amdgpu radeonkms 2> /dev/null)
[ "$_r" = "amdgpu radeonkms" ] && ok "guard_kenv_fit: a short list is kept whole" || no "guard_kenv_fit: a short list gave '$_r'"
_v127=$(printf 'b%.0s' $(seq 1 127)); _v128=$(printf 'b%.0s' $(seq 1 128))
printf 'x="%s"\n# y="%s"\nz=%s\n' "$_v127" "$_v128" "$_v127" > "$T/k1"
if type guard_kenv_toolong > /dev/null 2>&1 && ! guard_kenv_toolong "$T/k1" > /dev/null; then ok "guard_kenv_toolong: a value of 127 bytes (quoted or not) and a commented 128 are fine"; else no "guard_kenv_toolong: 127-byte values refused or the function is missing"; fi
printf 'x="ok"\ndevmatch_blocklist="%s"\n' "$_v128" > "$T/k2"
_r=$(guard_kenv_toolong "$T/k2" 2> /dev/null); _s=$?
if [ "$_s" = 0 ] && printf '%s' "$_r" | grep -q 'devmatch_blocklist is 128 bytes'; then ok "guard_kenv_toolong: a 128-byte value is named with its length"; else no "guard_kenv_toolong: 128 bytes gave status $_s '$_r'"; fi
_r=$(guard_kenv_toolong "$T/nosuchfile" 2> /dev/null); _s=$?
[ "$_s" = 2 ] && ok "guard_kenv_toolong: an unreadable file is status 2" || no "guard_kenv_toolong: an unreadable file gave status $_s"
_blk="amdgpu radeonkms i915kms drm dmabuf linuxkpi linuxkpi_video lindebugfs linux linux64 linux_common nvidia nvidia-modeset nvidia-drm nvidia_linux nvidia_modeset_linux"
[ "${#_blk}" -gt 127 ] && ok "the kit's own block list is longer than a kenv string (${#_blk} bytes), which is why it needs the fit" || no "the kit's block list is no longer than a kenv string: the fit is not needed"
grep -q 'GUARD_GB10SMMU_MODE_IDENTITY' "$MB" && ok "make-be.sh writes gb10smmu.mode from GUARD_GB10SMMU_MODE_IDENTITY" || no "make-be.sh does not write gb10smmu.mode"
grep -q 'guard_kenv_fit' "$MB" && ok "make-be.sh fits the loader devmatch_blocklist into a kenv string" || no "make-be.sh does not fit the loader blocklist"
grep -q 'guard_kenv_toolong' "$KIT/check-be.sh" && grep -q 'gb10smmu.mode' "$KIT/check-be.sh" && ok "check-be.sh checks the kenv lengths and gb10smmu.mode" || no "check-be.sh does not check the kenv lengths or gb10smmu.mode"

echo "failed checks: $fails"
exit "$fails"
