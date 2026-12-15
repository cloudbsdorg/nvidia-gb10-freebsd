#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_rows_harness_test.sh - the native-rows harness (tests/native-rows, Track #2371) on fake programs, no GPU, no
# module loaded, no boot:
#   (a) the providers register themselves: the registry lists the files of providers/ (and a provider file added to
#       another directory), the core names none;
#   (b) every row is written with its layer and validates against schema/native-row-1.schema.json; the summary
#       validates against schema/native-rows-summary-1.schema.json;
#   (c) a requirement is met only by a native row: native rows passing give pass; a linux row that passed with no
#       native row beside it is linux-only and fails the run; missing programs are skips and leave the run incomplete;
#   (d) a native row fails when a Linux-layer module is loaded while it runs (a fake kldstat), and is an error when the
#       module list cannot be read; a linux row is not held to it;
#   (e) a native provider whose row runs through a Linux launcher is refused whatever the command; a deadline, an option error,
#       a program that cannot run and a requirement with a row that did not run (partial) are read as stated in the man page;
#   (f) summarize refuses an unlabelled row; --json and --jsonl are one document and one object per line.
#
# Run: TMPDIR=<scratch dir> sh tests/native_rows_harness_test.sh
# TMPDIR must name an existing scratch directory; the system /tmp is never used.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "native_rows_harness_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PYTHON=${PYTHON:-/usr/local/bin/python3}
[ -x "$PYTHON" ] || { echo "native_rows_harness_test: $PYTHON is not executable (set PYTHON)" >&2; exit 99; }
NR="$PYTHON -I $repo/tests/native-rows/native-rows"
VALID="$PYTHON -I $repo/tests/libnvrm/schema_validate.py"
T=$(mktemp -d "$TMPDIR/native-rows-harness.XXXXXX") || exit 99
trap 'rm -rf "$T"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
no() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect() {	# expect <want> <got> <what>
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (got $2, want $1)"; fi
}
field() { $PYTHON -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$1" "$2"; }

# the fakes: programs that print what the real ones print, a clean module list and one with a LinuxKPI module
BIN=$T/bin; REPO=$T/repo
mkdir -p "$BIN" "$REPO/tests" "$REPO/scripts"
mkexe() { printf '#!/bin/sh\n%s\n' "$2" > "$1"; chmod 755 "$1"; }
mkexe "$BIN/uvm_ioctl_test" 'echo "uvm_ioctl_test: 41 checks, 0 failed"'
mkexe "$BIN/cuda_launch_probe" 'echo "PASS saxpy"; echo "PASS revblock"'
mkexe "$BIN/nvptx-compile" 'exit 0'
printf 'ok one\nok two\npassed: 2 failed: 0\n' > "$T/suite.out"
for s in libcuda_test.sh libcudart_test.sh; do printf '#!/bin/sh\ncat %s\n' "$T/suite.out" > "$REPO/tests/$s"; done
printf '#!/bin/sh\necho "vecadd PASS"\n' > "$REPO/scripts/run-linux-cuda.sh"
cat > "$T/kld-clean" <<'EOF'
Id Refs Address                Size Name
 1   12 0xffff000000200000  1d1f000 kernel
        Contains modules:
                Id Name
                 1 kernel
                 2 uhub/usb_linux
                 3 lkpi_iic/iicbus
 2    1 0xffff000001f00000   1a000 nvidia.ko
        Contains modules:
                Id Name
                 9 nvidia
EOF
{ cat "$T/kld-clean"; cat <<'EOF'
 3    1 0xffff000002000000   9a000 linuxkpi.ko
        Contains modules:
                Id Name
                10 linuxkpi
EOF
} > "$T/kld-linux"
mkexe "$BIN/kldstat-clean" "cat $T/kld-clean"
mkexe "$BIN/kldstat-linux" "cat $T/kld-linux"
mkexe "$BIN/kldstat-broken" 'exit 1'
env_clean() { env NATIVE_ROWS_BIN=$BIN NATIVE_ROWS_REPO=$REPO NATIVE_ROWS_KLDSTAT=$BIN/kldstat-clean TMPDIR=$T "$@"; }

# (a) the registry
env_clean $NR list --json > "$T/list.json"; expect 0 $? "list exits 0"
expect "cuda-launch,cuda-runtime,linux-cuda,uvm-ioctl" "$(field "$T/list.json" "','.join(p['provider'] for p in d['providers'])")" "list shows the four providers of providers/"
expect "native,native,linux,native" "$(field "$T/list.json" "','.join(p['layer'] for p in d['providers'])")" "each provider says its layer"
expect "True" "$(field "$T/list.json" "[p['comparison'] for p in d['providers'] if p['provider']=='linux-cuda'][0]")" "the linux provider is a comparison"
expect "not native" "$(field "$T/list.json" "[p['label'] for p in d['providers'] if p['provider']=='linux-cuda'][0]")" "and is labelled not native"
mkdir -p "$T/prov"; cp "$repo"/tests/native-rows/providers/*.py "$T/prov/"
cat > "$T/prov/extra_probe.py" <<'EOF'
import registry
import rows
registry.register(registry.Provider("extra-probe", rows.LAYER_NATIVE, "extra-req",
                 lambda env: [registry.RowSpec("extra.row", ["true"], 5, registry.exit_check)]))
EOF
env_clean NATIVE_ROWS_PROVIDERS=$T/prov $NR list --jsonl > "$T/list.jsonl"; expect 0 $? "list --jsonl exits 0 with an added provider file"
grep -q '"provider": "extra-probe"' "$T/list.jsonl" && ok "a provider file added to the directory registers itself, no edit to the core" || no "the added provider is not listed"
expect 5 "$(wc -l < "$T/list.jsonl" | tr -d ' ')" "list --jsonl is one object per provider"

# (b), (c) a full run on the fakes
env_clean $NR run --out "$T/run1" 2> /dev/null > "$T/run1.out"; expect 0 $? "every native row passing gives exit 0"
expect PASS "$(tail -1 "$T/run1.out" | tr a-z A-Z)" "the text ends with PASS"
$VALID "$repo/schema/native-row-1.schema.json" "$T/run1/results.jsonl" > /dev/null; expect 0 $? "every row validates against native-row-1.schema.json"
$VALID "$repo/schema/native-rows-summary-1.schema.json" "$T/run1/summary.json" > /dev/null 2>&1 || {
	# the validator reads one JSON value per line: give it the document on one line
	$PYTHON -I -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))))' "$T/run1/summary.json" > "$T/run1.sum.l"
	$VALID "$repo/schema/native-rows-summary-1.schema.json" "$T/run1.sum.l" > /dev/null
}
expect 0 $? "the summary validates against native-rows-summary-1.schema.json"
expect "native,native,native,native,linux" "$($PYTHON -I -c 'import json,sys; print(",".join(json.loads(l)["layer"] for l in open(sys.argv[1])))' "$T/run1/results.jsonl")" "every row line carries its layer (four native, the comparison linux)"
grep -q '^pass  *not native  *cuda.vecadd-linux' "$T/run1.out" && ok "the comparison row is printed as not native" || no "the comparison row is not marked: $(grep vecadd "$T/run1.out")"
expect "cuda-launch=met,cuda-runtime=met,uvm-ioctl=met" "$(field "$T/run1/summary.json" "','.join('%s=%s' % (r['requirement'], r['state']) for r in d['requirements'])")" "the three native requirements are met"
expect cuda.vecadd-linux "$(field "$T/run1/summary.json" "','.join(d['comparison_rows'])")" "the linux row is listed as a comparison"

# a linux pass is not a native pass: remove the native launch probe, keep the linux sample
mkdir -p "$T/bin2"; for f in uvm_ioctl_test; do cp "$BIN/$f" "$T/bin2/$f"; done
cp "$BIN/kldstat-clean" "$T/bin2/"
env NATIVE_ROWS_BIN=$T/bin2 NATIVE_ROWS_REPO=$REPO NATIVE_ROWS_KLDSTAT=$T/bin2/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run2" 2> /dev/null > "$T/run2.out"; _rc=$?
expect 1 "$_rc" "a linux pass with no native pass for the same requirement exits 1"
expect linux-only "$(field "$T/run2/summary.json" "[r['state'] for r in d['requirements'] if r['requirement']=='cuda-launch'][0]")" "the requirement reads linux-only"
expect fail "$(field "$T/run2/summary.json" "d['verdict']")" "the verdict is fail"
grep -q 'skip .*cuda.launch-probe.*not available: cuda_launch_probe' "$T/run2.out" && ok "the native launch row is a skip that names the missing program" || no "no skip line: $(grep launch "$T/run2.out")"

# nothing at all available natively and no linux sample: incomplete
mkdir -p "$T/bin3"; cp "$BIN/kldstat-clean" "$T/bin3/"; mkdir -p "$T/repo3"
env NATIVE_ROWS_BIN=$T/bin3 NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/bin3/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run3" 2> /dev/null > /dev/null; expect 3 $? "every program missing is incomplete (exit 3)"

# (d) a Linux-layer module while a native row runs
env_clean NATIVE_ROWS_KLDSTAT=$BIN/kldstat-linux $NR run --out "$T/run4" --rows uvm.ioctl-suite 2> /dev/null > "$T/run4.out"; expect 1 $? "a LinuxKPI module loaded during a native row exits 1"
grep -q 'Linux-layer module is loaded before or after a native row (linuxkpi.ko); unload it (kldunload)' "$T/run4.out" && ok "the row says which module was loaded" || no "the row does not name the module: $(cat "$T/run4.out")"
first_result() { $PYTHON -I -c 'import json,sys; print(json.loads(open(sys.argv[1]).readline())["result"])' "$1"; }
expect fail "$(first_result "$T/run4/results.jsonl")" "the row result is fail although the program passed"
env_clean NATIVE_ROWS_KLDSTAT=$BIN/kldstat-broken $NR run --out "$T/run5" --rows uvm.ioctl-suite 2> /dev/null > /dev/null; expect 1 $? "an unreadable module list is not a pass (exit 1)"
expect error "$(first_result "$T/run5/results.jsonl")" "the row result is error"
env_clean NATIVE_ROWS_KLDSTAT=$BIN/kldstat-linux $NR run --out "$T/run6" --rows cuda.vecadd-linux 2> /dev/null > /dev/null
expect pass "$(first_result "$T/run6/results.jsonl")" "a linux row is not held to the module rule: it passes with LinuxKPI loaded"

# (e) a native provider through a Linux launcher is refused
mkdir -p "$T/prov2"
cat > "$T/prov2/bad.py" <<'EOF'
import registry
import rows
registry.register(registry.Provider("bad-native", rows.LAYER_NATIVE, "bad-req",
                 lambda env: [registry.RowSpec("bad.row", ["sh", "/x/run-linux-cuda.sh", "cuda_vecadd"], 5, registry.exit_check)]))
EOF
env_clean NATIVE_ROWS_PROVIDERS=$T/prov2 $NR list > "$T/bad.out" 2>&1; expect 2 $? "a native row that runs through a Linux launcher is refused (exit 2)"
grep -q 'native row bad.row runs through the Linux launcher' "$T/bad.out" && ok "the refusal names the row and the launcher" || no "the refusal is: $(cat "$T/bad.out")"
printf 'raise RuntimeError("broken")\n' > "$T/prov2/bad.py"
env_clean NATIVE_ROWS_PROVIDERS=$T/prov2 $NR list > "$T/bad.out" 2>&1; expect 2 $? "a provider file that cannot be imported is an error (exit 2)"
grep -q 'provider file bad.py' "$T/bad.out" && ok "and it names the file" || no "it does not name the file: $(cat "$T/bad.out")"

# (f) summarize and the output modes
printf '{"row":"x","result":"pass"}\n' > "$T/unl.jsonl"
$NR summarize "$T/unl.jsonl" > "$T/unl.out"; expect 1 $? "summarize refuses a row with no layer (exit 1)"
grep -q '^problem: line 1' "$T/unl.out" && ok "it names the line" || no "it does not name the line: $(cat "$T/unl.out")"
env_clean $NR summarize "$T/run1/results.jsonl" --json > "$T/sum.json"; expect 0 $? "summarize of a good run exits 0"
expect pass "$(field "$T/sum.json" "d['summary']['verdict']")" "summarize --json carries the summary"
env_clean $NR run --jsonl > "$T/stream.jsonl"; expect 0 $? "run --jsonl exits 0"
expect 6 "$(wc -l < "$T/stream.jsonl" | tr -d ' ')" "run --jsonl is one object per row (five) and the summary"
$NR --help > /dev/null; expect 0 $? "--help exits 0"
$NR > /dev/null 2>&1; expect 2 $? "no arguments exit 2"
$NR frobnicate > /dev/null 2>&1; expect 2 $? "an unknown command exits 2"
env_clean $NR run --rows no.such.row > /dev/null 2>&1; expect 2 $? "an unknown row exits 2"

# the rows of the linux layer run last: a comparison that leaves LinuxKPI loaded does not fail a native row
printf 'Id Refs Address Size Name\n 1 1 0xffff000000200000 1d1f000 kernel\n' > "$T/state-clean"
cp "$T/kld-linux" "$T/state-linux"
mkexe "$BIN/kldstat-state" "cat \$(cat $T/state-file)"
echo "$T/state-clean" > "$T/state-file"
printf '#!/bin/sh\necho %s > %s\necho "vecadd PASS"\n' "$T/state-linux" "$T/state-file" > "$REPO/scripts/run-linux-cuda.sh"
env_clean NATIVE_ROWS_KLDSTAT=$BIN/kldstat-state $NR run --out "$T/run7" > /dev/null 2>&1
expect 0 $? "a comparison row that leaves LinuxKPI loaded does not fail the native rows (exit 0)"
expect cuda.vecadd-linux "$($PYTHON -I -c 'import json,sys; print(json.loads(open(sys.argv[1]).readlines()[-1])["row"])' "$T/run7/results.jsonl")" "the linux row is the last row written"
printf '#!/bin/sh\necho "vecadd PASS"\n' > "$REPO/scripts/run-linux-cuda.sh"

# a requirement with a native row that did not run is partial, not met
mv "$REPO/tests/libcuda_test.sh" "$T/libcuda_test.sh.away"
env_clean $NR run --out "$T/run8" > /dev/null 2>&1
expect 3 $? "a requirement with one native row skipped is incomplete (exit 3)"
expect partial "$(field "$T/run8/summary.json" "[r['state'] for r in d['requirements'] if r['requirement']=='cuda-runtime'][0]")" "and reads partial"
mv "$T/libcuda_test.sh.away" "$REPO/tests/libcuda_test.sh"

# a suite that printed nothing checked nothing
mkdir -p "$T/binq"
cp "$BIN/kldstat-clean" "$T/binq/"
mkexe "$T/binq/uvm_ioctl_test" 'exit 0'
env NATIVE_ROWS_BIN=$T/binq NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/binq/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run9" --rows uvm.ioctl-suite > /dev/null 2>&1
expect 1 $? "an ioctl suite that exits 0 and prints nothing is a fail"

# a need is searched in NATIVE_ROWS_BIN and PATH, never in the current directory; a file that cannot run is not a crash
mkdir -p "$T/cwd" "$T/binx" "$T/binn"
cp "$BIN/kldstat-clean" "$T/binx/"
cp "$BIN/kldstat-clean" "$T/binn/"
mkexe "$T/cwd/uvm_ioctl_test" 'echo x'
( cd "$T/cwd" && env NATIVE_ROWS_BIN=$T/binx NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/binx/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run10" --rows uvm.ioctl-suite > "$T/run10.out" 2>&1 )
expect skip "$(first_result "$T/run10/results.jsonl")" "a program in the current directory only is not found: the row is a skip"
grep -q 'NATIVE_ROWS_BIN and PATH, a file under NATIVE_ROWS_REPO' "$T/run10.out" && ok "the skip says where it looked" || no "the skip does not say where it looked"
printf '#!/bin/sh\necho x\n' > "$T/binn/uvm_ioctl_test"
chmod 644 "$T/binn/uvm_ioctl_test"
env NATIVE_ROWS_BIN=$T/binn NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/binn/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run11" --rows uvm.ioctl-suite > "$T/run11.out" 2>&1
[ -s "$T/run11/summary.json" ] && ok "a program that cannot run leaves a summary, not a traceback" || no "no summary after a program that cannot run: $(tail -3 "$T/run11.out")"

# the deadline: a row that blocks is stopped, with its detail, and the run goes on
mkfifo "$T/fifo"
mkdir -p "$T/prov3"
cat > "$T/prov3/blocker.py" <<EOF
import registry
import rows
registry.register(registry.Provider("blocker", rows.LAYER_NATIVE, "blocker-req",
                 lambda env: [registry.RowSpec("blocker.row", ["cat", "$T/fifo"], 1, registry.exit_check),
                              registry.RowSpec("after.row", ["true"], 5, registry.exit_check)]))
EOF
env_clean NATIVE_ROWS_PROVIDERS=$T/prov3 $NR run --out "$T/run12" > "$T/run12.out" 2>&1
grep -q 'stopped after 1 s' "$T/run12/results.jsonl" && ok "a row that blocks is stopped at its deadline and says so" || no "no deadline row: $(cat "$T/run12.out")"
expect 2 "$(wc -l < "$T/run12/results.jsonl" | tr -d ' ')" "the row after the blocked one still ran"

# options: a missing value, an option the command does not take, --help after a command
$NR run --out > "$T/o1.out" 2>&1
expect 2 $? "run --out with no value exits 2"
grep -q -- '--out needs a value' "$T/o1.out" && ok "and says which option" || no "it does not say which option: $(head -1 "$T/o1.out")"
$NR summarize "$T/run1/results.jsonl" --out x > "$T/o2.out" 2>&1
expect 2 $? "summarize --out exits 2 (the command does not take it)"
grep -q 'summarize does not take --out' "$T/o2.out" && ok "and says so" || no "it does not say so: $(head -1 "$T/o2.out")"
$NR list --hlep > /dev/null 2>&1
expect 2 $? "a mistyped option exits 2"
$NR run --help > /dev/null 2>&1
expect 0 $? "--help after a command prints the usage and exits 0"

# an empty PATH entry is not the current directory; a subset list that names nothing is a usage error
( cd "$T/cwd" && env NATIVE_ROWS_BIN=$T/binx NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/binx/kldstat-clean PATH=/bin::/usr/bin: TMPDIR=$T $NR run --out "$T/run13" --rows uvm.ioctl-suite > /dev/null 2>&1 )
expect skip "$(first_result "$T/run13/results.jsonl")" "a program in the current directory is not found through an empty PATH entry either"
$NR run --rows , > /dev/null 2>&1
expect 2 $? "run --rows , (no row name) exits 2"
$NR summarize > "$T/o3.out" 2>&1
expect 2 $? "summarize with no file exits 2"
grep -q 'summarize needs one FILE' "$T/o3.out" && ok "and says what it needs" || no "it does not say what it needs: $(head -1 "$T/o3.out")"
printf '{"schema":"native-row/1","schema_version":1,"row":"x","layer":"native","provider":"p","requirement":[],"result":"pass","detail":""}\n' > "$T/typed.jsonl"
$NR summarize "$T/typed.jsonl" > "$T/typed.out" 2>&1
expect 1 $? "a row whose requirement is not a string is a problem line, not a crash (exit 1)"
grep -q '^problem: line 1' "$T/typed.out" && ok "and the line is named" || no "the line is not named: $(head -2 "$T/typed.out")"

# the probe's library path keeps what the caller had, behind NATIVE_ROWS_BIN
mkexe "$T/bin4-probe" 'echo "$LD_LIBRARY_PATH" > "$LDOUT"; echo "PASS saxpy"; echo "PASS revblock"'
mkdir -p "$T/bin4"
cp "$BIN/kldstat-clean" "$BIN/nvptx-compile" "$T/bin4/"
cp "$T/bin4-probe" "$T/bin4/cuda_launch_probe"
env NATIVE_ROWS_BIN=$T/bin4 NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/bin4/kldstat-clean PATH=/bin:/usr/bin LD_LIBRARY_PATH=/opt/own LDOUT=$T/ld.out TMPDIR=$T $NR run --out "$T/run14" --rows cuda.launch-probe > /dev/null 2>&1
expect "$T/bin4:/opt/own" "$(cat "$T/ld.out" 2> /dev/null)" "the probe gets NATIVE_ROWS_BIN and the caller's own LD_LIBRARY_PATH"

# output that is not UTF-8 is a row, not a crash; a suite that printed only indented lines checked nothing
mkdir -p "$T/bin5"
cp "$BIN/kldstat-clean" "$BIN/nvptx-compile" "$T/bin5/"
mkexe "$T/bin5/cuda_launch_probe" 'printf "\377\n"; echo "PASS saxpy"; echo "PASS revblock"'
env NATIVE_ROWS_BIN=$T/bin5 NATIVE_ROWS_REPO=$T/repo3 NATIVE_ROWS_KLDSTAT=$T/bin5/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run15" --rows cuda.launch-probe > /dev/null 2>&1
expect pass "$(first_result "$T/run15/results.jsonl")" "a program that prints a byte that is not UTF-8 still gives its row"
mkdir -p "$T/repo5/tests"
printf '#!/bin/sh\nprintf "\\tonly an indented line\\n"\n' > "$T/repo5/tests/libcuda_test.sh"
cp "$T/repo5/tests/libcuda_test.sh" "$T/repo5/tests/libcudart_test.sh"
env NATIVE_ROWS_BIN=$T/bin5 NATIVE_ROWS_REPO=$T/repo5 NATIVE_ROWS_KLDSTAT=$T/bin5/kldstat-clean PATH=/bin:/usr/bin TMPDIR=$T $NR run --out "$T/run16" --rows cuda.libcuda-suite > /dev/null 2>&1
expect fail "$(first_result "$T/run16/results.jsonl")" "a suite that printed only an indented line is a fail"

# a path that cannot be made, a provider directory that is not there, an option that swallows the next one: exit 2, no traceback
env_clean $NR run --out /dev/null/x > "$T/e1.out" 2>&1
expect 2 $? "run --out under a file exits 2"
grep -q 'cannot write the results' "$T/e1.out" && ok "and says what it could not write" || no "it does not say: $(head -2 "$T/e1.out")"
env_clean NATIVE_ROWS_PROVIDERS=$T/no-such-dir $NR list > "$T/e2.out" 2>&1
expect 2 $? "a provider directory that is not there exits 2"
grep -q 'cannot read the provider directory' "$T/e2.out" && ok "and names it" || no "it does not name it: $(head -2 "$T/e2.out")"
( cd "$T" && env_clean $NR run --out --json > "$T/e3.out" 2>&1 )
expect 2 $? "run --out --json exits 2 (the value of --out is missing)"
[ -d "$T/--json" ] && no "a directory named --json was made" || ok "and no directory named --json is made"

# the text says what each state means and what was written
grep -q 'requirement cuda-launch  *linux-only  *only a linux row passed it' "$T/run2.out" && ok "a state is followed by what it means" || no "no hint after the state: $(grep requirement "$T/run2.out")"
grep -q 'wrote .*results.jsonl' "$T/run1.out" && ok "the text says where the files are" || no "the text does not say where the files are"
printf '{"row":"x","result":"pass"}\n' > "$T/unl2.jsonl"
$NR summarize "$T/unl2.jsonl" 2>&1 | grep -q 'valid layer' && ok "the problem line of an unlabelled row talks about the layer" || no "the problem line does not name the layer"

# the man page lints and names every command, option and variable of --help
mandoc -T lint -W warning "$repo/man/native-rows.1" > "$T/lint.out" 2>&1; _rc=$?
[ "$_rc" -eq 0 ] && [ ! -s "$T/lint.out" ] && ok "man/native-rows.1: mandoc -T lint -W warning is quiet" || no "man/native-rows.1 lint: rc=$_rc $(tr '\n' ' ' < "$T/lint.out")"
_miss=
for _w in list run summarize out rows json jsonl help NATIVE_ROWS_BIN NATIVE_ROWS_REPO NATIVE_ROWS_KLDSTAT NATIVE_ROWS_PROVIDERS; do
	$NR --help | grep -q -w -- "$_w" || _miss="$_miss (not in --help)$_w"
	grep -q -w -- "$_w" "$repo/man/native-rows.1" || _miss="$_miss (not in the page)$_w"
done
[ -z "$_miss" ] && ok "--help and the man page name every command, option and variable" || no "these are missing:$_miss"

printf '\n%s passed, %s failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
