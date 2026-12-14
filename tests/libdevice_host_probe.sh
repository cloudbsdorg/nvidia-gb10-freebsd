#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libdevice_host_probe.sh - does the host C++ compiler give a long double that
# is IEEE quad (binary128)?  The host ULP suite of the libdevice
# (tests/libdevice_test.sh) measures every function against exact quad
# products, and tests/cuda-native/libdevice/harness_round.h refuses to build
# with a narrower type (amd64 has the 64-bit-mantissa x87 long double; arm64
# has quad).
#
# Usage: libdevice_host_probe.sh CXX WORKDIR
#   CXX      the host C++ compiler the suite builds with
#   WORKDIR  an existing directory; the probe makes a private directory of its
#            own inside it and removes it
#
# Prints one line on the standard output and exits:
#   0   the long double is binary128 (radix 2, a 113-bit mantissa, exponents
#       -16381 to 16384, IEC 559): the host suite can run
#   10  it is not: the line is the reason the host suite is skipped
#   1   the probe could not compile, run (or exited nonzero), or read its own
#       answer: the line "libdevice host probe failed: ..." is an error,
#       never a skip
#   2   usage error
# The first line of a failure is followed by the compiler's own output.

LC_ALL=C
export LC_ALL

EXIT_QUAD=0
EXIT_NOT_QUAD=10
EXIT_PROBE_FAILED=1
EXIT_USAGE=2
QUAD_RADIX=2
QUAD_MANTISSA_BITS=113
QUAD_MIN_EXPONENT=-16381
QUAD_MAX_EXPONENT=16384
IEC559=1

if [ $# -ne 2 ] || [ ! -d "$2" ]; then
	echo "usage: libdevice_host_probe.sh CXX WORKDIR (an existing directory)" >&2
	exit $EXIT_USAGE
fi
CXX=$1
P=$(mktemp -d "$2/ldprobe.XXXXXXXX") || {
	echo "libdevice host probe failed: no private directory under $2"
	exit $EXIT_PROBE_FAILED
}
trap 'rm -rf "$P"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

fail() {
	echo "libdevice host probe failed: $1"
	[ ! -s "$P/out.log" ] || cat "$P/out.log"
	exit $EXIT_PROBE_FAILED
}

cat >"$P/probe.cc" <<'SRC' || fail "the probe source could not be written"
#include <cstdio>
#include <limits>
int main()
{
	typedef std::numeric_limits<long double> L;
	std::printf("%d %d %d %d %d\n", L::radix, L::digits, L::min_exponent, L::max_exponent, L::is_iec559 ? 1 : 0);
	return 0;
}
SRC

"$CXX" -x c++ -std=c++17 -o "$P/probe" "$P/probe.cc" >"$P/out.log" 2>&1 ||
    fail "$CXX could not compile the probe (check that CXX is a working C++17 compiler)"
"$P/probe" >"$P/answer" 2>"$P/out.log" || fail "the probe program exited nonzero"
read -r radix digits min_exp max_exp iec <"$P/answer"
for v in "$radix" "$digits" "$min_exp" "$max_exp" "$iec"; do
	case $v in
	'' | *[!0-9-]* | - | *?-*) fail "the probe printed no usable long double traits (got '$(cat "$P/answer")')" ;;
	esac
done
if [ "$radix" -eq $QUAD_RADIX ] && [ "$digits" -ge $QUAD_MANTISSA_BITS ] &&
    [ "$min_exp" -le $QUAD_MIN_EXPONENT ] && [ "$max_exp" -ge $QUAD_MAX_EXPONENT ] && [ "$iec" -eq $IEC559 ]; then
	echo "long double is IEEE quad ($digits-bit mantissa)"
	exit $EXIT_QUAD
fi
echo "libdevice host suite skipped: long double has a $digits-bit mantissa and is not IEEE quad (needs radix $QUAD_RADIX, a $QUAD_MANTISSA_BITS-bit mantissa, exponents $QUAD_MIN_EXPONENT to $QUAD_MAX_EXPONENT, IEC 559); run the suite on a host whose long double is quad"
exit $EXIT_NOT_QUAD
