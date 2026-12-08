#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 2 of 8: guard brand and trace
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

# (b) guard_brand
guard_brand /bin/sh > /dev/null; expect 0 $? "guard_brand: /bin/sh passes"
printf '#!/bin/sh\necho hi\n' > "$T/s.sh"; chmod 0755 "$T/s.sh"
guard_brand "$T/s.sh" > /dev/null; expect 0 $? "guard_brand: a #! script passes"
cp /bin/echo "$T/echo-linux"; chmod u+w "$T/echo-linux"; brandelf -t Linux "$T/echo-linux"
guard_brand "$T/echo-linux" > /dev/null; expect 1 $? "guard_brand: a Linux-branded ELF fails"
echo "plain text" > "$T/text"; guard_brand "$T/text" > /dev/null; expect 1 $? "guard_brand: a text file fails"
guard_brand "$T/missing" > /dev/null; expect 2 $? "guard_brand: a missing file is an error"

# (c) guard_trace, real traces
printf '#!/bin/sh\n"%s" hello > /dev/null 2>&1\n/usr/bin/true\n' "$T/echo-linux" > "$T/bad.sh"; chmod 0755 "$T/bad.sh"
ktrace -i -t cn -f "$T/bad.kt" /bin/sh "$T/bad.sh"; kdump -f "$T/bad.kt" > "$T/bad.kd"
guard_trace "$T/bad.kd" /bin/sh "$T/bad.rep" > /dev/null; expect 1 $? "guard_trace: a script that runs a Linux-branded ELF by absolute path fails"
grep -q "fail $T/echo-linux" "$T/bad.rep" && ok "guard_trace: the report names the Linux-branded file" || no "guard_trace: the report does not name $T/echo-linux"
printf '#!/bin/sh\n/usr/bin/true\nls / > /dev/null\n' > "$T/good.sh"; chmod 0755 "$T/good.sh"
ktrace -i -t cn -f "$T/good.kt" "$T/good.sh"; kdump -f "$T/good.kt" > "$T/good.kd"
guard_trace "$T/good.kd" "$T/good.sh" "$T/good.rep" > /dev/null; expect 0 $? "guard_trace: a clean script (run as a #! file) passes"
grep -q 'pass /bin/sh' "$T/good.rep" && ok "guard_trace: the #! interpreter /bin/sh is checked" || no "guard_trace: /bin/sh is not in the report"
grep -q 'pass /bin/ls' "$T/good.rep" && ok "guard_trace: a command found through PATH (/bin/ls) is checked" || no "guard_trace: /bin/ls is not in the report"
guard_trace "$T/good.kd" /usr/sbin/not-run "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a trace without the tool is an error"
: > "$T/empty.kd"; guard_trace "$T/empty.kd" /bin/sh "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an empty trace is an error"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  kldload(0x123456)'; } > "$T/kl.kd"
guard_trace "$T/kl.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 1 $? "guard_trace: a kldload call fails"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  kldunload(0x3)'; } > "$T/ku.kd"
guard_trace "$T/ku.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 1 $? "guard_trace: a kldunload call fails"
# a Linux-branded file that is run, then removed: it cannot be checked afterwards, so the row is an error
cp "$T/echo-linux" "$T/gone"
printf '#!/bin/sh\n"%s" x > /dev/null 2>&1\nrm -f "%s"\n' "$T/gone" "$T/gone" > "$T/rm.sh"; chmod 0755 "$T/rm.sh"
ktrace -i -t cn -f "$T/rm.kt" "$T/rm.sh"; kdump -f "$T/rm.kt" > "$T/rm.kd"
guard_trace "$T/rm.kd" "$T/rm.sh" "$T/x.rep" > /dev/null; _s=$?
[ "$_s" != 0 ] && ok "guard_trace: a file run and then removed is not a pass (exit $_s)" || no "guard_trace: a file run and then removed passes"
# a file run by a relative path after cd: an error, not a skip
mkdir -p "$T/sub"; cp /usr/bin/true "$T/sub/rel"
printf '#!/bin/sh\ncd "%s" && ./rel\n' "$T/sub" > "$T/rel.sh"; chmod 0755 "$T/rel.sh"
ktrace -i -t cn -f "$T/rel.kt" "$T/rel.sh"; kdump -f "$T/rel.kt" > "$T/rel.kd"
guard_trace "$T/rel.kd" "$T/rel.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a file run by a relative path is an error"
# a process whose name holds a space: its calls are still seen
cp /bin/sh "$T/x y"; ktrace -i -t cn -f "$T/sp.kt" "$T/x y" -c 'kldload /nonexistent/nvnt-test.ko' > /dev/null 2>&1; kdump -f "$T/sp.kt" > "$T/sp.kd"
grep -q 'x y' "$T/sp.kd" && ok "the trace names the process 'x y'" || no "the trace does not name 'x y'"
guard_trace "$T/sp.kd" "$T/x y" "$T/x.rep" > /dev/null; _s=$?
[ "$_s" != 0 ] && ok "guard_trace: a kldload by a process named with a space is caught (exit $_s)" || no "guard_trace: a process named 'x y' escapes the kldload check"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  fexecve(0x3,0x4,0x5)'; echo ' 77777 sh       RET   fexecve JUSTRETURN'; } > "$T/fx.kd"
guard_trace "$T/fx.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an exec with no path in the trace (fexecve) is an error"
{ cat "$T/good.kd"; echo ' 77777 sh       CALL  fexecve(0x3,0x4,0x5)'; echo ' 77777 sh       NAMI  "/libexec/ld-elf.so.1"'; echo ' 77777 sh       RET   fexecve JUSTRETURN'; } > "$T/fx2.kd"
guard_trace "$T/fx2.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: an fexecve is an error even when its interpreter has a path"
guard_plain_path /var/a/b > /dev/null; expect 0 $? "guard_plain_path: a plain path passes"
for _bad in relative/x /a/b/ /a//b /a/./b /a/../b /a/b/.. '/a/*/b'; do
	guard_plain_path "$_bad" > /dev/null; expect 1 $? "guard_plain_path: '$_bad' is refused"
done
guard_elf /bin/sh > /dev/null; expect 0 $? "guard_elf: /bin/sh passes"
guard_elf "$T/s.sh" > /dev/null; expect 1 $? "guard_elf: a #! script is not an ELF"
{ cat "$T/good.kd"; echo 'garbage line'; } > "$T/gb.kd"
guard_trace "$T/gb.kd" "$T/good.sh" "$T/x.rep" > /dev/null; expect 2 $? "guard_trace: a line of no known shape is an error"

