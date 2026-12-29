# Driver benchmark

From this directory run `python3 bench.py SIDE WORKER MACHINE DRIVER VERSION`
with side `native` or `cuda`, a compiled worker, a stable anonymous physical
machine label, and the actual driver name and release. Pass the same
`--pci-address DOMAIN:BUS:SLOT.FUNCTION` on both boots, or take
`pci_address` from the first boot's raw JSON and pass it on the second.
Use the same clocks, power policy and thermal starting conditions. Supply
`--firmware` and `--clocks` when automatic readings are unavailable.
Use anonymous labels only, with no host, user or serial in any argument.
The kernel fields record release and architecture, omitting build identities.

Redirect stdout to a private raw file. Run
`python3 bench.py compare native.raw.json cuda.raw.json` with the raw files.
Use `python3 bench.py publish native.raw.json > native.json` and likewise for
CUDA before sharing. The published JSON omits the PCI address while keeping
the PCI vendor/device ID. The schema covers both forms. Comparison also
checks the current PTX digest, workload schedule and sample statistics.
A failed run produces no result.

Each row has three warm-ups and 101 host monotonic samples in ns, with the
median and nearest-rank p99. Timing starts at submission and ends at observed
completion. Allocation, compilation, initialization and readback are outside.
Waits have a one-second budget and the worker has a five-minute backstop.

* Submit 1, 16 or 256 empty operations and wait once on the last point.
  Native uses a NOP and channel progress, CUDA records fresh events. These
  are whole batch times. Neither implies one hardware doorbell per call.
* CUDA doubles from 4 KiB through 256 MiB between distinct device buffers.
  Check every byte every round. DtoD does not guarantee a physical engine.
  Native copy is missing. libnvrm binds a copy class, but its DMA encoder
  example targets the fake. A real path needs class-specific methods,
  ordered completion and verified readback on distinct GPU mappings.
* affine.ptx computes 2x + 3 for 1,048,576 floats initialized to their
  indices. The long variant performs N additions of one after 2x + 2.
  Check every value exactly. Pilot with `--loops 20000`, scale N by
  10 ms divided by the observed median and freeze the same N for both runs.
  Native uses system mappings and Mesa nvptx-compile for SM120. CUDA links
  PTX in the current context and uses device allocations. Image hashes cover
  raw NAK code and a CUDA cubin respectively. Compute includes compiler
  differences. CUDA timing starts immediately before cuLaunchKernelEx
  and ends when the subsequent default-stream event reports completion.
  Native timing spans nvrm_compute_launch through nvrm_compute_wait.
  Both run compute before any copy sweep. No instruction parity or isolated
  kernel time is claimed.

Build CUDA with `cc -O2 cuda.c -ldl -o cuda`. Build native as in test.sh
against a production libnvrm and put nvptx-compile on PATH. For offline
proof set OGKM to the MIT module tree and run `sh test.sh` on FreeBSD.
Fixtures use three samples. The fake GPU runs only the probe's store kernel.
The CUDA stand-in models results on the CPU. Tests also use a stand-in native
compiler and check the committed PTX's arithmetic constants against the
worker's CPU verifier. The fixtures measure no hardware.

The native worker names the GPU it will use and the compiler target of that
GPU (`native FIXTURE LOOPS PCI probe`); a card it does not support is skipped
unless its PCI address is given. `compare` takes one native run and one CUDA
run of the same machine, GPU, driver release and PCI address. The compiler target and the
clock telemetry of a side live in `sides.py`, not in `bench.py`.
