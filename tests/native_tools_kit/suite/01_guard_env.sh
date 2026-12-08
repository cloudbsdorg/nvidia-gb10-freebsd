#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 1 of 8: guard env
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

# (a) guard_env
cat > "$T/kld-clean" <<'EOF'
Id Refs Address                Size Name
 1  164 0xffff000000000000  1594e28 kernel (/boot/kernel/kernel)
	Contains modules:
		 Id Name
		295 cubic
 2    1 0xffff0005ce600000   993000 nvidia.ko (/boot/modules.nvnative-test/nvidia.ko)
	Contains modules:
		 Id Name
		500 nvidia
EOF
echo "sysctl: unknown oid 'compat.linux'" > "$T/sys-absent"
echo "compat.linux.osrelease: 5.15.0" > "$T/sys-present"
echo "sysctl: Operation not permitted" > "$T/sys-other"
guard_env "$T/kld-clean" 0 "$T/sys-absent" 1 nvidia.ko > /dev/null; expect 0 $? "guard_env: a clean listing passes"
{ cat "$T/kld-clean"; echo ' 3    1 0xffff0005ea000000    63000 linux64.ko (/boot/kernel/linux64.ko)'; } > "$T/kld-l64"
guard_env "$T/kld-l64" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: linux64.ko fails"
{ cat "$T/kld-clean"; echo ' 3    1 0xffff0005ea000000    63000 nvidia_linux.ko (/boot/modules/nvidia_linux.ko)'; } > "$T/kld-nvl"
guard_env "$T/kld-nvl" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: nvidia_linux.ko without linux64 fails"
{ cat "$T/kld-clean"; printf ' 4    2 0xffff0005ef000000    26000 drm.ko (/boot/modules/drm.ko)\n\tContains modules:\n\t\t Id Name\n\t\t612 linuxkpi\n'; } > "$T/kld-lkpi"
guard_env "$T/kld-lkpi" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: a module named linuxkpi inside another file fails"
{ cat "$T/kld-clean"; echo ' 5    1 0xffff0005ef100000    16000 lindebugfs.ko (/boot/modules/lindebugfs.ko)'; } > "$T/kld-ldfs"
guard_env "$T/kld-ldfs" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: lindebugfs.ko fails"
guard_env "$T/kld-clean" 0 "$T/sys-present" 0 > /dev/null; expect 1 $? "guard_env: compat.linux that answers fails"
guard_env "$T/kld-clean" 0 "$T/sys-other" 1 > /dev/null; expect 2 $? "guard_env: a sysctl failure that is not unknown oid is an error"
guard_env "$T/kld-clean" 1 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: kldstat that failed is an error"
: > "$T/kld-empty"
guard_env "$T/kld-empty" 0 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: an empty listing is an error"
sed -n '1,5p' "$T/kld-clean" > "$T/kld-kernel-only"
guard_env "$T/kld-kernel-only" 0 "$T/sys-absent" 1 nvidia.ko > /dev/null; expect 2 $? "guard_env: a listing without the required nvidia.ko is an error"
sed '2,5d' "$T/kld-clean" > "$T/kld-no-kernel"
guard_env "$T/kld-no-kernel" 0 "$T/sys-absent" 1 > /dev/null; expect 2 $? "guard_env: a listing without kernel is an error"
cp "$T/kld-nvl" "$T/after"; guard_env_delta "$T/kld-clean" "$T/after" > /dev/null; expect 1 $? "guard_env_delta: a module that appeared fails"
cp "$T/kld-clean" "$T/after2"; guard_env_delta "$T/kld-clean" "$T/after2" > /dev/null; expect 0 $? "guard_env_delta: no change passes"
# the env-before listing of the 2026-11-22 native-tools boot (stock kernel with COMPAT_LINUXKPI): Linux-named module
# records inside the kernel file are not loaded files; they are listed, and the guard passes
FIX=$repo/tests/data/native-tools-env-before-20261122T072752Z.kldstat
guard_env "$FIX" 0 "$T/sys-absent" 1 > "$T/fix.out"; expect 0 $? "guard_env: the 2026-11-22 boot listing (kernel-built-in lkpi and usb_linux records) passes"
_krec=$(sed -n 's/^records //p' "$T/fix.out")
for _r in uhub/usb_linux lkpi_iic/iicbus lkpi_iicbb/iicbb drm/lkpi_iic drmn/lkpi_iicbb pci/lkpi_mlx5_core_pci_table; do
	case " $_krec " in *" $_r "*) ok "guard_env: kernel record $_r is listed as info" ;; *) no "guard_env: kernel record $_r is not listed ($_krec)" ;; esac
done
_r=sentinel; _name=sentinel; _x=$(guard_env "$FIX" 0 "$T/sys-absent" 1)
[ "$_r $_name" = "sentinel sentinel" ] && ok "guard_env in a command substitution leaves the caller variables alone" || no "guard_env changed _r or _name"
# a Linux-layer module under an innocuous file name: its record gives it away
{ cat "$FIX"; printf '99    1 0xffff0005ea000000    63000 foo.ko (/boot/modules/foo.ko)\n\tContains modules:\n\t\t Id Name\n\t\t700 linux64elf\n'; } > "$T/fix-foo"
guard_env "$T/fix-foo" 0 "$T/sys-absent" 1 > "$T/fix-foo.out"; expect 1 $? "guard_env: a record linux64elf inside foo.ko fails"
grep -q 'foo.ko:linux64elf' "$T/fix-foo.out" && ok "guard_env: the message names foo.ko:linux64elf" || no "guard_env: $(head -1 "$T/fix-foo.out")"
{ cat "$FIX"; printf '99    1 0xffff0005ea000000    63000 foo.ko (/boot/modules/foo.ko)\n\tContains modules:\n\t\t Id Name\n\t\t701 drmn/lkpi_iic\n'; } > "$T/fix-foo2"
guard_env "$T/fix-foo2" 0 "$T/sys-absent" 1 > "$T/fix-foo2.out"; expect 1 $? "guard_env: a record drmn/lkpi_iic inside foo.ko fails"
[ "$(sed -n 's/^records //p' "$T/fix-foo2.out" | tr ' ' '\n' | grep -cx 'drmn/lkpi_iic')" = 1 ] && ok "guard_env: drmn/lkpi_iic is listed once, from the kernel" || no "guard_env: drmn/lkpi_iic is not listed exactly once"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 drm.ko (/boot/modules/drm.ko)'; } > "$T/fix-drm"
guard_env "$T/fix-drm" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus drm.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 linux64.ko (/boot/kernel/linux64.ko)'; } > "$T/fix-l64"
guard_env "$T/fix-l64" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus linux64.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 nvidia_modeset_linux.ko (/boot/modules/nvidia_modeset_linux.ko)'; } > "$T/fix-nml"
guard_env "$T/fix-nml" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus nvidia_modeset_linux.ko fails"
{ cat "$FIX"; echo '99    1 0xffff0005ea000000    63000 linsysfs.ko (/boot/kernel/linsysfs.ko)'; } > "$T/fix-lsfs"
guard_env "$T/fix-lsfs" 0 "$T/sys-absent" 1 > /dev/null; expect 1 $? "guard_env: the boot listing plus linsysfs.ko fails"
guard_env "$FIX" 0 "$T/sys-present" 0 > /dev/null; expect 1 $? "guard_env: the boot listing with compat.linux answering fails"
# the capture of the 2026-11-23 native-tools boot: the clone had kld_list stripped, yet amdgpu.ko, drm.ko,
# linuxkpi_video.ko, dmabuf.ko, lindebugfs.ko and ttm.ko were loaded (an rc.d service loads them by itself)
FIX23=$repo/tests/data/native-tools-boot-20261123T013024Z/env-before.kldstat
SUM23=$repo/tests/data/native-tools-boot-20261123T013024Z/summary.txt
if [ -f "$FIX23" ]; then ok "the capture of the 2026-11-23 boot is in the tree"; else no "the capture of the 2026-11-23 boot is missing"; fi
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23.out"; expect 1 $? "guard_env: the 2026-11-23 boot listing (amdgpu.ko, drm.ko, linuxkpi_video.ko, dmabuf.ko, lindebugfs.ko, ttm.ko) fails"
_g23=$(head -1 "$T/fix23.out")
# the message points at check-be.sh, it does not blame kld_list alone, and it names no service it cannot see
printf '%s' "$_g23" | grep -q 'check-be.sh' && ok "guard_env: the failure of the 2026-11-23 capture points at check-be.sh" || no "guard_env: the failure does not point at check-be.sh: $_g23"
printf '%s' "$_g23" | grep -q 'not kld_list alone' && no "guard_env: the failure still blames kld_list alone: $_g23" || ok "guard_env: the failure does not blame kld_list alone"
printf '%s' "$_g23" | grep -q 'drm_ready' && no "guard_env: the failure names drm_ready although no tree was read: $_g23" || ok "guard_env: the failure names no service when no tree was read"
# the summary of that boot is a fixture of the capture: it must name the files the capture shows
if [ -f "$SUM23" ]; then
	ok "the summary of the 2026-11-23 boot is in the tree"
	_bad=
	for _f in amdgpu.ko drm.ko linuxkpi_video.ko dmabuf.ko lindebugfs.ko ttm.ko; do
		grep -q "$_f" "$SUM23" || _bad="$_bad (not in the summary)$_f"
		grep -q "$_f" "$FIX23" || _bad="$_bad (not in the capture)$_f"
	done
	[ -z "$_bad" ] && ok "the summary of the 2026-11-23 boot names the files the capture shows" || no "the summary of the 2026-11-23 boot and its capture disagree:$_bad"
	[ "$(tail -1 "$SUM23")" = FAIL ] && ok "the summary of the 2026-11-23 boot ends with FAIL" || no "the summary of the 2026-11-23 boot ends with $(tail -1 "$SUM23")"
	# the summary of the capture has the layout summarize.py writes today: a row line is rendered and the fixture
	# must start with the same prefix, so the fixture cannot drift away from the format
	mkdir -p "$T/fmt23"
	/usr/local/bin/python3 -I -c 'import json,sys; open(sys.argv[1],"w").write(json.dumps({"row":"env-before","status":"fail","detail":"x"})+"\n")' "$T/fmt23/results.jsonl"
	/usr/local/bin/python3 -I "$KIT/summarize.py" "$T/fmt23" > "$T/fmt23.txt" 2>&1
	_pre=$(printf '%s\n' "$(grep '^fail  *env-before' "$T/fmt23.txt" | head -1)" | sed -e 's/.$//')
	case "$(grep '^fail  *env-before' "$SUM23" | head -1)" in
	"$_pre"*) ok "the summary of the 2026-11-23 boot has the layout summarize.py writes today" ;;
	*) no "the summary of the 2026-11-23 boot does not have the layout summarize.py writes today" ;;
	esac
	case "fail env-before x" in
	"$_pre"*) no "the summary layout: the control cannot fail: a row line with another layout is accepted" ;;
	*) ok "control: the summary layout: a row line with another layout is seen (the check can fail)" ;;
	esac
else
	no "the summary of the 2026-11-23 boot is missing"
fi
# a fake root with a service that loads amdgpu by itself, and a devd rule that starts the probe: the guard names them
mkdir -p "$T/fakeroot/etc/rc.d" "$T/fakeroot/usr/local/etc/rc.d" "$T/fakeroot/usr/local/etc/devd"
printf 'drm_ready_enable="YES"\ndrm_ready_modules="amdgpu"\ncloudbsd_hwprobe_enable="YES"\n' > "$T/fakeroot/etc/rc.conf"
cat > "$T/fakeroot/usr/local/etc/rc.d/drm_ready" <<'EOF'
#!/bin/sh
# PROVIDE: drm_ready
name="drm_ready"
rcvar="drm_ready_enable"
load_rc_config $name
required_modules="${drm_ready_modules:-amdgpu}"
run_rc_command "$1"
EOF
cat > "$T/fakeroot/usr/local/etc/rc.d/cloudbsd_hwprobe" <<'EOF'
#!/bin/sh
# PROVIDE: cloudbsd_hwprobe
name="cloudbsd_hwprobe"
rcvar="cloudbsd_hwprobe_enable"
: "${cloudbsd_hwprobe_command:="apply"}"
load_rc_config $name
run_rc_command "$1"
EOF
chmod 0755 "$T/fakeroot/usr/local/etc/rc.d/drm_ready" "$T/fakeroot/usr/local/etc/rc.d/cloudbsd_hwprobe"
cat > "$T/fakeroot/usr/local/etc/devd/cloudbsd-gpu-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service cloudbsd_hwprobe quietstart &";
};
EOF
# a second tree with the idioms a script can use: the rcvar built from the name of the script, the modules as a
# default of the script, a module list that cannot be read, and a Linux-layer module the first list did not hold
mkdir -p "$T/fakeroot-idioms/etc/rc.d" "$T/fakeroot-idioms/usr/local/etc/rc.d"
printf 'drm_named_enable="YES"\ndrm_default_enable="YES"\ndrm_unknown_enable="YES"\ndrm_lsfs_enable="YES"\n' > "$T/fakeroot-idioms/etc/rc.conf"
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_named" <<'EOF'
#!/bin/sh
# PROVIDE: drm_named
name="drm_named"
rcvar="${name}_enable"
required_modules="amdgpu"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_default" <<'EOF'
#!/bin/sh
# PROVIDE: drm_default
name="drm_default"
rcvar="drm_default_enable"
: "${drm_default_modules:=amdgpu}"
required_modules="$drm_default_modules"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
# PROVIDE: drm_unknown
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
run_rc_command "$1"
EOF
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_lsfs" <<'EOF'
#!/bin/sh
# PROVIDE: drm_lsfs
name="drm_lsfs"
rcvar="drm_lsfs_enable"
required_modules="linsysfs"
run_rc_command "$1"
EOF
# a service that its own script enables: the rc.conf says nothing about it
cat > "$T/fakeroot-idioms/usr/local/etc/rc.d/drm_enab" <<'EOF'
#!/bin/sh
# PROVIDE: drm_enab
name="drm_enab"
rcvar="drm_enab_enable"
: "${drm_enab_enable:="YES"}"
required_modules="amdgpu"
run_rc_command "$1"
EOF
chmod 0755 "$T/fakeroot-idioms/usr/local/etc/rc.d/"*
_l23=$(guard_rc_loaders "$T/fakeroot")
printf '%s\n' "$_l23" | grep -q 'rc.d service drm_ready (required_modules amdgpu)' && ok "guard_rc_loaders: the service that loads amdgpu by itself is named" || no "guard_rc_loaders: the service is not named: $_l23"
printf '%s\n' "$_l23" | grep -q 'devd rule cloudbsd-gpu-hotplug.conf starts cloudbsd_hwprobe' && ok "guard_rc_loaders: the devd rule that starts the probe is named" || no "guard_rc_loaders: the devd rule is not named: $_l23"
_l23i=$(guard_rc_loaders "$T/fakeroot-idioms")
# the rcvar built from the name of the script is resolved, so the service is known
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_named (required_modules amdgpu)' && ok "guard_rc_loaders: a service whose rcvar is built from its name is named" || no "guard_rc_loaders: the service with rcvar=\${name}_enable is not named: $_l23i"
# the default of the script itself is the module list
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_default (required_modules amdgpu)' && ok "guard_rc_loaders: a service whose modules are a default of the script is named" || no "guard_rc_loaders: the service with a script default is not named: $_l23i"
# the Linux-layer names of the guard list, not only the ones of the first list
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_lsfs (required_modules linsysfs)' && ok "guard_rc_loaders: a service that loads linsysfs is named" || no "guard_rc_loaders: the service that loads linsysfs is not named: $_l23i"
# a service that its own script enables is enabled: the rc.conf says nothing about it
printf '%s\n' "$(guard_rc_services "$T/fakeroot-idioms")" | grep -q '^drm_enab|drm_enab_enable|yes|amdgpu' \
    && ok "guard_rc_services: a service that its own script enables is enabled" \
    || no "guard_rc_services: the service its own script enables is not enabled: $(guard_rc_services "$T/fakeroot-idioms")"
printf '%s\n' "$_l23i" | grep -q 'rc.d service drm_enab (required_modules amdgpu)' \
    && ok "guard_rc_loaders: the service that its own script enables is named" \
    || no "guard_rc_loaders: the service that its own script enables is not named: $_l23i"
# the control: the reader of the old code, which ignored the defaults of the script, does not know the service
_ct=$( . "$KIT/guard.sh"; guard_rc_service_defaults() { :; }; guard_rc_services "$T/fakeroot-idioms" | grep '^drm_enab|' )
printf '%s' "$_ct" | grep -q '|yes|' \
    && no "guard_rc_services: the check cannot fail: the service is enabled even without the defaults of the script" \
    || ok "control: guard_rc_services: without the defaults of the script the service is not enabled (the check can fail)"
# a service that cannot be read is reported as unknown, not ignored
_l23u=$(guard_rc_offenders "$T/fakeroot-idioms")
printf '%s\n' "$_l23u" | grep -q '^drm_unknown|?|unknown|' && ok "guard_rc_offenders: a service whose modules cannot be read is reported as unknown" || no "guard_rc_offenders: the service that cannot be read is not reported: $_l23u"
printf '%s\n' "$_l23u" | grep -q '^drm_unknown|drm_unknown_enable|' && no "guard_rc_offenders: the service that cannot be read is reported as a known offender" || ok "guard_rc_offenders: the service that cannot be read is not reported as a known offender"
# a service whose enable state cannot be read (it has no rcvar: devd starts it per device) and whose modules are
# known is an offender only when the modules it loads are forbidden: the kit refused a base because of
# /etc/rc.d/bluetooth, whose modules are ng_bluetooth and friends, and none of them is a driver (Track #2437)
mkdir -p "$T/fakeroot-bt/etc/rc.d"
cat > "$T/fakeroot-bt/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
cat > "$T/fakeroot-bt/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
cat > "$T/fakeroot-bt/etc/rc.d/bt_unreadable" <<'EOF'
#!/bin/sh
# PROVIDE: bt_unreadable
required_modules="${bt_unreadable_modules}"
EOF
chmod 0755 "$T/fakeroot-bt/etc/rc.d/"*
_l24=$(guard_rc_offenders "$T/fakeroot-bt")
printf '%s\n' "$_l24" | grep -q '^bluetooth|' \
    && no "guard_rc_offenders: a service whose enable state is unknown and whose modules are not forbidden is an offender: $_l24" \
    || ok "guard_rc_offenders: a service whose enable state is unknown and whose modules are not forbidden is not an offender"
printf '%s\n' "$_l24" | grep -q '^bt_amd|?|unknown-enable|amdgpu' \
    && ok "guard_rc_offenders: a service whose enable state is unknown and whose modules are forbidden is an offender" \
    || no "guard_rc_offenders: the service whose modules are forbidden is not an offender: $_l24"
printf '%s\n' "$_l24" | grep -q '^bt_unreadable|?|unknown|' \
    && ok "guard_rc_offenders: a service whose enable state and modules are unknown is refused" \
    || no "guard_rc_offenders: the service that cannot be read is not refused: $_l24"
printf '%s\n' "$_l24" | grep -q '^bt_unreadable|?|unknown-enable|' \
    && no "guard_rc_offenders: the service that cannot be read is reported as one whose enable state is unknown" \
    || ok "guard_rc_offenders: the service that cannot be read is not reported as one whose enable state is unknown"
GUARD_ROOT=$T/fakeroot; export GUARD_ROOT
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23-known.out"; expect 1 $? "guard_env with GUARD_ROOT fails the 2026-11-23 capture"
grep -q 'rc.d service drm_ready (required_modules amdgpu)' "$T/fix23-known.out" && ok "guard_env: the failure names the loader it can see" || no "guard_env: the failure names no loader: $(head -1 "$T/fix23-known.out")"
grep -q 'check-be.sh' "$T/fix23-known.out" && ok "guard_env: the failure that names the loader points at check-be.sh" || no "guard_env: the failure does not point at check-be.sh: $(head -1 "$T/fix23-known.out")"
unset GUARD_ROOT
# a tree whose only loader is the loader list: the failure names it, and does not claim the loader list is not the
# loader
mkdir -p "$T/fakeroot-kl/etc"
printf 'kld_list="amdgpu"\n' > "$T/fakeroot-kl/etc/rc.conf"
GUARD_ROOT=$T/fakeroot-kl; export GUARD_ROOT
guard_env "$FIX23" 0 "$T/sys-absent" 1 > "$T/fix23-kl.out"; expect 1 $? "guard_env with a loader list fails the 2026-11-23 capture"
_gkl=$(head -1 "$T/fix23-kl.out")
printf '%s' "$_gkl" | grep -q 'loaded by kld_list amdgpu' && ok "guard_env: the failure names the loader list when it is the loader" || no "guard_env: the loader list is not named: $_gkl"
printf '%s' "$_gkl" | grep -q 'not kld_list alone' && no "guard_env: the failure claims the loader list is not the loader: $_gkl" || ok "guard_env: the failure does not claim the loader list is not the loader"
unset GUARD_ROOT
# the cause comes first: the truncated summary of the failed boot still names the loader and check-be.sh
mkdir -p "$T/sum23"
/usr/local/bin/python3 -I -c 'import json,sys; open(sys.argv[1],"w").write(json.dumps({"row":"env-before","status":"fail","detail":sys.argv[2]})+"\n")' "$T/sum23/results.jsonl" "$(head -1 "$T/fix23-known.out")"
/usr/local/bin/python3 -I "$KIT/summarize.py" "$T/sum23" > "$T/sum23.txt" 2>&1
_sum=$(grep 'env-before' "$T/sum23.txt" | head -1)
printf '%s' "$_sum" | grep -q 'check-be.sh' && ok "summarize: the truncated env-before line still points at check-be.sh" || no "summarize: the truncated env-before line lost the pointer: $_sum"
printf '%s' "$_sum" | grep -q 'drm_ready' && ok "summarize: the truncated env-before line still names the loader" || no "summarize: the truncated env-before line lost the loader: $_sum"
# the same tree with the probe that only probes: the devd rule loads no KMS driver and is not named any more
printf 'cloudbsd_hwprobe_command="probe"\n' >> "$T/fakeroot/etc/rc.conf"
_l23=$(guard_rc_loaders "$T/fakeroot")
printf '%s\n' "$_l23" | grep -q 'devd rule' && no "guard_rc_loaders: the devd rule is named although the probe only probes: $_l23" || ok "guard_rc_loaders: the devd rule is not named when the probe only probes"
printf '%s\n' "$_l23" | grep -q 'rc.d service drm_ready' && ok "guard_rc_loaders: the service that loads amdgpu is still named" || no "guard_rc_loaders: the service is not named any more: $_l23"
# the expansion of a variable reference: a variable that is not set is not one that is set to nothing
printf '' | guard_rc_expand '${x-amdgpu}' | grep -qx 'amdgpu' && ok "guard_rc_expand: \${x-default} takes the default when the variable is not set" || no "guard_rc_expand: \${x-default} gives $(printf '' | guard_rc_expand '${x-amdgpu}')"
printf 'x\t\n' | guard_rc_expand '${x-amdgpu}' | grep -qx '' && ok "guard_rc_expand: \${x-default} keeps the value when the variable is set to nothing" || no "guard_rc_expand: \${x-default} gives $(printf 'x\t\n' | guard_rc_expand '${x-amdgpu}')"
printf '' | guard_rc_expand '${x:=amdgpu}' | grep -qx 'amdgpu' && ok "guard_rc_expand: \${x:=default} takes the default when the variable is not set" || no "guard_rc_expand: \${x:=default} gives $(printf '' | guard_rc_expand '${x:=amdgpu}')"
printf '' | guard_rc_expand '${x+amdgpu}' | grep -qx '' && ok "guard_rc_expand: \${x+word} is empty when the variable is not set" || no "guard_rc_expand: \${x+word} gives $(printf '' | guard_rc_expand '${x+word}')"
# the rc.conf.d file of a service is read for that service, and no other file of rc.conf.d is read at all
mkdir -p "$T/fakeroot/etc/rc.conf.d"
printf 'drm_ready_enable="NO"\n' > "$T/fakeroot/etc/rc.conf.d/drm_ready"
guard_rc_services "$T/fakeroot" | grep -q '^drm_ready|drm_ready_enable|no|' && ok "guard_rc_services: the rc.conf.d file of the service wins" || no "guard_rc_services: the rc.conf.d file of the service is not read: $(guard_rc_services "$T/fakeroot")"
rm "$T/fakeroot/etc/rc.conf.d/drm_ready"
printf 'drm_ready_enable="NO"\n' > "$T/fakeroot/etc/rc.conf.d/other"
guard_rc_services "$T/fakeroot" | grep -q '^drm_ready|drm_ready_enable|yes|' && ok "guard_rc_services: a file of rc.conf.d that is not the file of the service is not read" || no "guard_rc_services: a file of rc.conf.d that is not the file of the service was read: $(guard_rc_services "$T/fakeroot")"
rm "$T/fakeroot/etc/rc.conf.d/other"
# the value of a variable is read the same way by every reader
printf 'drm_ready_modules="amdgpu radeonkms" # x\n' > "$T/rcconf"
_v=$(guard_rcconf_pairs "$T/rcconf" | guard_rcconf_value drm_ready_modules)
_e=$(guard_rcconf_pairs "$T/rcconf" | guard_rc_expand '$drm_ready_modules' '')
[ "$_v" = 'amdgpu radeonkms' ] && ok "guard_rcconf_value: the value of a quoted assignment is read as it is" || no "guard_rcconf_value: the value is '$_v'"
[ "$_e" = "$_v" ] && ok "guard_rcconf_value and guard_rc_expand read the same value" || no "guard_rcconf_value gives '$_v' and guard_rc_expand gives '$_e'"
# the defaults of a script are read with the same rule as the rc.conf: one rule, one reader
printf ': "${drm_ready_modules:="amdgpu radeonkms"}" # x\n' > "$T/scriptdef"
_d=$(guard_rc_service_defaults "$T/scriptdef" | guard_rcconf_value drm_ready_modules)
[ "$_d" = "$_v" ] && ok "guard_rc_service_defaults and guard_rcconf_pairs read the value with the same rule" || no "guard_rcconf_pairs gives '$_v' and guard_rc_service_defaults gives '$_d'"
# the control: another value is another value (the check can fail)
printf ': "${drm_ready_modules:="radeonkms"}"\n' > "$T/scriptdef2"
_d2=$(guard_rc_service_defaults "$T/scriptdef2" | guard_rcconf_value drm_ready_modules)
[ "$_d2" = "$_v" ] \
    && no "guard_rc_service_defaults: the control cannot fail: another value is read like this one" \
    || ok "control: guard_rc_service_defaults: another value is another value (the check can fail)"
_live=$T/kld-live; kldstat -v > "$_live" 2>&1; _ks=$?; sysctl compat.linux > "$T/sys-live" 2>&1; _ss=$?
_l=$(guard_env "$_live" "$_ks" "$T/sys-live" "$_ss"); _s=$?
if kldstat -q -m linux64elf 2> /dev/null || kldstat -q -m linuxkpi 2> /dev/null || kldstat -q -m linux 2> /dev/null; then
	expect 1 "$_s" "guard_env on this host (a Linux or LinuxKPI module is loaded) fails: $_l"
else
	expect 0 "$_s" "guard_env on this host (no Linux module) passes: $_l"
fi

