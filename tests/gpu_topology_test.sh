#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gpu_topology_test.sh - the multi-GPU decision layer (Track #2757): every
# fixture of tests/data/gpu-topology/ is replayed through gpu-topology --from
# and the roles, the per-pair paths and the ready-made environment the tool
# computes are asserted here.  The fixtures are the only test input: no DRM
# node is needed, no module is loaded, no root is required.
#
# The tool is found in APPC_GPU_TOPOLOGY, on PATH, in tools/gpu-topology/, or
# built from its source into the scratch directory; when it is nowhere, the
# suite says so once, with the remedy, and fails (it is the red half of the
# plan's item 0).
# Run: sh tests/gpu_topology_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
DATA=$REPO/tests/data/gpu-topology
PROVIDERS=$REPO/tools/gpu-topology/providers

[ "$(id -u)" -ne 0 ] || { echo "gpu_topology_test.sh: run as a normal user" >&2; exit 99; }
base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/gpu-topology.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then
		ok "$1"
	else
		bad "$1 (no line of $2 matches: $3)"
		if [ -r "$2" ]; then
			printf '  what the file holds:\n'
			sed 's/^/    /' "$2" | head -12
		fi
	fi
}
expect_not_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2" 2> /dev/null; then
		bad "$1 (a line of $2 matches: $3)"
		grep -E -e "$3" "$2" | head -5 | sed 's/^/    /'
	else
		ok "$1"
	fi
}

# ---- the tool ------------------------------------------------------------------------------
# The tool is looked for in four places, in this order: APPC_GPU_TOPOLOGY,
# PATH, tools/gpu-topology/gpu-topology, then a build from its source (a build
# is only attempted when cc exists).  When it is nowhere, the suite says so
# once, with the remedy, and fails: it is the red half of the plan's item 0.
TOOL=
if [ -n "${APPC_GPU_TOPOLOGY:-}" ]; then
	if [ -x "$APPC_GPU_TOPOLOGY" ]; then
		TOOL=$APPC_GPU_TOPOLOGY
	else
		printf 'gpu_topology_test.sh: APPC_GPU_TOPOLOGY=%s is set but is not an executable program\n' "$APPC_GPU_TOPOLOGY" >&2
		exit 2
	fi
elif command -v gpu-topology > /dev/null 2>&1; then
	TOOL=$(command -v gpu-topology)
elif [ -x "$REPO/tools/gpu-topology/gpu-topology" ]; then
	TOOL=$REPO/tools/gpu-topology/gpu-topology
elif [ -f "$REPO/tools/gpu-topology/gpu_topology.c" ]; then
	if command -v cc > /dev/null 2>&1; then
		_commit=$(git -C "$REPO" rev-parse --short HEAD 2> /dev/null || echo unknown)
		if cc -O2 -o "$W/gpu-topology" "$REPO"/tools/gpu-topology/gpu_topology*.c \
		    -I/usr/local/include -I/usr/local/include/libdrm -L/usr/local/lib -ldrm \
		    -DTOOL_COMMIT="\"$_commit\"" > "$W/cc.err" 2>&1; then
			TOOL=$W/gpu-topology
		else
			printf 'gpu_topology_test.sh: the tool does not build (the libdrm headers are expected under /usr/local/include and /usr/local/include/libdrm, and -ldrm under /usr/local/lib):\n' >&2
			sed 's/^/  /' "$W/cc.err" >&2
			exit 2
		fi
	fi
fi
if [ -z "$TOOL" ]; then
	printf 'gpu_topology_test.sh: gpu-topology not found; set APPC_GPU_TOPOLOGY=/path/to/gpu-topology, put gpu-topology on PATH, or carry tools/gpu-topology/gpu_topology.c and a C compiler (item 1 of the plan); the suite is red until the tool exists\n' >&2
	bad "gpu_topology_test.sh: the suite is red: gpu-topology does not exist yet, so no fixture can be replayed"
	printf 'gpu topology: %s ok, %s failed\n' "$(grep -c '^ok$' "$TALLY")" "$(grep -c '^bad$' "$TALLY")"
	exit 1
fi

# run_tool FIXTURE: replay one fixture; the summary lines the cases assert on
run_tool() { # FIXTURE
	"$TOOL" --from "$DATA/$1" --providers "$PROVIDERS" --json > "$W/$1.json" 2> "$W/$1.err"
	echo $? > "$W/$1.rc"
	python3 -I - "$W/$1.json" > "$W/$1.sum" <<'PYEOF'
import json, sys
try:
	d = json.load(open(sys.argv[1]))
except ValueError as e:
	print("PARSE-ERROR %s" % e)
	sys.exit(0)
for dev in d.get("devices", []):
	print("DEVICE %s %s %s" % (dev.get("node"), dev.get("role"), dev.get("reason", "")))
for p in d.get("pairs", []):
	print("PAIR %s %s %s %s" % (p.get("render"), p.get("scanout"), p.get("path"), p.get("reason", "")))
env = d.get("environment") or {}
print("ENV-DESKTOP %s" % env.get("wlr_drm_devices_desktop"))
off = env.get("offload") or {}
print("ENV-OFFLOAD %s" % json.dumps(off, sort_keys=True))
PYEOF
}

# fixture_case NAME: replay one fixture; when the tool refuses it, the reason
# is printed here and the fixture's remaining cases are skipped (one cause,
# one FAIL line, and the tool's own words are not thrown away with $W)
FC_OK=0
fixture_case() { # FIXTURE
	_f=$1
	FC_OK=0
	run_tool "$_f"
	_rc=$(cat "$W/$_f.rc")
	if [ "$_rc" -ne 0 ]; then
		bad "$_f: gpu-topology exited $_rc; it said:"
		sed 's/^/  /' "$W/$_f.err" | head -5
		return
	fi
	FC_OK=1
	ok "$_f: the fixture replays"
}

# ---- freedev004: the hybrid of this ticket (i915 scanout, nvidia-drm render) ------------------
fixture_case freedev004.json
if [ "$FC_OK" = 1 ]; then
	expect_in "freedev004: the iGPU card is the scanout device" "$W/freedev004.json.sum" '^DEVICE /dev/dri/card0 scanout'
	expect_in "freedev004: the nvidia-drm card is the render device" "$W/freedev004.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_in "freedev004: the pair is a direct path (the scanout device scans out imported system-memory buffers)" "$W/freedev004.json.sum" '^PAIR /dev/dri/card1 /dev/dri/card0 direct'
	expect_in "freedev004: the desktop order renders on the dGPU and scans out on the panel device" "$W/freedev004.json.sum" '^ENV-DESKTOP /dev/dri/renderD129:/dev/dri/card0$'
	expect_not_in "freedev004: no device is guessed as scanout besides the panel one" "$W/freedev004.json.sum" '^DEVICE /dev/dri/card1 scanout'
fi

# ---- freedev001: the control (one nvidia-drm device, the panel on it) -------------------------
fixture_case freedev001.json
if [ "$FC_OK" = 1 ]; then
	expect_in "freedev001: the only device is the scanout device" "$W/freedev001.json.sum" '^DEVICE /dev/dri/card0 scanout'
	expect_not_in "freedev001: there is no pair (no second device to render)" "$W/freedev001.json.sum" '^PAIR '
	expect_in "freedev001: the desktop order is the scanout device alone" "$W/freedev001.json.sum" '^ENV-DESKTOP /dev/dri/card0$'
fi

# ---- freedev009: Intel iGPU plus AMD discrete, panel wiring unverified -------------------------
fixture_case freedev009.json
if [ "$FC_OK" = 1 ]; then
	expect_in "freedev009: the iGPU card is a render device (no connector fact says connected)" "$W/freedev009.json.sum" '^DEVICE /dev/dri/card0 render'
	expect_in "freedev009: the AMD card is a render device" "$W/freedev009.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_not_in "freedev009: no scanout device is guessed from unverified facts" "$W/freedev009.json.sum" ' scanout'
	expect_not_in "freedev009: there is no pair" "$W/freedev009.json.sum" '^PAIR '
fi

# ---- amp001: the arm64 pairing (amdgpu plus nvidia-drm, no DRM stack loaded) ------------------
fixture_case amp001.json
if [ "$FC_OK" = 1 ]; then
	expect_in "amp001: the AMD card is a render device" "$W/amp001.json.sum" '^DEVICE /dev/dri/card0 render'
	expect_in "amp001: the nvidia-drm card is a render device" "$W/amp001.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_not_in "amp001: no scanout device is guessed" "$W/amp001.json.sum" ' scanout'
	expect_not_in "amp001: there is no pair" "$W/amp001.json.sum" '^PAIR '
fi

# ---- freedev010: one AMD APU, no driver bound yet ----------------------------------------------
fixture_case freedev010.json
if [ "$FC_OK" = 1 ]; then
	expect_in "freedev010: the APU is a render device until a connector fact says otherwise" "$W/freedev010.json.sum" '^DEVICE /dev/dri/card0 render'
	expect_not_in "freedev010: there is no pair" "$W/freedev010.json.sum" '^PAIR '
fi

# ---- framework16-strix-nvidia: the APU is wired to the panel (#1523 rule) ----------------------
fixture_case framework16-strix-nvidia.json
if [ "$FC_OK" = 1 ]; then
	expect_in "framework16: the console device is the scanout device" "$W/framework16-strix-nvidia.json.sum" '^DEVICE /dev/dri/card0 scanout'
	expect_in "framework16: the nvidia-drm card is the render device" "$W/framework16-strix-nvidia.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_in "framework16: the pair blits (the scanout capability of the driver is unverified)" "$W/framework16-strix-nvidia.json.sum" '^PAIR /dev/dri/card1 /dev/dri/card0 blit'
	expect_in "framework16: the desktop order renders on the dGPU and scans out on the APU" "$W/framework16-strix-nvidia.json.sum" '^ENV-DESKTOP /dev/dri/renderD129:/dev/dri/card0$'
fi

# ---- intel-arc-discrete: two devices of one driver, decided by connectors ---------------------
fixture_case intel-arc-discrete.json
if [ "$FC_OK" = 1 ]; then
	expect_in "intel-arc-discrete: the card with the connected panel is the scanout device" "$W/intel-arc-discrete.json.sum" '^DEVICE /dev/dri/card0 scanout'
	expect_in "intel-arc-discrete: the other card is the render device" "$W/intel-arc-discrete.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_in "intel-arc-discrete: the pair is a direct path" "$W/intel-arc-discrete.json.sum" '^PAIR /dev/dri/card1 /dev/dri/card0 direct'
fi

# ---- two-nvidia: the display pairing whose scanout device refuses imports ---------------------
fixture_case two-nvidia.json
if [ "$FC_OK" = 1 ]; then
	expect_in "two-nvidia: the card with the connected monitor is the scanout device" "$W/two-nvidia.json.sum" '^DEVICE /dev/dri/card0 scanout'
	expect_in "two-nvidia: the other card is the render device" "$W/two-nvidia.json.sum" '^DEVICE /dev/dri/card1 render'
	expect_in "two-nvidia: the pair has no path (an import into the scanout device is not safe)" "$W/two-nvidia.json.sum" '^PAIR /dev/dri/card1 /dev/dri/card0 none'
fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'gpu topology: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
