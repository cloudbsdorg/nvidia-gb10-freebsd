#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# red_set_test.sh - the engine of the red set (tests/red/run.sh) against a
# small fake library: it passes when every entry is red for its recorded
# reason, tells "now passes" and "red for another reason", tells a contract
# that cannot judge from one that can, and refuses what it cannot read.
# Each check is shown twice: a right library makes the contract pass, a wrong
# one makes it fail.
# usage: sh tests/red/red_set_test.sh      (TMPDIR names a scratch directory)

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
W=$(mktemp -d "$TMPDIR/red-set-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }

mkdir -p "$W/lib"
cc -shared -fPIC -o "$W/lib/libfake.so" "$HERE/fixtures/fake_lib.c" || exit 99

# table NAME ENTRY...: a table of the fake library
table() {
	_t=$W/$1.tab
	shift
	printf '@area fake\n@lib libfake.so\n' >"$_t"
	for _e in "$@"; do printf '%s\n' "$_e" >>"$_t"; done
	printf '%s\n' "$_t"
}
# check NAME WANTED-EXIT PATTERN TABLE: run the red set on one table
check() {
	RED_LIBDIR=$W/lib sh "$HERE/run.sh" "$4" >"$W/out" 2>&1
	_rc=$?
	if [ "$_rc" -eq "$2" ] && grep -q -- "$3" "$W/out"; then
		ok "$1"
	else
		bad "$1 (exit $_rc, wanted $2 with: $3)"
		sed -n '1,8p' "$W/out"
	fi
}

RIGHT='fakeSet(7)==OK; fakeGet(&x)==OK; x==7'
WRONG='fakeSet(7)==OK; fakeWrongGet(&x)==OK; x==7'

t=$(table absent "a-1 | fakeMissing | symbol-absent | s | the function does not exist yet | fakeMissing(&x)==OK; x==5")
check "a symbol that is absent is red for symbol-absent" 0 "1 red for their reason" "$t"

t=$(table notsup "a-2 | fakeUnsupported | not-supported | s | it answers not-supported | fakeUnsupported(&x)==OK; x==3")
check "a function that answers not-supported is red for not-supported" 0 "1 red for their reason" "$t"

t=$(table exempt "a-3 | fakeMissing | needs-hardware: only a card shows the clock | s | the clock runs | -" \
    "a-4 | fakeMissing | no-known-path: nobody knows how to do it | s | it works | -" \
    "a-4w | fakeNoSuch | row-wrong: no page names it, the pages read are 1 and 2 | s | it works | -")
check "an exempt entry is skipped" 0 "3 skipped" "$t"
check "the wrong row says which pages were read" 0 "row-wrong: no page names it" "$t"
check "the first exemption says why" 0 "needs-hardware: only a card shows the clock" "$t"
check "the second exemption says why" 0 "no-known-path: nobody knows how to do it" "$t"

t=$(table now "a-5 | fakeGet | symbol-absent | s | a value that is set is read back | $RIGHT")
check "the right library: the contract passes, the entry says now passes" 1 "now-passes a-5" "$t"

t=$(table wrong "a-6 | fakeWrongGet | symbol-absent | s | a value that is set is read back | $WRONG")
check "the wrong library: the contract fails, the entry is red for another reason" 1 "wrong-reason a-6" "$t"

t=$(table other "a-7 | fakeUnsupported | symbol-absent | s | it exists | fakeUnsupported(&x)==OK; x==3")
check "red for not-supported where symbol-absent is recorded is a finding" 1 "recorded=symbol-absent observed=not-supported" "$t"

t=$(table other2 "a-8 | fakeMissing | not-supported | s | it answers not-supported | fakeMissing(&x)==OK; x==3")
check "absent where not-supported is recorded is a finding" 1 "recorded=not-supported observed=symbol-absent" "$t"

t=$(table blunt "a-9 | fakeMissing | symbol-absent | s | it succeeds | fakeMissing(1)==OK")
check "a contract that every model satisfies is an error" 2 "cannot tell right from wrong" "$t"

t=$(table reason "a-10 | fakeMissing | nothing | s | x | fakeMissing(&x)==OK; x==5")
check "a reason outside the list is an error" 2 "is not one of" "$t"

t=$(table unread "a-11 | fakeMissing | symbol-absent | s | x | fakeMissing(&x==OK; x==5")
check "a contract that cannot be read is an error" 2 "error" "$t"

t=$(table fields "a-12 | fakeMissing | symbol-absent | only three fields")
check "an entry with too few fields is an error" 2 "six fields" "$t"

t=$(table nosentence "a-13 | fakeMissing | needs-hardware: | s | x | -")
check "an exemption without its sentence is an error" 2 "needs its sentence" "$t"

printf '@area fake\n@lib libmissing.so\na-14 | f | symbol-absent | s | x | f(&x)==OK; x==1\n' >"$W/nolib.tab"
check "a library that cannot be opened is an error" 2 "cannot open" "$W/nolib.tab"

t=$(table notcalled "a-15 | fakeMissing | symbol-absent | s | x | fakeSet(7)==OK; fakeGet(&x)==OK; x==7")
check "a contract that never calls the function of its entry is an error" 2 "does not call fakeMissing" "$t"

# a contract longer than any fixed buffer is read to its end
_pad=$(printf '%2200s' '')
t=$(table longc "a-16 | fakeGet | symbol-absent | s | x | fakeSet(7)==OK; fakeGet(&x)==OK; x==7;$_pad fakeGet(&y)==OK; y==8")
check "a long contract is judged to its last check" 1 "wrong-reason a-16" "$t"

t=$(table junk "a-17 | fakeGet | symbol-absent | s | x | fakeSet(7)==OK; fakeGet(&x)==OK; x==7junk")
check "text after a value is an error" 2 "error" "$t"

t=$(table overflow "a-18 | fakeGet | symbol-absent | s | x | fakeSet(7)==OK; fakeGet(&x)==OK; x==999999999999999999999")
check "a number that does not fit is an error" 2 "error" "$t"

t=$(table seq "a-19 | fakeSeven | symbol-absent | s | two calls write two values | fakeFive(&x)==OK; x==5; fakeSeven(&x)==OK; x==7")
check "a variable that is written twice has the value of each call: the models pass, the library passes" 1 "now-passes a-19" "$t"

printf '@area fake\n@lib libmissing.so\n' >"$W/empty.tab"
check "a table without an entry is an error, also when its library is missing" 2 "has no entry" "$W/empty.tab"

printf '@area fake\n@lib libfake.so\n@wat x\na-20 | fakeMissing | symbol-absent | s | x | fakeMissing(&x)==OK; x==5\n' >"$W/directive.tab"
check "an unknown directive is named" 2 "unknown directive.*@wat" "$W/directive.tab"

t=$(table lastbyte "a-21 | fakeGet | symbol-absent | s | x | set x:1+4095 = 99; fakeGet(&x)==OK; x:1+4095==0")
check "the last byte of a variable is a place" 1 "wrong-reason a-21" "$t"

_long=$(printf '%5000s' '' | tr ' ' 'x')
t=$(table toolong "a-22 | fakeMissing | symbol-absent | $_long | x | fakeMissing(&x)==OK; x==5")
check "a line longer than the engine reads is an error" 2 "too long" "$t"

# the library of an entry needs one that sits beside it
cc -shared -fPIC -o "$W/lib/libconsumer.so" "$HERE/fixtures/consumer.c" -L"$W/lib" -lfake || exit 99
printf '@area fake\n@lib libconsumer.so\na-23 | consumerGet | symbol-absent | s | x | set x = 99; consumerGet(&x)==OK; x==0\n' >"$W/consumer.tab"
env -u LD_LIBRARY_PATH RED_LIBDIR="$W/lib" sh "$HERE/run.sh" "$W/consumer.tab" >"$W/out" 2>&1
_rc=$?
if [ "$_rc" -eq 1 ] && grep -q "now-passes a-23" "$W/out"; then
	ok "the libraries beside the library of an entry are found"
else
	bad "the libraries beside the library of an entry are found (exit $_rc)"; sed -n '1,5p' "$W/out"
fi

# the generators of a table: an item with & or \ is text, not a pattern
t=$(table many "m-1 | fakeSum12 | symbol-absent | s | twelve arguments reach the function | fakeSum12(&x, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11)==OK; x==66")
check "a call with twelve arguments reaches the function" 1 "now-passes m-1" "$t"

# the function of the fixture has its twelve fixed parameters, not a variable list: the engine's call of a wide entry
# point and the call of a function with a variable list are two different paths
# twelve_fixed FILE: the parameter list of fakeSum12 in FILE (from its name to the closing bracket of the list, not the body) has twelve
# parameters of type long and no variable list
twelve_fixed() {
	awk '/^fakeSum12\(/ { inside = 1 } inside { text = text $0; if ($0 ~ /\)[[:space:]]*$/) inside = 0 }
	    END { n = gsub(/long /, "long ", text); exit !(n == 12 && text !~ /\.\.\./) }' "$1"
}
if twelve_fixed "$HERE/fixtures/fake_lib.c"; then
	ok "fakeSum12 of the fixture has twelve fixed parameters"
else
	bad "fakeSum12 of the fixture has twelve fixed parameters"
fi
# the check looks at the parameter list only: eleven parameters and a local of type long in the body are not twelve, and a body with
# a long in it does not make a twelfth of the twelve
printf 'int\nfakeSum12(long *out, long a, long b, long c, long d, long e, long f, long g,\n    long h, long i, long j)\n{\n\tlong k = 0;\n\t*out = k;\n\treturn (0);\n}\n' > "$W/eleven.c"
if twelve_fixed "$W/eleven.c"; then
	bad "a fixture with eleven parameters and a long local is taken for twelve parameters"
else
	ok "eleven parameters and a long local in the body are not twelve parameters"
fi
printf 'int\nfakeSum12(long *out, long a, long b, long c, long d, long e, long f, long g,\n    long h, long i, long j, long k)\n{\n\tlong total = 0;\n\t*out = total;\n\treturn (0);\n}\n' > "$W/twelve.c"
if twelve_fixed "$W/twelve.c"; then
	ok "twelve parameters and a long local in the body are twelve parameters"
else
	bad "a long local in the body makes a fixture with twelve parameters fail"
fi

t=$(table many2 "m-2 | fakeSum12 | symbol-absent | s | twenty-one arguments are refused | fakeSum12(&x, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20)==OK; x==66")
check "a call with twenty-one arguments is an error" 2 "error" "$t"

t=$(table alwayserr "m-3 | fakeMissing | symbol-absent | s | a refusal only | fakeMissing(0)==!0")
check "a contract that a stub which always answers an error satisfies is an error" 2 "alwayserror=" "$t"

t=$(table refusepos "m-4 | fakeMissing | symbol-absent | s | a refusal and a value | fakeMissing(0)==!0; fakeMissing(&x)==OK; x==5")
check "a refusal beside a positive step is fine" 0 "1 red for their reason" "$t"

t=$(table refonly "m-5 | fakeMissing | symbol-absent | s | refusal-only: nothing else is known | fakeMissing(0)==!0")
check "a row that says refusal-only may hold only refusals" 0 "1 refusal-only" "$t"
check "a refusal-only entry is listed apart from the red ones" 0 "refusal-only-ok m-5 fakeMissing" "$t"
check "a refusal-only entry is not counted as red" 0 "0 red for their reason" "$t"

t=$(table refpass "m-7 | fakeAlwaysNo | symbol-absent | s | refusal-only: nothing else is known | fakeAlwaysNo(0)==!0")
check "a refusal-only entry that passes says the function is not judged" 1 "refusals-there m-7 fakeAlwaysNo: the refusals are there, the function itself is not judged" "$t"
check "a refusal-only entry that passes is never move-to-covered" 1 "^refusals-there" "$t"
if grep -q "now-passes" "$W/out"; then bad "a refusal-only entry that passes must not say now-passes"; else ok "a refusal-only entry that passes does not say now-passes"; fi

t=$(table reflie "m-8 | fakeMissing | symbol-absent | s | refusal-only: but a step works | fakeMissing(0)==!0; fakeMissing(&x)==OK; x==5")
check "the word refusal-only is an error when the contract has a step that works" 2 "drop the word" "$t"

t=$(table weak "m-9 | fakeSet | symbol-absent | s | says ok | fakeSet(1)==OK")
check "a contract that a function that does nothing satisfies is an error" 2 "error" "$t"
t=$(table weak2 "m-10 | fakeMissing | symbol-absent | s | refuses and says ok | fakeMissing(0)==!0; fakeMissing(1)==OK")
check "a contract with a step that says OK and no value is listed" 0 "weak-contract m-10" "$t"
check "the summary counts the weak contracts" 0 "1 weak contracts" "$t"

t=$(table offset "m-11 | fakeAtOffset | symbol-absent | s | writes at the address | fakeAtOffset(&x+8)==OK; x:8+8==42")
check "an address with an offset reaches the function at that offset" 1 "now-passes m-11" "$t"
t=$(table offsetbad "m-12 | fakeAtOffset | symbol-absent | s | writes at the address | fakeAtOffset(&x+8)==OK; x==42")
check "a function that writes at the offset does not write at the start" 1 "x is 0, the documentation says 42" "$t"
t=$(table widthbad "m-13 | fakeAtOffset | symbol-absent | s | an address has no width | fakeAtOffset(&x:4)==OK; x==42")
check "the width of an address is an error" 2 "error" "$t"

t=$(table cb "m-6 | fakeCallback | symbol-absent | s | the callback runs once | set n:4 = 0; fakeCallback(CallbackCount, &n)==OK; n:4==1")
check "the callback of the engine runs and counts" 1 "now-passes m-6" "$t"

_g=$(printf '@each K=a&b X=c\\d/e\n{K}|{V}|{V1}|{V2}\n@end\n' | awk -f "$HERE/expand.awk")
if [ "$_g" = "K|a&b|a&b|
X|c\\d/e|c\\d|e" ]; then
	ok "a generator keeps & and \\ of an item as they are"
else
	bad "a generator keeps & and \\ of an item as they are: $_g"
fi
printf '@each K=a\nx\n' | awk -f "$HERE/expand.awk" >/dev/null 2>&1
[ $? -ne 0 ] && ok "an @each without @end is refused" || bad "an @each without @end is refused"

t=$(table suffix "b-1 | fakeGet | symbol-absent | s | x | fakeSet(7)==OK; fakeGet(&x)==123OK; x==7")
check "a number followed by a name is not read as the name" 2 "error" "$t"

t=$(table broad "b-2 | fakeUnsupported | not-supported | s | it answers not-supported | fakeUnsupported(&x)==!0; x==3")
check "a broad expectation does not turn not-supported into now-passes" 0 "1 red for their reason" "$t"

# the engine alone, without the self-test pass of the runner: an absent
# function does not excuse a contract that cannot be read or judges nothing
cc -std=gnu11 -o "$W/probe" "$HERE/red_probe.c" -ldl || exit 99
t=$(table direct1 "b-3 | fakeMissing | symbol-absent | s | x | fakeMissing(&x==OK; x==5")
"$W/probe" "$W/lib" "$t" >"$W/out" 2>&1
[ $? -eq 2 ] && ok "direct mode: an absent function with an unreadable contract is an error" ||
    bad "direct mode: an absent function with an unreadable contract is an error"
t=$(table direct2 "b-4 | fakeMissing | symbol-absent | s | x | fakeMissing(1)==OK")
"$W/probe" "$W/lib" "$t" >"$W/out" 2>&1
[ $? -eq 2 ] && ok "direct mode: an absent function with a blunt contract is an error" ||
    bad "direct mode: an absent function with a blunt contract is an error"
"$W/probe" --selftest "$W/lib" "$t" >"$W/out" 2>&1
[ $? -eq 2 ] && ok "the self-test form takes tables only" || bad "the self-test form takes tables only"

t=$(table quoted "b-5 | fakeStrLen | symbol-absent | s | a string may hold ; | fakeStrLen(\"a;b\", &x)==OK; x==3")
check "a string that holds a semicolon is one argument" 1 "now-passes b-5" "$t"
t=$(table quoted2 "b-6 | fakeStrLen | symbol-absent | s | a string may hold & | fakeFive(&x)==OK; fakeStrLen(\"&x\", &y)==OK; x==5; y==2")
check "an ampersand in a string does not make an output" 1 "now-passes b-6" "$t"

t=$(table extreme "b-7 | fakeMissing | symbol-absent | s | the largest value | fakeMissing(&x)==OK; x==9223372036854775807")
check "the extreme values of a long are judged without overflow" 0 "1 red for their reason" "$t"

_g=$(printf '@each {V2}=a/b\n{K}|{V}|{V1}\n@end\n' | awk -f "$HERE/expand.awk")
[ "$_g" = "{V2}|a/b|a" ] && ok "a generator does not read again what it inserted" ||
    bad "a generator does not read again what it inserted: $_g"

echo "red_set_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
