# SPDX-License-Identifier: BSD-2-Clause
"""What differs between the two sides of the benchmark: how the kernel is made
ready for the chosen GPU and where the telemetry of the card comes from.  The
runner in bench.py asks the side and knows neither a compiler target nor a
vendor tool."""
import subprocess


def compile_native(folder, ptx, target):
    blob = subprocess.check_output(["nvptx-compile", "--sm", str(target)],
                                   input=ptx, timeout=60)
    header, entry, body = blob.split(b"\n", 2)
    kind, name, size, regs, shared, local = entry.split()
    if (header, kind, name, shared, local) != (b"NVPTXIMG 1", b"entry", b"affine", b"0", b"0"):
        raise ValueError("unsupported kernel")
    if not (size.isdigit() and regs.isdigit()):
        raise ValueError("invalid compiler metadata")
    code_bytes = int(size)
    if not code_bytes or body[code_bytes:] != b"\nend\n":
        raise ValueError("invalid code length")
    (folder / "sass").write_bytes(size + b" " + regs + b"\n" + body[:code_bytes])


def _header(worker_output):
    """The identity, the PCI address and the telemetry the worker prints."""
    identity, address, *lines = worker_output.splitlines()
    return identity, address, lines


class Native:
    """The libnvrm side: the worker names the GPU it will use and the
    compiler target of it, and prints the telemetry of the card."""

    name = "native"

    @staticmethod
    def prepare(args, worker, folder, ptx):
        """Probe the worker, compile for the target it names, and return the
        PCI address the run must use so that both steps meet one card."""
        probe = subprocess.run(
            [worker, str(int(args.fixture)), str(args.loops), args.pci_address or "", "probe"],
            cwd=folder, stdout=subprocess.PIPE, text=True, timeout=60, check=True)
        target, address = probe.stdout.split()
        if not args.fixture:
            compile_native(folder, ptx, int(target))
        return address

    @staticmethod
    def telemetry(args, bus, lines):
        return lines.pop(0), lines.pop(0)


class Cuda:
    """The Driver API side: nothing to compile, and the clocks come from the
    vendor tool of the card."""

    name = "cuda"

    @staticmethod
    def prepare(args, worker, folder, ptx):
        return args.pci_address or ""

    @staticmethod
    def telemetry(args, bus, lines):
        if args.fixture:
            return "unknown", "unknown"
        try:
            output = subprocess.check_output(
                ["nvidia-smi", "-i", bus, "--query-gpu=clocks.sm,clocks.mem",
                 "--format=csv,noheader"], timeout=5, text=True, stderr=subprocess.DEVNULL)
            return "unknown", output.strip() or "unknown"
        except (OSError, subprocess.SubprocessError):
            return "unknown", "unknown"


SIDES = {side.name: side for side in (Native, Cuda)}
