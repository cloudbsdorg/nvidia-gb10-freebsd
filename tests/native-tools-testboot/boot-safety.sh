#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Shared by make-be, check-be and the boot recorder. Never source the clone's configuration.
PANIC_WAIT_SECONDS=5
DEADMAN_MINUTES=30
PANIC_SETTINGS="kern.panic_reboot_wait_time=$PANIC_WAIT_SECONDS debug.debugger_on_panic=0 debug.trace_on_panic=1 kern.powercycle_on_panic=1"
# Force a panic at WS0. Otherwise the interrupt filter refreshes forever.
SBSA_PANIC=dev.sbsa_wdt.panic_first=1
SBSA_ATTACH=hint.sbsa_wdt.0.disabled=0
# The most the policy asks of the first stage (WS0).  boot_watchdog_choose lowers it, by halving, to the longest
# stage the driver accepts: a 32-bit offset register at 25 MHz holds 171 s, a 48-bit one days.
WATCHDOG_SECONDS=2048
# Below this a stage is shorter than one step of a boot: refuse instead of arming it.
WATCHDOG_MIN_SECONDS=8
# The feeder pets at this fraction of the stage when the stage does not cover the dead-man budget.
WATCHDOG_FEED_DIVISOR=3
# The record of the choice, one line per field, for the run directory.
WATCHDOG_PLAN_FILE=${WATCHDOG_PLAN_FILE:-/var/run/nvidia_native_watchdog.plan}
# Bound shell arithmetic to one day of requested time.
WATCHDOG_MAX_SECONDS=86400
SECONDS_PER_MINUTE=60
NS_PER_SECOND=1000000000

# boot_kernel_options FILE: the options of an extracted kernel configuration, one per line.  A line may carry several,
# separated by blanks or by commas.
boot_kernel_options()
{
	awk '$1 == "options" { for (i = 2; i <= NF; i++) { n = split($i, part, ","); for (j = 1; j <= n; j++) if (part[j] != "") print part[j] } }' "$1"
}

# GEOM's init_dumpdev compares a device name literally. AUTO only works in rc.
boot_dump_device()
{
	awk '$1 ~ /^\/dev\/[[:alnum:]_.\/-]+$/ && $3 == "swap" &&
	    $1 !~ /\.\./ && $1 !~ /\.eli$/ && $4 !~ /noauto/ { print $1; exit }' "$1/etc/fstab"
}

# FreeBSD sends flsll(request_ns) to legacy watchdog_list handlers.
# SW_WATCHDOG counts 2^(shift - WD_TO_1SEC) seconds. SBSA rounds up to ticks.
boot_timeout_check()
{
	case $WATCHDOG_SECONDS in ''|0*|*[!0-9]*) return 1 ;; esac
	_budget=$((DEADMAN_MINUTES * SECONDS_PER_MINUTE))
	[ "$WATCHDOG_SECONDS" -gt "$_budget" ] && [ "$WATCHDOG_SECONDS" -le "$WATCHDOG_MAX_SECONDS" ] || return 1
	_sbsa_ns=$(boot_stage_ns "$WATCHDOG_SECONDS")
	_wd_one_second_shift=30
	[ "$((_sbsa_ns >> _wd_one_second_shift))" -gt "$_budget" ]
}

# boot_stage_ns SECONDS: the stage the framework programs for a request, the first power of two above it in ns.
boot_stage_ns()
{
	_n=1
	while [ "$_n" -le "$(($1 * NS_PER_SECOND))" ]; do _n=$((_n * 2)); done
	echo "$_n"
}

# boot_watchdog_choose: ask the driver for the longest first stage it accepts, from the policy's request down by
# halves; the refusal of the first try is the driver saying its maximum.  Sets WATCHDOG_REQUEST_SECONDS (the request that
# worked), _sbsa_ns (the stage it became) and WATCHDOG_FEED_SECONDS (0 when the stage outlasts the dead-man
# budget, else the interval of the feeder).  The same input gives the same answer in every shell of the boot.
boot_watchdog_choose()
{
	boot_timeout_check || { echo "unsafe watchdog timeout" >&2; return 1; }
	_req=$WATCHDOG_SECONDS
	while [ "$_req" -ge "$WATCHDOG_MIN_SECONDS" ]; do
		if /usr/sbin/watchdog -t "$_req" 2> /dev/null; then
			WATCHDOG_REQUEST_SECONDS=$_req
			_sbsa_ns=$(boot_stage_ns "$_req")
			_stage=$((_sbsa_ns / NS_PER_SECOND))
			if [ "$_stage" -gt "$((DEADMAN_MINUTES * SECONDS_PER_MINUTE))" ]; then
				WATCHDOG_FEED_SECONDS=0
			else
				WATCHDOG_FEED_SECONDS=$((_stage / WATCHDOG_FEED_DIVISOR))
			fi
			return 0
		fi
		_req=$((_req / 2))
	done
	echo "watchdog -t refused every request from $WATCHDOG_SECONDS down to $WATCHDOG_MIN_SECONDS seconds" >&2
	return 1
}

# boot_watchdog_feed: the feeder, run in the background by the supervisor when WATCHDOG_FEED_SECONDS is above 0.
# It re-arms with the request that worked, which pets the watchdog; a kernel that no longer runs it stops it.
boot_watchdog_feed()
{
	while :; do
		sleep "$WATCHDOG_FEED_SECONDS"
		/usr/sbin/watchdog -t "$WATCHDOG_REQUEST_SECONDS" > /dev/null 2>&1
	done
}

# boot_watchdog_feed_start: start the feeder when the plan needs one; it outlives the shell that started it.
boot_watchdog_feed_start()
{
	[ "$WATCHDOG_FEED_SECONDS" -gt 0 ] || return 0
	trap '' HUP
	boot_watchdog_feed < /dev/null > /dev/null 2>&1 &
}

boot_watchdog_arm()
{
	boot_watchdog_choose || return 1
	boot_watchdog_ready && [ "$(sysctl -n dev.sbsa_wdt.panic_first)" = "${SBSA_PANIC#*=}" ] ||
	    { echo "SBSA disabled or WS0 panic off" >&2; return 1; }
	_clk=$(sysctl -n dev.sbsa_wdt.clk)
	_wor=$(sysctl -n dev.sbsa_wdt.wor)
	case $_clk in ''|0*|*[!0-9]*) echo "invalid SBSA clock" >&2; return 1 ;; esac
	# Split whole seconds from the remainder as in sbsa_wdt_timeout_ticks.
	_ticks=$((_sbsa_ns / NS_PER_SECOND * _clk +
	    (_sbsa_ns % NS_PER_SECOND * _clk + NS_PER_SECOND - 1) / NS_PER_SECOND))
	[ "$_wor" = "$_ticks" ] ||
	    { echo "SBSA WOR=$_wor, expected $_ticks ticks at $_clk Hz" >&2; return 1; }
	echo "SBSA armed: $_ticks ticks at $_clk Hz"
	boot_watchdog_record "$_clk" "$_ticks"
}

# boot_watchdog_record CLK TICKS: the plan, as the run directory shows it: the driver's registers after the arm, the
# request, the first stage (WS0), the reset (WS1 is one more stage), the feeder.
boot_watchdog_record()
{
	{
		echo "request_seconds=$WATCHDOG_REQUEST_SECONDS"
		echo "stage_ns=$_sbsa_ns"
		echo "reset_after_ns=$((_sbsa_ns * 2))"
		echo "clock_hz=$1"
		echo "wor_ticks=$2"
		echo "feed_seconds=$WATCHDOG_FEED_SECONDS"
		sysctl dev.sbsa_wdt 2> /dev/null
	} > "$WATCHDOG_PLAN_FILE" 2> /dev/null || :
}

boot_loader_settings()
{
	for setting in $PANIC_SETTINGS "$SBSA_ATTACH" "$SBSA_PANIC" "dumpdev=$1"; do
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
	_options=$(boot_kernel_options "$SCR/kernel.conf")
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
	[ "$_unattended" = yes ] || bad "kernel requires KDB_UNATTENDED (KDB requires KDB_UNATTENDED even before loader settings)"
	[ "$_sw" = yes ] || bad "kernel requires SW_WATCHDOG"
	grep -Eq '^[[:space:]]*device[[:space:]]+sbsa_wdt([[:space:]]|$)' "$SCR/kernel.conf" ||
	    bad "kernel requires sbsa_wdt"
}

boot_safety_check()
{
	boot_timeout_check || bad "watchdog timeout must cover the dead-man budget"
	cmp -s "$KITDIR/boot-safety.sh" "$KROOT/boot-safety.sh" || bad "watchdog policy missing or changed"
	[ -f "$MNT/usr/sbin/watchdog" ] && [ -x "$MNT/usr/sbin/watchdog" ] || bad "watchdog utility missing or not executable"
	[ -f "$MNT/etc/rc.d/nvidia_native_watchdog" ] && [ -x "$MNT/etc/rc.d/nvidia_native_watchdog" ] ||
	    bad "watchdog service missing or not executable"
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
		w=pos["nvidia_native_watchdog"]
		exit !(w && w<pos["sysctl"] && w<pos["fsck"] && w<pos["cleanvar"] && pos["cleanvar"]<d && d<pos["FILESYSTEMS"] &&
		    d<pos["kld"] && d<pos["devmatch"] && d<pos["LOGIN"])
	    }' "$SCR/order"; then
		ok "rcorder: early dead-man before kld, devmatch and LOGIN"
	else
		bad "rcorder: unsafe watchdog or dead-man order $(head -2 "$SCR/order.err" 2>/dev/null)"
	fi
	_dump=$(boot_dump_device "$MNT")
	[ -n "$_dump" ] || bad "no early dump device in fstab"
	for _setting in $PANIC_SETTINGS "$SBSA_ATTACH" "$SBSA_PANIC" "dumpdev=$_dump"; do
		_key=${_setting%=*}; _want=${_setting#*=}
		[ "$(boot_value "$_key" < "$MNT/boot/loader.conf")" = "$_want" ] &&
		    [ "$(cat $_lfl | boot_value "$_key")" = "$_want" ] ||
		    bad "loader.conf requires $_setting"
		case $_key in debug.*|kern.*|dev.sbsa_wdt.panic_first)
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
			echo "non-GB10 host: SBSA hardware unverified"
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
