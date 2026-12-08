#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_kit_test.sh - the hardware test kit for the cross-GPU buffer
# import (tests/prime-import-testboot/, Track #2228) is sound without the
# hardware:
#
#   (a) prime_import_probe.c compiles with -Wall -Wextra -Werror; --help
#       exits 0, a usage error exits 2, a missing device exits 3;
#   (b) every JSON row the probe prints (done, refused at import, failed at
#       create, the "none" row) validates against
#       prime-import-probe.schema.json, and a row with an unknown field or a
#       wrong type is refused by the same validator;
#   (c) prime_import_probe.8 is mandoc -T lint clean;
#   (d) make-be.sh: -b is required, the BE is named
#       nvidia-prime-import-test-<date>-<n>, a dry run prints the plan and
#       changes nothing, a run with a fake bectl installs the modules, the
#       rc script, the probe and the rc.conf.d file into the clone, verifies
#       the copies, and arms the boot (bectl activate -t) only with
#       --activate;
#   (e) no file of the kit can load or unload a module, suspend a device,
#       reboot or activate a boot environment other than make-be.sh's
#       one `bectl activate -t`;
#   (f) the rc one-shot is valid sh, records under logs/prime-import-*, and
#       its row() writes valid JSON lines for awkward details;
#   (g) controls: a kit file with a planted kldunload and a make-be.sh that
#       always arms the boot are each refused by the checks above.
#
# Run: sh tests/prime_import_kit_test.sh

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KIT=$repo/tests/prime-import-testboot
# the one shared bare-shutdown detector (also used by check-be.sh in kits that have one)
. "$KIT/bare-shutdown-check.sh"
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
mkdir -p "$WORK/tmp"
TMPD=$(mktemp -d "$WORK/tmp/prime-kit-test.XXXXXXXX") || exit 1
TEST_PIDS=$TMPD/test-pids
: > "$TEST_PIDS"
cleanup() {
	if [ -f "$TEST_PIDS" ]; then
		while IFS= read -r _pid; do
			case $_pid in
			''|*[!0-9]*) ;;
			*)	# only a pid that is still one of our own shutdown copies
				[ "$(ps -o uid= -o comm= -p "$_pid" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ] && kill "$_pid" 2> /dev/null
				: ;;
			esac
		done < "$TEST_PIDS"
	fi
	rm -rf -- "${TMPD:?}"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
export TMPDIR=$TMPD TEST_PIDS

passed=0
failed=0
ok() { echo "PASS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }


# The concerns of this suite, one file each, in the order they run.
. "$repo/tests/prime_import_kit/suite/01_kit_probe.sh"
. "$repo/tests/prime_import_kit/suite/02_make_be.sh"
. "$repo/tests/prime_import_kit/suite/03_rc_script.sh"
. "$repo/tests/prime_import_kit/suite/04_guards.sh"
