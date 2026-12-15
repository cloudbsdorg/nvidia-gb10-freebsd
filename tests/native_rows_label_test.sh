#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_rows_label_test.sh - every row of the native-tools test-boot kit carries a layer label, native or linux, and
# a numbered schema version (Track #2371), and a summary that counts a linux row as a pass for a native requirement
# fails:
#   (a) the row() of the rc one-shot writes "layer":"native" and "schema_version":1 on every row;
#   (b) summarize.py reads the label: a planned row of the linux layer is a fail (a native requirement is met only by
#       a native row), a row of the linux layer that is not planned is a comparison (listed, never counted), a row with
#       no label or with a label that is neither native nor linux is an error;
#   (c) summary.json is native-tools-summary/2: every row has its layer, the linux rows are listed apart from the
#       native ones, and the document validates against native-tools-summary.schema.json, which refuses a wrong layer.
#
# Run: TMPDIR=<scratch dir> sh tests/native_rows_label_test.sh
# TMPDIR must name an existing scratch directory; the system /tmp is never used.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "native_rows_label_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KIT=$repo/tests/native-tools-testboot
PYTHON=${PYTHON:-/usr/local/bin/python3}
[ -x "$PYTHON" ] || { echo "native_rows_label_test: $PYTHON is not executable (set PYTHON)" >&2; exit 99; }
PY="$PYTHON -I"
SUMM="$PY $KIT/summarize.py"
VALID="$PY $repo/tests/libnvrm/schema_validate.py $KIT/native-tools-summary.schema.json"
T=$(mktemp -d "$TMPDIR/native-rows-label.XXXXXX") || exit 99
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

planned=$($SUMM --planned)
nplanned=$(echo $planned | wc -w | tr -d ' ')
ran=$((nplanned - 1))	# every planned row but done
for _row in nvrm-info gpu-verify; do
	case " $planned " in *" $_row "*) ;; *) echo "native_rows_label_test: $_row is not a planned row" >&2; exit 99 ;; esac
done

# (a) the rc one-shot's row()
RC=$KIT/nvidia_native_tools_testboot
sed -n '/^row()/,/^}/p' "$RC" > "$T/row.sh"
[ -s "$T/row.sh" ] && ok "row() is in the rc one-shot" || no "row() is not in the rc one-shot"
OUT=$T/out; mkdir -p "$OUT"
export OUT
(. "$T/row.sh"; row env-before pass "a detail" > /dev/null; row load fail 'with "quotes" and \ slash' > /dev/null)
expect 2 "$(wc -l < "$OUT/results.jsonl" | tr -d ' ')" "row() writes one line per row"
while IFS= read -r _l; do
	printf '%s\n' "$_l" | $PY -c 'import json,sys; d=json.loads(sys.stdin.read()); sys.exit(0 if d.get("layer")=="native" and d.get("schema_version")==1 and sorted(d)==["detail","layer","row","schema_version","status"] else 1)' \
	    && ok "row() line is labelled native with schema_version 1: $(printf '%s' "$_l" | cut -c1-40)" || no "row() line is not labelled: $_l"
done < "$OUT/results.jsonl"

ROWSCHEMA="$PY $repo/tests/libnvrm/schema_validate.py $repo/schema/native-tools-row-1.schema.json"
$ROWSCHEMA "$OUT/results.jsonl" > /dev/null; expect 0 $? "the rows row() wrote validate against schema/native-tools-row-1.schema.json"
printf '{"row":"x","status":"pass","detail":"d","layer":"windows","schema_version":1}\n' > "$T/badrow.jsonl"
$ROWSCHEMA "$T/badrow.jsonl" > /dev/null 2>&1; expect 1 $? "the row schema refuses a layer that is neither native nor linux"
printf '{"row":"x","status":"pass","detail":"d","schema_version":1}\n' > "$T/badrow.jsonl"
$ROWSCHEMA "$T/badrow.jsonl" > /dev/null 2>&1; expect 1 $? "the row schema refuses a row with no layer"

# mkrun <dir> <default status> [<row>=<status>[:<layer>] ...]; a layer of "-" leaves the key out
mkrun() {
	_dir=$1; _def=$2; shift 2
	mkdir -p "$_dir"; : > "$_dir/results.jsonl"
	for _r in $planned; do
		_s=$_def
		[ "$_r" = done ] && _s=info
		_l=native
		for _o in "$@"; do
			[ "${_o%%=*}" = "$_r" ] || continue
			_v=${_o#*=}; _s=${_v%%:*}
			case $_v in *:*) _l=${_v#*:} ;; esac
		done
		if [ "$_l" = - ]; then
			printf '{"row":"%s","status":"%s","detail":"d"}\n' "$_r" "$_s" >> "$_dir/results.jsonl"
		else
			printf '{"row":"%s","status":"%s","detail":"d","layer":"%s","schema_version":1}\n' "$_r" "$_s" "$_l" >> "$_dir/results.jsonl"
		fi
	done
}
field() { $PY -c 'import json,sys; d=json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$1" "$2"; }
rowf() { field "$1" "[r['$3'] for r in d['rows'] if r['name']=='$2'][0]"; }
oneline() { $PY -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))))' "$1"; }

# (b) and (c): an all-native run
mkrun "$T/pass" pass
$SUMM "$T/pass" > "$T/pass.out"; expect 0 $? "a run of native rows exits 0"
expect native-tools-summary/2 "$(field "$T/pass/summary.json" "d['schema']")" "summary.json is native-tools-summary/2"
expect 2 "$(field "$T/pass/summary.json" "d['version']")" "its version is the integer 2"
expect $ran "$(field "$T/pass/summary.json" "len(d['native_rows'])")" "all $ran rows that ran are native rows"
expect 0 "$(field "$T/pass/summary.json" "len(d['linux_rows'])")" "no row is a linux row"
expect native "$(rowf "$T/pass/summary.json" nvrm-info layer)" "a row of the summary carries its layer"
oneline "$T/pass/summary.json" > "$T/pass.l"; $VALID "$T/pass.l" > /dev/null; expect 0 $? "the all-native summary validates against the schema"

# a linux row on a planned row: a native requirement is not met by it
mkrun "$T/lin" pass nvrm-info=pass:linux
$SUMM "$T/lin" > "$T/lin.out"; expect 1 $? "a linux row that passed a planned row exits 1"
expect FAIL "$(tail -1 "$T/lin.out")" "that run ends with FAIL"
expect fail "$(rowf "$T/lin/summary.json" nvrm-info status)" "the planned row is a fail, not a pass"
rowf "$T/lin/summary.json" nvrm-info detail | grep -q 'not native' && ok "its detail says the row is not native" || no "its detail does not say not native: $(rowf "$T/lin/summary.json" nvrm-info detail)"
expect linux "$(rowf "$T/lin/summary.json" nvrm-info layer)" "its layer stays linux in the summary"
expect $((ran - 1)) "$(field "$T/lin/summary.json" "len(d['native_rows'])")" "the linux row is not counted as a native row"
expect "" "$(field "$T/lin/summary.json" "','.join(d['linux_rows'])")" "linux_rows holds comparisons only: the planned row is not in it"
expect nvrm-info "$(field "$T/lin/summary.json" "','.join(d['answered_rows'])")" "the planned row the linux layer wrote is in answered_rows"
expect nvrm-info "$(field "$T/lin/summary.json" "','.join(d['failed_rows'])")" "the planned row is a failed row"
oneline "$T/lin/summary.json" > "$T/lin.l"; $VALID "$T/lin.l" > /dev/null; expect 0 $? "the summary with a linux row validates against the schema"
grep -q '^fail  *nvrm-info .*not native' "$T/lin.out" && ok "the text summary marks the row not native" || no "the text summary does not mark the row: $(grep nvrm-info "$T/lin.out")"

# a linux row that is not planned is a comparison: listed, never counted, never a verdict
mkrun "$T/cmp" pass
printf '{"row":"cuda-vecadd-linux","status":"pass","detail":"vecadd PASS","layer":"linux","schema_version":1}\n' >> "$T/cmp/results.jsonl"
$SUMM "$T/cmp" > "$T/cmp.out"; expect 0 $? "a passing linux comparison row leaves the verdict as it was (exit 0)"
expect cuda-vecadd-linux "$(field "$T/cmp/summary.json" "','.join(d['linux_rows'])")" "the comparison row is listed as a linux row"
expect $ran "$(field "$T/cmp/summary.json" "len(d['native_rows'])")" "and is not counted among the native rows"
printf '{"row":"cuda-vecadd-linux2","status":"fail","detail":"x","layer":"linux","schema_version":1}\n' >> "$T/cmp/results.jsonl"
$SUMM "$T/cmp" > /dev/null; expect 0 $? "a failing linux comparison row does not fail the native verdict either"

# a linux pass cannot stand in for a native row that did not run
mkrun "$T/skiplin" pass nvrm-s2-memory=not-available
printf '{"row":"nvrm-s2-memory-linux","status":"pass","detail":"x","layer":"linux","schema_version":1}\n' >> "$T/skiplin/results.jsonl"
$SUMM "$T/skiplin" > /dev/null; expect 3 $? "a linux pass beside a native not-available row leaves the run incomplete (exit 3)"

# no label, a wrong label
mkrun "$T/nolabel" pass nvrm-info=pass:-
$SUMM "$T/nolabel" > "$T/nolabel.out"; expect 1 $? "a planned row with no layer label exits 1"
expect error "$(rowf "$T/nolabel/summary.json" nvrm-info status)" "an unlabelled row is an error"
rowf "$T/nolabel/summary.json" nvrm-info detail | grep -q 'no "layer" field' && ok "its detail says there is no layer label" || no "its detail does not say it: $(rowf "$T/nolabel/summary.json" nvrm-info detail)"
mkrun "$T/badlabel" pass gpu-verify=pass:windows
$SUMM "$T/badlabel" > /dev/null; expect 1 $? "a row with a layer that is neither native nor linux exits 1"
expect error "$(rowf "$T/badlabel/summary.json" gpu-verify status)" "a wrong label is an error"
oneline "$T/badlabel/summary.json" > "$T/badlabel.l"; $VALID "$T/badlabel.l" > /dev/null; expect 0 $? "a summary with an error row of a wrong label still validates (the layer reads unlabelled)"
$PY -c 'import json,sys; d=json.load(open(sys.argv[1])); d["rows"][0]["layer"]="windows"; print(json.dumps(d))' "$T/pass/summary.json" > "$T/pass.bad"
$VALID "$T/pass.bad" > /dev/null 2>&1; expect 1 $? "the schema refuses a row whose layer is neither native nor linux"

# an unlabelled row is not a native row: it is listed nowhere as native and it fails the run
expect $((ran - 1)) "$(field "$T/nolabel/summary.json" "len(d['native_rows'])")" "an unlabelled row is not counted among the native rows"
expect nvrm-info "$(field "$T/nolabel/summary.json" "','.join(d['failed_rows'])")" "an unlabelled row is a failed row"
for _w in 'no "layer" field' 'must carry' 'status=pass'; do
	rowf "$T/nolabel/summary.json" nvrm-info detail | grep -q "$_w" && ok "the unlabelled row's detail says: $_w" || no "the unlabelled row's detail lacks: $_w"
done
rowf "$T/nolabel/summary.json" nvrm-info detail | grep -q '(native or linux)' && no "the unlabelled row's detail has the dangling (native or linux)" || ok "the unlabelled row's detail has no dangling fragment"

grep -q "^native rows that ran: $((ran - 1)), failed: 0 (none)" "$T/nolabel.out" && ok "an unlabelled row is not in the native failed count either" || no "the native line of the unlabelled run reads: $(grep '^native rows' "$T/nolabel.out")"
grep -q '^rows with no valid layer label or schema_version (each is an error): nvrm-info' "$T/nolabel.out" && ok "the text lists the unlabelled row on its own line" || no "the text does not list it: $(grep 'no valid label' "$T/nolabel.out")"
expect nvrm-info "$(field "$T/nolabel/summary.json" "','.join(d['unlabelled_rows'])")" "unlabelled_rows names it in summary.json"
grep -q 'unlabelled' "$KIT/ROWS.md" && ok "ROWS.md says what an unlabelled row looks like" || no "ROWS.md does not mention unlabelled"

# a clean run prints none of the three lists, and the summary's lists agree: failed = native_failed + answered + unlabelled
grep -q 'linux layer\|valid layer label\|comparison rows' "$T/pass.out" && no "a clean run prints a line for an empty list" || ok "a clean run prints no line for the empty lists"
expect "native-tools-summary/2" "$(field "$T/pass/summary.json" "'native-tools-summary/%d' % d['version']")" "the summary's schema string ends with its version number"
for _run in lin nolabel; do
	expect True "$(field "$T/$_run/summary.json" "sorted(d['failed_rows']) == sorted(d['native_failed_rows'] + d['answered_rows'] + d['unlabelled_rows'])")" "$_run: failed_rows is native_failed_rows, answered_rows and unlabelled_rows together"
	expect True "$(field "$T/$_run/summary.json" "not (set(d['answered_rows']) & set(d['linux_rows'])) and not (set(d['unlabelled_rows']) & set(d['native_rows']))")" "$_run: the lists do not overlap"
done
$SUMM --bogus 2>&1 | grep -q -- '--row-schema-version' && ok "the usage names --row-schema-version" || no "the usage does not name --row-schema-version"
$SUMM --bogus 2>&1 | grep -q -- '--planned' && ok "the usage names --planned" || no "the usage does not name --planned"

# the schema_version is honoured: a row of another version, or with none, is an error row
mkrun "$T/ver" pass
sed 's/"row":"nvrm-info","status":"pass","detail":"d","layer":"native","schema_version":1/"row":"nvrm-info","status":"pass","detail":"d","layer":"native","schema_version":2/' "$T/ver/results.jsonl" > "$T/ver/x"; mv "$T/ver/x" "$T/ver/results.jsonl"
$SUMM "$T/ver" > /dev/null; expect 1 $? "a row with schema_version 2 exits 1"
expect error "$(rowf "$T/ver/summary.json" nvrm-info status)" "a row of another schema_version is an error"
rowf "$T/ver/summary.json" nvrm-info detail | grep -q 'schema_version 2, want the integer 1' && ok "its detail names both versions" || no "its detail does not name the versions: $(rowf "$T/ver/summary.json" nvrm-info detail)"
mkrun "$T/nover" pass
sed 's/"row":"nvrm-info","status":"pass","detail":"d","layer":"native","schema_version":1/"row":"nvrm-info","status":"pass","detail":"d","layer":"native"/' "$T/nover/results.jsonl" > "$T/nover/x"; mv "$T/nover/x" "$T/nover/results.jsonl"
$SUMM "$T/nover" > /dev/null; expect 1 $? "a labelled row with no schema_version exits 1"

# the version is the integer 1: true and 1.0 are not it, and a row of another version reads as unlabelled whatever its layer
for _v in true 1.0 '"1"'; do
	mkrun "$T/vt" pass
	sed "s/\"row\":\"nvrm-info\",\"status\":\"pass\",\"detail\":\"d\",\"layer\":\"native\",\"schema_version\":1/\"row\":\"nvrm-info\",\"status\":\"pass\",\"detail\":\"d\",\"layer\":\"native\",\"schema_version\":$_v/" "$T/vt/results.jsonl" > "$T/vt/x"; mv "$T/vt/x" "$T/vt/results.jsonl"
	$SUMM "$T/vt" > /dev/null; expect 1 $? "schema_version $_v is not the integer 1: exit 1"
	expect error "$(rowf "$T/vt/summary.json" nvrm-info status)" "schema_version $_v makes an error row"
done
mkrun "$T/cmpver" pass
printf '{"row":"cuda-vecadd-linux","status":"pass","detail":"x","layer":"linux","schema_version":2}\n' >> "$T/cmpver/results.jsonl"
$SUMM "$T/cmpver" > /dev/null; expect 1 $? "a linux comparison row of schema_version 2 fails the run (its label cannot be trusted)"
expect cuda-vecadd-linux "$(field "$T/cmpver/summary.json" "','.join(d['unlabelled_rows'])")" "it is listed as unlabelled, not as a comparison"
mkrun "$T/planver" pass nvrm-info=pass:linux
sed 's/"row":"nvrm-info","status":"pass","detail":"d","layer":"linux","schema_version":1/"row":"nvrm-info","status":"pass","detail":"d","layer":"linux","schema_version":2/' "$T/planver/results.jsonl" > "$T/planver/x"; mv "$T/planver/x" "$T/planver/results.jsonl"
$SUMM "$T/planver" > /dev/null; expect 1 $? "a planned linux row of schema_version 2 exits 1"
rowf "$T/planver/summary.json" nvrm-info detail | grep -q '^this row has schema_version 2' && ok "its detail gives the version reason first, not a bare not native" || no "its detail is: $(rowf "$T/planver/summary.json" nvrm-info detail)"

# the row version is one number: the summarizer, the rc one-shot's row() and the row schema agree
_rv=$($SUMM --row-schema-version)
expect "$_rv" "$($PY -c 'import json,sys; print(json.load(open(sys.argv[1]))["properties"]["schema_version"]["const"])' "$repo/schema/native-tools-row-1.schema.json")" "the row schema's version is the summarizer's"
expect "$_rv" "$(head -1 "$OUT/results.jsonl" | $PY -c 'import json,sys; print(json.loads(sys.stdin.read())["schema_version"])')" "the version row() writes is the summarizer's"

# a failing linux comparison row is never a verdict: it does not turn a lost planned row from an error into not-run
mkrun "$T/lost" pass
grep -v '"row":"gpu-verify"' "$T/lost/results.jsonl" > "$T/lost/x"; mv "$T/lost/x" "$T/lost/results.jsonl"
printf '{"row":"cuda-vecadd-linux","status":"fail","detail":"x","layer":"linux","schema_version":1}\n' >> "$T/lost/results.jsonl"
$SUMM "$T/lost" > /dev/null; expect 1 $? "a lost planned row beside a failing linux comparison row exits 1 (not 3)"
expect error "$(rowf "$T/lost/summary.json" gpu-verify status)" "the lost row is an error, not not-run"

# the text names a planned row answered by the linux layer apart from the comparisons
grep -q '^planned rows written by the linux layer, not native (each is a fail; .*): nvrm-info' "$T/lin.out" && ok "the text lists the planned row the linux layer wrote, and says what to do" || no "the text does not list it: $(grep 'linux layer' "$T/lin.out")"
grep -q "^native rows that ran: $((ran - 1)), failed: 0 (none)" "$T/lin.out" && ok "the native count does not pair the rows that ran with a row outside them" || no "the native line reads: $(grep '^native rows' "$T/lin.out")"
grep '^linux comparison rows' "$T/lin.out" | grep -q nvrm-info && no "the planned row is called a comparison" || ok "the planned row is not called a comparison"
rowf "$T/lin/summary.json" nvrm-info detail | grep -q 'check the step that wrote this one' && ok "its detail says what to do" || no "its detail does not say what to do"

printf '\n%s passed, %s failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
