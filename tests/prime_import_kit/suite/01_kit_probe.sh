#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_kit_test.sh, part 1 of 4: kit probe
# Sourced by prime_import_kit_test.sh; not a program of its own.
#

# (guard G1) sentinels precede every kit run.  The PATH sentinel can only log
# and exit; the override stub starts a copied sleep named shutdown so the rc's
# exact-pid confirmation exercises the real ps check without shutdown(8).
SENT=$TMPD/sent
SENT2=$TMPD/sent2
TEST_CHILD=$TMPD/child
mkdir -p "$SENT" "$SENT2" "$TEST_CHILD"
cat > "$SENT/shutdown" <<'EOF'
#!/bin/sh
printf 'REACHED %s %s\n' "$0" "$*" >> "$SENT/hits"
exit 99
EOF
cat > "$SENT2/real-shutdown" <<'EOF'
#!/bin/sh
printf 'REAL REACHED %s %s\n' "$0" "$*" >> "$SENT2/hits"
exit 99
EOF
cp /bin/sleep "$TEST_CHILD/shutdown"
cat > "$TMPD/prime-shutdown-stub" <<'EOF'
#!/bin/sh
printf 'shutdown %s\n' "$*" >> "$PRIME_STUB_LOG"
if [ -n "${PRIME_STUB_REFUSE:-}" ] && [ -e "$PRIME_STUB_REFUSE" ]; then
	echo 'shutdown: cannot' >&2
	exit 1
fi
"$TEST_CHILD/shutdown" 300 > /dev/null 2>&1 < /dev/null &
_child=$!
printf '%s\n' "$_child" >> "$TEST_PIDS"
# the pid is announced only once ps says it is a shutdown (bounded, no timer)
_i=0
while [ "$(ps -o comm= -p "$_child" 2> /dev/null | tr -d ' ')" != shutdown ]; do
	_i=$((_i + 1))
	if [ "$_i" -gt 2000 ]; then
		echo 'stub: the child never became a shutdown' >&2
		exit 1
	fi
done
printf 'shutdown: [pid %s]\n' "$_child"
exit 0
EOF
chmod 755 "$SENT/shutdown" "$SENT2/real-shutdown" "$TEST_CHILD/shutdown" "$TMPD/prime-shutdown-stub"
PATH=$SENT:$PATH
prime_import_testboot_shutdown=$TMPD/prime-shutdown-stub
export PATH SENT SENT2 TEST_CHILD prime_import_testboot_shutdown
if [ -n "$prime_import_testboot_shutdown" ] && [ "$prime_import_testboot_shutdown" != /sbin/shutdown ] &&
    [ -x "$prime_import_testboot_shutdown" ] && [ ! -u "$prime_import_testboot_shutdown" ] &&
    [ "${PATH%%:*}" = "$SENT" ]; then
	ok "(guard G1) PATH and absolute non-setuid shutdown stub sentinels are armed before kit code runs"
else
	echo "guard: the harness left prime_import_testboot_shutdown at /sbin/shutdown" >&2
	exit 1
fi

DRMINC="-I/usr/local/include -I/usr/local/include/libdrm"
DRMLIB="-L/usr/local/lib -ldrm"

# (a)
if cc -Wall -Wextra -Werror -o "$TMPD/probe" "$KIT/prime_import_probe.c" $DRMINC $DRMLIB 2> "$TMPD/cc.err"; then
	ok "(a) the probe compiles with -Wall -Wextra -Werror"
else
	bad "(a) the probe does not compile: $(head -3 "$TMPD/cc.err" | tr '\n' ' ')"
fi
if [ -x "$TMPD/probe" ]; then
	"$TMPD/probe" --help > "$TMPD/help.out" 2>&1; rc=$?
	if [ "$rc" -eq 0 ] && grep -q '^usage:' "$TMPD/help.out"; then
		ok "(a) --help exits 0 and prints usage"
	else
		bad "(a) --help rc=$rc"
	fi
	"$TMPD/probe" > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "(a) no arguments exits 2" || bad "(a) no arguments rc=$rc"
	"$TMPD/probe" -s 0x5 /dev/null /dev/null > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "(a) a zero-sized buffer exits 2" || bad "(a) -s 0x5 rc=$rc"
	"$TMPD/probe" --json --jsonl /dev/null /dev/null > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "(a) --json with --jsonl exits 2" || bad "(a) --json --jsonl rc=$rc"
	"$TMPD/probe" -s 1920X1080 /dev/null /dev/null > /dev/null 2> "$TMPD/s.err"; rc=$?
	if [ "$rc" -eq 2 ] && grep -q "1920X1080" "$TMPD/s.err"; then
		ok "(a) a bad -s operand exits 2 and is named in the message"
	else
		bad "(a) bad -s operand: rc=$rc $(cat "$TMPD/s.err")"
	fi
	"$TMPD/probe" /nonexistent/card0 /nonexistent/card1 > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 3 ] && ok "(a) a missing device exits 3" || bad "(a) missing device rc=$rc"
fi

# (b) rows from the probe's own printer, no DRM device needed
cat > "$TMPD/rows.c" <<'CEOF'
#define main probe_main
#include "prime_import_probe.c"
#undef main
int
main(void)
{
	struct row r;

	memset(&r, 0, sizeof(r));
	r.src = "/dev/dri/card0"; r.dst = "/dev/dri/card1";
	r.w = 1920; r.h = 1080; r.bytes = 8294400;
	r.create = r.map = r.fill = r.export = r.import = r.addfb = 0;
	r.stage = "done";
	print_row(&r, 0);
	r.import = -1; r.addfb = -1; r.stage = "import"; r.err = EINVAL;
	print_row(&r, 0);
	r.create = -1; r.map = r.fill = r.export = -1; r.bytes = 0; r.stage = "create"; r.err = ENOMEM;
	print_row(&r, 0);
	r.create = 0; r.map = -1; r.stage = "map"; r.err = EINVAL;
	print_row(&r, 0);
	memset(&r, 0, sizeof(r));
	r.src = "a\"b"; r.dst = "c"; r.w = 1; r.h = 1; r.stage = "none";
	r.create = r.map = r.fill = r.export = r.import = r.addfb = -1;
	print_row(&r, 0);
	return 0;
}
CEOF
if cc -w -I"$KIT" -o "$TMPD/rows" "$TMPD/rows.c" $DRMINC $DRMLIB 2> "$TMPD/cc2.err"; then
	"$TMPD/rows" > "$TMPD/rows.jsonl"
	cat > "$TMPD/validate.py" <<'PYEOF'
import json, sys
schema = json.load(open(sys.argv[1]))
def check(obj):
    errs = []
    if not isinstance(obj, dict):
        return ["not an object"]
    for k in schema["required"]:
        if k not in obj:
            errs.append("missing " + k)
    for k, v in obj.items():
        spec = schema["properties"].get(k)
        if spec is None:
            errs.append("unknown field " + k)
            continue
        if "const" in spec and v != spec["const"]:
            errs.append(k + " != const")
        if "enum" in spec and v not in spec["enum"]:
            errs.append(k + " not in enum")
        t = spec.get("type")
        if t == "string" and not isinstance(v, str):
            errs.append(k + " not a string")
        if t == "integer":
            if not isinstance(v, int) or isinstance(v, bool):
                errs.append(k + " not an integer")
            elif "minimum" in spec and v < spec["minimum"]:
                errs.append(k + " below minimum")
    return errs
bad = 0
for n, line in enumerate(open(sys.argv[2]), 1):
    try:
        o = json.loads(line)
    except ValueError as e:
        print("line %d: not JSON: %s" % (n, e)); bad += 1; continue
    e = check(o)
    if e:
        print("line %d: %s" % (n, "; ".join(e))); bad += 1
sys.exit(1 if bad else 0)
PYEOF
	if python3 -I "$TMPD/validate.py" "$KIT/prime-import-probe.schema.json" "$TMPD/rows.jsonl" > "$TMPD/val.out" 2>&1; then
		ok "(b) every probe row validates against prime-import-probe.schema.json ($(wc -l < "$TMPD/rows.jsonl" | tr -d ' ') rows)"
	else
		bad "(b) a probe row does not validate: $(head -3 "$TMPD/val.out" | tr '\n' ' ')"
	fi
	sed 's/"stage":"done"/"stage":"done","extra":1/' "$TMPD/rows.jsonl" | head -1 > "$TMPD/rows-bad1.jsonl"
	sed 's/"width":1920/"width":"1920"/' "$TMPD/rows.jsonl" | head -1 > "$TMPD/rows-bad2.jsonl"
	sed 's/"stage":"done"/"stage":"finished"/' "$TMPD/rows.jsonl" | head -1 > "$TMPD/rows-bad3.jsonl"
	_all=1
	for b in 1 2 3; do
		if python3 -I "$TMPD/validate.py" "$KIT/prime-import-probe.schema.json" "$TMPD/rows-bad$b.jsonl" > /dev/null 2>&1; then
			_all=0
		fi
	done
	if [ "$_all" -eq 1 ]; then
		ok "(b) control: an extra field, a wrong type and a bad stage are each refused"
	else
		bad "(b) control: the validator accepted a bad row"
	fi
else
	bad "(b) the row harness does not compile: $(head -3 "$TMPD/cc2.err" | tr '\n' ' ')"
fi

# (c)
if mandoc -T lint "$KIT/prime_import_probe.8" > "$TMPD/lint.out" 2>&1; then
	ok "(c) prime_import_probe.8 is mandoc -T lint clean"
else
	bad "(c) mandoc -T lint: $(head -3 "$TMPD/lint.out" | tr '\n' ' ')"
fi

