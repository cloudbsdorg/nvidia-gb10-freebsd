#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Shared by make-be and check-be. Never source the clone's configuration.
PANIC_WAIT_SECONDS=5
DEADMAN_MINUTES=30
PANIC_SETTINGS="debug.debugger_on_panic=0 debug.trace_on_panic=1 kern.powercycle_on_panic=1 kern.panic_reboot_wait_time=$PANIC_WAIT_SECONDS"

# GEOM's init_dumpdev compares a device name literally. AUTO only works in rc.
boot_dump_device()
{
	awk '$1 ~ /^\/dev\/[[:alnum:]_.\/-]+$/ && $3 == "swap" &&
	    $1 !~ /\.eli$/ && $4 !~ /noauto/ { print $1; exit }' "$1/etc/fstab"
}

# GB10 firmware arms SBSA at power-on. FreeBSD newbus checks this hint
# before attach. Otherwise sbsa_wdt_boot_pet refreshes forever before rc.
boot_loader_settings()
{
	for setting in $PANIC_SETTINGS hint.sbsa_wdt.0.disabled=1 "dumpdev=$1"; do
		printf '%s="%s"\n' "${setting%=*}" "${setting#*=}"
	done
}

# Read literal assignments only. A later conflicting assignment must not
# be hidden by an earlier good line. No evaluation of shell or loader code.
boot_value()
{
	awk -v key="$1" '
		{ sub(/#.*/, ""); gsub(/[[:space:]"]/, "") }
		index($0, key "=") == 1 { value=substr($0,length(key)+2) }
		END { print value }
	'
}

boot_kernel_check()
{
	_dir=$(cat $_lfl | boot_value kernel)
	_dir=${_dir:-kernel}
	case $_dir in *[!a-zA-Z0-9_.-]*|.|..) bad "cannot determine test kernel directory"; return ;; esac
	_bootfile=$(cat $_lfl | boot_value bootfile)
	[ "${_bootfile:-kernel}" = kernel ] || { bad "unsupported bootfile override $_bootfile"; return; }
	_kernel=$MNT/boot/$_dir/kernel
	if [ -f "$_kernel" ]; then
		config -x "$_kernel" > "$SCR/kernel.conf" 2>/dev/null ||
		    { bad "cannot extract kernel config from $_kernel"; return; }
	elif [ "$NOOWNER" = 1 ] && [ "${GB10_TEST_HOOKS:-}" = 1 ] && [ -s "$_kernel.conf" ]; then
		cp "$_kernel.conf" "$SCR/kernel.conf" || { bad "unreadable kernel configuration"; return; }
	else
		bad "cannot find test kernel $_kernel"; return
	fi
	_options=$(awk '$1=="options" {print $2}' "$SCR/kernel.conf")
	[ -n "$_options" ] || { bad "empty test kernel configuration"; return; }
	_kdb=no; _unattended=no; _sw=no
	for _option in $_options; do
		case $_option in
		KDB) _kdb=yes ;;
		KDB_UNATTENDED) _unattended=yes ;;
		SW_WATCHDOG) _sw=yes ;;
		esac
	done
	ok "kernel $_dir KDB=$_kdb KDB_UNATTENDED=$_unattended SW_WATCHDOG=$_sw"
	[ "$_kdb:$_unattended" != yes:no ] || bad "KDB requires KDB_UNATTENDED"
}

boot_safety_check()
{
	_early=$MNT/etc/rc.d/nvidia_native_deadman
	[ -f "$_early" ] && [ -x "$_early" ] || bad "early dead-man executable missing"
	# /etc/rc runs the system-only graph through FILESYSTEMS first.
	set --
	for _script in "$MNT"/etc/rc.d/*; do
		case $_script in *.pkgsave) continue ;; esac
		[ ! -x "$_script" ] || set -- "$@" "$_script"
	done
	if [ "$#" -gt 0 ] && rcorder -s nostart -s firstboot "$@" > "$SCR/order" 2>"$SCR/order.err" &&
	    awk -F/ '{ pos[$NF]=NR } END {
		d=pos["nvidia_native_deadman"]
		exit !(pos["cleanvar"] && pos["cleanvar"]<d && d<pos["FILESYSTEMS"] &&
		    d<pos["kld"] && d<pos["devmatch"] && d<pos["LOGIN"])
	    }' "$SCR/order"; then
		ok "rcorder: early dead-man before kld, devmatch and LOGIN"
	else
		bad "rcorder: unsafe early dead-man order $(head -2 "$SCR/order.err" 2>/dev/null)"
	fi
	_dump=$(boot_dump_device "$MNT")
	[ -n "$_dump" ] || bad "no early dump device in fstab"
	for _setting in $PANIC_SETTINGS hint.sbsa_wdt.0.disabled=1 "dumpdev=$_dump"; do
		_key=${_setting%=*}; _want=${_setting#*=}
		[ "$(boot_value "$_key" < "$MNT/boot/loader.conf")" = "$_want" ] &&
		    [ "$(cat $_lfl | boot_value "$_key")" = "$_want" ] ||
		    bad "loader.conf requires $_setting"
		case $_key in debug.*|kern.*)
			[ "$(boot_value "$_key" < "$MNT/etc/sysctl.conf")" = "$_want" ] &&
			    [ "$(cat "$MNT/etc/sysctl.conf" "$MNT/etc/sysctl.conf.local" 2>/dev/null | boot_value "$_key")" = "$_want" ] ||
			    bad "sysctl.conf requires $_setting" ;;
		esac
	done
	for _setting in watchdogd_enable=NO "dumpdev=$_dump" "nvidia_native_tools_testboot_deadman=$DEADMAN_MINUTES"; do
		_key=${_setting%=*}
		_values=$(printf '%s\n' "$_ovr" | awk -v key="$_key" '
		    { sub(/#.*/, ""); gsub(/[[:space:]"]/, "") }
		    index($0,key "=")==1 {print substr($0,length(key)+2)}' | sort -u)
		if [ "$_values" != "${_setting#*=}" ]; then
			case $_key in
			nvidia_native_tools_testboot_deadman) bad "dead-man minutes must be $DEADMAN_MINUTES in every rc.conf" ;;
			*) bad "rc.conf requires $_setting without overrides" ;;
			esac
		fi
	done
	grep -qx "nvidia_native_tools_testboot_deadman=\"$DEADMAN_MINUTES\"" "$MNT/etc/rc.conf.d/nvidia_native_tools_testboot" &&
	    [ "$_def" = "$DEADMAN_MINUTES" ] || bad "dead-man minutes must match $DEADMAN_MINUTES"
	boot_kernel_check
	# A mounted tree on a build machine cannot attest to the target hardware.
	if [ "$NOOWNER" = 0 ]; then
		if guard_is_gb10; then
			boot_watchdog_ready && ok "GB10 SBSA watchdog enabled on the running host" ||
			    bad "GB10 needs an enabled SBSA watchdog (dev.sbsa_wdt.wcs)"
		elif [ "$?" != 1 ]; then
			bad "cannot identify watchdog platform"
		else
			echo "non-GB10 host: firmware watchdog coverage unverified"
		fi
	fi
}

# SBSA Generic Watchdog Control and Status register, bit 0 (EN).
SBSA_WCS_ENABLE=1
boot_watchdog_ready()
{
	_wcs=$(sysctl -n dev.sbsa_wdt.wcs 2>/dev/null) || return 1
	case $_wcs in ''|*[!0-9]*) return 1 ;; esac
	[ "$((_wcs & SBSA_WCS_ENABLE))" = "$SBSA_WCS_ENABLE" ]
}
