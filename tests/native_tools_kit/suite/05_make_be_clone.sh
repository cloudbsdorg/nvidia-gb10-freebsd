#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 5 of 8: make be clone
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

	mkclone() {
		rm -rf "$1"; mkdir -p "$1/etc/rc.conf.d" "$1/boot/modules" "$1/boot/kernel" "$1/sbin" "$1/usr/local/etc/rc.d"
		printf 'hostname="t"\nlinux_enable="YES"\nkld_list="filemon amdgpu /boot/kernel/linux64.ko"\nother_testboot_enable="YES"\ndrm_ready_enable="YES"\ndrm_ready_modules="amdgpu"\ndrm_named_enable="YES"\ncloudbsd_hwprobe_enable="YES"\n' > "$1/etc/rc.conf"
		printf 'zfs_load="YES"\n' > "$1/boot/loader.conf"
		printf '#!/bin/sh\nexit 0\n' > "$1/sbin/shutdown"; chmod 0755 "$1/sbin/shutdown"
		mkdir -p "$1/usr/local/bin"; printf '#!/bin/sh\n' > "$1/usr/local/bin/python3"; chmod 0755 "$1/usr/local/bin/python3"
		# the users of the clone: the owner of the run directory must be one of them (the one-shot gives the run to
		# it with chown(8)), and the one the tests name
		# the home directories are the one FreeBSD gives system users: no home of a person, so no personal path
		printf 'root:*:0:0:root:/root:/bin/sh\n%s:*:%s:%s:%s:/nonexistent:/bin/sh\nkitowner:*:1002:1002:kitowner:/nonexistent:/bin/sh\n' \
		    "$(id -un)" "$(id -u)" "$(id -g)" "$(id -un)" > "$1/etc/master.passwd"
		# the two services of the base BE that load a driver by themselves: drm_ready through its required_modules
		# entry, the hwprobe through the probe it runs
		cat > "$1/usr/local/etc/rc.d/drm_ready" <<'EOF'
#!/bin/sh
# PROVIDE: drm_ready
# REQUIRE: kld
name="drm_ready"
rcvar="drm_ready_enable"
start_precmd="drm_ready_wait"
start_cmd=":"
stop_cmd=":"
load_rc_config $name
required_modules="${drm_ready_modules:-amdgpu}"
run_rc_command "$1"
EOF
		# the same, with the rcvar built from the name of the script: the common ports idiom
		cat > "$1/usr/local/etc/rc.d/drm_named" <<'EOF'
#!/bin/sh
# PROVIDE: drm_named
name="drm_named"
rcvar="${name}_enable"
load_rc_config $name
required_modules="amdgpu"
run_rc_command "$1"
EOF
		cat > "$1/usr/local/etc/rc.d/cloudbsd_hwprobe" <<'EOF'
#!/bin/sh
# PROVIDE: cloudbsd_hwprobe
name="cloudbsd_hwprobe"
rcvar="cloudbsd_hwprobe_enable"
start_cmd="cloudbsd_hwprobe_start"
stop_cmd=":"
: "${cloudbsd_hwprobe_enable:="NO"}"
: "${cloudbsd_hwprobe_command:="apply"}"
load_rc_config $name
run_rc_command "$1"
EOF
		chmod 0755 "$1/usr/local/etc/rc.d/drm_ready" "$1/usr/local/etc/rc.d/drm_named" "$1/usr/local/etc/rc.d/cloudbsd_hwprobe"
	}
	cat > "$T/bectl" <<EOF
#!/bin/sh
echo "bectl \$*" >> "$T/bectl.log"
case \$1 in list) printf 'cloudbsd-rx7600\tNR\nnvidia-native-tools-test-20990101-1\t-\n' ;; esac
exit 0
EOF
	chmod 0755 "$T/bectl"
	UVMKO=${NVNT_UVM_KO:-}
	DRMKO=${NVNT_DRM_KO:-}
	if [ -n "$UVMKO" ]; then UVM_WANT=needs-linux; else UVM_WANT=not-available; fi
	if [ -n "$DRMKO" ]; then PRIME_WANT=needs-linuxkpi; else PRIME_WANT=not-available; fi
	MB() {
		[ -z "$UVMKO" ] || set -- -u "$UVMKO" "$@"
		[ -z "$DRMKO" ] || set -- -d "$DRMKO" "$@"
		# DOAS_USER and SUDO_USER are unset: the owner of the run directory is then the owner of the copy-out
		# parent, which is what the test checks
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$@"
	}
	for _opt in u d; do
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-$_opt/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -$_opt "$T/missing-$_opt.ko" > "$T/missing-$_opt.out" 2>&1
		expect 2 $? "make-be.sh -$_opt: a missing control module is a usage error"
		grep -q "control module $T/missing-$_opt.ko is missing or unreadable" "$T/missing-$_opt.out" && ok "make-be.sh -$_opt: the usage error names the missing control" || no "make-be.sh -$_opt: $(cat "$T/missing-$_opt.out")"
	done
	# a probe timeout of zero is no deadline at all (timeout's duration zero means no limit), and a probe
	# with no limit is the hang the deadline was made to stop: it is refused here, not written to rc.conf.d
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -T 0 > "$T/missing-t.out" 2>&1
	expect 2 $? "make-be.sh -T 0: a probe timeout of zero is a usage error"
	grep -q -- "-T must be more than zero seconds" "$T/missing-t.out" && ok "make-be.sh -T 0: the usage error says why" || no "make-be.sh -T 0: $(cat "$T/missing-t.out")"
	# a number with a leading zero is refused by every numeric option, before the value is written to rc.conf.d: the
	# shell's arithmetic reads "08" as an octal constant, "08" is not a valid one, and the arithmetic then ends the
	# shell of the one-shot (and with it the return to the safe boot environment); "010" is a valid octal constant but
	# the wrong number (10 written as octal is 8).  A value the kit writes must be a number the kit can use.  Every
	# option is tried with all three forms, so a check that refuses "08" but lets "010" through is caught.  "00" is
	# tried as well: it is a leading zero, and the zero itself is not a number of seconds.  Every refusal says what the
	# value must be ("a decimal number ... without a leading zero"), so that the operator does not fix the leading zero
	# and meet the next rule.
	for _o in "-T 08" "-T 09" "-T 010" "-T 00" "-V 08" "-V 09" "-V 010" "-V 00" "-R 08" "-R 09" "-R 010" "-R 00" \
	    "-c 08" "-c 09" "-c 010" "-c 00" "-C 08" "-C 09" "-C 010" "-C 00" "-n 08" "-n 09" "-n 010" "-n 00"; do
		_opt=${_o%% *}; _val=${_o##* }
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$_opt" "$_val" > "$T/missing-lz.out" 2>&1
		expect 2 $? "make-be.sh $_o: a number with a leading zero is a usage error"
		grep -q -- "without a leading zero" "$T/missing-lz.out" && grep -q -- "decimal number" "$T/missing-lz.out" && ok "make-be.sh $_o: the usage error says why and what the value must be" || no "make-be.sh $_o: $(cat "$T/missing-lz.out")"
	done
	# the compute capability is two numbers: a leading zero in either part is refused ("08.1" is not the capability
	# 8.1), and a part that is a plain zero is a number and is not refused ("0.9" and "1.0" are capabilities)
	for _o in "-S 08.1" "-S 1.08" "-S 010.1" "-S 1.010"; do
		_opt=${_o%% *}; _val=${_o##* }
		env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/missing-t/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" "$_opt" "$_val" > "$T/missing-lz.out" 2>&1
		expect 2 $? "make-be.sh $_o: a part with a leading zero is a usage error"
		grep -q -- "without a leading zero" "$T/missing-lz.out" && ok "make-be.sh $_o: the usage error says why" || no "make-be.sh $_o: $(cat "$T/missing-lz.out")"
	done
	mkclone "$T/clone-sm/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-sm/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" -S 0.9 > "$T/mb-sm.out" 2>&1
	expect 0 $? "make-be.sh: a compute capability of 0.9 is accepted (a part that is a plain zero is a number)"
	grep -q '^nvidia_native_tools_testboot_sm="0.9"$' "$T/clone-sm/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null && ok "make-be.sh: the compute capability 0.9 is written to rc.conf.d" || no "make-be.sh: the compute capability 0.9 was not written: $(cat "$T/mb-sm.out")"
	# a refused value never reaches a rc.conf.d: the tool stops at the option, before it writes anything.  The run is
	# against a real clone with every argument a good run has (the -S 0.9 run above is the positive control: it writes
	# the file), so a refusal that moved after the write would leave the file behind and fail here; a missing mount
	# would fail the run for another reason and prove nothing.
	_lzbad=
	for _o in "-T 08" "-V 08" "-R 08" "-c 08" "-C 08" "-n 08" "-S 08.1" "-T 010" "-T 00"; do
		_opt=${_o%% *}; _val=${_o##* }
		mkclone "$T/clone-lz/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-lz/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" "$_opt" "$_val" > "$T/mb-lz.out" 2>&1
		[ $? = 2 ] && grep -q -- "without a leading zero" "$T/mb-lz.out" && [ ! -e "$T/clone-lz/root/etc/rc.conf.d/nvidia_native_tools_testboot" ] || _lzbad="$_lzbad [$_o]"
	done
	# the positive control of each option whose plain value is usable on its own: the same run with the zero taken off
	# is accepted and writes the file, so the refusal above is the leading-zero check and not some other usage error
	for _o in "-T 8" "-c 8" "-C 8" "-n 8"; do
		_opt=${_o%% *}; _val=${_o##* }
		mkclone "$T/clone-lz/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-lz/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" "$_opt" "$_val" > "$T/mb-lz.out" 2>&1
		[ $? = 0 ] && [ -e "$T/clone-lz/root/etc/rc.conf.d/nvidia_native_tools_testboot" ] || _lzbad="$_lzbad [control $_o: $(head -c 200 "$T/mb-lz.out")]"
	done
	[ -z "$_lzbad" ] && ok "make-be.sh: a number with a leading zero never reaches rc.conf.d (a real clone, a good run's arguments)" || no "make-be.sh: a number with a leading zero was written to rc.conf.d or the run did not stop at the option:$_lzbad"
	mkclone "$T/clone/root"
	MB -D 20990102 -m "$STAGE" -o "$WORK/logs/native-tools-testboot" > "$T/mb.out" 2>&1; expect 0 $? "make-be.sh builds the fake clone"
	R=$T/clone/root
	# G6: the clone's marker names the one-shot BE, is read-only, and is checked by check-be.sh.
	_marker=$R/usr/local/etc/nvidia_native_tools_testboot.marker
	[ "$(cat "$_marker" 2> /dev/null)" = nvidia-native-tools-test-20990102-1 ] && [ "$(stat -f %Lp "$_marker" 2> /dev/null)" = 444 ] \
	    && ok "G6 make-be.sh writes the BE marker with mode 0444" || no "G6 make-be.sh marker is '$(cat "$_marker" 2> /dev/null)', mode $(stat -f %Lp "$_marker" 2> /dev/null)"
	[ "$(sysrc -f "$R/etc/rc.conf" -n linux_enable)" = NO ] && ok "make-be.sh: linux_enable is NO" || no "make-be.sh: linux_enable is $(sysrc -f "$R/etc/rc.conf" -n linux_enable)"
	[ "$(sysrc -f "$R/etc/rc.conf" -n kld_list)" = filemon ] && ok "make-be.sh: amdgpu and linux64 are stripped from kld_list" || no "make-be.sh: kld_list is $(sysrc -f "$R/etc/rc.conf" -n kld_list)"
	sysrc -f "$R/etc/rc.conf" -n devmatch_blocklist | grep -q 'amdgpu .*linuxkpi' && ok "make-be.sh: devmatch_blocklist is set in rc.conf" || no "make-be.sh: no devmatch_blocklist in rc.conf"
	grep -q '^devmatch_blocklist=".*amdgpu' "$R/boot/loader.conf" && ok "make-be.sh: devmatch_blocklist kenv in loader.conf" || no "make-be.sh: no devmatch_blocklist kenv"
	# A module of the clone that depends on the Linux layer must be blocked: devmatch loads a driver of its own when
	# it sees the device of it (Track #2437: a Wi-Fi card in the host brought if_rtw89.ko, which pulled in
	# linuxkpi_wlan.ko).  The stub of kldxref reads the name of the file it is given.
	mkdir -p "$T/blkstub"
	cat > "$T/blkstub/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n' "${_n%.ko}"
	case $_n in
	if_rtw89.ko) printf '    depends on kernel.\n    depends on linuxkpi_wlan.1\n' ;;
	nvidia_linux.ko) printf '    depends on kernel.\n    depends on linux64elf.1\n' ;;
	*) printf '    depends on kernel.\n' ;;
	esac
done
EOF
	chmod 0755 "$T/blkstub/kldxref"
	mkclone "$T/clone-blk/root"
	: > "$T/clone-blk/root/boot/modules/if_rtw89.ko"
	printf 'devmatch_blocklist="basewifi"\n' >> "$T/clone-blk/root/etc/rc.conf"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-blk/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/blkstub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990121 -m "$STAGE" > "$T/mb-blk.out" 2>&1
	expect 0 $? "make-be.sh builds the fake clone with a module that depends on the Linux layer"
	_RB=$T/clone-blk/root
	_blkv=$(sysrc -f "$_RB/etc/rc.conf" -n devmatch_blocklist 2> /dev/null)
	case "$_blkv" in *if_rtw89*) ok "make-be.sh: the module that depends on the Linux layer is blocked" ;; *) no "make-be.sh: if_rtw89 is not in the blocklist: '$_blkv'" ;; esac
	case "$_blkv" in *basewifi*) ok "make-be.sh: the blocklist entry of the base is kept" ;; *) no "make-be.sh: the blocklist entry of the base is gone: '$_blkv'" ;; esac
	# the blocklist of this clone is the list of the kit, the entry of the base and the discovered module, and nothing else
	_blkkit=$(sysrc -f "$R/etc/rc.conf" -n devmatch_blocklist 2> /dev/null)
	printf '%s\n' $_blkkit basewifi if_rtw89 | tr ' ' '\n' | sort -u > "$T/blkexpect"
	printf '%s\n' $_blkv | tr ' ' '\n' | sort -u > "$T/blkgot"
	cmp -s "$T/blkexpect" "$T/blkgot" && ok "make-be.sh: the blocklist is the list of the kit, the entry of the base and the discovered module" || no "make-be.sh: the blocklist is not that list: $(tr '\n' ' ' < "$T/blkgot")"
	grep -q '^blocked if_rtw89' "$T/mb-blk.out" && ok "make-be.sh: the blocked module is printed" || no "make-be.sh: the blocked module is not printed: $(grep -c '^blocked' "$T/mb-blk.out") blocked lines"
	grep -q '^devmatch_blocklist=".*if_rtw89' "$_RB/boot/loader.conf" && ok "make-be.sh: the loader.conf kenv names the blocked module" || no "make-be.sh: the loader.conf kenv does not name if_rtw89"
	# make-be.sh -K reads the paths of the NVK build one per line: a file named "*" is that file, never a glob
	# that expands against the working directory (every file of $T would be listed and installed)
	mknvk "$T/nvkglob"; cp /bin/sh "$T/nvkglob/*"; chmod u+w "$T/nvkglob/*"
	printf 'SHA256 (*) = %s\n' "$(sha256 -q "$T/nvkglob/*")" >> "$T/nvkglob/SHA256.txt"
	mkclone "$T/clone-nvk/root"
	( cd "$T" && env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-nvk/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990122 -m "$STAGE" -K "$T/nvkglob" > "$T/mb-nvk.out" 2>&1 )
	expect 0 $? "make-be.sh -K builds the fake clone with a staged NVK build that has a file named *"
	[ "$(grep -c '^native nvk/' "$T/mb-nvk.out")" = 5 ] && grep -q '^native nvk/\*: checked against' "$T/mb-nvk.out" && ok "make-be.sh -K: the five files of the list are checked, the one named * as itself" || no "make-be.sh -K: the checked files are: $(grep '^native nvk/' "$T/mb-nvk.out" | head -8 | tr '\n' ';')"
	[ -f "$T/clone-nvk/root/boot/modules.nvnative-test/nvk/*" ] && [ "$(find "$T/clone-nvk/root/boot/modules.nvnative-test/nvk" -type f | wc -l | tr -d ' ')" = 6 ] && ok "make-be.sh -K: the clone holds the five files, the one named *, and the list" || no "make-be.sh -K: the clone holds $(find "$T/clone-nvk/root/boot/modules.nvnative-test/nvk" -type f 2> /dev/null | wc -l) files"
	# the modules of the kit are never blocked: the kit loads its own nvidia.ko and refuses every other one
	mkdir -p "$T/blkmods"; : > "$T/blkmods/if_rtw89.ko"; : > "$T/blkmods/nvidia_linux.ko"
	_lkm=$( ( PATH="$T/blkstub:$PATH"; export PATH; guard_linux_modules "$T/blkscr" "$T/blkmods" ) )
	case "$_lkm" in *if_rtw89*) ok "guard_linux_modules: the module that depends on the Linux layer is named" ;; *) no "guard_linux_modules: if_rtw89 is not named: '$_lkm'" ;; esac
	case "$_lkm" in *nvidia*) no "guard_linux_modules: an nvidia module is named: '$_lkm'" ;; *) ok "guard_linux_modules: no nvidia module is named" ;; esac
	# check-be.sh: the blocked module of the clone passes, and it is a FAIL that names it when it is not blocked
	env TMPDIR="$T" NVNT_TEST_PATH="$T/blkstub" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_RB" -U -s "$SHAFILE" > "$T/cb-blk.out" 2>&1
	grep -q '^ok   rc.conf: devmatch_blocklist names every module that depends on the Linux layer' "$T/cb-blk.out" && ok "check-be.sh: the module of the clone that depends on the Linux layer and is blocked passes the blocklist check" || no "check-be.sh: the blocklist check of the clone did not pass: $(grep -c '^FAIL' "$T/cb-blk.out") FAIL lines"
	_cbf2=$(grep '^FAIL' "$T/cb-blk.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf2" ] && ok "check-be.sh: the clone whose module that depends on the Linux layer is blocked passes every check but the commit comparison" || no "check-be.sh on the clone with the blocked module: $_cbf2"
	_blkv2=$(sysrc -f "$_RB/etc/rc.conf" -n devmatch_blocklist 2> /dev/null | tr ' ' '\n' | grep -v '^if_rtw89$' | tr '\n' ' ')
	sysrc -f "$_RB/etc/rc.conf" devmatch_blocklist="${_blkv2% }" > /dev/null 2>&1
	env TMPDIR="$T" NVNT_TEST_PATH="$T/blkstub" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$_RB" -U -s "$SHAFILE" > "$T/cb-blkmiss.out" 2>&1
	grep -q '^FAIL rc.conf: devmatch_blocklist does not name if_rtw89' "$T/cb-blkmiss.out" && ok "check-be.sh: a module that depends on the Linux layer and is not blocked is a FAIL that names it" || no "check-be.sh: the module that is not blocked is not reported: $(grep '^FAIL' "$T/cb-blkmiss.out" | head -3 | tr '\n' ' ')"
	grep -q '^other_testboot_enable="NO"' "$R/etc/rc.conf" && ok "make-be.sh: another kit is turned off" || no "make-be.sh: the other kit is still on"
	# an enabled rc.d service that loads a forbidden module by itself must be turned off in the clone
	[ "$(sysrc -f "$R/etc/rc.conf" -n drm_ready_enable)" = NO ] && ok "make-be.sh: the service whose required_modules loads amdgpu is turned off" || no "make-be.sh: drm_ready_enable is $(sysrc -f "$R/etc/rc.conf" -n drm_ready_enable)"
	grep -q '^disabled drm_ready: loads amdgpu' "$T/mb.out" && ok "make-be.sh: the disabled service and the module it loads are printed" || no "make-be.sh: the disabled service is not printed: $(grep -c disabled "$T/mb.out") disabled lines"
	[ "$(sysrc -f "$R/etc/rc.conf" -n drm_named_enable)" = NO ] && ok "make-be.sh: the service whose rcvar is built from its name is turned off" || no "make-be.sh: drm_named_enable is $(sysrc -f "$R/etc/rc.conf" -n drm_named_enable)"
	grep -q '^disabled drm_named: loads amdgpu' "$T/mb.out" && ok "make-be.sh: the service with rcvar=\${name}_enable is disabled and printed" || no "make-be.sh: the service with rcvar=\${name}_enable is not printed: $(grep '^disabled' "$T/mb.out")"
	[ "$(sysrc -f "$R/etc/rc.conf" -n cloudbsd_hwprobe_command)" = probe ] && ok "make-be.sh: the hwprobe service gets the command probe (it loads no KMS driver)" || no "make-be.sh: cloudbsd_hwprobe_command is $(sysrc -f "$R/etc/rc.conf" -n cloudbsd_hwprobe_command)"
	grep -q '^cloudbsd_hwprobe: command=probe' "$T/mb.out" && ok "make-be.sh: the hwprobe command is printed" || no "make-be.sh: the hwprobe command is not printed"
	_own=$(sed -n 's/^nvidia_native_tools_testboot_owner="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ -n "$_own" ] && ok "make-be.sh: the owner of the run directory is recorded ($_own)" || no "make-be.sh: no owner of the run directory is recorded"
	[ "$_own" = "$(stat -f %Su "$WORK/logs" 2> /dev/null)" ] && ok "make-be.sh: the recorded owner is the owner of the copy-out parent ($_own)" || no "make-be.sh: the recorded owner is '$_own', the copy-out parent is owned by $(stat -f %Su "$WORK/logs" 2> /dev/null)"
	# the two channel knobs of the one-shot, with their defaults
	_cst=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cst" = 100000 ] && ok "make-be.sh: the channel stress count is written to rc.conf.d ($_cst)" || no "make-be.sh: the channel stress count is '${_cst:-unset}', wanted 100000"
	_css=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress_seconds="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_css" = 300 ] && ok "make-be.sh: the channel stress seconds are written to rc.conf.d ($_css)" || no "make-be.sh: the channel stress seconds are '${_css:-unset}', wanted 300"
	_cpt=$(sed -n 's/^nvidia_native_tools_testboot_probe_timeout="\(.*\)"$/\1/p' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cpt" = 120 ] && ok "make-be.sh: the probe timeout is written to rc.conf.d ($_cpt)" || no "make-be.sh: the probe timeout is '${_cpt:-unset}', wanted 120"
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do
		cmp -s "$STAGE/$_f" "$R/boot/modules.nvnative-test/$_f" && ok "make-be.sh: $_f is installed" || no "make-be.sh: $_f is not installed"
	done
	[ "$(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/uvm-ioctl-suite" 2> /dev/null)" = "$UVM_WANT" ] && ok "make-be.sh: the uvm row is $UVM_WANT" || no "make-be.sh: the uvm row is $(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/uvm-ioctl-suite" 2> /dev/null), wanted $UVM_WANT"
	[ "$(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null)" = "$PRIME_WANT" ] && ok "make-be.sh: the PRIME row is $PRIME_WANT" || no "make-be.sh: the PRIME row is $(head -1 "$R/usr/local/share/nvidia-native-tools-test/static-rows/prime-import" 2> /dev/null), wanted $PRIME_WANT"
	# Synthetic controls always cover classification, without depending on a historical module or a personal dataset.
	: > "$T/synthetic-uvm.ko"; : > "$T/synthetic-drm.ko"; mkdir -p "$T/classify-stub"
	cat > "$T/classify-stub/kldxref" <<'EOF'
#!/bin/sh
for _d do :; done
for _k in "$_d"/*; do
	_n=${_k##*/}; printf '  module %s\n' "${_n%.ko}"
	case $_n in
	synthetic-uvm.ko) printf '    depends on kernel.\n    depends on linux64elf.\n' ;;
	synthetic-drm.ko) printf '    depends on kernel.\n    depends on linuxkpi.\n' ;;
	*) printf '    depends on kernel.\n' ;;
	esac
done
EOF
	cat > "$T/classify-stub/nm" <<'EOF'
#!/bin/sh
for _k do :; done
case ${_k##*/} in
synthetic-uvm.ko) printf '                 U linux_uvm_synthetic\n' ;;
synthetic-drm.ko) printf '                 U linuxkpi_drm_synthetic\n' ;;
*) printf '                 U printf\n' ;;
esac
EOF
	chmod 0755 "$T/classify-stub/kldxref" "$T/classify-stub/nm"
	mkclone "$T/clone-synthetic/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-synthetic/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/classify-stub" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -u "$T/synthetic-uvm.ko" -d "$T/synthetic-drm.ko" -D 20990106 -m "$STAGE" -s "$SHAFILE" -o "$WORK/logs/native-tools-testboot" > "$T/mb-synthetic.out" 2>&1
	expect 0 $? "make-be.sh classifies synthetic controls with stubbed kldxref and nm"
	_sr=$T/clone-synthetic/root/usr/local/share/nvidia-native-tools-test/static-rows
	[ "$(head -1 "$_sr/uvm-ioctl-suite" 2> /dev/null)" = needs-linux ] && grep -q 'linux64elf' "$_sr/uvm-ioctl-suite" && ok "make-be.sh: a Linux dependency makes the uvm row needs-linux" || no "make-be.sh: the synthetic uvm row is $(head -2 "$_sr/uvm-ioctl-suite" 2> /dev/null)"
	[ "$(head -1 "$_sr/prime-import" 2> /dev/null)" = needs-linuxkpi ] && grep -q 'linuxkpi_drm_synthetic' "$_sr/prime-import" && ok "make-be.sh: a LinuxKPI importer makes the PRIME row needs-linuxkpi" || no "make-be.sh: the synthetic PRIME row is $(head -2 "$_sr/prime-import" 2> /dev/null)"
	grep -q 'bectl activate' "$T/bectl.log" && no "make-be.sh armed the boot without --activate" || ok "make-be.sh does not arm without --activate"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb.out" 2>&1
	# the commit comparisons (the version file, the files of the commit, the VENDOR pins read from the commit) cannot
	# pass for a work tree installed with NVNT_NO_GIT_CHECK; every other check must
	_cbf=$(grep '^FAIL' "$T/cb.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf" ] && ok "check-be.sh: every check but the commit comparison passes on the fake clone ($(grep -c '^ok' "$T/cb.out") ok)" || no "check-be.sh on the fake clone: $_cbf"
	# the clone holds eight staged files: the hash list counts eight and the probes are two of them
	grep -q '^ok   the list holds eight entries' "$T/cb.out" && ok "check-be.sh: the hash list of the clone holds eight entries" || no "check-be.sh: the list of the clone does not hold eight entries: $(grep 'entries' "$T/cb.out")"
	grep -q '^ok   mem_probe is ' "$T/cb.out" && ok "check-be.sh: mem_probe is checked in the clone" || no "check-be.sh: mem_probe is not checked in the clone: $(grep 'mem_probe' "$T/cb.out")"
	grep -q '^ok   chan_probe is ' "$T/cb.out" && ok "check-be.sh: chan_probe is checked in the clone" || no "check-be.sh: chan_probe is not checked in the clone: $(grep 'chan_probe' "$T/cb.out")"
	grep -q '^ok   launch_probe is ' "$T/cb.out" && ok "check-be.sh: launch_probe is checked in the clone" || no "check-be.sh: launch_probe is not checked in the clone: $(grep 'launch_probe' "$T/cb.out")"
	# the staged NVK build (make-be.sh -K): check-be.sh accepts nvk/ only when it is exactly its hash list
	_NV=$R/boot/modules.nvnative-test/nvk
	nvkbe() {	# nvkbe <out name>: check-be.sh on the clone; the FAIL lines land in $T/<name>.out
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/$1.out" 2>&1
	}
	nvkother() {	# nvkother <name>: the FAIL lines of a run that are not the comparison with a commit (a work tree clone has none)
		grep '^FAIL' "$T/$1.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin'
	}
	nvkfail() {	# nvkfail <name> <pattern> <text>: the run FAILs on the pattern
		nvkbe "$1"
		_nf=$(nvkother "$1")
		if printf '%s\n' "$_nf" | grep -q "$2"; then ok "check-be.sh: $3"; else no "check-be.sh: $3 (FAIL lines: $_nf)"; fi
	}
	nvkmk() {	# a good nvk/ in the clone, as make-be.sh -K installs it
		rm -rf "$_NV"; mknvk "$_NV"
		chmod 0555 "$_NV"/lib/* "$_NV"/bin/*; chmod 0444 "$_NV/SHA256.txt"; chmod 0755 "$_NV" "$_NV/lib" "$_NV/bin"
	}
	nvkmk
	nvkbe cb-nvk
	_nf=$(nvkother cb-nvk)
	[ -z "$_nf" ] && grep -q '^ok   nvk/ holds the files of its list' "$T/cb-nvk.out" && grep -q '^ok   nvk/: the files are 0555' "$T/cb-nvk.out" && ok "check-be.sh: a good nvk/ passes (every other check unchanged)" || no "check-be.sh: a good nvk/ is not accepted: $_nf"
	nvkmk; printf 'x' >> "$_NV/bin/nvk-nvrm-probe" 2> /dev/null || { chmod u+w "$_NV/bin/nvk-nvrm-probe"; printf 'x' >> "$_NV/bin/nvk-nvrm-probe"; chmod 0555 "$_NV/bin/nvk-nvrm-probe"; }
	nvkfail cb-nvk-hash 'FAIL nvk/: .*differs from the list' "an nvk file that differs from its hash is a FAIL"
	nvkmk; : > "$_NV/extra"; chmod 0555 "$_NV/extra"
	nvkfail cb-nvk-extra 'FAIL nvk/ does not hold exactly.*extra' "an extra file in nvk/ is a FAIL"
	nvkmk; rm "$_NV/bin/nvk-nvrm-probe"
	nvkfail cb-nvk-missing 'FAIL nvk/: missing' "a listed file missing from nvk/ is a FAIL"
	nvkmk; chmod 0755 "$_NV/lib/libnvrm.so.1"
	nvkfail cb-nvk-mode 'FAIL nvk/: wrong mode.*libnvrm.so.1:mode-755' "an nvk file of mode 0755 is a FAIL"
	nvkmk; chmod 0644 "$_NV/SHA256.txt"
	nvkfail cb-nvk-listmode 'FAIL nvk/: wrong mode.*SHA256.txt:mode-644' "an nvk hash list of mode 0644 is a FAIL"
	nvkmk; ln -s libnvrm.so.1 "$_NV/lib/link"
	nvkfail cb-nvk-link 'FAIL nvk/ holds a symbolic link' "a symbolic link in nvk/ is a FAIL"
	nvkmk; rm "$_NV/lib/libnvrm.so.1"; ln -s /bin/sh "$_NV/lib/libnvrm.so.1"
	nvkfail cb-nvk-linkfile 'FAIL nvk/ holds a symbolic link' "a listed nvk file that is a symbolic link is a FAIL"
	nvkmk; chmod u+w "$_NV/lib/libnvrm.so.1"; cp "$T/echo-linux" "$_NV/lib/libnvrm.so.1"; chmod 0555 "$_NV/lib/libnvrm.so.1"
	sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$_NV/lib/libnvrm.so.1")|" "$_NV/SHA256.txt" > "$T/nvk-list"; chmod u+w "$_NV/SHA256.txt"; cat "$T/nvk-list" > "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-linuxelf "FAIL nvk/: .*brand 'Linux'" "a Linux-branded nvk file is a FAIL"
	nvkmk; cp /bin/sh "$_NV/lib/drm_helper.so"; chmod 0555 "$_NV/lib/drm_helper.so"; chmod u+w "$_NV/SHA256.txt"
	printf 'SHA256 (lib/drm_helper.so) = %s\n' "$(sha256 -q /bin/sh)" >> "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-forbid 'FAIL nvk/ holds a forbidden name: lib/drm_helper.so' "a drm-named nvk file is a FAIL even when it is listed"
	nvkmk; chmod 0777 "$_NV/bin"
	nvkfail cb-nvk-dirmode 'FAIL nvk/: wrong mode.*nvk/bin:mode-777' "an nvk directory of mode 0777 is a FAIL"
	nvkmk; mkdir "$_NV/junk"; chmod 0755 "$_NV/junk"
	nvkfail cb-nvk-extradir 'FAIL nvk/ does not hold exactly.*junk' "an extra directory in nvk/ is a FAIL"
	nvkmk; cp /bin/sh "$_NV/lib/a b.so"; chmod 0777 "$_NV/lib/a b.so"; chmod u+w "$_NV/SHA256.txt"
	printf 'SHA256 (lib/a b.so) = %s\n' "$(sha256 -q /bin/sh)" >> "$_NV/SHA256.txt"; chmod 0444 "$_NV/SHA256.txt"
	nvkfail cb-nvk-blank 'FAIL nvk/: .*a b.so:mode-777' "a listed nvk file with a blank in its name is checked for its mode"
	nvkmk
	if [ "$(id -u)" != 0 ]; then
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -s "$SHAFILE" > "$T/cb-nvk-owner.out" 2>&1
		grep -q '^FAIL nvk/: wrong mode or owner.*-uid-[1-9]' "$T/cb-nvk-owner.out" && ok "check-be.sh: without -U an nvk file that root does not own is a FAIL" || no "check-be.sh: no owner FAIL for nvk without -U: $(grep nvk "$T/cb-nvk-owner.out")"
	fi
	rm -rf "$_NV"; : > "$_NV"
	nvkfail cb-nvk-file 'FAIL other files are staged: nvk' "an nvk that is a plain file is an extra file"
	rm -f "$_NV"; ln -s /bin "$_NV"
	nvkfail cb-nvk-dirlink 'FAIL other files are staged: nvk' "an nvk that is a symbolic link is an extra file"
	rm -f "$_NV"
	nvkbe cb-nonvk
	! grep -q 'nvk' "$T/cb-nonvk.out" && ok "check-be.sh: without nvk/ no nvk check runs and none fails" || no "check-be.sh: nvk appears without an nvk/ dir: $(grep nvk "$T/cb-nonvk.out")"
	# a list of seven files is refused: the kit stages eight
	head -7 "$SHAFILE" > "$T/SHA256.seven"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$T/SHA256.seven" > "$T/cb-seven.out" 2>&1
	grep -q 'does not hold exactly eight SHA256 entries' "$T/cb-seven.out" && ok "check-be.sh: a hash list of seven files is refused" || no "check-be.sh: a hash list of seven files is not refused: $(grep 'entries' "$T/cb-seven.out")"
	# the native CUDA files of the stage (row cuda-native-launch): a stage that carries libcuda.so.1, cuda_launch_probe
	# and nvptx-compile (stand-ins: FreeBSD ELF copies of sh) is built into a clone, the clone is checked, and every
	# way the files can be wrong is refused
	CUDASTAGE=$T/stage-cuda
	mkcudastage() {	# mkcudastage <files>: the stage of the run plus these stand-ins and a hash list that counts them
		rm -rf "$CUDASTAGE"; mkdir -p "$CUDASTAGE"; cp "$STAGE"/* "$CUDASTAGE"/
		for _f in $1; do cp /bin/sh "$CUDASTAGE/$_f"; chmod 755 "$CUDASTAGE/$_f"; done
		cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
		for _f in $1; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$CUDASTAGE/$_f")" >> "$CUDASTAGE/SHA256.txt"; done
	}
	cudamb() {	# cudamb <name> <date>: make-be.sh on a fresh clone with the stage in CUDASTAGE
		_cn=$1; _cd=$2; shift 2
		mkclone "$T/$_cn/root"
		env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/$_cn/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D "$_cd" -m "$CUDASTAGE" -s "$CUDASTAGE/SHA256.txt" "$@" > "$T/$_cn.out" 2>&1
	}
	cudacb() {	# cudacb <name> [list]: check-be.sh on that clone
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$T/$1/root" -U -s "${2:-$CUDASTAGE/SHA256.txt}" > "$T/$1-cb.out" 2>&1
	}
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	cudamb clone-cuda 20990131
	expect 0 $? "make-be.sh builds the fake clone with the three native CUDA launch files"
	_cm=$T/clone-cuda/root/boot/modules.nvnative-test
	for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do
		cmp -s "$CUDASTAGE/$_f" "$_cm/$_f" && ok "make-be.sh: $_f is installed" || no "make-be.sh: $_f is not installed"
	done
	[ "$(stat -f %Lp "$_cm/nvptx-compile")" = 555 ] && [ "$(stat -f %Lp "$_cm/cuda_launch_probe")" = 555 ] && [ "$(stat -f %Lp "$_cm/libcuda.so.1")" = 444 ] && ok "make-be.sh: the compiler and the probe are 0555, the library 0444" || no "make-be.sh: the modes of the native CUDA files are not 0555, 0555 and 0444"
	cudacb clone-cuda
	_cbf=$(grep '^FAIL' "$T/clone-cuda-cb.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin')
	[ -z "$_cbf" ] && ok "check-be.sh: a clone with the native CUDA launch files passes every check but the comparison with the kit version" || no "check-be.sh on the CUDA clone: $_cbf"
	grep -q '^ok   the list holds 11 entries (eight and the optional files: libcuda.so.1 cuda_launch_probe nvptx-compile)' "$T/clone-cuda-cb.out" && ok "check-be.sh: the list holds the eight and the three native CUDA entries" || no "check-be.sh: the entry count of the CUDA clone: $(grep 'entries' "$T/clone-cuda-cb.out")"
	grep -q '^ok   the native CUDA launch files are all staged or none is' "$T/clone-cuda-cb.out" && ok "check-be.sh: the three launch files are all there" || no "check-be.sh: the launch files check: $(grep 'launch files' "$T/clone-cuda-cb.out")"
	grep -q '^ok   .*nvptx-compile is a FreeBSD-branded ELF' "$T/clone-cuda-cb.out" && ok "check-be.sh: nvptx-compile is checked as a FreeBSD-branded ELF" || no "check-be.sh: nvptx-compile is not checked as an ELF"
	# check-be.sh refuses: a launch file taken out of the clone, a list that does not count the files, a compiler that is not its hash
	grep -v 'nvptx-compile' "$CUDASTAGE/SHA256.txt" > "$T/SHA256.cuda-short"
	mv "$_cm/nvptx-compile" "$T/nvptx-compile.away"
	cudacb clone-cuda "$T/SHA256.cuda-short"
	grep -q '^FAIL the native CUDA launch files are staged in part: missing nvptx-compile' "$T/clone-cuda-cb.out" && ok "check-be.sh: a clone with the compiler missing is a FAIL that names it" || no "check-be.sh: the partial CUDA clone is not refused: $(grep '^FAIL' "$T/clone-cuda-cb.out" | head -2)"
	mv "$T/nvptx-compile.away" "$_cm/nvptx-compile"
	cudacb clone-cuda "$T/SHA256.cuda-short"
	grep -q '^FAIL the list .* does not hold exactly 11 (eight and' "$T/clone-cuda-cb.out" && ok "check-be.sh: a list that does not count the staged CUDA files is refused" || no "check-be.sh: the uncounted CUDA files are not refused: $(grep 'entries' "$T/clone-cuda-cb.out")"
	chmod u+w "$_cm/nvptx-compile"; printf 'x' >> "$_cm/nvptx-compile"; chmod 555 "$_cm/nvptx-compile"
	cudacb clone-cuda
	grep -q '^FAIL nvptx-compile is [0-9a-f]*, the list says' "$T/clone-cuda-cb.out" && ok "check-be.sh: a compiler that is not its hash is a FAIL" || no "check-be.sh: a changed compiler is not refused: $(grep '^FAIL' "$T/clone-cuda-cb.out" | head -2)"
	# the memory-only stage (the library and cuda_mem_probe) is accepted and checked: it is the stage of the cuda-mem row
	mkcudastage 'libcuda.so.1 cuda_mem_probe'
	cudamb clone-cuda-mem 20990136
	expect 0 $? "make-be.sh builds the fake clone with the library and the memory probe only"
	cudacb clone-cuda-mem
	grep -q '^ok   the native CUDA launch files are all staged or none is' "$T/clone-cuda-mem-cb.out" && ok "check-be.sh: a memory-only clone is not a partial launch stage" || no "check-be.sh: the memory-only clone: $(grep 'launch files\|cuda_mem' "$T/clone-cuda-mem-cb.out")"
	mkcudastage 'cuda_mem_probe'
	cudamb clone-cuda-nolib 20990137
	expect 1 $? "make-be.sh refuses the memory probe without the library"
	grep -q 'carries cuda_mem_probe but not libcuda.so.1' "$T/clone-cuda-nolib.out" && ok "make-be.sh: the refusal of the memory probe without the library names both" || no "make-be.sh: the memory-probe refusal: $(tail -2 "$T/clone-cuda-nolib.out")"
	# make-be.sh refuses: a stage with the probe or the compiler and not all three, a list that does not count the
	# files, a hash that differs, a compiler that is a script
	mkcudastage 'libcuda.so.1 cuda_launch_probe'
	cudamb clone-cuda-part 20990132
	expect 1 $? "make-be.sh refuses a stage that carries the library and the probe but not the compiler"
	grep -q 'carries libcuda.so.1 cuda_launch_probe but not nvptx-compile: the row cuda-native-launch needs' "$T/clone-cuda-part.out" && ok "make-be.sh: the refusal of a partial stage names the file that is missing" || no "make-be.sh: the partial stage refusal: $(tail -2 "$T/clone-cuda-part.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
	cudamb clone-cuda-uncounted 20990133
	expect 1 $? "make-be.sh refuses a stage whose hash list does not count the CUDA files it carries"
	grep -q 'must hold exactly 11 SHA256 lines' "$T/clone-cuda-uncounted.out" && ok "make-be.sh: the refusal says how many lines the list must hold" || no "make-be.sh: the uncounted-list refusal: $(tail -2 "$T/clone-cuda-uncounted.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf 'x' >> "$CUDASTAGE/nvptx-compile"
	cudamb clone-cuda-hash 20990134
	expect 1 $? "make-be.sh refuses a staged compiler that is not the hash of the list"
	grep -q 'nvptx-compile differs from the list' "$T/clone-cuda-hash.out" && ok "make-be.sh: the refusal of a changed compiler names it" || no "make-be.sh: the changed-compiler refusal: $(tail -2 "$T/clone-cuda-hash.out")"
	mkcudastage 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf '#!/bin/sh\necho not an elf\n' > "$CUDASTAGE/nvptx-compile"; chmod 755 "$CUDASTAGE/nvptx-compile"
	cp "$SHAFILE" "$CUDASTAGE/SHA256.txt"
	for _f in libcuda.so.1 cuda_launch_probe nvptx-compile; do printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$CUDASTAGE/$_f")" >> "$CUDASTAGE/SHA256.txt"; done
	cudamb clone-cuda-script 20990135
	expect 1 $? "make-be.sh refuses a staged compiler that is a script and not a FreeBSD ELF"
	grep -q 'nvptx-compile is not an ELF file' "$T/clone-cuda-script.out" && ok "make-be.sh: the refusal of a script as the compiler says it is not an ELF" || no "make-be.sh: the script-compiler refusal: $(tail -2 "$T/clone-cuda-script.out")"
	# the clone with the service that loads amdgpu by itself enabled again: check-be.sh must refuse it, naming the
	# service and the module, and the fixed clone must pass
	sysrc -f "$R/etc/rc.conf" drm_ready_enable=YES > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-drm.out" 2>&1
	grep -q '^FAIL the rc.d service drm_ready (drm_ready_enable) is enabled and its required_modules loads amdgpu' "$T/cb-drm.out" \
	    && ok "check-be.sh: a clone with drm_ready enabled is a FAIL that names the service and the module" \
	    || no "check-be.sh: the clone with drm_ready enabled is not refused: $(grep '^FAIL' "$T/cb-drm.out" | head -3)"
	sysrc -f "$R/etc/rc.conf" drm_ready_enable=NO > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-drm-fixed.out" 2>&1
	_cbf2=$(grep '^FAIL' "$T/cb-drm-fixed.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf2" ] && ok "check-be.sh: the clone with drm_ready turned off passes" || no "check-be.sh on the fixed clone: $_cbf2"
	# the hwprobe service loads the KMS driver of the card it finds, unless its command is probe
	sysrc -f "$R/etc/rc.conf" cloudbsd_hwprobe_command=apply > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-hp.out" 2>&1
	grep -q '^FAIL cloudbsd_hwprobe is enabled with command' "$T/cb-hp.out" \
	    && ok "check-be.sh: an enabled cloudbsd_hwprobe without the command probe is a FAIL" \
	    || no "check-be.sh: the clone with the hwprobe command apply is not refused: $(grep '^FAIL' "$T/cb-hp.out" | head -3)"
	sysrc -f "$R/etc/rc.conf" cloudbsd_hwprobe_command=probe > /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-hp-fixed.out" 2>&1
	_cbf3=$(grep '^FAIL' "$T/cb-hp-fixed.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf3" ] && ok "check-be.sh: the clone with the hwprobe command probe passes" || no "check-be.sh on the clone with the hwprobe command probe: $_cbf3"
	# a service whose modules cannot be read is a FAIL: a service that is not read is a service that is not known
	cat > "$R/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/drm_unknown"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-unknown.out" 2>&1
	grep -q '^FAIL the rc.d service drm_unknown has a required_modules entry that could not be read' "$T/cb-unknown.out" \
	    && ok "check-be.sh: a service whose modules cannot be read is a FAIL" \
	    || no "check-be.sh: the service that cannot be read is not refused: $(grep '^FAIL' "$T/cb-unknown.out" | head -3)"
	rm -f "$R/usr/local/etc/rc.d/drm_unknown"
	# a service whose enable state cannot be read (its script has no rcvar) and whose modules are not forbidden is not
	# a FAIL: the base of a machine with /etc/rc.d/bluetooth must pass (Track #2437)
	cat > "$R/usr/local/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/bluetooth"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-bt.out" 2>&1
	_cbf4=$(grep '^FAIL' "$T/cb-bt.out" | grep -v 'differs from the one of commit' | grep -v 'the clone records' | grep -v 'does not equal its VENDOR pin' | grep -v "$ENV_FAIL_RE")
	[ -z "$_cbf4" ] && ok "check-be.sh: a clone with /etc/rc.d/bluetooth passes" || no "check-be.sh on the clone with bluetooth: $_cbf4"
	rm -f "$R/usr/local/etc/rc.d/bluetooth"
	# the same service with a forbidden module in its list is a FAIL: it cannot be turned off
	cat > "$R/usr/local/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
	chmod 0755 "$R/usr/local/etc/rc.d/bt_amd"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-btamd.out" 2>&1
	grep -q '^FAIL the rc.d service bt_amd has an enable state that cannot be read and its required_modules loads amdgpu' "$T/cb-btamd.out" \
	    && ok "check-be.sh: a service whose enable state cannot be read and whose modules are forbidden is a FAIL" \
	    || no "check-be.sh: the service whose enable state cannot be read is not refused: $(grep '^FAIL' "$T/cb-btamd.out" | head -3)"
	rm -f "$R/usr/local/etc/rc.d/bt_amd"
	# a devd rule that loads a driver by itself is a FAIL
	mkdir -p "$R/usr/local/etc/devd"
	cat > "$R/usr/local/etc/devd/cloudbsd-gpu-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/kldload -v /boot/kernel/amdgpu.ko";
};
EOF
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-devd.out" 2>&1
	grep -q '^FAIL the devd rule cloudbsd-gpu-hotplug.conf kldloads' "$T/cb-devd.out" \
	    && ok "check-be.sh: a devd rule that loads a driver by itself is a FAIL" \
	    || no "check-be.sh: the devd rule that loads a driver is not refused: $(grep '^FAIL' "$T/cb-devd.out" | head -3)"
	rm -rf "$R/usr/local/etc/devd"
	# a devd rule that starts a service which loads a driver by itself is a loader too: service X onestart runs the
	# service even when its rcvar is NO, so the rule is refused although the service itself is off in the clone
	mkdir -p "$R/usr/local/etc/devd"
	cat > "$R/usr/local/etc/devd/drm-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service drm_ready quietstart &";
};
EOF
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-devd2.out" 2>&1
	grep -q '^FAIL the devd rule drm-hotplug.conf starts drm_ready' "$T/cb-devd2.out" \
	    && ok "check-be.sh: a devd rule that starts a service which loads a driver is a FAIL" \
	    || no "check-be.sh: the devd rule that starts a driver-loading service is not refused: $(grep '^FAIL' "$T/cb-devd2.out" | head -3)"
	rm -rf "$R/usr/local/etc/devd"
	# the owner of the run directory must be a user of the boot environment
	sed -i.bak 's/^nvidia_native_tools_testboot_owner=.*/nvidia_native_tools_testboot_owner="nobodyhere"/' "$R/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-owner.out" 2>&1
	grep -q '^FAIL the owner of the run directory (nobodyhere) is not a user of this boot environment' "$T/cb-owner.out" \
	    && ok "check-be.sh: an owner that is not a user of the boot environment is a FAIL" \
	    || no "check-be.sh: the owner that is not a user of the boot environment is not refused: $(grep '^FAIL' "$T/cb-owner.out" | head -3)"
	mv "$R/etc/rc.conf.d/nvidia_native_tools_testboot.bak" "$R/etc/rc.conf.d/nvidia_native_tools_testboot"
	chmod u+w "$_marker"; printf 'wrong-be\n' > "$_marker"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-marker-mutant.out" 2>&1
	grep -q "^FAIL the marker holds 'wrong-be'" "$T/cb-marker-mutant.out" && ok "G6 control: a wrong marker is seen" || no "G6 control: check-be.sh did not reject the wrong marker"
	printf 'nvidia-native-tools-test-20990102-1\n' > "$_marker"; chmod 0444 "$_marker"
	# F1 control: an rc.conf.local that sets the shutdown override is refused by check-be.sh
	printf 'nvidia_native_tools_testboot_shutdown="/usr/bin/true"\n' > "$R/etc/rc.conf.local"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-ovr-mutant.out" 2>&1
	grep -q "^FAIL dead-man: an rc.conf file of the clone sets nvidia_native_tools_testboot_shutdown" "$T/cb-ovr-mutant.out" && ok "F1 control: a shutdown override in rc.conf.local is seen by check-be.sh" || no "F1 control: check-be.sh did not reject the shutdown override"
	rm -f "$R/etc/rc.conf.local"
	# G2 (fix 3): the shared detector file is used by BOTH check-be.sh and the host test; a blinded copy makes each miss a planted bare call
	_rcins=$R/usr/local/etc/rc.d/nvidia_native_tools_testboot
	if [ -f "$_rcins" ]; then
		cp "$_rcins" "$T/rc-installed.orig"; chmod u+w "$_rcins" "$R/usr/local/etc/rc.d" 2> /dev/null
		printf '%s\n' 'sh -c "shutdown -r now"' >> "$_rcins"
		env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-m6.out" 2>&1
		grep -q "^FAIL dead-man: the installed rc script contains a bare shutdown call" "$T/cb-m6.out" && ok "check-be.sh sees a planted sh -c shutdown call (shared detector)" || no "check-be.sh does not see a planted sh -c shutdown call"
		mkdir -p "$T/kit-blind/tests"; cp -R "$KIT" "$T/kit-blind/tests/native-tools-testboot"
		_kb=$T/kit-blind/tests/native-tools-testboot
		printf 'bare_shutdown_lines() {\n\treturn 0\n}\n' > "$_kb/bare-shutdown-check.sh"
		if cmp -s "$KIT/bare-shutdown-check.sh" "$_kb/bare-shutdown-check.sh"; then no "control: the blinded shared detector does not differ"; else
			env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$_kb/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-blind.out" 2>&1
			grep -q "^ok   dead-man: the installed rc script contains no bare shutdown call" "$T/cb-blind.out" && ok "control: a blinded shared detector makes check-be.sh miss the planted call (seen)" || no "control: check-be.sh still saw the call with a blinded shared detector: the file is not what it sources"
			( . "$_kb/bare-shutdown-check.sh"; [ -z "$(bare_shutdown_lines "$_rcins")" ] ) && ok "control: a blinded shared detector makes the host test miss the planted call (seen)" || no "control: the host test still sees the planted call with a blinded shared detector"
			[ -n "$(bare_shutdown_lines "$_rcins")" ] && ok "the real shared detector sees the same planted call in the host test" || no "the real shared detector misses the planted call in the host test"
		fi
		cp "$T/rc-installed.orig" "$_rcins"
	else
		no "G2 the installed rc script is not in the fake clone"
	fi
	for _f in gpu-detect.sh testboot-return; do
		_w=$(awk -v f="$_f" '$1 == "file" && $3 == f { on = 1; next } $1 == "file" { on = 0 } on && $1 == "sha256" { print $3; exit }' "$KIT/VENDOR")
		[ "$(sha256 -q "$KIT/$_f")" = "$_w" ] && ok "$_f of the work tree equals its VENDOR pin" || no "$_f of the work tree differs from its VENDOR pin"
	done
	# controls
	mkclone "$T/clone2/root"; printf 'linux_load="YES"\n' >> "$T/clone2/root/boot/loader.conf"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/make-be.sh" -D 20990102 -m "$STAGE" > "$T/mb2.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose loader.conf loads linux"
	# the copy-out parent is owned by root and nobody says who the user is: the run directory would be root-owned and
	# unreadable by the person who has to read it
	_bcl=$(wc -l < "$T/bectl.log" 2> /dev/null || echo 0)
	mkclone "$T/clone-owner/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990107 -m "$STAGE" -o /usr/local/etc/nvnt-testboot-owner > "$T/mb-owner.out" 2>&1
	expect 2 $? "make-be.sh refuses a copy-out whose parent is owned by root when nobody says who the user is"
	grep -q 'is root and neither DOAS_USER nor SUDO_USER is set' "$T/mb-owner.out" && ok "make-be.sh: the refusal of the root-owned copy-out parent says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner.out")"
	[ "$(wc -l < "$T/bectl.log" 2> /dev/null || echo 0)" = "$_bcl" ] && ok "make-be.sh: the refused run created no boot environment" || no "make-be.sh: the refused run still called bectl"
	# the channel knobs of the one-shot: -c and -C reach rc.conf.d
	mkclone "$T/clone-chan/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-chan/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990103 -m "$STAGE" -c 500 -C 10 > "$T/mb-chan.out" 2>&1
	expect 0 $? "make-be.sh builds the fake clone with the channel knobs"
	_cst=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress="\(.*\)"$/\1/p' "$T/clone-chan/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	_css=$(sed -n 's/^nvidia_native_tools_testboot_chan_stress_seconds="\(.*\)"$/\1/p' "$T/clone-chan/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_cst" = 500 ] && [ "$_css" = 10 ] && ok "make-be.sh: -c and -C reach rc.conf.d ($_cst releases, $_css seconds)" || no "make-be.sh: -c and -C wrote '$_cst' and '$_css' to rc.conf.d, wanted 500 and 10"
	# a later rc.conf file that enables the service again: make-be.sh cannot turn it off and must refuse the base
	mkclone "$T/clone-drmready/root"; printf 'drm_ready_enable="YES"\n' > "$T/clone-drmready/root/etc/rc.conf.local"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-drmready/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990109 -m "$STAGE" > "$T/mb-drmready.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose rc.conf.local enables a service that loads a forbidden module"
	grep -q 'is still enabled and its required_modules loads amdgpu' "$T/mb-drmready.out" && ok "make-be.sh: the refusal names the service and the module" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-drmready.out")"
	# with DOAS_USER the owner is the one doas names
	mkclone "$T/clone-owner2/root"
	env DOAS_USER=kitowner GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990108 -m "$STAGE" > "$T/mb-owner2.out" 2>&1
	expect 0 $? "make-be.sh builds the clone with the owner doas names"
	_o2=$(sed -n 's/^nvidia_native_tools_testboot_owner="\(.*\)"$/\1/p' "$T/clone-owner2/root/etc/rc.conf.d/nvidia_native_tools_testboot" 2> /dev/null)
	[ "$_o2" = kitowner ] && ok "make-be.sh: DOAS_USER is the recorded owner of the run directory" || no "make-be.sh: the recorded owner is '$_o2', DOAS_USER said kitowner: $(tail -2 "$T/mb-owner2.out")"
	# an owner name that starts with a dash would be read as an option by chown(8)
	mkclone "$T/clone-owner3/root"
	env DOAS_USER=-h GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990111 -m "$STAGE" > "$T/mb-owner3.out" 2>&1
	expect 2 $? "make-be.sh refuses an owner name that starts with a dash"
	grep -q 'starts with a dash' "$T/mb-owner3.out" && ok "make-be.sh: the refusal of a dash in the owner name says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner3.out")"
	# a number is not a user name, and 0 would bypass the root rule
	mkclone "$T/clone-owner4/root"
	env DOAS_USER=0 GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990112 -m "$STAGE" > "$T/mb-owner4.out" 2>&1
	expect 2 $? "make-be.sh refuses a number as the owner name"
	grep -q 'a number is not a user name' "$T/mb-owner4.out" && ok "make-be.sh: the refusal of a number as the owner says why" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner4.out")"
	# the owner must be a user of the boot environment: the one-shot gives the run to it with chown(8)
	mkclone "$T/clone-owner5/root"
	env DOAS_USER=nobodyhere GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner5/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990113 -m "$STAGE" > "$T/mb-owner5.out" 2>&1
	expect 1 $? "make-be.sh refuses an owner that is not a user of the boot environment"
	grep -q 'is not a user of this boot environment' "$T/mb-owner5.out" && ok "make-be.sh: the refusal of an unknown owner says why" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-owner5.out")"
	# a service whose modules cannot be read is refused, not ignored
	mkclone "$T/clone-unknown/root"
	cat > "$T/clone-unknown/root/usr/local/etc/rc.d/drm_unknown" <<'EOF'
#!/bin/sh
name="drm_unknown"
rcvar="drm_unknown_enable"
required_modules="${drm_unknown_modules}"
EOF
	chmod 0755 "$T/clone-unknown/root/usr/local/etc/rc.d/drm_unknown"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-unknown/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990114 -m "$STAGE" > "$T/mb-unknown.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a service whose required_modules cannot be read"
	grep -q 'drm_unknown has a required_modules entry that could not be read' "$T/mb-unknown.out" && ok "make-be.sh: the refusal names the service that cannot be read" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-unknown.out")"
	# a base with /etc/rc.d/bluetooth is not refused: its enable state cannot be read (the script has no rcvar) but
	# the modules it loads are none of the drivers the kit refuses (Track #2437)
	mkclone "$T/clone-bt/root"
	cat > "$T/clone-bt/root/usr/local/etc/rc.d/bluetooth" <<'EOF'
#!/bin/sh
# PROVIDE: bluetooth
# REQUIRE: DEVFS
required_modules="ng_bluetooth ng_hci ng_l2cap ng_btsocket"
EOF
	chmod 0755 "$T/clone-bt/root/usr/local/etc/rc.d/bluetooth"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-bt/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990119 -m "$STAGE" > "$T/mb-bt.out" 2>&1
	expect 0 $? "make-be.sh builds a base with /etc/rc.d/bluetooth"
	grep -q 'bluetooth' "$T/mb-bt.out" && no "make-be.sh: a base with /etc/rc.d/bluetooth is refused: $(grep bluetooth "$T/mb-bt.out" | head -2)" || ok "make-be.sh: a base with /etc/rc.d/bluetooth is not refused"
	# the same service with a forbidden module in its list is refused: it cannot be turned off
	mkclone "$T/clone-btamd/root"
	cat > "$T/clone-btamd/root/usr/local/etc/rc.d/bt_amd" <<'EOF'
#!/bin/sh
# PROVIDE: bt_amd
required_modules="ng_bluetooth amdgpu ng_btsocket"
EOF
	chmod 0755 "$T/clone-btamd/root/usr/local/etc/rc.d/bt_amd"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-btamd/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990120 -m "$STAGE" > "$T/mb-btamd.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a service whose enable state cannot be read and whose modules are forbidden"
	grep -q 'bt_amd has an enable state that cannot be read and its required_modules loads amdgpu' "$T/mb-btamd.out" && ok "make-be.sh: the refusal names the service and the module it loads" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-btamd.out")"
	# a devd rule that starts a service which loads a driver by itself is refused: devd runs it when the device
	# appears, and the kit cannot make such a rule safe
	mkclone "$T/clone-devd/root"
	mkdir -p "$T/clone-devd/root/usr/local/etc/devd"
	cat > "$T/clone-devd/root/usr/local/etc/devd/drm-hotplug.conf" <<'EOF'
attach 100 {
	match "class" "0x03.*";
	match "vendor" "0x1002";
	action "/usr/sbin/service drm_ready quietstart &";
};
EOF
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-devd/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990117 -m "$STAGE" > "$T/mb-devd.out" 2>&1
	expect 1 $? "make-be.sh refuses a base with a devd rule that starts a service which loads a driver"
	grep -q 'the devd rule drm-hotplug.conf starts drm_ready' "$T/mb-devd.out" && ok "make-be.sh: the refusal names the devd rule and the service" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-devd.out")"
	# the control: the same base without that rule is built, so the refusal is the rule and nothing else
	mkclone "$T/clone-devd2/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-devd2/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990118 -m "$STAGE" > "$T/mb-devd2.out" 2>&1
	expect 0 $? "control: make-be.sh builds the same base without the devd rule"
	# the owner of the copy-out parent cannot be read: the refusal says so, and does not claim the owner is root
	mkdir -p "$T/stub-stat"
	printf '#!/bin/sh\nexit 1\n' > "$T/stub-stat/stat"; chmod 0755 "$T/stub-stat/stat"
	mkclone "$T/clone-owner6/root"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-owner6/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 NVNT_TEST_PATH="$T/stub-stat" GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990116 -m "$STAGE" -o "$T/copyout-owner6/out" > "$T/mb-owner6.out" 2>&1
	expect 2 $? "make-be.sh refuses a copy-out whose parent cannot be read"
	grep -q 'could not be read' "$T/mb-owner6.out" && ok "make-be.sh: the refusal of an unreadable copy-out parent says so" || no "make-be.sh: the refusal is not clear: $(head -2 "$T/mb-owner6.out")"
	grep -q 'is root' "$T/mb-owner6.out" && no "make-be.sh: the refusal claims the parent is root although it could not be read" || ok "make-be.sh: the refusal does not claim the parent is root"
	# the hwprobe command must really be probe: another rc.conf file of the base may set it again
	mkclone "$T/clone-hwprobe/root"; printf 'cloudbsd_hwprobe_command="apply"\n' > "$T/clone-hwprobe/root/etc/rc.conf.local"
	env -u DOAS_USER -u SUDO_USER GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone-hwprobe/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990115 -m "$STAGE" > "$T/mb-hwprobe.out" 2>&1
	expect 1 $? "make-be.sh refuses a base whose rc.conf.local sets the hwprobe command back to apply"
	grep -q 'cloudbsd_hwprobe_command is' "$T/mb-hwprobe.out" && ok "make-be.sh: the refusal names the hwprobe command" || no "make-be.sh: the refusal is not clear: $(tail -2 "$T/mb-hwprobe.out")"
	sh "$KIT/make-be.sh" -h > "$T/help.out" 2>&1; grep -q 'NVNT_NO_GIT_CHECK (the work tree is installed)' "$T/help.out" && ok "make-be.sh -h prints the whole header" || no "make-be.sh -h is cut short"
	grep -q "logs/native-tools-testboot" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && grep -q "^nvidia_native_tools_testboot_copyout=\"$WORK/logs/native-tools-testboot\"" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh: the copy-out is under GB10_WORK by default" || no "make-be.sh: copy-out $(grep copyout "$R/etc/rc.conf.d/nvidia_native_tools_testboot")"
	# the VRAM reserve (make-be.sh -R): written to rc.conf.d (the board default), checked by check-be.sh, malformed refused
	grep -q "^nvidia_native_tools_testboot_vram_reserve=\"$BOARD_VRAM_RESERVE_MAX_BYTES\"\$" "$R/etc/rc.conf.d/nvidia_native_tools_testboot" && ok "make-be.sh: the VRAM reserve is written to rc.conf.d (the board default)" || no "make-be.sh: no default VRAM reserve in rc.conf.d: $(cat "$R/etc/rc.conf.d/nvidia_native_tools_testboot")"
	grep -q 'RESERVE_BYTES' "$T/help.out" && ok "make-be.sh -h documents -R" || no "make-be.sh -h does not document -R"
	MB -D 20990105 -m "$STAGE" -R 12G > "$T/mb7.out" 2>&1; expect 2 $? "make-be.sh refuses a -R that is not a number of bytes"
	MB -D 20990106 -m "$STAGE" -V 268435456 -R 268435456 > "$T/mb8.out" 2>&1; expect 2 $? "make-be.sh refuses a -R that is not below -V (the boot would reject it)"
	grep -q 'must be below -V' "$T/mb8.out" && ok "make-be.sh: the -R refusal says -R must be below -V" || no "make-be.sh: -R refusal text: $(cat "$T/mb8.out")"
	MB -D 20990106 -m "$STAGE" -V 100 -R 100 > "$T/mb9.out" 2>&1; expect 2 $? "make-be.sh refuses -V 100 -R 100"
	MB -D 20990106 -m "$STAGE" -V 0 -R 268435456 --dry-run > "$T/mb10.out" 2>&1; _rc=$?
	if [ "$_rc" -ne 2 ] && ! grep -q 'must be below -V' "$T/mb10.out"; then ok "make-be.sh accepts any -R when -V is 0"; else no "make-be.sh refused -V 0 -R 268435456: $(cat "$T/mb10.out")"; fi
	grep -q '^ok   the board.s nominal VRAM, the largest VRAM reserve and the compute capability are set' "$T/cb.out" && ok "check-be.sh: the VRAM reserve variable is checked and set on the fake clone" || no "check-be.sh: no ok for the VRAM reserve on the fake clone"
	_rcf=$R/etc/rc.conf.d/nvidia_native_tools_testboot
	cp "$_rcf" "$T/rcconf.orig"; grep -v '_vram_reserve=' "$T/rcconf.orig" > "$_rcf"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-noreserve.out" 2>&1
	grep -q '^FAIL the board.s nominal VRAM, VRAM reserve (make-be.sh -R)' "$T/cb-noreserve.out" && ok "check-be.sh: a clone without the VRAM reserve variable is a FAIL" || no "check-be.sh did not FAIL on a missing VRAM reserve"
	cp "$T/rcconf.orig" "$_rcf"
	printf '#!/bin/sh\nexit 1\n' > "$T/bectl-bad"; chmod 0755 "$T/bectl-bad"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl-bad" NVNT_MNT="$T/clone3/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/make-be.sh" -D 20990103 -m "$STAGE" > "$T/mb4.out" 2>&1
	expect 2 $? "make-be.sh stops when bectl list fails"
	grep -q 'bectl list failed' "$T/mb4.out" && ok "make-be.sh says bectl list failed" || no "make-be.sh: $(cat "$T/mb4.out" | head -2)"
	MB -D 20990101 -m "$STAGE" > "$T/mb3.out" 2>&1; expect 2 $? "make-be.sh refuses an existing BE name"
	MB -D 20990104 -m "$STAGE" -o "$WORK/logs/x/" > "$T/mb5.out" 2>&1; expect 2 $? "make-be.sh refuses a copy-out with a trailing /"
	MB -D 20990104 -m "$STAGE" -o "$WORK/logs/../x" > "$T/mb6.out" 2>&1; expect 2 $? "make-be.sh refuses a copy-out with a .. component"
	: > "$T/bectl.log"; mkclone "$T/clone4/root"
	env GB10_TEST_HOOKS=1 NVNT_BECTL="$T/bectl" NVNT_MNT="$T/clone4/root" NVNT_NOT_ROOT=1 NVNT_NO_GIT_CHECK=1 GB10_WORK="$WORK" sh "$KIT/make-be.sh" -D 20990105 -m "$STAGE" --activate > "$T/mb8.out" 2>&1
	_s=$?; [ "$_s" = 1 ] && ! grep -q 'bectl activate' "$T/bectl.log" && grep -q 'NOT armed' "$T/mb8.out" && ok "make-be.sh --activate arms nothing when check-be.sh fails" || no "make-be.sh --activate: exit $_s, $(grep activate "$T/bectl.log")"
	sh "$KIT/check-be.sh" -s > "$T/cb-s.out" 2>&1; grep -q -- '-s needs a value' "$T/cb-s.out" && ok "check-be.sh -s without a value says so" || no "check-be.sh -s: $(cat "$T/cb-s.out")"
	MB -D 20990104 -m "$STAGE" --bogus > "$T/mb7.out" 2>&1; [ "$(wc -l < "$T/mb7.out" | tr -d ' ')" = 1 ] && ok "make-be.sh: a usage error is one line" || no "make-be.sh: a usage error prints $(wc -l < "$T/mb7.out") lines"
	grep -q 'with -n 2' "$T/mb3.out" && ok "make-be.sh names the next free number" || no "make-be.sh: $(cat "$T/mb3.out")"
	# an nm that fails, an nm that lists nothing, and a copy-out under a boot environment root of any name are not passes
	mkdir -p "$T/nmstub"; printf '#!/bin/sh\nexit 1\n' > "$T/nmstub/nm"; chmod 0755 "$T/nmstub/nm"
	( PATH="$T/nmstub:$PATH"; guard_undef "$STAGE/nvidia.ko" > /dev/null ); expect 2 $? "guard_undef: an nm that fails is an error"
	printf '#!/bin/sh\nexit 0\n' > "$T/nmstub/nm"
	( PATH="$T/nmstub:$PATH"; guard_undef "$STAGE/nvidia.ko" > /dev/null ); expect 2 $? "guard_undef: an nm that lists no symbol is an error"
	guard_undef "$STAGE/nvidia.ko" > /dev/null; expect 0 $? "guard_undef: the staged nvidia.ko has no Linux symbol"
	_kd=$(dirname "$(sysctl -n kern.bootfile)"); LK=; for _m in "$_kd"/linuxkpi*.ko "$_kd"/lindebugfs.ko; do [ -f "$_m" ] && LK="$LK $_m"; done
	# A machine whose kernel directory has no LinuxKPI module (a jail, a build node) gets the reference set built from
	# the kernel source tree in use: the guards compare with what LinuxKPI defines, so they need it.
	if [ -z "$LK" ]; then
		echo "note: no LinuxKPI module beside the kernel ($_kd): building the reference set from ${SYSDIR:-/usr/src/sys}"
		LK=$(sh "$repo/scripts/build-lkpi-refs.sh" "${SYSDIR:-/usr/src/sys}" "$T/lkpi-refs") || { no "the LinuxKPI reference modules could not be built from ${SYSDIR:-/usr/src/sys}"; LK=; }
		LK=$(printf '%s' "$LK" | tr '\n' ' ')
		LK=" ${LK% }"
	fi
	_gk=$(guard_ko_native "$STAGE/nvidia.ko" "$T/kodep" $LK); expect_msg 0 $? "guard_ko_native: the staged nvidia.ko of main is native" "$_gk"
	_gk=$(guard_ko_native "$STAGE/nvidia-modeset.ko" "$T/kodep" $LK); expect_msg 0 $? "guard_ko_native: the staged nvidia-modeset.ko of main is native" "$_gk"
	guard_ko_native "$STAGE/nvidia.ko" "$T/kodep" > /dev/null; expect 2 $? "guard_ko_native: no LinuxKPI module to compare with is an error"
	guard_ko_native "$STAGE/nvidia.ko" "$T/elsewhere-dir" $LK > /dev/null; expect 2 $? "guard_ko_native: a scratch directory not ending in /kodep is refused"
	if [ -n "${NVNT_PHASE0_KO:-}" ]; then
		guard_ko_native "$NVNT_PHASE0_KO" "$T/kodep" $LK > /dev/null; expect 1 $? "guard_ko_native: the real phase-0 nvidia.ko control fails"
	else
		skip "guard_ko_native phase-0 module" NVNT_PHASE0_KO "the phase-0 nvidia.ko built with the Linuxulator"
	fi
	if [ -n "${NVNT_UVM_KO:-}" ]; then
		guard_ko_native "$NVNT_UVM_KO" "$T/kodep" $LK > /dev/null; expect 1 $? "guard_ko_native: the real nvidia-uvm.ko control fails"
	else
		skip "guard_ko_native uvm module" NVNT_UVM_KO "a nvidia-uvm.ko built with the Linuxulator"
	fi
	# Synthetic controls make the Linux-dependent cases testable without a historical module or a personal dataset.
	: > "$T/synthetic.ko"
	mkdir -p "$T/kldstub"
	cat > "$T/kldstub/kldxref" <<'EOF'
#!/bin/sh
printf '  module nvidia\n    depends on linux64elf.\n    depends on linux_common.\n'
EOF
	chmod 0755 "$T/kldstub/kldxref"
	( PATH="$T/kldstub:$PATH"; guard_ko_native "$T/synthetic.ko" "$T/kodep" $LK > "$T/synthetic-deps.out" ); expect 1 $? "guard_ko_native: a synthetic module with Linux dependencies fails"
	grep -q 'depends on linux64elf linux_common' "$T/synthetic-deps.out" && ok "guard_ko_native: the synthetic dependency plant is what fails" || no "guard_ko_native: the synthetic dependency plant did not fire"
	# a module calling into LinuxKPI by unprefixed names, with no MODULE_DEPEND on it, is caught by its imports
	_gk=$(guard_lkpi_imports "$STAGE/nvidia.ko" $LK); expect_msg 0 $? "guard_lkpi_imports: nvidia.ko of main imports nothing LinuxKPI defines" "$_gk"
	if [ -n "${NVNT_DRM_KO:-}" ]; then
		guard_lkpi_imports "$NVNT_DRM_KO" $LK > "$T/lki.out"; expect 1 $? "guard_lkpi_imports: the real nvidia-drm.ko control fails: $(cut -c1-90 "$T/lki.out")"
	else
		skip "guard_lkpi_imports drm module" NVNT_DRM_KO "a nvidia-drm.ko built with LinuxKPI"
	fi
	mkdir -p "$T/nmstub2"; printf '#!/bin/sh\ncase "$1" in -u) echo "                 U idr_alloc"; echo "                 U printf" ;; *) echo "0000000000001000 T idr_alloc" ;; esac\n' > "$T/nmstub2/nm"; chmod 0755 "$T/nmstub2/nm"
	( PATH="$T/nmstub2:$PATH"; guard_lkpi_imports /x /y > "$T/synthetic-import.out" ); expect 1 $? "guard_lkpi_imports: an unprefixed LinuxKPI import (idr_alloc) fails"
	grep -q 'idr_alloc' "$T/synthetic-import.out" && ok "guard_lkpi_imports: the failure names the planted idr_alloc import" || no "guard_lkpi_imports: the planted import did not fire: $(cat "$T/synthetic-import.out")"
	if [ -n "${NVNT_UVM_KO:-}" ]; then
		guard_undef "$NVNT_UVM_KO" > /dev/null; expect 1 $? "guard_undef: the real nvidia-uvm.ko control has Linux symbols"
	else
		skip "guard_undef uvm module" NVNT_UVM_KO "a nvidia-uvm.ko built with the Linuxulator"
	fi
	cat > "$T/kldstub/kldxref" <<'EOF'
#!/bin/sh
printf '  module nvidia_uvm\n    depends on kernel.\n'
EOF
	mkdir -p "$T/nmstub3"
	printf '#!/bin/sh\nprintf "                 U linux_synthetic\\n                 U printf\\n"\n' > "$T/nmstub3/nm"; chmod 0755 "$T/nmstub3/nm" "$T/kldstub/kldxref"
	( PATH="$T/kldstub:$T/nmstub3:$PATH"; guard_ko_native "$T/synthetic.ko" "$T/kodep" $LK > "$T/synthetic-native-undef.out" ); expect 1 $? "guard_ko_native: a synthetic module with an undefined Linux symbol fails"
	grep -q 'linux_synthetic' "$T/synthetic-native-undef.out" && ok "guard_ko_native: the failure names the planted linux_synthetic symbol" || no "guard_ko_native: the planted undefined symbol did not fire: $(cat "$T/synthetic-native-undef.out")"
	( PATH="$T/nmstub3:$PATH"; guard_undef "$T/synthetic.ko" > "$T/synthetic-undef.out" ); expect 1 $? "guard_undef: a synthetic undefined Linux symbol fails"
	grep -q 'linux_synthetic' "$T/synthetic-undef.out" && ok "guard_undef: the failure names the planted linux_synthetic symbol" || no "guard_undef: the planted undefined symbol did not fire: $(cat "$T/synthetic-undef.out")"
	guard_copyout_dataset /x zroot/bootenv/cloudbsd-rx7600 zroot/bootenv/cloudbsd-rx7600 > /dev/null; expect 1 $? "guard_copyout_dataset: under a boot environment root named bootenv fails"
	guard_copyout_dataset /x zroot/ROOT zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 1 $? "guard_copyout_dataset: the boot environment root itself fails"
	guard_copyout_dataset /x tank/ROOT/x zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: another pool's ROOT is not a boot environment"
	guard_copyout_dataset /x zroot/home/test zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: the home dataset passes"
	guard_copyout_dataset /x zroot/home/test - > /dev/null; expect 2 $? "guard_copyout_dataset: no bootfs is an error"
	guard_copyout_dataset /x tank/results - zroot/ROOT/cloudbsd-rx7600 > /dev/null; expect 0 $? "guard_copyout_dataset: a data pool without bootfs passes"
	guard_copyout_dataset /x tank/ROOT/a zroot/ROOT/b tank/ROOT/c > /dev/null; expect 1 $? "guard_copyout_dataset: under the boot environment root of a second pool fails"
	mkdir -p "$R/etc/rc.conf.d"; : > "$R/etc/rc.conf.d/linux"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb-ov.out" 2>&1
	grep -q '^FAIL etc/rc.conf.d/linux exists' "$T/cb-ov.out" && ! grep -q '^ok   no later rc.conf' "$T/cb-ov.out" && ok "check-be.sh: an rc.conf.d/linux override is a FAIL, with no ok after it" || no "check-be.sh: the rc.conf.d/linux override is not reported cleanly"
	rm -f "$R/etc/rc.conf.d/linux"
	printf 'linux_enable="YES"\n' >> "$R/etc/rc.conf"
	env TMPDIR="$T" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$R" -U -s "$SHAFILE" > "$T/cb2.out" 2>&1
	grep -q '^FAIL rc.conf: linux_enable' "$T/cb2.out" && ok "check-be.sh catches linux_enable=YES planted in the clone" || no "check-be.sh misses a planted linux_enable=YES"

