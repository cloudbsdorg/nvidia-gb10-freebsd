#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# The kernel messages a row judges are the ones of THIS boot.  The kernel's message buffer keeps the text of the boots before it
# (boot B2 of the GA106 laptop, 2026-12-29: a count taken by an offset at the start missed the Xid 31 of its own boot and every
# "dmesg:" line of its rows).  guard_boot_dmesg and the reader of boot_nvrm_info.sh read from the last "---<<BOOT>>---" line on, and
# no judging line of the recorder reads the whole buffer.  usage: sh boot_dmesg_test.sh TMPDIR
set -eu
kit=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
repo=$(CDPATH= cd -- "$kit/../.." && pwd)
T=$(mktemp -d "$1/bootdmesg.XXXXXXXX")
trap 'rm -rf "$T"' EXIT
fails=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', wanted '$3'"; fails=$((fails + 1)); fi; }
mkdir "$T/bin"
# a buffer that holds two boots: the first one has an Xid and a signal 11, the second one is clean except for one real line
cat > "$T/bin/dmesg" <<'EOS'
#!/bin/sh
cat <<'EOT'
---<<BOOT>>---
NVRM: Xid (PCI:0000:01:00): 31, pid=1, name=old, channel 0x00000005
pid 9 (sh), jid 0, uid 0: exited on signal 11 (no core dump)
nvidia0: <old boot>
---<<BOOT>>---
Copyright (c) 1992-2026 The FreeBSD Project.
nvidia0: <this boot>
NVRM: this boot says one thing
EOT
EOS
chmod +x "$T/bin/dmesg"
PATH=$T/bin:$PATH; export PATH
now=$(. "$kit/guard.sh"; guard_boot_dmesg)
check "guard_boot_dmesg starts at the last boot marker" "$(printf '%s\n' "$now" | sed -n 1p)" "---<<BOOT>>---"
check "guard_boot_dmesg holds this boot's lines" "$(printf '%s\n' "$now" | grep -c 'this boot')" 2
check "guard_boot_dmesg holds no line of the boot before" "$(printf '%s\n' "$now" | grep -c 'Xid\|signal 11\|old boot')" 0
check "the whole buffer would hold them (the stand-in has two boots)" "$(dmesg | grep -c 'Xid\|signal 11\|old boot')" 3
# the reader of boot_nvrm_info.sh is the same awk
fn=$(sed -n '/^boot_dmesg()/,/^}/p' "$repo/tests/libnvrm/boot_nvrm_info.sh")
check "boot_nvrm_info.sh has its boot_dmesg" "$(printf '%s\n' "$fn" | grep -c 'BOOT')" 1
b=$(eval "$fn"; boot_dmesg | grep -iE 'nvrm|nvidia' | tr '\n' '|')
check "boot_nvrm_info.sh reads the lines of this boot only" "$b" "nvidia0: <this boot>|NVRM: this boot says one thing|"
# no line of the recorder or the probe script reads the whole buffer to judge it
bare() { grep -nE '(^|[^-./[:alnum:]_"])dmesg( >| \| grep| \| tail| \| wc)' "$1" | grep -v '^[0-9]*:[[:space:]]*#' || :; }
check "the recorder has no line that reads the whole kernel message buffer" "$(bare "$kit/nvidia_native_tools_testboot" | grep -c .)" 0
check "boot_nvrm_info.sh has no line that reads the whole buffer outside its own reader" "$(bare "$repo/tests/libnvrm/boot_nvrm_info.sh" | grep -vc 'dmesg | awk')" 0
# the plant: a recorder line with a bare dmesg is seen
cp "$kit/nvidia_native_tools_testboot" "$T/planted"; printf '\tdmesg > "$OUT/x.txt" 2>&1\n' >> "$T/planted"
check "planted fault: a bare dmesg line is seen" "$(bare "$T/planted" | grep -c .)" 1
[ "$fails" -eq 0 ] && echo "boot_dmesg_test: all ok" || { echo "boot_dmesg_test: $fails failed"; exit 1; }
