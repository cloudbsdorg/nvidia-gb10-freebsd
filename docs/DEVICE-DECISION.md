# GPU support decisions

Determine support per PCI display device before loading a driver. An Ampere
Altra server can have an RTX 5060 Ti, a Radeon RX 7600 and a BMC display adapter
at the same time. They need independent decisions. Device indexes depend on
enumeration order. Use PCI location to identify a device.

## Detection and support

The user-space decision reads PCI configuration. It uses the PCI class
and the vendor and device IDs to select a provider and to check packages.
The kernel can identify the architecture and implementation from NVIDIA's
BOOT registers after mapping BAR0 safely. A PCI ID hint alone can be
incomplete. Keep PCI identification, provider policy and privileged
activation as separate steps.

Use `make preflight` or `make preflight JSON=1` for the current support verdict.
For NVIDIA, a recognized GPU below the GA10x architecture floor can attach by
default if it has the required firmware. The probe reports it in
`hw.nvidia.flagged`.
Set the loader tunable `hw.nvidia.enforce_floor=1` to refuse below-floor
devices at probe. The same setting is available as a sysctl for later probes.
Firmware requirements follow the GPU architecture.
In particular, GA100 needs `gsp_tu10x`, while GA10x and later supported chips
use `gsp_ga10x`. Consult [the support matrix](../README.md) for what the
current driver builds and loads on each host architecture.

## Provider registry design

[`gpu-decide(8)`](../lib/libgpudecide/gpu-decide/gpu-decide.8) implements
the decision interface and describes its output and exit codes. The
installed library has no hardware providers yet. The test provider exercises
device matching, ranking, and refusal paths. The current CLI only decides
and reports.

The registry design uses a single provider description for device matches,
capabilities, modules, firmware and host requirements. JSON and UCL
representations of the same record are intended to yield identical generated
data. Rank candidates per device. Resolve equal provider ranks by provider
name and report the tie. Report a policy floor refusal as `below_policy`,
an unavailable architecture as `not_built_<arch>`, an unsupported matched
device as `uncovered`, and an unclaimed device as `no_provider`.

Select a native backend for each supported NVIDIA device. Multiple devices
can share a backend instance when they use the same backend and RM branch.
Different instances need distinct kernel module names, device node prefixes
and sysctl roots so they can coexist. Older architectures require their own
native support. An uncovered device receives a refusal and a reason.

A future loader checks packages and modules before activation. It deduplicates
firmware images across the selected instances and loads them before drivers.
An instance holds a reference to the images it uses until the instance unloads.
After driver attachment, the loader compares the reported firmware with the
selection by PCI location. A new hot-plug arrival gets a fresh decision. PCI
locations can be reused by different devices. The driver should also be
loadable before a supported device arrives and release an instance after
its final device detaches.

For native display drivers on other vendors, use the same per-device
decision. A provider that cannot build on the host architecture, such as
i915 on arm64, reports that condition directly.
