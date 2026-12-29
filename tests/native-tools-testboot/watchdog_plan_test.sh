#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# The first stage the kit asks of the SBSA watchdog follows what the driver accepts: a 48-bit offset register keeps the
# policy's request, a 32-bit one at 25 MHz (171 s) gets the longest power-of-two stage below it and a feeder.
# No device is touched: watchdog(8) and sysctl(8) are shell functions.
set -eu
kit=$(dirname "$0")
T=$(mktemp -d "$1/wdplan.XXXXXXXX")
trap 'rm -rf "$T"' EXIT
fails=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', wanted '$3'"; fails=$((fails + 1)); fi; }

# plan POLICY CLOCK_HZ MAX_STAGE_NS: what boot_watchdog_choose settles on when the driver refuses a stage above MAX_STAGE_NS
plan() {
	sed 's|/usr/sbin/watchdog|fake_watchdog|g' "$1" > "$T/policy"
	(
		. "$T/policy"
		stage_max=$3
		fake_watchdog() {
			[ "$1" = -t ] || return 1
			echo "$2" >> "$T/tries"
			_ns=$(boot_stage_ns "$2")
			[ "$_ns" -le "$stage_max" ]
		}
		: > "$T/tries"
		boot_watchdog_choose || { echo "refused"; exit 0; }
		echo "$WATCHDOG_REQUEST_SECONDS $((_sbsa_ns / NS_PER_SECOND)) $WATCHDOG_FEED_SECONDS"
	)
}

V1_MAX=$((1 << 62))			# a 48-bit offset: the policy's request fits
V0_MAX=$((4294967295 / 25000000 * 1000000000 + 4294967295 % 25000000 * 40))	# 32 bits at 25 MHz, in ns (171.8 s)
policy=$kit/boot-safety.sh
check "48-bit frame: the request of the policy, no feeder" "$(plan "$policy" 25000000 "$V1_MAX")" "2048 2199 0"
check "32-bit frame at 25 MHz: 128 s asked, a 137 s stage, a feeder every 45 s" "$(plan "$policy" 25000000 "$V0_MAX")" "128 137 45"
check "a driver that takes nothing above 20 s: 16 s asked" "$(plan "$policy" 25000000 20000000000)" "16 17 5"
check "a driver that takes nothing: refused, nothing armed" "$(plan "$policy" 25000000 1000)" "refused"
plan "$policy" 25000000 "$V0_MAX" > /dev/null
check "the ladder halves: 2048 1024 512 256 128, the first four refused" "$(tr '\n' ' ' < "$T/tries")" "2048 1024 512 256 128 "

# the planted fault: a ladder that starts at the feeder's divisor instead of halving must make the 32-bit case red
sed 's|_req=$((_req / 2))|_req=$((_req - 1))|' "$policy" > "$T/mutant.sh"
if [ "$(plan "$T/mutant.sh" 25000000 "$V0_MAX")" = "128 137 45" ]; then
	echo "FAIL the planted fault (a ladder that steps by one) was not seen"; fails=$((fails + 1))
else
	echo "ok   the planted fault (a ladder that steps by one) is seen"
fi
# the planted fault: a feeder interval of the whole stage must be seen
sed 's|WATCHDOG_FEED_DIVISOR=3|WATCHDOG_FEED_DIVISOR=1|' "$policy" > "$T/mutant2.sh"
[ "$(plan "$T/mutant2.sh" 25000000 "$V0_MAX")" != "128 137 45" ] && echo "ok   the planted fault (a feeder as slow as the stage) is seen" || { echo "FAIL feeder fault not seen"; fails=$((fails + 1)); }
[ "$fails" -eq 0 ]
