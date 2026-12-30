# NVIDIA driver for FreeBSD on arm64 and amd64

NVIDIA ships a FreeBSD driver only for x86-64, with a prebuilt `nv-kernel.o` for that
architecture. This repository builds the same native driver for **arm64 (aarch64) and
amd64**: NVIDIA's FreeBSD OS layer, linked to NVIDIA's open GPU kernel module core
(open-gpu-kernel-modules, MIT, 580.178.04) compiled for the running architecture
(`TARGET_ARCH=aarch64` or `x86_64`). The shipped RM core objects are
`nv-kernel-aarch64.o` and `nv-kernel-amd64.o`. On amd64 we still rebuild that open
core rather than linking NVIDIA's prebuilt `nv-kernel.o`, so both architectures take
the same path, from the same pinned source, and the kernel modules are linked with
the base system's `ld.lld` (the build refuses a module that LLD did not link: the
build's record of the linker that linked that exact file has to name LLD, and a
module that is not a readable ELF module fails the build; the module's own comment
is never that evidence, because a part of the file being judged can be edited).
Driver version **580.178.04**.

NVIDIA's sources and binaries are not stored here. The scripts fetch them and check them
against the pins in [`SOURCES`](SOURCES) (a sha256 for the FreeBSD tarball, a tag and commit
for open-gpu-kernel-modules). This repository holds the build scripts, our patches to NVIDIA's
code (`patches/`, unified diffs in a series, grouped by domain), a few
small source files of our own, and the tests.

## Install

Use this path on a stock **FreeBSD arm64 or amd64** installation: 16.0-CURRENT or
15.1-RELEASE or later. On a fresh system, run this one-time setup as root:

```sh
pkg install -y doas git
buser=$(logname 2>/dev/null)
case $buser in
''|root|*[!A-Za-z0-9_.-]*|[!A-Za-z0-9_]*)
    echo "no valid build user (logname gave '$buser'): edit the buser= line above to your account name, then run this block again" >&2
    false ;;
*)
    grep -F -x -q -- "permit $buser" /usr/local/etc/doas.conf 2>/dev/null || {
        [ -z "$(tail -c 1 /usr/local/etc/doas.conf 2>/dev/null)" ] || echo >> /usr/local/etc/doas.conf
        echo "permit $buser" >> /usr/local/etc/doas.conf
    } ;;
esac
```

`logname` is the user who opened the root shell with `su`, and that user gets the `permit`
line. The block never reads `buser` from the environment: it sets it itself. If root logged in
directly, `logname` names root or fails, and the block refuses (exit status 1) and writes
nothing; change its second line to `buser=alice`, with the name of the account that will run
the build, and run it again. A name must start with a letter, digit or underscore and contain
only letters, digits, `_`, `.` and `-`. The line is added only when it is missing (compared
literally), on a line of its own, so an existing `/usr/local/etc/doas.conf` keeps its other
rules. (`sudo`, if you set it up yourself, works as well.)

Then, as that user:

```sh
git clone https://github.com/cloudbsdorg/nvidia-gb10-freebsd.git
cd nvidia-gb10-freebsd
make install ACCEPT_NVIDIA_LICENSE=1
```

Set `RMCORE_JOBS` to a positive integer of at most six digits to cap parallel RM compilation.
For a manual arm64 build, follow the steps of [docs/MANUAL-BUILD.md](docs/MANUAL-BUILD.md).

This install path has not yet been run end to end on a stock FreeBSD VM. Its pieces are
tested separately, so expect rough edges. Report them at
<https://github.com/cloudbsdorg/nvidia-gb10-freebsd/issues>.

That one command runs the preflight, installs the prerequisites, fetches and verifies the
sources, builds what is needed, and installs the result. It asks once before doing anything as
root; add `YES=1` to answer that confirmation non-interactively. A signal interrupts the
install, and a failed install rolls back the files it changed.

NVIDIA's terms require the person installing the driver to accept its licence first.
`ACCEPT_NVIDIA_LICENSE=1` records acceptance of that licence; `ACCEPT_ALL_LICENSES=1` accepts
every licence encountered by the install. `YES=1` alone never accepts a licence. Without an
accept setting, a terminal shows the licence and asks; acceptance is tied to the licence's
sha256, so a changed licence must be accepted again. The blocker names the licence it
requires, by that name and hash, and the one the acceptance on record names: an acceptance
of another licence text is never carried over to the one now required.

Optional, for Linux binaries only (Steam, the Linux CUDA stack): after `make install` the two
Linux providers load by module name. They pull in the Linuxulator; native use does not need them.
Run these lines as root, with the root tool you set up above:

```sh
# as root:
kldload nvidia_linux
kldload nvidia_modeset_linux
sysrc linux_enable=YES           # the Linuxulator at boot, which rc.d/nvidia_linux needs
sysrc nvidia_linux_mode=AUTO     # rc.d/nvidia_linux loads the providers at boot when it is on
```

### Installed

A successful install exits 0. Example output (from `scripts/make.sh`, an excerpt: a
successful run also prints its prerequisite, build and copying progress):

```text
install: copying done
install: installed
```

A live install, without a DESTDIR, also lists its next steps, one command per line. Example
output (from `scripts/make.sh`) for a user who has doas; yours names the root tool you have:
`sudo`, `su root -c`, or no prefix as root. With no root tool at all the commands are
printed bare, and the line above them says to ask an administrator to run them as root, or
to open a root shell on the console and run them there.

```text
next: doas kenv hw.nvidia.registry.EnableGpuFirmware=1
next: doas kldload nvidia-drm
next: kldstat
next: nvrm-info --json
To load the driver at boot instead of the firmware setting and the module load, run make configure YES=1 once.
```

A staged install, with a DESTDIR, has no next steps: the files are only staged, so nothing
was loaded and there is nothing to run on this system. Its summary only says where the files
are. Do not run the load commands below on a staging system: they load a driver that system
does not have.

The summary lists every installed file and mode. Kernel modules go into `/boot/modules`;
the devd and rc.d configuration, `nvrm-info`, libnvrm, headers, schema, manual pages and
licences go under `/usr/local`. For a live install, load the driver now: first set the
firmware setting as root (with doas or sudo, whichever you have),
`kenv hw.nvidia.registry.EnableGpuFirmware=1`, then run the `kldload` line exactly as
`install` printed it. The root tool in that line is the one you have, so copy that line;
with no root tool at all, ask an administrator to run those two lines as root, or open a
root shell on the console and run them there. Or configure loading at boot with
`make configure`, described
below: it sets the same firmware value in `/boot/loader.conf` and makes the devd rule load
`nvidia-drm` at boot, so it replaces the firmware setting and the module load above. Then
check it without assuming a device number:

```sh
kldstat
dmesg | grep -i nvidia
nvrm-info --json
```

With a PREFIX of your own, the last line names the installed tool
(`'/opt/gb10/sbin/nvrm-info' --json`), because it is not on your PATH. The path is quoted,
so a prefix with a space in it is still one command. A prefix is data: a command
substitution or a backtick in it is never run, and it reaches the command as text.

### Blocked

A blocked install exits 1 and prints every blocker with its fix. It writes nothing to
`/boot/modules` or the install prefix. Sources already fetched stay in `./work`, and packages
the prerequisite step already installed stay installed. For example, withholding licence
acceptance produces this example output (from `scripts/make.sh`; BSD make's own failure
lines follow it):

```text
fix: make install ACCEPT_NVIDIA_LICENSE=1
install: blocked
```

The blocker itself is one long line: it says that NVIDIA's terms ask the person installing
the driver to read and accept the driver licence before install, that `YES=1` alone does not
accept it, and the two other ways to accept it: accept every licence this install meets
with `ACCEPT_ALL_LICENSES=1`, or run the same command on a terminal and answer the licence
question. The `fix:` line above is that same command with the accept setting added.

Follow the `fix:` line of the licence blocker: it is one command, ready to paste. The other
blockers name their fix in words, because each of them has more than one way to be fixed.
For the licence, the line names the command you ran, so under `make install` it says
`make install`, as above,
and it keeps the settings that change where the install goes, so a `DESTDIR` or a `PREFIX` you
gave is in the line too. The other ways to accept the licence are in the blocker's reason:
add `ACCEPT_ALL_LICENSES=1`, or run the command on a terminal and answer the licence
question. `make preflight` shows the same checks without installing, with `make install-prereqs`
in its fix. For a missing kernel change, see [`kernel-patches/README.md`](kernel-patches/README.md).

`make preflight` also reports a support verdict for each NVIDIA display device. A recognized GPU
below the GA10x (RTX 30) floor can attach by default if it has the required firmware. With
`nvidia.ko` loaded, the verdict comes from the kernel. Otherwise it comes from the chip name
`pciconf -lv` gives and the
architecture table in `driver/core/archfloor/nv_arch_floor.h`. A GM10x, GM20x, GP10x, GV10x, GV11x
or TU10x card below the floor prints `present, below the supported floor: ...`; an older card
(one the table has no row for) has no name in it and prints `present, support unknown: ...` until
`nvidia.ko` has probed it, and the kernel then refuses it as below the floor. It is never a
missing item, because the build needs no GPU. In the JSON each item has a `support` object
(`state`, `architecture`, `source`, `reason`) and the document has `min_architecture`; both are
required (schema 2.0: the document carries `schema_version` as a string and `schema_major` and
`schema_minor` as the same version as integers).

For machines, `JSON=1` makes preflight or install print one JSON object on stdout; `JSONL=1`
streams install progress objects followed by the summary and wins when both are set. When a
run fails, BSD make's own error lines are mixed in, so a machine should call the
driver directly: `sh scripts/make.sh preflight --json`, or `sh scripts/make.sh install` with
the environment variable `MK_JSON` set to 1 (the driver reads its settings from `MK_*`
variables, listed in the header of `scripts/make.sh`), and read the object only.

The prerequisite phase does all of this without separate manual steps:

- installs the packages the build needs with `pkg` (`git` and `gmake`; on a system
  where pkg is not set up yet it bootstraps pkg first). The compiler and linker are the base
  system's `cc` and `ld.lld`; `/usr/bin` comes first on `PATH`, so a GNU `ld` from ports is never
  used, and the build refuses a module that LLD did not link (the linker that linked that
  exact file has to be in the build's record; the host's own linker is no evidence about
  one file). The build resolves that linker once, before it links anything, and links
  every module with it, so the record names the linker that ran.
- fetches NVIDIA's FreeBSD driver tarball and `open-gpu-kernel-modules` 580.178.04, checked
  against the pins in `SOURCES`. The GSP firmware comes from that tarball; it is not shipped
  in this repository (its licence limits it to NVIDIA hardware), it is fetched on your machine.
- fetches the FreeBSD source of the kernel you are running into `./work/src` (16.0-CURRENT
  and 15.1-RELEASE or later): for a RELEASE, that release's `src.txz`, checked against its `MANIFEST`; for a CURRENT, STABLE, BETA or RC
  kernel, the exact git commit `uname -v` names (`main-n291235-611046b15dbb`), from
  git.freebsd.org. A stock install usually has no `/usr/src`; a matching `/usr/src` is used
  when there is one. A kernel you built from your own tree names no commit: then set
  `SYSDIR=/path/to/that/tree/sys`.
- fetches drm-kmod at the tag pinned in `SOURCES` for your kernel (drm_v6.12.110_1 for
  16.0-CURRENT and 15.1). FreeBSD's drm-kmod packages are amd64-only. On amd64, `make
  build` does not build our own `drm.ko`: preflight asks you to install FreeBSD's
  `drm-kmod` packages, and `nvidia-drm` is built against that installed `drm.ko`. On
  arm64 `make build` builds `drm.ko` and `dmabuf.ko` from the pinned tree and `make
  install` installs them, unless a `drm.ko` from somewhere else is already in
  `/boot/modules` (then nvidia-drm is built against `DRMKMODDIR=`, which must be that
  drm.ko's source).

What `make install` writes (listed with mode, owner and sha256 in
`/var/db/nvidia-gb10-freebsd/installed.manifest`; it never replaces a file it did not write,
or one that changed since it wrote it):

- `/boot/modules`: `nvidia_gsp_ga10x_fw.ko` (the GSP firmware), `nvidia.ko`,
  `nvidia-modeset.ko`, `nvidia-drm.ko`, `nvidia_linux.ko`, `nvidia_modeset_linux.ko`;
  on arm64 also `drm.ko` and `dmabuf.ko` (on amd64 those come from FreeBSD's drm-kmod
  packages, not from this install) and `gb10smmu.ko` (the SMMU in front of the GB10 GPU);
  then `kldxref /boot/modules`, so the stock loader and `kldload` find them and their
  dependencies by name.
- under `/usr/local`: `etc/rc.d/nvidia_linux`, `etc/devd/nvidia_gb10.conf`, the manual pages
  nvidia(4), nvidia_drm_render(4), nvidia_linux(4), gb10smmu(4), nvrm(3), nvrm(7), nvrm-info(8),
  `lib/libnvrm`,
  `include/nvrm/nvrm.h`, `sbin/nvrm-info` and its JSON schema, and the licences in
  `share/licenses/nvidia-gb10-freebsd`.
- NVKMS files under `/usr/local`: `lib/libnvkms.so.1`, `lib/libnvkms.so`,
  `lib/libnvkms.a`, `include/nvkms/*.h`, `sbin/nvkms-info`,
  `share/nvkms/schema/nvkms-info-2.schema.json` and the original version 1 schema,
  plus nvkms(3) with its API aliases, nvkms(7) and nvkms-info(8).

`make configure` shows the change, backs up each file next to itself (`.bak-<UTC time>`), and
asks (`YES=1` does not ask). To apply the boot-loading configuration:

```sh
make configure YES=1
```

It changes:

- `/boot/loader.conf`: `hw.nvidia.registry.EnableGpuFirmware="1"` (the open RM core runs the
  GPU through its GSP firmware);
- `/etc/rc.conf`: `nvidia_gb10_autoload="YES"`: the installed devd rule then runs
  `kldload nvidia-drm` when vgapci(4) attaches to an NVIDIA display device; nvidia-drm pulls in
  nvidia-modeset, nvidia, drm and dmabuf, and nvidia loads its firmware module.

Without `make configure`, load by hand as root (doas or sudo): `kenv
hw.nvidia.registry.EnableGpuFirmware=1`, then `kldload nvidia-drm`.

`make deinstall YES=1` removes every file `make install` wrote and the directories it created,
and takes out what `make configure` set (restoring the earlier values and removing the
backups). A file changed since install is kept, listed, and deinstall exits 1. It refuses
while a module is loaded.

Kernel changes: `make install` never patches or rebuilds your kernel. `make preflight` reports
whether the running kernel has the changes in `kernel-patches/` (see
`kernel-patches/README.md`): on an Ampere Altra only (found by its ACPI MCFG table), the platform
quirk registry (`hw.platform.quirks`) with the PCIe ECAM quirk, the forced device mappings and the
alignment fixup (`machdep.align_fixup`). They are reported as `warn`: the build and install work
without them.

The default work root is the `work/` directory of the checkout; `WORK=` (or `GB10_WORK` for
the individual scripts) overrides it. `WORK=`, `PREFIX=`, `DESTDIR=`, `SYSDIR=`, `BSDSRCTOP=` and `DRMKMODDIR=` override the
defaults. `make help` lists every target and switch.

Developers who need the individual build and test-load commands should use
[`docs/MANUAL-BUILD.md`](docs/MANUAL-BUILD.md); they are not a second installation path.

### What works today and what does not

- KMS and Xorg modesetting work, with software rendering only.
- Native NVIDIA user space is limited to `nvrm-info` device enumeration and the `gpu-smi` monitor
  through [libnvrm](#libnvrm-and-nvrm-info). They pass against a simulated device but are untested on
  hardware. Native NVK and CUDA have not reached a workload.
- CUDA, Vulkan and NVIDIA's own `nvidia-smi` monitoring are Linux-only fallbacks through NVIDIA's Linux
  libraries and the Linuxulator. They need `nvidia_linux.ko` and `nvidia_modeset_linux.ko`, and Linuxulator
  changes that are not in a stock FreeBSD kernel. See [Linux dependencies](docs/LINUX-DEPENDENCY-AUDIT.md) and
  [Linux bridges](#linux-bridges-nvidia_linuxko). The native `gpu-smi` of this repository is
  the replacement for the monitoring part.
- Linux CUDA binaries also need `nvidia-uvm.ko` and the uvm-bsd bridge `nvidia-uvm-linux.ko`, which is optional for everything
  else. The native `nvidia-uvm.ko` needs no Linux layer.
- Wayfire cannot yet use the NVIDIA output, cross-GPU PRIME import is not merged, and no
  packages are published.
- Report problems at <https://github.com/cloudbsdorg/nvidia-gb10-freebsd/issues> with the
  failing step's output, `dmesg` and `uname -a`.

## Firmware

`nvidia.ko` depends on the GSP firmware module for its GPUs. `nvidia_gsp_ga10x_fw` serves
GA10x other than GA100, AD10x, GH100, GB10x and GB20x, on every architecture. `nvidia_gsp_tu10x_fw`
serves the GA100 (it uses the tu10x firmware) and is built on amd64 only, so an arm64 build
refuses a GA100 when it probes it. Once the modules are installed next to `nvidia.ko` and `kldxref` has indexed the directory, `kldload nvidia`
loads them first, as root, so the first open of the GPU by an unprivileged process finds the
firmware already registered. The kernel names the module after the file with `_fw` appended, so
`nvidia_gsp_ga10x_fw_fw` shows in `kldstat -v`; a firmware module cannot be unloaded while
`nvidia` is loaded. If `kldload` says `depends on nvidia_gsp_ga10x_fw_fw - not available`, the
module is not installed or the index is stale: run `make install` again, which runs `kldxref`.
See `man/nvidia.4`.

Today `nvidia.ko` loads both GSP firmware modules on every machine (amd64; arm64 loads the one it builds).
[`docs/DEVICE-DECISION.md`](docs/DEVICE-DECISION.md) designs a step that decides, per card and before
anything loads, which firmware and driver it gets. Design only; nothing changes yet.

## Diagnostics

The GPU is initialised, and GSP booted, on the first open of its `/dev/nvidiaN`. If that first
open fails (`nvidiaN: NVRM: rm_init_adapter() failed!` in `dmesg`, and the program gets `EIO`),
the driver frees what the open took and the open can be tried again. `N` is the unit number:
find it by PCI bus, never by assuming 0. See `man/nvidia.4`.

## What works

| | Status |
|---|---|
| `nvidia.ko` loads and attaches to the GPU; GSP firmware boots | works |
| Recognized GPUs below GA10x (RTX 30) with the required firmware | Reported at probe and listed in `hw.nvidia.flagged`. They can attach by default. Set `hw.nvidia.enforce_floor=1` as a loader tunable or sysctl to refuse them at probe. |
| `nvidia-modeset.ko` and `nvidia-drm.ko` load | works |
| Display (DRM/KMS on the NVIDIA card: mode set, scan-out) | works: colour bars on the NVIDIA card's DRM node, found by PCI bus; Xorg modesetting at 2560x1440 on HDMI, software rendering only |
| CPU writes to a dumb buffer in video memory | works: written data reads back through a fresh `mmap` |
| Device enumeration, native (`nvrm-info`, libnvrm) | passes against a simulated device; on a GB10 (`10de:2e12`) the test boot of 2026-12-22 (kit commit 7beea01d) ran it against `nvidia.ko` and 64 checks passed |
| GPU monitoring, native (`gpu-smi`, libnvrm) | in the tree, against the fake backend and a scripted kernel; the test-boot kit runs it on the card, not yet on hardware |
| Native GPU memory (libnvrm: allocation, mappings, export/import) | in the tree, against the fake backend; the test-boot kit measures it on the card (row `nvrm-s2-memory`); that row passed on a GB10 in the test boot of 2026-12-22 (kit commit 7beea01d) |
| Native compute launch (libnvrm: `nvrm_compute_*`, a NAK-compiled kernel) | in the tree, against the fake backend; the test-boot kit measures it on the card (row `nvrm-s4-launch`); that row passed on a GB10 in the test boot of 2026-12-22 (kit commit 7beea01d) |
| Semaphore pool, CPU wait and OS event (libnvrm, `nvrm_sem(3)`, `nvrm_event(3)`) | passes against a simulated device only (the fake backend); untested on hardware |
| Managed-memory session (libnvrm, `nvrm_managed(3)`) | passes against a simulated UVM device (the fake backend) and against a scripted `/dev/nvidia-uvm` and RM (the native transport); untested against the real module (`managed_probe` is the check to run there) |
| `nvidia-smi` (NVIDIA's Linux arm64 build, through the Linuxulator) | works; Linux-only, last resort |
| Vulkan (NVIDIA's Linux arm64 ICD, through the Linuxulator) | not tested on hardware since the BAR0 mapping fix (register window as Device memory, not cached); it ran earlier on the tested machine (numbers below); Linux-only, last resort |
| CUDA (NVIDIA's Linux `libcuda`, through the Linuxulator) | works, with the prerequisites below; Linux-only, last resort |
| CUDA, native | in progress: the SDK tree carries `ptxas`, which compiles device code ahead of time through the PTX compiler helper, the real runtime (`libcudart.so.13`, `libcudart_static.a`), `libcudadevrt.a` and `libcuda.so.1`, so compile, link and launch work; a launch goes through `libcuda`, which runs the kernel on the GPU through `libnvrm` (saxpy checked on an RTX 5060 Ti in the test boot of 2026-12-15, and on a GB10 in the test boot of 2026-12-22, kit commit 7beea01d: 17 launch steps passed and 159 device rows of the coverage inventory passed) or on the fake provider, which runs no device code |
| Wayfire on the NVIDIA output | not yet: Wayfire runs on the other GPU and the NVIDIA output stays blank. It needs cross-GPU import. A framebuffer without NVIDIA memory is refused with `EINVAL` |
| Cross-GPU buffer import (PRIME) of system-memory buffers | implemented; not tested on hardware yet; see [Cross-GPU buffers](#cross-gpu-buffers-prime-import) |
| Accelerated native rendering and native Vulkan (Mesa NVK) | The desktop render interface is a contract ([`nvidia-drm-render.h`](driver/core/render-uapi/nvidia-drm-render.h), [nvidia_drm_render(4)](man/nvidia_drm_render.4)). The NVK compute backend uses libnvrm and has run against a simulated RM. A native NVIDIA Vulkan LLM run has yet to be measured. |

Tested on two machines: an Ampere Altra running FreeBSD 16.0-CURRENT with a GeForce RTX
5060 Ti (GB206), and the DGX Spark (GB10, `10de:2e12`, FreeBSD 16.0-CURRENT arm64), the
primary GB10 test target. On the GB10 the native test boot of 2026-12-22 (kit commit 7beea01d)
loaded `gb10smmu.ko`, the GSP firmware module, `nvidia.ko`, `nvidia-modeset.ko` and
`nvidia-uvm.ko` with no Linux layer, and 53 rows ran with none failed: `nvrm-info`, the UVM
ioctl and owner checks, the libnvrm memory, channel and launch rows, `cuda_mem_probe`, the
native CUDA launch row and the device rows of the coverage inventory: its table lists 159
rows with a pass, 156 of them carry the evidence of the run in the inventory, and three
(`runtime_api-0046`, `runtime_api-0062`, `runtime_api-0068`: `cudaStreamAddCallback`,
`cudaLaunchHostFunc`, `cudaEventRecordWithFlags`) are excluded because `libcudart` of this tree
does not export them and the program that ran under those ids is not in the tree. That run is marked
incomplete: PRIME import, the render uAPI and NVK on libnvrm were not available in its kit.
Not tested yet: other arm64 machines, other GPUs, amd64. What follows outside those rows is
what the code is written to do, not a measured result.

On the DGX Spark (GB10) FreeBSD leaves the SMMU in front of the GPU in global bypass, so the GPU's
firmware cannot translate its own addresses.
`gb10smmu.ko` (from Dave Cottlehuber (dch), [gb10smmu(4)](man/gb10smmu.4)) programs that SMMU from
the facts in the ACPI IORT, and it has to be loaded before `nvidia.ko`.
The module finds the GB10 in the device tree of the running machine and programs the SMMU that
stands in front of that GPU and of no other one; a machine without the GPU has nothing for it to
program, and it refuses to attach and says so.
The mode it runs in comes from the loader variable `gb10smmu.mode`, which `make configure` writes
into `/boot/loader.conf` on arm64.
The loader is told to load the module only on a machine that has the GB10: `make configure` asks
the running machine (`pciconf -lv`), `MK_GB10_PCI=1` says so when the configuration is written for
another machine that has the GPU, and `MK_GB10_PCI=0` says that the machine it is written for has
none, so the module is not loaded there.
The module refuses to attach without the mode, refuses to attach while the nvidia driver is
attached, and refuses to unload while it is.

**CUDA prerequisites.** `libcuda` needs `/dev/nvidia-uvm`, which NVIDIA does not ship for
FreeBSD. It comes from the module [uvm-bsd](https://github.com/cloudbsdorg/uvm-bsd), which builds two modules: the native module `nvidia-uvm.ko`, and the bridge `nvidia-uvm-linux.ko`, the Linux ioctl handler that only Linux binaries need.

- uvm-bsd [6392d6e](https://github.com/cloudbsdorg/uvm-bsd/commit/6392d6e) or later has this split, verified from the source and not yet run with `libcuda`. The steps below need it, and so does the version 2 `nvidia.ko` (see Versions).
- uvm-bsd [256297e](https://github.com/cloudbsdorg/uvm-bsd/commit/256297e) is the last commit CUDA was tested at. Its single module predates the split and still depends on the Linuxulator, so there is no bridge step, and it is too old for the version 2 `nvidia.ko`.

What each kind of program needs, on a uvm-bsd with the split:

- Programs that use the native uvm-bsd interface, rather than NVIDIA's Linux `libcuda`, need `nvidia.ko` and `nvidia-uvm.ko`, which needs no Linux layer.
- Linux CUDA binaries (NVIDIA's Linux `libcuda`) need `nvidia.ko`, `nvidia-uvm.ko` and the bridge `nvidia-uvm-linux.ko`, the optional module that only they require. In order:
  1. Run `make install WITH_LINUX=1` in uvm-bsd, which installs both modules.
  2. Add `nvidia_uvm_linux_load="YES"` to `/boot/loader.conf`.

Linux `libcuda` needs the same Linuxulator additions in the kernel on either commit: the `/proc` files it reads, and Linux abstract UNIX sockets. Those are kernel changes in the base system, not in this repository.

**Numbers.** These predate the BAR0 mapping fix, which has not been run on hardware yet. Linux-only, last resort: the official Ubuntu arm64 llama.cpp b12531 builds on
NVIDIA's Linux libraries, under the Linuxulator (`llama-bench`, defaults otherwise), in tokens per
second. They are not native numbers; there is no native NVIDIA path to measure yet. pp512 is the prompt-processing speed over a 512-token prompt, and tg128 the generation
speed over 128 tokens.

| Backend | Model | pp512 | tg128 |
|---|---|---|---|
| Vulkan | Llama-3.2-3B-Instruct Q4_K_M | 7047 | 159 |
| CUDA | Llama-3.2-3B-Instruct Q4_K_M | 8728 | 166.2 |
| CUDA | 7B Q4_0 | 3706 | 97.8 |

CUDA also ran a 30-minute stress test (5992 CUDA processes, 220 of them killed with `kill -9`)
with no failure.

**Packages.** No package is published yet. The CloudBSD ports overlay accepts the 580 driver
set on aarch64 (`x11/nvidia-kmod-580`, `graphics/nvidia-drm-612-kmod-580`,
`x11/nvidia-driver-580`, `x11/linux-nvidia-libs-580`) and builds `graphics/nvidia-uvm-kmod`
from uvm-bsd. The Jenkins builds come next.

**Native desktop.** The goal is a native FreeBSD accelerated desktop on the NVIDIA card (Mesa NVK
and Zink), with Linux binaries running on top of the same drivers. NVK already builds on FreeBSD
arm64 and finds the GB206 through a test shim. It cannot drive the card until the render
interface exists in the kernel.

The arm64 BAR mapping and the `SIGBUS` on the first Vulkan register read are described under
[Memory attributes on arm64](#memory-attributes-on-arm64). See uvm-bsd's README, under
"Status", for CUDA start-up.

Example, on that machine:

```
NVIDIA-SMI 580.178.04             Driver Version: 580.178.04     CUDA Version: N/A
  0  NVIDIA GeForce RTX 5060 Ti     Off |   0000000C:01:00.0 Off |                  N/A
 47%   30C    P0             13W /  180W |       0MiB /  16311MiB |      3%      Default
```

## Kernel

`nvidia.ko` needs no kernel change: its symbols resolve against a stock 16.0-CURRENT kernel alone.
It needs no Linux layer: `linux64.ko` and `linux_common.ko` are not dependencies; the
Linux ioctl bridges are the optional modules `nvidia_linux.ko` and `nvidia_modeset_linux.ko`
(see [Linux bridges](#linux-bridges-nvidia_linuxko) below). An **Ampere Altra** does need kernel workarounds for its PCIe
(32-bit configuration reads, emulation of misaligned device accesses), and `nvidia-drm`, like
every drm-kmod driver, runs on LinuxKPI, which the same patches teach to map the Altra's PCIe windows as Device memory.
Those are FreeBSD kernel patches, kept in [`kernel-patches/`](kernel-patches/README.md) with a
step-by-step guide (check whether you need them, fetch the matching source, apply, build,
install as `kernel.patched`, test once with `nextboot`, make it the default, go back, redo after
updates), a helper `kernel-patches/apply.sh` and the manual page `kernel-patches(7)`. They
change nothing on other arm64 machines. The stock LinuxKPI write-combining mapping on arm64
(cacheable write-through, `VM_MEMATTR_WRITE_COMBINING`) is not changed by them.

On the Altra the driver also maps write-combining BARs as Device memory. It decides this itself
from the ACPI MCFG table and reports the decision in `hw.nvidia.altra_device_wc_active`; see
[Tunables and sysctls](#tunables-and-sysctls).

## Requirements

- FreeBSD 16.0-CURRENT on arm64, and the matching kernel source (`SYSDIR`, default
  `/usr/src/sys`).
- For `nvidia-drm`: the drm-kmod **source tree** the running `drm.ko` was built from
  (`DRMKMODDIR`), and the FreeBSD source tree it takes its headers from (`BSDSRCTOP`,
  the parent of `SYSDIR` by default).
- `git`, `gmake`, `zstd`; the base system's `clang` and `ld.lld`.
- For `nvidia-smi` (and any Linux binary): the Linuxulator (`linux64.ko`), `nvidia_linux.ko` and
  `linux_base-rl9`. `nvidia.ko` does not load the Linuxulator; load `nvidia_linux.ko` for Linux
  programs, or install `rc.d/nvidia_linux` in `/usr/local/etc/rc.d`, put `nvidia` (and `nvidia_modeset` if you use it) in `kld_list`, set
  `linux_enable=YES` and let it do it at boot (`nvidia_linux_mode=AUTO` loads a provider only for a
  driver that is already loaded).
- For GPU use, a recognized NVIDIA GPU with the required firmware. The driver reports GPUs
  below GA10x (RTX 30) at probe and lets them attach by default. The build provides
  `gsp_ga10x` on both architectures and `gsp_tu10x` on amd64 only. GA100 needs
  `gsp_tu10x`, so the arm64 build refuses it.

## Memory attributes on arm64

On x86 NVIDIA's driver picks a PAT type for each mapping, and the BAR's MTRR keeps register
pages uncached whatever the driver asks for. arm64 has no MTRRs: the attribute in the page
table is the only one, so a wrong choice reaches the hardware. The policy for a physical range
lives in [`driver/core/memattr/nv_memattr.h`](driver/core/memattr/nv_memattr.h). Both mapping
paths in `nvidia.ko` use it: kernel mappings (`os_map_kernel_space`) and the device mappings
that user clients `mmap` (`nvidia_mmap_dev_single`).

First the range is classified, page by page, with `vm_phys_paddr_to_vm_page()`:

- every page is managed RAM: the system-memory policy (write-back);
- no page is managed RAM: it is a PCIe BAR, and the table below applies;
- a mix of the two: the mapping is refused.

For a BAR the caching class the driver requests (NVIDIA's `NV_MEMORY_*`) maps to:

| Request | Other arm64 systems | Ampere Altra |
|---|---|---|
| `CACHED` | Device-nGnRE | Device-nGnRE |
| `UNCACHED` | Device-nGnRE | Device-nGnRE |
| `DEFAULT` | Device-nGnRE | Device-nGnRE |
| `WRITECOMBINED` | Normal non-cacheable | Device-nGnRE |
| anything else | mapping refused | mapping refused |

Device-nGnRE is `VM_MEMATTR_DEVICE`; Normal non-cacheable is `VM_MEMATTR_UNCACHEABLE`, which is
arm64's write-combining attribute. `VM_MEMATTR_WRITE_COMBINING` is not used: on arm64 it is an
alias of write-through, which is cacheable.

A BAR is never mapped cacheable, even when the driver asks for `CACHED`. The open RM core does
ask for it: it maps the 64 KiB USERMODE register window in BAR0, the first thing every Vulkan
and CUDA process maps, as `NV_MEMORY_CACHED`. On x86 the MTRR makes that harmless. On the Altra
a cacheable load from a register page is a synchronous external abort, which the process sees as
`SIGBUS` (`BUS_OBJERR`). The mapping rule above prevents that Vulkan crash.

On the Altra, Normal memory accesses to PCIe BARs are not safe (the root complex mishandles
some of them), so write-combining requests fall back to Device-nGnRE there as well. The
FreeBSD kernel patches in [`kernel-patches/`](kernel-patches/README.md) apply the same rule to
LinuxKPI's write-combining mappings, Device for the kernel and Normal non-cacheable for user
processes (`hw.platform.pcie_mappings`). `nvidia.ko` applies its table to the
mappings it makes itself, the kernel ones and the user ones alike.

## Video memory and fictitious pages (nvidia-drm)

A program draws into a dumb buffer by `mmap`ing it from the DRM device. For a buffer in video
memory the mapping points into BAR1. `nvidia-drm` is built against linuxkpi, and linuxkpi maps
a page frame through its `struct vm_page`. A PCIe BAR has no `vm_page`s unless someone
registers a fictitious range for it; ttm does that for its VRAM aperture, but NVIDIA's
upstream FreeBSD code does not. Without one, `vmf_insert_pfn` fails, linuxkpi's pager returns `VM_PAGER_BAD`,
and the VM system falls back to an ordinary fault: the user page becomes a zero-filled RAM
page. Nothing reports an error. The program writes into RAM, video memory never changes, and
the monitor stays black.

`nvidia-drm` therefore registers each video-memory window with
`vm_phys_fictitious_reg_range()` right after `nvKms->mapMemory()`. If registration fails, the
window is unmapped and the map fails (`ENOMEM`), so a mapping never quietly lands in RAM. The
kernel panics on an overlapping registration, so the window is probed first. Pages that are
all fictitious already, at the same physical addresses, are shared and not registered again. A
partial overlap is refused (`EBUSY`). On free, the range is unregistered before
`unmapMemory()`, unless another VM object still holds one of its pages.

The cost is one `struct vm_page` per page of each video-memory buffer while it is mapped (about
200 KiB for a 1920x1080 32-bit buffer), not the whole BAR. This is not Altra-specific: amd64
FreeBSD takes the same path.

The same mappings are write-combining (`pgprot_writecombine`), as Linux's DRM core makes them,
not write-back. On arm64 that is Normal non-cacheable.

`sysctl vm.phys_fictitious_segs` lists the registered ranges while a buffer is mapped.

### The PAGE_MASK trap

Code compiled against linuxkpi (here `nvidia-drm`) gets Linux's `PAGE_MASK`: linuxkpi's
`linux/page.h` redefines it as `~(PAGE_SIZE - 1)`, the page address, where FreeBSD's
`PAGE_MASK` is `PAGE_SIZE - 1`, the offset within the page. So `addr & PAGE_MASK` is the
opposite test in the two worlds: a FreeBSD-style alignment check in `nvidia-drm` rejects every
video-memory window as "not page aligned", so no dumb buffer can be created. The registration
code tests `start & (PAGE_SIZE - 1)` (`patches/freebsd/display/03-drm-os-layer.diff`),
and `tests/drm_fault_index_test.sh` fails if it tests `& PAGE_MASK`. In FreeBSD-only code
that includes linuxkpi headers, test alignment with `addr & (PAGE_SIZE - 1)`. `nvidia.ko` is
native FreeBSD code, where `PAGE_MASK` means what FreeBSD says.

## Cross-GPU buffers (PRIME import)

The NVIDIA driver can import a **system memory** buffer rendered by another GPU. One example
is an Ampere Altra server with an RTX 5060 Ti and an RX 7600 running `amdgpu`. NVIDIA's unpatched FreeBSD OS layer answers every
dma-buf import with "not supported" and then `nvidia-drm` hands the KAPI a NULL handle.
[`patches/freebsd/display/03-drm-os-layer.diff`](patches/freebsd/display/03-drm-os-layer.diff) rejects
that NULL handle with `EINVAL` instead of panicking. The design, the exact failure chain and
every decision are in [`docs/PRIME-IMPORT.md`](docs/PRIME-IMPORT.md); the sources consulted are
in [`PROVENANCE.md`](PROVENANCE.md).

How it works, in one paragraph. `nvidia-drm` walks the buffer's scatter list and expands it to one
`vm_page` pointer per page; anything that is not a whole number of managed RAM pages (a partial
page, a buffer in the other card's video memory, an empty or over-4-GiB buffer, a list that
disagrees with the size) is refused with `EINVAL` and a line in the log saying why, and the GEM
object is created without an NVKMS handle, so it cannot become a framebuffer (the guard
answers `ADDFB2` with `EINVAL`). Otherwise `nvidia.ko` wires the pages (`nv_import_pages()`) and
the KAPI entry `getSystemMemoryHandleFromPageArray()` gives them to the RM as a write-back
page-array descriptor; the RM's own teardown unwires and frees them. The export ioctl always goes through the SGT entry points (`nv_register_sgt()` and friends)
when the pages were imported, never straight from the page-array handle: that holds no
reference, and the SGT path holds the GEM
object for as long as the RM file descriptor maps the pages. The exporter's dma-buf is held for
the whole life of the imported GEM object.

A buffer the exporter has already CPU-mapped and touched when it is imported (a page the exporter
faulted in has a VM object) is refused with a log line. One it maps later is fine: the page gets
an object after the wiring and is dirtied correctly at the release.

Two read-only sysctls report the release path: `hw.nvidia_unlock_dirty_refused` (pages with a VM
object that were not all valid when the RM unpinned them; unexpected for an imported buffer) and
`hw.nvidia_unlock_dirty_busy_fallback` (pages dirtied without their busy lock after a short spin);
see section 7.6 of `docs/PRIME-IMPORT.md`. `kldunload nvidia_drm` is refused (`EBUSY`, with the reason in the log) while an RM file descriptor
still holds an exported imported buffer, also for `kldunload -f`, and once the driver has agreed to an unload (a quiesce with no
export open) new exports are refused until the next boot, even if the unload is then abandoned. The guard is a second module of `nvidia-drm.ko` that loads
last (`SI_ORDER_LAST`) so that it is unloaded first; the boot kit checks that with `kldstat -v`
(docs/PRIME-IMPORT.md 7.7).

What does not work yet: a buffer in the other GPU's video memory (needs a copy), the dma-buf file
descriptor interface the NVIDIA userspace driver uses, and scanning an imported
system-memory buffer out directly (NVIDIA's own rule: a card with video memory does not).

Tests. `tests/pageimport_test.sh` (the conversion, wiring and SGT logic against a fake VM, with
mutants that must fail), `tests/kapi_table_test.sh` (both copies of the KAPI table header agree;
a planted mismatch fails), `tests/prime_import_test.sh` (the patched sources are wired as the
design says). Hardware: [`tests/prime-import-testboot/`](tests/prime-import-testboot/) holds the
one-shot test-boot kit and `prime_import_probe(8)`; nothing here is loaded on a running system.

## Tunables and sysctls

| Name | Kind | Values |
|---|---|---|
| `hw.nvidia.altra_device_wc` | loader tunable, read when `nvidia.ko` loads | `-1` decide from ACPI (default), `0` force Normal non-cacheable write-combining, `1` force Device-nGnRE write-combining |
| `hw.nvidia.altra_device_wc_active` | read-only sysctl | `1` write-combining BAR mappings are Device-nGnRE, `0` they are Normal non-cacheable |
| `hw.nvidia_gb10_max_page_size` | loader tunable and sysctl, in bytes | `4096` (default) NVIDIA's own page size, `4194304` the 4 MiB the GB10 wants |
| `hw.nvidia.gpu_gid` | loader tunable, read when `nvidia.ko` loads | the gid that owns the RM device nodes; the default is the `video` group (44) |
| `hw.nvidia.gpu_access` | read-only sysctl | `1` when the GPU access check is in force |
| `hw.nvidia.gpu_access_group` | read-only sysctl | the gid that owns the RM device nodes |
| `hw.nvidia.gpu_access_denied` | read-only sysctl | the number of GPU attaches that were refused |
| `hw.nvidia.gpu_access_jails` | read-write sysctl (string) | the GPUs each jail may use, as `jailid:unit,unit` separated by `;`; empty grants nothing |
| `hw.nvidia.gpu_access_max_clients` | read-write sysctl (int) | the number of clients (open control nodes) after which a GPU refuses a new attach; the accepted values are in `_values` |
| `hw.nvidia.gpu_access_max_clients_values` | read-only sysctl (string) | the accepted values of the limit above, as a range (`1-32`) |
| `hw.nvidia.gpu_wired_bytes` | read-only sysctl | the wired memory of the GPU charged to the users, in bytes |
| `hw.nvidia.gpu_wired_limit` | read-write sysctl | the wired memory of the GPU one user (or one jail) may hold, in bytes; `0` is no limit |
| `hw.nvidia.gpu_wired_total_limit` | read-write sysctl | the wired memory of the GPU the whole host may hold, in bytes; `0` is no limit |
| `hw.nvidia.gpu_wired_refused` | read-only sysctl | the number of GPU allocations that were refused |
| `hw.nvidia.gpu_wired_uids` | read-only sysctl (string) | the wired memory of the GPU per user and per jail, in bytes |

The largest system-memory page size the driver offers the resource manager is
`hw.nvidia_gb10_max_page_size` (with an underscore between `nvidia` and `gb10`, not a dot). It is `4096` on every card: the 4 MiB offer is for the GB10, whose
resource manager only describes a client's buffers in 4 KiB pages without it, and the driver is
installed on every arm64 host whatever card is in it. The value has to be a power of two from 4096 to
4194304; the sysctl refuses any other value (the old value stays) and the loader tunable ignores it
with a message. `make configure` writes `hw.nvidia_gb10_max_page_size="4194304"` to
`/boot/loader.conf` on a machine that has the GB10, so the GB10 gets the 4 MiB pages after a reboot.
To ask for them by hand:

```sh
kenv hw.nvidia_gb10_max_page_size=4194304   # this boot only
sysctl hw.nvidia_gb10_max_page_size=4194304  # until the next reboot
```

With the default `-1` the driver reads the ACPI MCFG table header. It treats the system as an
Altra when the OEM ID is exactly `Ampere` and the OEM table ID starts with `Altra` (Altra and
Altra Max). The kernel's Altra workarounds use the same rule. No MCFG table means "not an
Altra". Any value of 0 or more overrides the detection. The decision is also printed at load:

```
NVRM: arm64 BAR write-combining: Device-nGnRE (MCFG Ampere/Altra   , tunable -1)
```

Set the tunable in `/boot/loader.conf`, or with `kenv` before `kldload`:

```sh
kenv hw.nvidia.altra_device_wc=0     # try Normal-NC write-combining on this boot only
sysctl hw.nvidia.altra_device_wc_active
```

Forcing `0` on an Altra brings back the unsafe Normal accesses to BARs. Use it only to test.

### Supported architecture and refused GPUs

GA10x (RTX 30) is the architecture floor. By default a recognized below-floor GPU can
attach if it has the required firmware. The driver logs the verdict at probe and lists
it in `hw.nvidia.flagged`. Set `hw.nvidia.enforce_floor=1` to refuse a below-floor GPU.
The driver always refuses a card that does not respond, whose registers cannot be read,
whose architecture is unknown, or whose firmware image this build lacks.
Set it in `/boot/loader.conf` (`hw.nvidia.enforce_floor="1"`) to apply it from the first
probe, or change it later with `sysctl`:

```sh
sysctl hw.nvidia.min_architecture hw.nvidia.min_architecture_name   # 23 and GA10x
sysctl hw.nvidia.flagged_count
sysctl -n hw.nvidia.flagged
sysctl hw.nvidia.enforce_floor                                       # 0: report, 1: refuse
```

With `sysctl hw.nvidia.enforce_floor=1` a GPU below the floor is refused at probe: it
never attaches, so it has no `dev.nvidia.N` tree, and the devd rule does not load
`nvidia-drm` for it. The default is 0, because a wrong refusal can take the user's GPU away.

The name is the chip family of that generation; the driver's own messages call
it GA10x (RTX 30), so they do not read as the CPU on an Ampere Altra host.

The chip families and the chips they cover:

| family | chips | product |
|---|---|---|
| GM10x | GM100 | the M40 |
| GM20x | GM200 | the M60 |
| GP10x | GP104 | the GTX 1080 |
| GV10x | GV100 | the V100 |
| GV11x | GV110 | the P100 |
| TU10x | TU104, TU106 | the RTX 20 series |
| GA10x | GA100, GA102, GA104 | the RTX 30 series, the A100 |
| GH100 | GH100 | the H100 |
| AD10x | AD102 | the RTX 40 series |
| GB10x | GB100 | the B200 |
| GB20x | GB200, GB206 | the RTX 50 series |

The table is the one in `driver/core/archfloor/nv_arch_floor.h`; `nvrm-info` publishes the same
names for the family of a GPU, so the two can be compared as they are.

`hw.nvidia.flagged` has one line per flagged GPU (refused, or below the floor and only
reported while the switch is 0): the PCI location, the parent device
name, the device id, a verdict keyword (`below-floor`, `unknown`, `no-firmware`,
`not-responding`, `unreadable`) and the message the driver logged once at probe. The
list holds at most 16 entries; a GPU past that bound is still counted in
`hw.nvidia.flagged_count` and still logged. A machine whose NVIDIA GPUs are all refused
keeps `nvidia.ko` and its firmware modules loaded and idle, and the devd rule does not
load `nvidia-drm`; `kldunload nvidia` frees them. See `nvidia(4)`.

The sysctls were named `hw.nvidia.refused` and `hw.nvidia.refused_count` in earlier builds. Those names still work as deprecated aliases that return the same values; they
were renamed because a GPU below the floor is only reported while the switch is 0.

### Version and identity sysctls

The driver exposes its version as integers, so a script never has to parse a version
string, and the UUID and PCI location of each GPU:

```sh
sysctl hw.nvidia.version_major hw.nvidia.version_minor hw.nvidia.version_patch
sysctl hw.nvidia.gpus.0.vbios_major hw.nvidia.gpus.0.firmware_major
sysctl dev.nvidia.0.uuid dev.nvidia.0.pci_bus_id
```

`nvidia-modeset.ko` has the same `version_*` variables under `hw.nvidiamodeset`. The full
list, the meaning of the `*_available` flags and what a read returns before the GPU is
initialized are in `nvidia(4)`.

## Display ownership: the seat daemon

**The problem.** `/dev/nvidia-modeset` used to be mode 0666, and NVKMS's grab path
(`GrabModesetOwnership()` in the modeset core) asked nobody who was asking. Any local
user, over ssh as well, could take modeset ownership and put a fake greeter on the
screen: before the greeter started, on every VT switch and after a compositor crash.

**The rule: the display belongs to the seat.**

- `nvidia-modeset.ko` creates `/dev/nvidia-modeset` **0660**, owner `root:video`, like the
  other RM nodes (the group policy, below): the group decides who may open it. The seat
  check is on top of that: a user of the `video` group who is not the seat owner and holds
  no grant may open the node and is still refused the display.
- The seat daemon keeps that file open (so that `revoke(2)` reaches every holder) and holds no modeset ownership. It grants the
  display to the session user when a session starts and revokes the grant when the
  session ends. Opening the node is the group's business; taking the
  display is the grant's: the seat daemon passes its open file to the session, and
  ownership is decided by the caller's credential, never by who opened the file. The greeter is a session too: the seat
  daemon grants the display to the greeter before anybody logs in, and to the user when
  the user session starts.
- A user-space client may take modeset ownership only while the grant names its
  credential: the session user's uid, and optionally a gid (matched against the caller's primary group). The check sits in the grab
  path, before any ownership changes, so a client that may not have the display cannot
  make the console owner ([`docs/CONSOLE-SHARING.md`](docs/CONSOLE-SHARING.md)) give it
  up either.
- The credential is the one of the caller, not the one of the file. The seat daemon passes
  its open file to the session, the session may pass it on, and a file that reaches a
  stranger gives them nothing.
- The kernel-space clients (the console owner and the native DRM module) are always
  allowed.

Before a session, between two sessions and after one, no user-space client may take the
display (root, the seat daemon, always may; a caller inside a jail never does): it belongs to the firmware console or is free. Without a seat daemon
the display stays with the firmware console. That is the fail-closed side of the rule.

**The seat daemon's side.** It changes the grant with the seat control ioctl on the node,
which only root may use:

```c
struct NvKmsCbsdSeatParams {
    NvU32 op;      /* NVKMS_CBSD_SEAT_GRANT or NVKMS_CBSD_SEAT_REVOKE */
    NvU32 uid;     /* the user id to grant the display to */
    NvU32 gid;     /* the group id, when NVKMS_CBSD_SEAT_HAS_GID is set */
    NvU32 flags;   /* NVKMS_CBSD_SEAT_HAS_GID */
};
```

The request is `NVKMS_IOCTL_CBSD_SEAT`, defined with `struct NvKmsCbsdSeatParams` in
`nvkms-ioctl.h` of the modeset sources. It fails with `EINVAL` when the user id is above
`0x7fffffff` (which includes -1, "nobody as no user"; the user `nobody`, uid 65534, may be
granted), when `NVKMS_CBSD_SEAT_HAS_GID` is set and the group id is above `0x7fffffff`,
when the operation is unknown, or when the parameter size is not that of the struct; an
ioctl from anybody but root fails with `EPERM`. The grant stays until it is revoked, so the
seat daemon revokes it when the session ends and calls `revoke(2)` on the file it handed
to the session: a file that is still open keeps working for its holder. `revoke(2)`
invalidates every open of the node, the seat daemon's own included, so the daemon reopens
`/dev/nvidia-modeset` afterwards. The revoke operation of the ioctl ends the grant; it does
not take the display from a client of the modeset node that already owns it, which ends with its file; the DRM module gives it up at once (below).

**When a client is refused.** A refused grab looks like "somebody already owns the
display" to the client. The module logs `display grab refused for uid N`, at most once a
second; check `hw.nvidiamodeset.seat_granted` and `hw.nvidiamodeset.seat_grant_uid`: the
seat daemon has not granted the display to that user.

**Display write commands.** Six commands of the modeset node change what the screen shows
without taking ownership: set cursor image, move cursor, set display attribute (power,
backlight, colour), set layer position, enable vblank sync object and signal VRR
semaphore. They ask for the same grant before anything else: a caller without it gets
`EPERM` and nothing changes, and the module logs `display write refused for uid N`, at
most once a second. `tests/seat-display-write-host/run.sh` drives all six on a host
with the module loaded (see `nvidia(4)`, "Display write commands").

**The DRM path.** `nvidia-drm.ko` is a kernel-space client of the modeset core, so it asks
the seat itself, about the calling thread, with the same rule (root, the granted user and
group pass; a jailed caller, root included, never does; a refusal is `EPERM`, logged as
`display write refused for uid N through DRM`). The requests that change the screen (set
crtc, set plane, cursor, page flip, atomic with or without test-only, set property, set
gamma, dirty fb, and a connector get with a mode count of zero from the master, which forces
a probe) and the delegations (create lease, the NVIDIA grant and revoke permission ioctls)
need the grant. `SET_MASTER` is not gated and takes no display, so a controller such as
seatd or logind may issue it for a compositor. The first display write or delegation the
seat allows to the DRM master takes the modeset ownership; the seat daemon holds none. A
revoke blanks the heads and releases the ownership at once, so the console or the next
session takes the display, and the old session's next write is `EPERM` (it keeps DRM
master). A buffer that is added as a framebuffer is marked for good: `mmap`, PRIME export,
the two NVIDIA GEM export ioctls, a handle to it (`GETFB`, `GEM_OPEN`) and the CRC ioctls
need the grant, and so does removing a framebuffer that shows one; a user's own render and
dumb buffers are not marked. The gates sit on the DRM object and the file operations, not in
the memory below them. See `nvidia(4)`, "The DRM path".

**What the operator sees.** The policy in force is reported by the sysctls:

```sh
sysctl hw.nvidiamodeset.seat_policy hw.nvidiamodeset.seat_granted
sysctl hw.nvidiamodeset.seat_grant_uid hw.nvidiamodeset.seat_grant_gid
```

`seat_granted` is 1 while a grant is in force, `seat_grant_uid` and `seat_grant_gid` are
the credential the display was granted to (-1 when there is none), and `seat_policy` names
the policy. `nvidia(4)` has the section.

**Tests.** `tests/seat_policy_test.sh` compiles the real glue
(`driver/core/seat/nv_seat_glue.h` and the pure policy `driver/core/seat/nv_seat_policy.h`) in
userland against fakes of the kernel and drives the three states of a seat (before a
session, during one, after it), with mutants that must fail.
`tests/seat_owner_patch_test.sh` applies the patches to the pinned sources and holds
them to the contract: the seat patch leaves the node to the group policy (0660 root:video), the grab path asks the OS layer before the
console owner yields, both copies of the OS interface header declare the same hook, and
the seat ioctl is dispatched with the caller's uid.

## GPU access, and the memory of the GPU

**The nodes.** `/dev/nvidiactl`, one `/dev/nvidiaN` per GPU and
`/dev/nvidia-modeset` are owned by `root` and by one group, the `video` group
by default, and their mode is `0660`. A user outside that group cannot open
them. `/dev/nvidia-modeset` has one more check: taking the display needs the seat
daemon's grant ([Display ownership](#display-ownership-the-seat-daemon)). The group is read when the driver loads, from the loader tunable
`hw.nvidia.gpu_gid`.

**Who may use a GPU.** Opening a node is not enough: the driver decides,
per credential and per jail, whether the caller may use the GPU it asks
for, and refuses the request otherwise, with the reason: `EACCES` (not in
the group that owns the nodes), `EPERM` (the jail was not granted the GPU),
`ENODEV` (no such GPU) or `EBUSY` (the GPU holds as many clients as it can).
Outside a jail a credential may use a GPU when it is in the group that owns
the nodes; the host root may use every GPU. In a jail the grant decides: a
jail is granted nothing by default, and the administrator names the GPUs it
may use with `hw.nvidia.gpu_access_jails`; only the host root writes it, the
root of a jail may not. The check runs before the RM sees the attach, and the
RM's own gate asks about every client that holds the GPU, so one client's
right never covers another's. A descriptor does not carry the right. The
attach is checked once, for the credential that makes it. Where the RM asks
whether a GPU may be used from the thread of a user, the answer is about that
thread's own credential, so a descriptor passed to a credential without the
right is refused wherever the RM asks; the memory that credential allocates is
charged to it, not to the opener. Where the RM asks from its own threads, the
answer is about every client that holds the GPU, each with the credential it
attached with. Revoking a grant does not detach a client that holds a GPU
(close the descriptor or end the process), but the RM's own question is refused
from then on.

**A grant belongs to the jail it was written for, not to its id.** The kernel
hands the id of a removed jail to the next jail that asks for it, so
`hw.nvidia.gpu_access_jails` binds each grant to the jail that is running with
that id when the grant is written. A new jail that takes the id of a removed
one gets nothing until the administrator writes the grants again; so does a
jail that starts later than the grant. Writing the same grants again does not
change a running jail. A stale grant stays in the list, inert, until it is
rewritten. A write of grants that fails with `ENOMEM` changed nothing: the number
that binds a grant to its jail could not be kept, and the write can be repeated.

**The clients of a GPU.** A new attach is refused once a GPU holds `hw.nvidia.gpu_access_max_clients`
clients (open control nodes), 32 by default. The accepted values are the whole
numbers in the range that `hw.nvidia.gpu_access_max_clients_values` shows
(`1-32`); a write of any other value, or of the wrong size, is refused with
`EINVAL` and changes nothing. Only the host root may write it; any other
credential, and the root of a jail, gets `EPERM`. A lower limit does not detach
clients that are already there, so a GPU can hold more clients than the new
limit until enough of them close: close as many as the clients held minus the
limit, plus one. The driver also writes that number to the kernel log, at most a
few lines a second.

**A jail with one GPU.** The jail's own `devfs.rules` decides which nodes
the jail can see; the grant decides which of those GPUs it may attach. The
two are independent, so a jail that sees only the node of GPU 0 still cannot
attach GPU 1 unless it was granted it. `driver/platform/nvidia/gb10/devd/nvidia_gb10.rules` holds a
ruleset that gives a jail the control node and one GPU:

```
[devfsrules_nvidia_gpu=10]
add include $devfsrules_hide_all
add include $devfsrules_unhide_basic
add path nvidiactl mode 0660 uid 0 gid 44 unhide
add path nvidia0 mode 0660 uid 0 gid 44 unhide
```

with `devfs_ruleset=10` in the jail's parameters, and

```sh
sysctl hw.nvidia.gpu_access_jails="3:0"
```

for jail 3 and GPU 0. The gid in the rules is the group the jail's users are
in: 44 is the `video` group, the group the driver owns its nodes with by
default. `nvidia(4)` has the whole story.

**The memory.** On this board the GPU has no memory of its own: every GPU
allocation is wired system RAM, so an allocation without a limit lets one
user take the memory of the host. The driver charges every allocation to
the credential that asked for it, per uid and per jail, and charges the kernel's own racct
containers too, so the uid and the jail see the wired memory of the GPU
under `memorylocked`, when the kernel has the `RACCT` option (`options
RACCT`, and `kern.racct.enable=1` in `loader.conf`; the build checks the
running kernel with `sysctl kern.racct.enable` and says so, and
`hw.nvidia.gpu_kernel_accounting` is 1). Without `RACCT` that sysctl is 0, `rctl(8)` rules do
not apply, and the driver's own limits still hold. An allocation over a limit is
refused before the memory is handed out, and the RM's allocation fails with
`NV_ERR_NO_MEMORY`: the host keeps its memory. The limits are
`hw.nvidia.gpu_wired_limit` (one user or one jail),
`hw.nvidia.gpu_wired_total_limit` (the whole host), and a rule of
`rctl(8)` on the `memorylocked` resource of a user or of a jail. They are
set in bytes:

```sh
sysctl hw.nvidia.gpu_wired_limit=1073741824
sysctl hw.nvidia.gpu_wired_total_limit=8589934592
```

A limit of 0 is no limit: the accounting is always on, and a limit is the
administrator's decision. Inside a jail the limit of one user holds for the
user and for the jail, and the tighter of the two holds.

The limits of the driver are tested and charged in one step, so they are exact.
The rule of `rctl(8)` is tested before the charge is made, and not in one step
with it: allocations of one user or jail that run at the same moment can each
pass the test and together go over a `memorylocked` rule, by at most the number
of allocations in flight times the size asked. The kernel call that charges a
credential does not test the rule, and the one that tests it charges a process
and gives the charge back when the process exits while the GPU memory is still
held, so neither is a reserve for this charge. Memory the RM allocates for a
user from one of its own kernel threads is charged to the host total only; a run
on hardware has not yet told which allocations those are.

## The UVM interface in nvidia.ko

CUDA needs `nvidia-uvm.ko`, a separate kernel module that is a client of the resource
manager (RM) inside `nvidia.ko`. NVIDIA's FreeBSD OS layer does not export the kernel
interface that module needs, although the open RM core already contains the implementation
("gpu-ops"). `driver/core/uvm-interface/nv-uvm-interface.[ch]`, built into `nvidia.ko`, adds it:

- the `nvUvmInterface*` entry points, each a wrapper that allocates an RM stack and calls
  the matching gpu-ops function of the core; `nvidia.ko` exports them
  (`patches/freebsd/core/01-os-layer.diff`, `EXPORT_SYMS`) for `nvidia-uvm.ko` to link against;
- GPU lookup by UUID (`nvUvmInterfaceRegisterGpu`): opens each attached device so RM knows its
  UUID, keeps the open reference on the match and raises RM's external-kernel-client count;
  returns the PCI `device_t` and the DMA window the OS layer recorded;
- the callback table UVM installs (`nvUvmInterfaceRegisterUvmCallbacks`); removing it waits
  for every callback in flight;
- the interrupt order UVM needs: `nvidia_intr()` runs UVM's top half before `rm_isr()`, and
  stops copying MMU faults itself while a UVM table is installed (RM fills UVM's shadow buffer);
  `nv_schedule_uvm_isr`, the hook RM calls, runs the same top half;
- suspend and resume: UVM is told before RM's standby (it may veto) and after RM's resume;
- the two RM stacks the lock-free fault calls use, allocated by `nvUvmInterfaceInitFaultInfo`.

Three MIT-licensed interface headers of the open RM core that the FreeBSD tarball does not
ship (`nv_uvm_types.h`, `nv_uvm_user_types.h`, `nvgputypes.h`) are copied into the tree by
`scripts/prepare-tree.sh` from the pinned checkout and recorded in the tree's manifest as
`ogkm:<path>`. `tests/uvm_glue_test.sh` checks the exports, the structure layouts against the
UVM specification, the interrupt order and the manifest.

The module itself is maintained in the uvm-bsd repository. This tree holds the `nvidia.ko` interface.

## gpu-smi (the native monitor)

`gpu-smi` is the monitor of this repository: what the GPUs are doing now, read through the RM
control interface of the driver by [libnvrm](#libnvrm-and-nvrm-info) (API minor 2.2, symbol
version `NVRM_2.2`, man page `nvrm_monitor(3)`). It is native on arm64 and amd64 and needs
neither the Linuxulator nor `nvidia_linux.ko`.

```sh
gpu-smi                      # text: utilization, memory, ECC, the processes
gpu-smi --json               # one JSON document (schema gpu-smi.v1)
gpu-smi --jsonl --watch      # a JSON Lines stream, one sample record per second
gpu-smi --schema             # the JSON Schema of every output
```

The values are the utilization of every engine, the video memory, the clocks, the power, the
temperature, the ECC counters, the Xid errors and the processes on the card. A value the driver
does not report carries the reason it is not there (`no_control`, `no_sample`,
`rm_not_supported`, `rm_control_failed`, `os_not_reported`); nothing is invented to fill it.
The JSON output is generated from the same field table as the text, and the schema is generated
from the table too, so the output and the schema cannot drift apart. The registered sample is
`tests/fixtures/gpu-smi.json` and the schema `lib/libnvrm/schema/gpu-smi-v1.schema.json`.

The parity with NVIDIA's `nvidia-smi` and with the NVML fields is written out in
[`docs/GPU-SMI-PARITY.md`](docs/GPU-SMI-PARITY.md): which fields are there, which are not, and
why. The RM controls the monitor sends are named there as well, so a test boot knows what to
exercise. Man page: `gpu-smi(8)`. Tests: `sh tests/gpu_smi_test.sh`.

## nvidia-smi

NVIDIA's own tool. Not built here: NVIDIA's Linux arm64 `nvidia-smi` of the same version runs through the
Linuxulator. `scripts/fetch-nvidia-smi.sh` fetches NVIDIA's Linux arm64 installer pinned in
`SOURCES`, checks its sha256, and unpacks only `nvidia-smi` and `libnvidia-ml.so` from it;
NVIDIA's installer is never run. On any failure it stops with a message and a non-zero exit,
and on a checksum mismatch it unpacks nothing.

```sh
sh scripts/fetch-nvidia-smi.sh          # into $GB10_WORK/nvidia-smi (or give a directory)
$GB10_WORK/nvidia-smi/nvidia-smi        # the wrapper sets LD_LIBRARY_PATH itself
```

The pins are `nvidia_linux_aarch64_url`, `_sha256` and `_skip` (the line where the
installer's compressed payload starts; the script checks that a zstd stream starts there), with
`ogkm_tag` as the library version. For another driver version update all four; read the new
payload line from the installer's header with `head -c 4096 <installer>.run | grep -a '^skip='`.

## Vulkan (Linux ICD under the Linuxulator)

There is no FreeBSD build of NVIDIA's Vulkan driver. NVIDIA's Linux arm64 ICD of the same
version talks to `nvidia.ko` through the Linuxulator, as `nvidia-smi` does. It was run from a
private Linux root, a directory of its own (`$GB10_WORK/linuxroot`), so nothing in
`/compat/linux` is changed:

| Directory | Contents |
|---|---|
| `nv/` | NVIDIA's 580.178.04 user-space libraries from the same Linux arm64 installer (`libGLX_nvidia`, `libEGL_nvidia`, `libnvidia-*`), with `nvidia_icd.json` and `10_nvidia.json` |
| `rl9/` | Rocky Linux 9 packages: the Vulkan loader, `vulkaninfo`, `libglvnd`, the X11, xcb and Wayland client libraries and `libffi` |
| `noble/` | Ubuntu 24.04 packages for programs built for a newer glibc (llama.cpp's `ubuntu-vulkan-arm64` build needs `GLIBC_2.38`): glibc 2.39, `libstdc++`, `libgomp`, the Vulkan loader, the X11 and glvnd libraries |

`fetch-nvidia-smi.sh` unpacks only `nvidia-smi` and `libnvidia-ml.so`; the other libraries in
`nv/` come from the same verified installer but are not unpacked by a script in this repository
yet. The `rl9/` binaries use the glibc of `linux_base-rl9`. The `noble/` binaries are started
through that root's own dynamic linker.

Two things are needed besides the libraries:

- `libglvnd`. Without it the ICD cannot load `libEGL.so.1` and returns no `vkCreateInstance`
  ("Could not get 'vkCreateInstance' via 'vk_icdGetInstanceProcAddr'").
- The environment that points the loader and glvnd at the private root:

```sh
R=$GB10_WORK/linuxroot
export VK_DRIVER_FILES=$R/nv/nvidia_icd.json
export __EGL_VENDOR_LIBRARY_FILENAMES=$R/nv/10_nvidia.json

# Rocky userland (glibc from linux_base-rl9):
LD_LIBRARY_PATH=$R/rl9/usr/lib64:$R/nv $R/rl9/usr/bin/vulkaninfo --summary

# Ubuntu userland, started through its own dynamic linker:
$R/noble/lib/ld-linux-aarch64.so.1 --library-path "$R/noble/lib/aarch64-linux-gnu:$R/nv" \
    <program> ...
```

Status: not tested on hardware yet (see [What works](#what-works)). Before the BAR0 mapping fix,
`vulkaninfo --summary` listed "NVIDIA GeForce RTX 5060 Ti" on the tested machine. The USERMODE
register window uses the mapping rule in [Memory attributes on arm64](#memory-attributes-on-arm64).
The ioctl `0xc23046d7` failing with `EINVAL` ("unknown NVRM ioctl") in a `ktrace` is harmless.

[`scripts/run-nv-vulkan.sh`](scripts/run-nv-vulkan.sh) wraps all of this: it sets the two
variables, runs the programs from the llama directory (so they find their backends, also under
`daemon(8)`) and starts them through the Ubuntu root's own dynamic linker. It is described in
[`docs/llm.md`](docs/llm.md#nvidia).

## Running LLMs

How to run llama.cpp on this kind of machine (Vulkan on the AMD card, the numbers measured,
splitting prefill and decode between two servers, the NVIDIA Vulkan launcher and the llama-bench
comparison tables): [`docs/llm.md`](docs/llm.md).

## Repository layout

| Path | What |
|---|---|
| `SOURCES` | pins for NVIDIA's sources |
| `scripts/` | fetch, prepare and build steps; `lib.sh` holds the shared helpers; `pd_split.py`, the prefill/decode split client, `bench_compare.py`, the llama-bench comparison tables, and `run-nv-vulkan.sh`, the Vulkan launcher of [`docs/llm.md`](docs/llm.md) |
| `patches/freebsd/` | the patch series on NVIDIA's FreeBSD OS layer: `series` lists `<domain>/NN-<what>.diff` in the order they apply; platform-specific diffs sit under `platform/<name>/` |
| `patches/ogkm/` | patches to the open-gpu-kernel-modules build for FreeBSD aarch64 |
| `kernel-patches/` | patches to the FreeBSD kernel itself (the platform quirk registry and the Ampere Altra PCIe workarounds), `apply.sh`, `kernel-patches(7)` and a [step-by-step README](kernel-patches/README.md) |
| `driver/platform/nvidia/gb10/stubs/` | fail-closed stubs for RM core functions the arm64 build lacks |
| `driver/core/memattr/` | the memory-type policy for kernel mappings on arm64 |
| `driver/core/linux-bridge/` | the compat provider interface of `nvidia.ko` (`nvidia_bridge.h`, `nvidia_bridge.c`) and the two Linux provider modules, `nvidia_linux.ko` and `nvidia_modeset_linux.ko` |
| `driver/platform/nvidia/gb10/smmu/` | `gb10smmu.ko` (gb10smmu_main.c and its concern files), the module that programs the SMMU in front of the GB10 GPU; it finds the GPU in the device tree of the running machine and reads the SMMU base address, the stream IDs and the RMR regions from the ACPI IORT: see [gb10smmu(4)](man/gb10smmu.4). The IORT parser is `gb10smmu_iort.c`: it bounds every read against the table and against the node it belongs to, and the unit test builds the same source outside the kernel; the rules that recognise the GPU are in `gb10smmu_gpu.h`, and their unit test builds that header outside the kernel too |
| `rc.d/nvidia_linux` | loads the providers when the Linuxulator is configured |
| `driver/core/render-uapi/` | `nvidia-drm-render.h`, the render uAPI of nvidia-drm: layouts and ioctl numbers for the kernel work packages and the Mesa `nvdrm` backend; MIT |
| `man/` | `nvidia_drm_render(4)`, the manual page of that interface; `nvidia(4)` and `nvidia_linux(4)`, the native driver and its Linux providers |
| `docs/` | how-tos: [`llm.md`](docs/llm.md), running LLMs; [`RENDER-UAPI.md`](docs/RENDER-UAPI.md), the full semantics of the render uAPI |
| `tests/` | one `*_test.sh` per script, plus the ABI layout and symbol checks; `render_uapi_layout_test.sh` and `render_uapi_docs_test.sh` check the render uAPI header and its documents (`render_uapi_layout_test.sh` reads `SYSDIR`, a FreeBSD `src/sys` checkout for the kernel compile, and `RENDER_UAPI_ALLOW_SKIP=1` to accept a skipped check; both read `GB10_WORK` and `TMPDIR`); run each with `sh`. A test that skips prints a `skip` line of its own (the reason after it) and exits 77, and its name has to be on the `test_skips` list of `scripts/make.sh`: a test that exits 77 without saying so, or a test that is not on that list, fails the run, so a check that never ran can never look like an approved skip |
| `src/vt-share/`, `src/nvidia-console/` | console sharing ([design](docs/CONSOLE-SHARING.md)): `vt_share.ko` is a vendor-neutral vt(4) backend that draws the console on every registered output ([vt_share(4)](man/vt_share.4); status JSON schema `schema/vt-share-status-1.schema.json`), `nvidia_console.ko` lights the heads of every NVIDIA GPU through the NVKMS KAPI and registers them with it ([nvidia_console(4)](man/nvidia_console.4)). `scripts/build-console.sh` builds both with the base LLD (`make build` runs it; they are built and checked, never loaded and not installed). Every knob has a `<knob>_values` entry |
| `driver/core/pageimport/` | the pure core of the cross-GPU buffer import: scatter list to page array, wiring, the SGT entry points |
| `driver/core/seat/` | the display ownership policy of `nvidia-modeset.ko`: `nv_seat_policy.h` (who may take the display), `nv_seat_glue.h` (the state, the seat ioctl and the sysctls that report it) and `nv_seat_watch.h` (the registry that tells the DRM module when the grant is revoked) |
| `driver/core/seat/` | the seat gates of `nvidia-drm.ko`: `nv_drm_seat.h` (the table of gated DRM commands and the probe and RMFB recognizers) and `nv_drm_seat_scanout.h` (who may read back a scanned-out buffer); `tests/seat-drm-host/` is the real-host run of them (`run.sh`, `checks.sh`, `sources.sh`, `drm_seat_probe`; a check that needs a display is reported `not-run`, never `FAIL`, when none is connected) and `tests/seat-drm-testboot/` the one-shot test-boot kit that runs it |
| `lib/libnvkms/` | libnvkms and its tool: the framework and its domains in the top directory (`nvkms.c`, `nvkms_registry.c`, `nvkms_names.c`, `nvkms_edid.c`, `nvkms_json.c`, `nvkms_json_schema.c`), the NVKMS requests (`nvkms_query.c`), the real backend (`nvkms_real.c`), the fake backend (`nvkms_fake.c`), `include/`, `man/`, `schema/`, `nvkms-info/`; see [libnvkms and nvkms-info](#libnvkms-and-nvkms-info) |
| `lib/libnvrm/` | libnvrm and its tools: the framework and its domains in the top directory, `chips/<family>/` (one directory per chip family: its family rows, compute capabilities, chipset names, channel classes), `chips/shared/` (what several families share), `platform/<arch>/` (what differs by host CPU architecture), `include/`, `man/`, `schema/`, `tool/`, `nvrm-info/`, `gpu-smi/`; see [libnvrm and nvrm-info](#libnvrm-and-nvrm-info) |
| `driver/core/uvm-interface/` | the UVM interface of the OS layer: `nvUvmInterface*` exports, callback table, ISR hook; `nv-uvm-interface.c` includes the `nvuvm_*.inc` parts, one concern each, in one translation unit |
| `lib/cuda-native/` | the native CUDA SDK tree for clang (`--cuda-path`): our headers, the libdevice source, `mksdk.sh`; see [Native CUDA toolchain](#native-cuda-toolchain-cuda-native) |
| `lib/libcudart/` | the native CUDA Runtime API on our own `libcuda`: `libcudart.so.13` and `libcudart_static.a`; see [libcudart](#libcudart-native-cuda-runtime-api) |
| `lib/libnvidia-ml/` | the NVML subset `libnvidia-ml.so.1` over `libnvrm`; `nvml.h` is in the SDK headers; see [Cooperative Groups, the pipeline primitives and NVML](#cooperative-groups-the-pipeline-primitives-and-nvml-what-ggml-cuda-includes) |
| `docs/` | how-tos: [`llm.md`](docs/llm.md), running LLMs; [`PRIME-IMPORT.md`](docs/PRIME-IMPORT.md), cross-GPU buffer import |
| `tests/` | one `*_test.sh` per script, plus the ABI layout and symbol checks; run each with `sh` |
| `tests/libnvkms/` | the libnvkms tests (`tests/libnvkms_test.sh` runs them all): the host test of the library and the fake backend, `fixtures/` (the made-up display), the schema validator |
| `tests/libnvrm/` | the libnvrm tests (`tests/libnvrm_test.sh` runs them all): one `*_test.c` per domain, `fixtures/` (the made-up chip of `chip_test.c`), the schema checks, the boot comparison |
| `tests/app-compat/` | the application compatibility kit: the matrix, the runner, the summary and the steps; see [Application compatibility](#application-compatibility-opt-in-test-boot-step) |
| `docs/coverage/`, `tools/` | the native CUDA coverage inventory (`native-cuda.jsonl`) and `tools/coverage-report`, its counts and check; see [Native CUDA coverage](#native-cuda-coverage) |
| `tests/cuda/` | Linux aarch64 CUDA test programs and the LD_PRELOAD shim ([`docs/llm.md`](docs/llm.md#cuda-linux-libcuda-through-the-linuxulator-linux-only-last-resort)); built by `scripts/build-linux-cuda.sh`, run by `scripts/run-linux-cuda.sh` |

## RM client ownership for nvidia-uvm

**What and why.** The RM resolves a client handle with kernel privilege and never asks who
is calling, and handles are predictable (`0xC1D00000` is the first client of a boot). So
`nvidia.ko` records which open `/dev/nvidiactl` file each client was allocated on
(`driver/core/client-owner/nv_client_owner.h`, hooked into `nvidia_handle_ioctl` and
`nvidia_close_ctl` by `patches/freebsd/owner/01-client-owner.diff`) and exports two
functions for `nvidia-uvm.ko` (the UVM driver, uvm-bsd):

- `NV_STATUS nvUvmInterfaceClientHold(struct file *fp, NvHandle hClient)`: `NV_OK` only for a
  devfs character device `nvidiactl` file of this module that owns the client, otherwise
  `NV_ERR_INSUFFICIENT_PERMISSIONS`. On `NV_OK` the client is held: a free of it waits, and
  the file cannot close (the hold keeps its own file reference).
- `void nvUvmInterfaceClientRelease(struct file *fp, NvHandle hClient)`: call it exactly once
  per `NV_OK`, never after a refusal. Holds are per client and nest, so an RM call made under
  a hold delays only a free of that one client, not other users.

**Guarantees.** The table lock is a leaf lock: it is never held across an RM call (the RM can run
a file's close destructor, which takes it, from inside an RM call), so the table is updated after
the RM call returns and may lag it; every lag fails closed. An unrecorded new client is refused. A reused handle leaves both parties
unowned. A free in flight keeps new holds out. A free of a handle the table has not recorded leaves
a short-lived marker (a tombstone) while it runs. A free of an unrecorded handle that the RM carried out is remembered
(the last 64, `NVCO_FREELOG`), and an allocation that began before such a free ended is refused its
record. A record that lands while a marker stands takes the marker over: no hold is granted on
it until that free ends. If the RM refused that free, the owner keeps its record; nvidia-uvm requests on that client fail until
the free ends, then work again. If the RM carried it out, the record is dropped with it. A free of a client the table lists by a file that does not own it is refused with `EPERM` before the
RM is called, so a stranger can neither reach the RM in that window nor raise the count of a
predictable handle. The owner's free first waits for the holds on the client, before the ioctl
takes any other lock. A client freed leaves the table, a closing file forgets its clients, and only
a control file can own one.
If a client's free is still running when the file that owns that client closes, the entry goes back to a
marker instead of being dropped, so a later record of the same handle is held back until the free ends.
Default client-handle validation does not prevent this: a control file linked by `NV_ESC_REGISTER_FD` to
another file of the same user is enough, so it does not need validation to be off.
The free counts use 64-bit generation numbers that are never 0.

**Versions.** `nvidia.ko` is module version 2. `nvidia-modeset.ko`, `nvidia-drm.ko` and
`nvidia-uvm.ko` depend on exactly that. `nvidia-uvm.ko` must declare the version 2 dependency in uvm-bsd.
Updating `nvidia.ko` alone does not fix the cross-user hole or keep the display: the four
modules go together.

- Symptom: `kldload` fails ("an error occurred while loading module"), and `dmesg` shows a
  version mismatch or `symbol nvUvmInterfaceClientHold undefined` (or `...ClientRelease`).
- Cause: the modules are from different builds, or `nvidia.ko` was built without the
  `patches/freebsd/owner/01-client-owner.diff` patch. An older `nvidia-uvm.ko` (version 1 dependency)
  refuses the new `nvidia.ko`, and the new one refuses an old `nvidia.ko`.
- Fix: rebuild `nvidia`, `nvidia-modeset`, `nvidia-drm` and `nvidia-uvm` from one tree made by
  `scripts/prepare-tree.sh` and reload them together.

**A stuck free.** A free of a client waits for the holds on it, in an interruptible sleep with
wait channel `nvcobusy`, and every other ioctl on the same file waits behind it. `nvidia-uvm.ko`
takes a hold for one request and releases it when the request ends, so the wait is normally
short. A process that stays in `nvcobusy` means a hold was leaked, which is a bug in
uvm-bsd: a leaked hold lasts until reboot (killing the waiting process only ends
that one wait, and the client is never freed). A fatal signal, or a caught signal without
`SA_RESTART`, ends the wait (`EINTR`, nothing freed); a restartable signal waits again.
`ps -axo pid,wchan,comm | grep nvcobusy` finds the process. A console line
`nvUvmInterfaceClientRelease: no hold on client ... (nvidia-uvm bug)` is the opposite fault, a
release without a matching hold; quote it in the report if you see it (a debug kernel panics
with "client release without a matching hold" instead). A console line
`RM client 0x... could not be recorded for nvidia-uvm` means the table and the RM disagreed about a
handle. The causes: the handle was listed for another file; a free of it that the RM carried out
ended after the allocation began; 64 or more frees of other unrecorded handles that the RM carried out
ended during the allocation (the log holds only the most recent ones); or memory ran out.
nvidia-uvm refuses requests on that client until it is freed and allocated again. A free by a
file that does not own a listed client fails with `EPERM` at once and changes nothing (free the
client through the `/dev/nvidiactl` file that allocated it). A stranger therefore cannot free a
client the table has recorded for its owner. While a handle is unrecorded (including while a free that found it
unrecorded is in flight), any control file may free it and the RM decides: if the RM carries the free out, the owner
loses that client. `nvUvmInterfaceClientHold` must be called from a sleepable context with
no RM lock held, never from an RM callback; the same goes for `nvUvmInterfaceClientRelease`.

**Tests.** `tests/client_owner_glue_test.sh` compiles the real glue (`driver/core/client-owner/nvco_glue.h`)
against fakes of the kernel and runs it, with mutants that must fail. `tests/client_owner_test.sh` reads `GB10_WORK` (a directory with `sources/` holding the
pinned open-gpu-kernel-modules 580.178.04 checkout and the NVIDIA FreeBSD tarball) and `TMPDIR`;
without them the layout and prepare-tree checks are skipped (a failure under `CI` or
`REQUIRE_INPUTS`). It runs the table logic (layouts compared with the real `nvos.h`), checks the
patch hooks, and runs deliberately broken copies of the header and the patch that it must reject.

## Linux bridges (`nvidia_linux.ko`)

`nvidia.ko` and `nvidia-modeset.ko` load and work with no `linux64`, no `linux_common` and no
`/compat/linux`. The native `nvidia-uvm.ko` module from uvm-bsd also needs no Linux layer; it declares only its `nvidia`
dependency, and only the optional bridge `nvidia-uvm-linux.ko` depends on the Linuxulator.
What Linux binaries need lives in two modules of this repository that belong to the Linuxulator (the optional uvm-bsd bridge `nvidia-uvm-linux.ko` is the third, in its own repository):

| Module | Serves | Depends on |
|---|---|---|
| `nvidia_linux.ko` | Linux ioctls 0x4600-0x46ff, Linux device names of `/dev/nvidiactl` and `/dev/nvidiaN` | `nvidia` (1 to 2), `linux64elf` (`linux64` on amd64), `linux_common` |
| `nvidia_modeset_linux.ko` | the NVKMS Linux ioctl and the `nvidia-modeset` device name | `nvidia_modeset`, `linux64elf` (`linux64` on amd64), `linux_common` |

On amd64 only the 64-bit Linuxulator is served: a 32-bit Linux binary gets no NVIDIA ioctl
translation from these modules.

```sh
sh scripts/build-shim.sh --module=nvidia-linux           # nvidia_linux.ko
sh scripts/build-shim.sh --module=nvidia-modeset-linux   # nvidia_modeset_linux.ko
kldload $GB10_WORK/build/tree/nvidia/nvidia.ko                          # no Linux layer
kldload $GB10_WORK/build/tree/nvidia-linux/nvidia_linux.ko              # loads linux64 and linux_common, then bridges nvidia
# or, once the modules are installed in /boot/modules and kldxref has run: kldload nvidia_linux
kldunload nvidia                  # refused (Device busy) while nvidia_linux is loaded
kldunload nvidia_linux            # unload the bridge first
```

`rc.d/nvidia_linux` loads them at boot when `linux_enable=YES` and the native module is already
loaded (`nvidia_linux_mode=AUTO`, `YES` or `NO`). To make `nvidia.ko` itself pull in the
Linuxulator, set `NV_CORE_LINUX_COMPAT=yes` in the environment of `scripts/build-shim.sh` for
`nvidia.ko` and `NVKMS_CORE_LINUX_COMPAT=yes` for `nvidia-modeset.ko` (for example
`NV_CORE_LINUX_COMPAT=yes sh scripts/build-shim.sh --module=nvidia`; the switches are in the
build stamp, so changing one cleans the objects first). `tests/linux_bridge_test.sh` checks the
module metadata, the imports and the fuzz 0 patch apply; see `nvidia_linux(4)` and `nvidia(4)`.

## Licence

Our scripts, patches and sources are BSD-3-Clause (see [`LICENSE`](LICENSE)). NVIDIA's code,
fetched at build time, keeps NVIDIA's licences: MIT for open-gpu-kernel-modules, NVIDIA's own
licence for the FreeBSD driver package and the firmware. `driver/core/render-uapi/nvidia-drm-render.h`
is MIT, because its layouts follow Mesa's MIT nouveau uAPI header and it is meant to be included by
NVIDIA's MIT nvidia-drm sources and by Mesa. Provenance: [`PROVENANCE.md`](PROVENANCE.md).

## libnvrm and nvrm-info

`lib/libnvrm/` is the shared user-space layer for native NVIDIA access: C, BSD-2-Clause, no
LinuxKPI and no Linux layer. `nvrm_enumerate()` opens `/dev/nvidiactl`, checks that the kernel
module is the RM version the library was built for (580.178.04), lists and attaches the probed
GPUs and describes each one (PCI identity, UUID, architecture, SM version, GPC/TPC/SM counts,
class list, VRAM, BAR1, page sizes, capability flags), and what the engine and the driver report
about it (the marketing name, the chipset, the multiprocessors of a TPC, the warps and the thread
blocks of a multiprocessor, the 2D, memory-to-memory and video decode classes, the shared
memory, the zcull information, the video memory in use and still free). Every value is available or carries a
reason; the layers are abstract device, class, family (a chip family table keyed by class ids)
and board decorators (none yet). Backends are providers: `rm` and `fake`
(`NVRM_BACKEND=fake`, for tests without a GPU; its made-up profiles are test data linked into test builds only, so the installed library's fake backend lists no GPU). After enumeration the process may enter Capsicum
capability mode (the descriptors keep RM control and free, plus allocate with `NVRM_ENUM_ALLOW_ALLOC`; the
enumeration descriptors never carry a mapping right). No GPU is a success with zero devices. The interface is provisional
until the first package release. A context is not thread-safe, and a forked child must only
`nvrm_close` it (see `nvrm(3)`). `nvrm-info [--json | --jsonl | --schema]` prints the result; the schema is
`lib/libnvrm/schema/nvrm-info-2.schema.json`, generated from the field table of the library, and
the build fails when it drifts. Man pages: `nvrm(3)`, `nvrm_mem(3)`, `nvrm_chan(3)`, `nvrm_compute(3)`, `nvrm_monitor(3)`, `nvrm_sem(3)`, `nvrm_event(3)`, `nvrm_managed(3)`, `nvrm(7)`, `nvrm-info(8)`. The build needs
the NVIDIA headers from `scripts/fetch-sources.sh`. Tests: `sh tests/libnvrm_test.sh`; with `UVMSYS=<a uvm-bsd checkout (or its sys directory)>` it also checks the UVM ABI the library carries against the module's header (without it that check says `skip`).

Source layout of `lib/libnvrm/`, by domain. The registries (`nvrm_chip.c`, `nvrm_platform.c`) and the lookups built on
them (`nvrm_cs.c`, the core `nvrm.c`) name no chip, board or architecture; each kind of behaviour that differs is data in
its own directory, named once in a `.def` file. (The fake backend's made-up profiles are test fixtures, `tests/libnvrm/fixtures/nvrm_fake_profiles.c`, linked into test builds with `make NVRM_FAKE_FIXTURES=<file>` and into no installed library.)

| Domain | Files |
|---|---|
| core: backends, enumeration, the device model, JSON | `nvrm.c`, `nvrm_registry.c`, `nvrm_query.c`, `nvrm_family.c`, `nvrm_fields.c`, `nvrm_json.c`, `nvrm_json_schema.c`, `nvrm_names.c`, `nvrm_cap.c`, `nvrm_owner.c`; the private contracts are `nvrm_internal.h`, an umbrella of `nvrm_backend.h`, `nvrm_mem_ops.h`, `nvrm_chan_ops.h`, `nvrm_client.h` and `nvrm_support.h` |
| memory core (client, VA, objects, GPU and CPU mappings, sharing, the attribute rule) | `nvrm_mem_*.c`, `nvrm_va.c`; the contract is in `nvrm_mem_priv.h` |
| RM backend (calls, OS facts, open, GPUs, properties, channel classes, memory, channels, monitor) | `nvrm_rm*.c` |
| fake backend (channels, the software GPU memory model, semaphores, events, the monitor provider, the lookup of profiles) | `nvrm_fake*.c`; the made-up profiles are test fixtures, `tests/libnvrm/fixtures/nvrm_fake_profiles.c` |
| channels, compute, semaphores and events, monitor | `nvrm_chan*.c`, `nvrm_compute*.c`, `nvrm_cs.c`, `nvrm_sem*.c`, `nvrm_event.c`, `nvrm_monitor*.c` |
| managed session (UVM device: descriptors, registration, common-address ranges) | `nvrm_mem_managed*.c` (the core), `nvrm_fake_uvm.c` and `nvrm_rm_uvm.c` (the two transports, named by the `uvm` member of each backend's memory table), `nvrm_uvm_abi.h`; the private contracts are `nvrm_managed_priv.h` and `nvrm_rm_uvm.h` |
| public headers | `include/nvrm/nvrm.h`, an umbrella of `nvrm_info.h`, `nvrm_device.h`, `nvrm_mem.h` and `nvrm_fields.h`; `nvrm_chan.h`, `nvrm_compute.h`, `nvrm_compute_abi.h`, `nvrm_event.h`, `nvrm_managed.h`, `nvrm_monitor.h`, `nvrm_sem.h`, `nvrm_version.h` |
| chip data: family rows, compute capability, chipset names, channel classes, usermode class, launch row | `chips/<family>/<family>.c`, one directory per family, registered by one line in `chips/nvrm_chips.def` (which lists them); what several families share is in `chips/shared/` |
| platform data: the memory attribute of a CPU mapping of video memory | `platform/<arch>/nvrm_platform_<arch>.c`, registered by one line in `platform/nvrm_platforms.def` (which lists them) |

To add a chip family: its directory `chips/<family>/<family>.c` with one `NVRM_CHIP_DEFINE`, and one line in
`chips/nvrm_chips.def`, newest family first. To add a platform: `platform/<arch>/nvrm_platform_<arch>.c` and one line
in `platform/nvrm_platforms.def`. Nothing in the framework changes. `tests/libnvrm/chip_test.c` registers a made-up chip
(`tests/libnvrm/fixtures/`) through the same call the built-in chips use. A source file of the library is at most 500 lines and a header at most 400; a set of files cut from one file shares a private header named for the set (`nvrm_chan_priv.h`, `nvrm_compute_priv.h`, `nvrm_core_priv.h`, `nvrm_fake_priv.h`, `nvrm_fake_chan_priv.h`, `nvrm_json_priv.h`, `nvrm_monitor_json_priv.h`, `nvrm_rm_chan_priv.h`, `nvrm_sem_priv.h`, `nvrm_fake_mem_priv.h`, `nvrm_rm_priv.h`, `nvrm_rm_mem_priv.h`, `nvrm_rm_ops_priv.h`). The other private headers are the contracts of one part each: `nvrm_chip.h` and `nvrm_platform.h` (the two registries), `nvrm_cs.h` and `nvrm_methods.h` (the command stream), `nvrm_barrier.h` (the memory barriers), `nvrm_rm_sys.h` (the RM backend's table of system calls, which the tests replace), `nvrm_fake.h` and `nvrm_fake_kernel.h` (the fake backend). A test program that was longer is its own `.c` file, which includes its parts in order from the directory of the same name (`tests/libnvrm/chan_test.c` includes `tests/libnvrm/chan_test/chan_test_*_cases.h`, each at most 400 lines and 25 cases); the scripted kernels `scripted_rm.h` and `scripted_mem.h` are cut the same way. The parts are the text of the program, not separate objects.

The monitor (`nvrm_monitor(3)`, API minor 2.2, symbol version `NVRM_2.2`) is the same library's
answer to "what is the GPU doing now": `nvrm_monitor_query()` fills the statistics of one GPU and
`nvrm_monitor_processes()` the processes the provider saw on it. It is a provider capability, not
a vendor one: the NVIDIA provider reads the RM controls, the fake provider fills the values from
the test profiles, and every value is either available or carries the reason it is not. The tool
that prints them is [`gpu-smi`](#gpu-smi-the-native-monitor).

GPU memory (`nvrm_mem(3)`, API minor 1, symbol version `NVRM_1.1`) is what NVK and a native CUDA
runtime build on. `nvrm_client_open()` makes a client for one GPU: its own RM session, its own GPU
virtual address space (the library hands out the addresses), and every object made through it.
On it: VA reservations (sparse or not), video and system memory with a chosen page size (4 KiB,
64 KiB, 2 MiB, 512 MiB), registered user pages, GPU mappings at fixed addresses, CPU mappings,
and sharing by descriptor (export, import). CPU mapping needs `NVRM_OPEN_ALLOW_MAP`: the client then
opens spare descriptors of this GPU's own device node (`/dev/nvidiaN`, N reported by the driver), so
it keeps working after `cap_enter()`; each CPU mapping or export uses one. A CPU mapping of video
memory is made on the device node and a CPU mapping of system memory on the control device
(`/dev/nvidiactl`), because the RM keeps the mapping of system memory on the control device and
refuses any other descriptor with `NV_ERR_INVALID_ARGUMENT`. Device memory that is not video
memory is mapped on the device node as well: the doorbell page of the client (the usermode object)
is in the GPU's BAR, and the RM refuses a mapping of it named on the control device. The
CPU attribute of a mapping follows the rule in `nvrm(7)` (on arm64, video memory is Device unless the
OS layer says write-combining is safe); `nvrm_mem_read()` and `nvrm_mem_write()` obey it. A release the
RM refuses is counted (`failed_releases`) and its addresses are never reused. The fake backend is a
software GPU (video and system memory in one shared object, a VA table, sparse reads), so the whole
API is tested without hardware; the RM backend is tested against a scripted kernel
(`tests/libnvrm/rm_mem_test.c`). The RM backend's channels are real RM objects: a channel
group, a GPFIFO channel, the engine objects, a userd page and an error notifier in system
memory, and a usermode page the doorbell is written in. The page size of an imported object is
the one the RM's own query for it answers (`NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE`): the surface info
of an import names the import and not the pages, so it never answers for them.
The class list of the device is read whole, as many entries as the RM's own class-list control
holds (200 in this RM version); a device that lists more is refused by name, with both numbers,
never cut.
Compute launches are `nvrm_compute_*` (`nvrm_compute(3)`), on top of the channel calls and the same
for every backend: a compute context owns a launch area of system memory, 8 slots of 4864 bytes (the QMD
and the pushbuffer of a launch in the first 512 bytes of a slot, then its constant buffer 0), and a launch binds the channel's compute class to its subchannel, sets the compute state
the class needs, and schedules the QMD. The QMD layout and the launch sequence of a compute class are
one row of the launch table (`nvrm_cs.c`, the rows in `chips/`); the row in `chips/shared/` serves the Blackwell classes. Constant buffer 0 of every launch is the layout of
`nvrm/nvrm_compute_abi.h` (grid at 0x00, block at 0x0c, parameters at 0x20), the one the PTX compiler
helper's kernels read. The kernel of the launch probe is PTX compiled by `nvptx-compile` for the card's
shader model (`tests/libnvrm/kernels/regen.sh` regenerates it), and the tests compare the library's QMD with
the QMD NAK writes for the same kernel, byte for byte.

The extended memory calls (API 2.1, symbol version `NVRM_2.1`) are what a Vulkan driver needs
on top of that: an allocation with a chosen page kind (the PTE kind) and compression, a CPU
mapping at an address the caller chooses and a second CPU mapping of the same object, the
overmap of a client mapping (the range is replaced with anonymous memory in place, and the driver
is told to forget the mapping it made), the unmap of a range of GPU addresses, and the driver's
handle of an object. The calls of one client take the client's own lock, so several threads may
use one client at the same time; the calls of a context do not.

## libnvkms and nvkms-info

`lib/libnvkms/` is the user-space layer of the native display seat: C, BSD-2-Clause, no
LinuxKPI and no Linux layer. It reads the NVIDIA display through the NVKMS interface of the
driver, on `/dev/nvidia-modeset`, and it reads only: it allocates no mode, takes no ownership of
the display and sets no mode. `nvkms_open()` opens the display device, checks the running RM
version and lists the GPUs through [libnvrm](#libnvrm-and-nvrm-info).
`nvkms_device_alloc()` sends the NVKMS version it was built for (580.178.04) when it allocates
the display device of a GPU. The driver refuses a request that carries another version.
The real backend uses the RM device instance returned by libnvrm's attach-time lookup.
A missing instance or one outside NVKMS's range for RM GPUs produces a per-GPU error before the
allocation ioctl. The instance comes from `nvrm_device_rm_instance()` and must be 0 through 31
(below `NVRM_RM_DEVICE_INSTANCE_COUNT`). NVIDIA's MIT 580.178.04 driver enforces that range in
the NVKMS device allocation (`nvkms-rm.c` in `src/nvidia-modeset`).
The listing's `rm_gpu_id` continues to carry the RM GPU identifier.
The library reads the device's disps, connectors, heads, EDID bytes and the modes every
connector offers, and `nvkms_device_free()` releases everything in the reverse order. A connector
knows its type (DisplayPort, HDMI, DVI, VGA, LVDS, USB-C, DSI), the signal format it carries,
whether a display is attached to it, its EDID (the manufacturer, the product code, the product
name, the serial number, the week and the year of manufacture, all read out of the bytes the
driver reported) and its modes; the preferred mode is the one the EDID marks, and a refresh rate
is reported in whole hertz and in thousandths, so 59.940 Hz is not 59 Hz. Backends are
providers: `nvkms` (the driver) and `fake` (`NVKMS_BACKEND=fake`, for tests without a GPU; its
made-up display is test data linked into test builds only, so the installed library's fake
backend lists no GPU). Automatic selection attempts the real backend and reports an error
when the modeset device is unavailable. A successful query can report zero GPUs. The interface is provisional until
the first package release. A context is not thread-safe, and a forked child must only
`nvkms_close` it (see `nvkms(3)`). `nvkms-info [--json | --schema]` prints the result; the schema
is `lib/libnvkms/schema/nvkms-info-2.schema.json`. The version 1 schema remains installed.
The library embeds version 2, and the test suite
validates the JSON listing against it. An inventory of static displays excludes dynamic
DisplayPort MST displays. The tool shows per-connector routing capabilities and leaves active
head routes unknown. A failed GPU query yields exit 1 and preserves the rest of the listing.
Man pages: `nvkms(3)`, `nvkms(7)`, `nvkms-info(8)`. The build needs the NVIDIA
headers from `scripts/fetch-sources.sh`. Run `sh tests/libnvkms_test.sh` through the build guard.
On arm64, set `NVKMS_TEST_AMD64_SYSROOT` to an extracted amd64 FreeBSD base
distribution to also link the libraries and tool for amd64.

Source layout of `lib/libnvkms/`, by domain. The framework holds no name of a chip, a board or a
machine; the requests of the NVKMS interface are one domain, and the fake backend another.

| Domain | Files |
|---|---|
| core: the context, the backend registry, the names, the EDID, the JSON document and its schema | `nvkms.c`, `nvkms_registry.c`, `nvkms_names.c`, `nvkms_edid.c`, `nvkms_json.c`, `nvkms_json_schema.c`, `nvkms_text.h`; the private contract is `nvkms_backend.h` and providers are listed in `nvkms_providers.def` |
| the NVKMS requests (the version handshake, the device, the disps, the connectors, the heads, the EDID, the modes) | `nvkms_query.c`, `nvkms_real_priv.h` |
| the real backend (the display device, the GPUs through libnvrm) | `nvkms_real.c` |
| the fake backend (a made-up display) | `nvkms_fake.c`, `nvkms_fake_priv.h`, `nvkms_fake_profile_none.c`; the made-up display is a test fixture, `tests/libnvkms/fixtures/nvkms_fake_profiles.c` |
| public headers | `include/nvkms/nvkms.h`, an umbrella of `nvkms_info.h`, `nvkms_device.h` and `nvkms_json.h` |

The library is the read side of the native seat: the surfaces, the flips, the ownership and the
events of the NVKMS interface are the next slices. The display device is opened read-only by the
tool (`NVKMS_OPEN_READONLY`).

## gpu-decide (in progress)

`lib/libgpudecide/` is the vendor-free device decision core of the device decision work. It reads the
device list of `pciconf(8)`, asks every provider which one claims each device, and decides
what to do with each one: `supported`, `refused`, `no_provider` or `provider_error`. The
core names no chip, no vendor and no family: every number it compares comes from the
record of a provider, and a provider registers itself in a linker set, so the core never
names one. The decisions of the design (`docs/DEVICE-DECISION.md`) are in
order: the policy floor first, then the architectures the backends and the firmware are
built for, then the binding of one backend per card.

In this release the tool is decide-only: it prints the decision and loads nothing
(`--act` is a later slice). The provider of the slice is the test provider of the test
suite, so the installed library carries none until the real providers land, and the
installed tool reports every device of the machine as unclaimed.
`gpu-decide [--json | --jsonl] [--pciconf file] [--arch amd64|arm64]` prints the
decisions as text, as one JSON document or as JSON Lines; the schema is
`lib/libgpudecide/schema/gpu-decision-1.schema.json`, and the `english` field of a
device holds the bytes of its text line. Man pages: `gpudecide(3)`, `gpu-decide(8)`.
Tests: `sh tests/gpu_decide_test.sh`.
Semaphores and the OS event (`nvrm_sem(3)`, `nvrm_event(3)`, API minor 2.3, symbol version
`NVRM_2.3`) are the user-space semaphore interface. A semaphore pool is
one object of system memory with 64-bit slots, mapped for the GPU and for the CPU; it is never a
mapping of the device's own memory, because a CPU wait reads a slot constantly. `nvrm_sem_wait()`
spins for a bounded time and then waits on the OS event of the client: `kevent(2)` on a kqueue of
the event when the device's character device can be registered there, and `poll(2)` on it when it
cannot, which is what the driver answers today (`nvrm_event_wait_kind()` says which one; a wait
that fell back says why in the client's message). A timeout names the deadline, the slot, the
value waited for and the value the slot held. `nvrm_sem_wait_any()` waits for any of
several slots, `nvrm_sem_signal()` writes a value and raises the wake, and a wait on a client whose
channel is dead returns the device loss instead of waiting for its deadline. A semaphore is shared
with another process by the export descriptor of the pool's memory and the documented
`nvrm_sem_ext` descriptor that names the slot. The fake backend releases semaphores from its
GPFIFO engine, so a submit and a wait complete in CI without hardware
(`tests/libnvrm/sem_test.c`). A pool, an event or a client that is not alive (destroyed or closed)
is refused with an error and nothing is written, so a stale handle never reads freed memory (a slot
that was given back is a place of the pool's own table, so it is refused without being read, and a
peer's `nvrm_sem_ext` is checked against the memory it was imported with, and against the cap of a
pool of our own, before any slot is read or written). The
RM backend has no OS event yet: on the real device a wait reports that the backend has none, until
the kernel event notification interface (`d_kqfilter` on the nvidia character devices, so that a waiter can use
`kevent(2)`) and the test boot land. `nvrm-info --json` reports the capabilities `semaphores` and
`events` (schema minor 8): derived from the backend, so the fake has both and the RM backend has
semaphores only.

A channel whose destroy the device refused stays counted as live and is held. When the client
closes, the owner asks the device to stop it (a quiesce): if the device stops it, the memory is
freed before the connection closes; if it refuses, the ring stays mapped until the connection
closes and only the host-side records go after it. A fork child only forgets the backend record
(a local operation) and makes no device call.

## Native test boot (no Linux layer)

### Recovery on GB10

Keep the normal BE selected permanently and activate the test clone once.
Use a kernel with `device sbsa_wdt`, `KDB_UNATTENDED` and `SW_WATCHDOG`.
`check-be.sh` refuses any missing entry. The loader enables driver attachment,
disables debugger entry, requests tracing and power cycling, and sets a
five-second panic wait. The first eligible plain /dev swap entry in fstab
must be suitable for dumps. A panic before that provider appears may leave
no dump.

Use a clone with /usr and /usr/local available on the root filesystem.
The clone-only `init_rc` supervisor asks for the longest first stage the driver
accepts before /etc/rc: it tries `watchdog -t` with 2048 seconds and halves down
to 8 until the driver takes it (`boot_watchdog_choose` in boot-safety.sh). A frame
with a 48-bit offset keeps 2048 seconds; a 32-bit one at 25 MHz holds 171 s, so it
gets a 128 second request (a 137 s stage, reset after 275 s). When the stage is
shorter than the 30-minute dead-man budget a feeder started by the supervisor
re-arms every third of the stage, and the choice is written to
`/var/run/nvidia_native_watchdog.plan` and copied into the run. The supervisor
checks SBSA enable, the clock, the programmed offset and panic on the first
interrupt. Failure requests an immediate reboot.
`nvidia_native_watchdog` repeats the check before sysctl and fsck. After cleanvar and before FILESYSTEMS, kld,
devmatch and LOGIN, `nvidia_native_deadman` confirms a 30-minute shutdown
and refreshes SBSA. LOGIN verifies the same shutdown PID and refreshes once
more. A missing timer or failed hardware check blocks driver loads. No daemon
feeds the watchdog; only the feeder of a short stage does, and a kernel that no
longer runs it stops it. A deliberate hold still expires.

**Coverage starts in stages.** Loader panic settings work before rc. The
driver arms at attach, but its bootstrap callout can feed a partial hang
until the first successful hardware request. There is no guaranteed reset
for a hard hang before attach or a stalled boot still running that callout.
Only a live boot proves the hardware handoff, timing and return to the normal BE.

### Measurements

`tests/native-tools-testboot/` builds a one-shot boot environment,
`nvidia-native-tools-test-YYYYMMDD-N`. It measures the card with native FreeBSD tools only:

- `linux_enable="NO"`;
- no Linuxulator or LinuxKPI module (amdgpu and drm are stripped from `kld_list` and blocked in
  devmatch; every module of the clone that depends on the Linux layer is blocked by name as well,
  because devmatch loads a driver of its own when it sees the device of it — a Wi-Fi card in the
  host brought `if_rtw89.ko`, which pulls in `linuxkpi_wlan.ko`);
- no rc.d service that loads such a module by itself: `make-be.sh` reads every rc script of the
  clone, expands the `required_modules` of each with the rc.conf variables it uses (the variables of
  the script itself and the rc.conf of the service), and turns off every service that is enabled and
  loads a forbidden driver (`drm_ready` loads `amdgpu`), and sets `cloudbsd_hwprobe_command="probe"`
  so the hwprobe loads no KMS driver. A service whose `rcvar` or whose modules cannot be read is
  refused, not ignored: a service that is not read is a service that is not known. `check-be.sh`
  refuses a clone that still has one, and names the service and the module; it also refuses a devd
  rule that loads a driver by itself, or that starts a service which loads one, and `make-be.sh`
  refuses a base with such a rule (devd runs it when the device appears, and the kit cannot make it
  safe);
- only the GSP firmware module, `nvidia.ko` and `nvidia-modeset.ko` of main, none of which has a
  Linux dependency;
- `gpu-detect.sh` and `nvrm-info` traced under `ktrace`, so that every file they execute is checked.
- `mem_probe` runs beside `nvrm-info`, in the same `boot_nvrm_info.sh` run: the row `nvrm-s2-memory` is the
  memory measurement of the card (a client with CPU mapping, a VA reservation, video and system memory, GPU
  and CPU mappings, a pattern written and read back, export and import into a second client, and nothing left
  after the frees). It is a native row now, not a static one: its status comes from the probe on the card, and
  its detail holds the FAIL lines of the probe.
- `chan_probe` runs beside it, in the same `boot_nvrm_info.sh` run: the row `nvrm-s3-channel` is the
  channel measurement of the card (a compute GPFIFO channel, a semaphore release the GPU writes into a
  memory object of the probe, so the release is seen, the latency of a thousand releases as p50, p99 and
  max in nanoseconds, a stress loop of releases, and the isolation: a push at an address that is not
  mapped kills one channel while the other one keeps releasing). It is a native row too: its status comes
  from the probe on the card, and its detail holds the latency line and the stress line of the probe.
- `launch_probe` runs after it, in the same `boot_nvrm_info.sh` run: the row `nvrm-s4-launch` is the
  compute launch measurement of the card (a compute channel and a compute context, a kernel that
  nvptx-compile compiled from PTX (NAK underneath), one thread storing a constant to a global address, launched with its program in system
  memory and in video memory, the launch's point waited for and the word the GPU wrote read back, a
  grid of several blocks, a thousand launches in a row with their latency, and a launch at an unmapped
  program address that kills one channel while the other one keeps launching). It is a native row too:
  its status comes from the probe on the card, and its detail holds the two launch lines and the latency
  line of the probe, or its FAIL lines with the word read, the word wanted, the channel's state and the
  QMD. `libnvrm` has `nvrm_compute_*` for it (see `nvrm_compute(3)`).

`managed_probe` is the live check of the managed session (`nvrm_managed(3)`). It is not part of the kit's
run: it needs a native `nvidia-uvm.ko` (no Linux or LinuxKPI dependency) loaded beside `nvidia.ko`. For every
GPU it first talks to `/dev/nvidia-uvm` directly and writes down the errno of each answer,
and the rmStatus too when the call is an ioctl (open, a request before the initialisation, unknown flags, initialize, the memory-map binding, an unknown GPU,
an unknown request, `mmap` with the offset equal to the address and with another one). It then asks the RM, on a
client of its own, for a second subdevice of a device that has one and records the status (expected: refused,
0x1a), and runs the library's session: open, add the GPU without and with a channel, register and unregister the channel, map, free, close,
and the refusals of a taken address, a second free and a second close. It touches no managed memory from the
CPU or the GPU. Build it with `sh tests/libnvrm/build-probes.sh LIBDIR OUTDIR managed_probe`; without an
argument it prints a line per step, with `--json` one document
(`tests/libnvrm/schema/managed-probe-1.schema.json`). The exit status is the number of failed steps (at most
100), 101 when no GPU was found, 102 for a bad command line. On the fake backend the direct part is not run.
Before the steps it names the loaded `nvidia.ko` and `nvidia-uvm.ko` with the path and the SHA-256 of each file,
and the version of `nvidia.ko` (`nvidia-uvm.ko` exposes none, and a version that could not be read is told apart). The build needs NVIDIA's RM headers: `OGKM` names
them, by default the sources under `GB10_WORK`.

The environment check fails when a loaded file other than the kernel, or a module record in such a
file, has a Linux-layer name listed by `guard_layer_name`, or when `compat.linux` answers. Module
records built into the kernel file are only reported. A failed environment check makes every row
`not-available` and the verdict `fail`. A module can be loaded by more than the loader list: an
enabled rc.d service loads the modules of its `required_modules` entry, and a devd rule can start
such a service. The failure message names the loader it can see and points at `check-be.sh`, which
names the service and the module; when it cannot see a loader it says so instead of naming one. A
traced tool fails its row when it
executes a non-FreeBSD binary, calls `fexecve`, or calls `execve` with no path. A correct run on
current main ends with the verdict `incomplete`: some rows are `not-available`, `needs-linux` or
`needs-linuxkpi`. Without the optional
UVM and DRM control modules their rows are `not-available`; the known Linux-dependent controls make
the uvm rows `needs-linux` and PRIME `needs-linuxkpi`. Results are `summary.json` (schema
`native-tools-summary/1`) plus per-tool JSON. The copy-out of a run belongs to the person who ran
`make-be.sh`: the user is recorded (`DOAS_USER`, else `SUDO_USER`, else the owner of the copy-out
parent directory), it must be a user of the boot environment, and the one-shot gives the copy to
them, the directory 0700 and the files 0600.
With `-u` a native `nvidia-uvm.ko` (no Linux or LinuxKPI dependency) and `-t` the uvm-bsd test programs built
natively, the one-shot also loads that module after `nvidia.ko`, runs `uvm-ioctl-suite`, `uvm-owner-probe` and
`uvm-owner-race`, and unloads it again; a Linux-dependent module is only classified (needs-linux), never installed.
See
[tests/native-tools-testboot/ROWS.md](tests/native-tools-testboot/ROWS.md) for the rows, the
statuses, the files and the build, check and arm commands. `sh tests/native_tools_kit_test.sh`
tests the kit without a boot.

What the `nvrm-info` row expects of the board. `boot_nvrm_info.sh` requires three environment
variables; `make-be.sh` always writes them to `rc.conf.d` from its options, whose defaults come from
`tests/libnvrm/board-altra-rtx5060ti.env` (an Ampere Altra server with a 16 GiB RTX 5060 Ti). `tests/libnvrm/boot_compare.py`
and `make-be.sh` reject reserves that would fail at boot.

- `-V` (`BOOT_EXPECT_VRAM_BYTES`, default 17179869184): the nominal VRAM in bytes, 0 for a
  unified-memory part;
- `-R` (`BOOT_EXPECT_VRAM_RESERVE_MAX_BYTES`, default 268435456): the most the driver may reserve
  of it, below `-V` unless `-V` is 0. The RM reports the usable size (17103323136 on that card),
  which must lie between nominal less the reserve and nominal;
- `-S` (`BOOT_EXPECT_SM`, default 12.0): the compute capability. It is compared with
  `compute_capability_major/minor`, not with the RM's own SM numbering (10.4 on that card);
- `-c` (`BOOT_CHAN_STRESS`, default 100000): how many semaphore releases the channel probe pushes in its
  stress loop; `make-be.sh` writes it to `rc.conf.d` as `nvidia_native_tools_testboot_chan_stress`;
- `-C` (`BOOT_CHAN_STRESS_SECONDS`, default 300): how long that stress loop may run, in seconds; the probe
  stops earlier when it is done, and `make-be.sh` writes it as
  `nvidia_native_tools_testboot_chan_stress_seconds`.

Two more settings are read from `rc.conf.d` at boot and have no `make-be.sh` option (they matter only with a native
`nvidia-uvm.ko`, `-u` and `-t`): `nvidia_native_tools_testboot_node_groups` (default `video`; the groups, names or
numbers, separated by spaces or commas, that the RM nodes may belong to before the uvm rows give that group to their
test users; gid 0, wheel, kmem, sys, operator and tty are always refused) and
`nvidia_native_tools_testboot_uvm_race_seconds` (default 20, from 1 to 3600; how long each of the five race loops runs).

The deadline of every program the kit runs (`-T`, written as `nvidia_native_tools_testboot_probe_timeout`, default 120
seconds) is checked once, when the run starts: it must be a plain decimal number from 1 to 86400. `timeout(1)` reads
`0`, `00`, `0s`, `0.0` and `nan` as "no limit", so none of them is passed to it: a value that is not such a number
(including an empty one) fails every row that would run a program under it (`cuda-native-launch`, `cuda-stream-event-vmm`, `uvm-ioctl-suite`,
`uvm-owner-probe`, `uvm-owner-race` and the probe rows of `nvrm-info`), the programs are not started, and the run
still ends with the return to the safe boot environment. The race loops get 5 x their seconds plus this deadline. Only the checked value reaches `timeout(1)` for a program; the unload of `nvidia-uvm` alone is given a fixed 120 seconds when the value is refused (and 5 more before it is killed; an unload stuck in a kernel wait that takes no signals outlives it, and the dead-man timer is the backstop).

A number in the kit is written without a leading zero. `make-be.sh` refuses a value with one (`-T 08` is a usage
error, and so are `-V 08`, `-R 08`, `-c 08`, `-C 08`, `-n 08` and `-S 08.1`) before it is written to `rc.conf.d`: the
shell's arithmetic reads `08` as an octal constant, `08` is not a valid one, and the arithmetic then ends the shell
of the one-shot (and with it the return to the safe boot environment); `010` is a valid octal constant but the wrong
number (10 written as octal is 8). The values the kit reads back at boot refuse one as well: the race seconds, the
probe timeout, the group of the RM nodes, the channel stress and its seconds and the dead-man timer, and the pid of
the dead-man child is not confirmed with one. Every refusal says what the value must be, so that a value that is
refused is not refused twice for two different faults. The date (`-D 20240105`, YYYYMMDD) is a date, not a number option, and is not read as one; the nominal VRAM, the reserve and the compute capability are read by a program, which reads them as the decimal
numbers they are.

The GPU uuid is found through the device unit whose `dev.nvidia.<unit>.pci_bus_id` is the device's
PCI location (000d:01:00.0 on the Ampere Altra test server; the units are not nvrm-info's indexes: a BMC display can take
unit 0). When the unit was found that way (a module with the new sysctls),
`dev.nvidia.<unit>.uuid` is required and must equal the nvrm-info uuid, as must
`hw.nvidia.gpus.<unit>.uuid`. When it was found only through `dev.nvidia.<unit>.%location` (an older
module), only `hw.nvidia.gpus.<unit>.uuid` is required. A `pci_bus_id` that is present but not
`dddd:bb:ss.f` in lowercase hex is a FAIL of its own ("malformed"), and the `%location` fallback is
still tried. `versions.driver` must equal
`hw.nvidia.version_major`, `_minor` and `_patch` as integers, with `hw.nvidia.version_available`
1 and the string equal to the pinned tag; `running_rm_version` must equal it.
`sh tests/libnvrm/boot_fixture_test.sh` runs the comparison on the real capture of the first boot
(`tests/data/nvrm-info-boot-20261122T095018Z`, which must fail), on a derived fixture (which must
pass) and on mutations of it. It makes its scratch directory (default `tmp/` of the checkout) when
it is missing; its exit status is the number of failures, or 99 when it cannot make the directory.

## Application compatibility (opt-in test-boot step)

The seat policy has to keep working programs working. `tests/app-compat/` runs real programs
against the NVIDIA modules and says whether the result is the one expected, and whether it is
the same as what NVIDIA's own FreeBSD driver does today. The matrix
(`tests/app-compat/matrix.tsv`) is small on purpose: a Wayland compositor on nvidia-drm (the
primary scenario, on the NVIDIA card whatever else is installed; the card is found, never named
by its PCI address; a second row runs our Wayfire fork the same way), a switch to another VT and back for a locked session, and one Xorg smoke row
(the NVIDIA driver of Xorg gives a picture to the granted user). More rows can be added in the
same format. Each row runs as three identities (unless its matrix cell says n/a): an ungranted video-group user (display-changing
steps must be refused with an error, never a crash, a hang or a black screen), the same user
while the seat is granted to it (everything works) and root. One JSON line is written for each
run (`schema/app-compat-result-3.schema.json`); it records the NVIDIA driver version (a string
plus integer major, minor and patch), the driver packages, whether the driver has the seat
policy and whether nvidia-drm is loaded. The console is restored after every program and every
program has a hard timeout.

```sh
sh tests/app-compat/run.sh -n                      # dry run first: packages, driver, plan; runs nothing
sh tests/app-compat/run.sh -B -u USER -o DIR       # baseline on the stock driver, no reboot, no seat probe
sh tests/app-compat/run.sh -u USER -P PROBE -g DIR/baseline.jsonl   # the seat-policy driver, compared
python3 tests/app-compat/summary.py [--json] RESULTS/results.jsonl
python3 tests/app-compat/baseline.py [--json] BASELINE.jsonl RESULTS.jsonl
```

The sway step is ready only when `swaymsg` reports an output that is active and has a mode; it stops the
compositor with `swaymsg exit` and reads its exit status, so a compositor that died by a signal fails the cell
whatever the program did.

The wayfire step is the same session with Wayfire: its generated configuration paints the frame colour (`background_color`) and loads
no plugin, it is ready only when `wlr-randr --json` reports an output that is enabled and has a current mode (it then prints `wayfire-ready outputs=N socket=NAME`), and it stops the
compositor with SIGTERM and reads its exit status. The wayfire row is not run as root: wayfire gives up root for the user nobody, which cannot reach the private runtime directory, so the compositor aborts. Both steps share `tests/app-compat/lib/compositor.sh`.

The lock row (`vt-return`) is a genuine lock: swaylock locks the session, the console goes to the host's VT and back with the
lock still held (the frame is unchanged), and the user's own password, typed into the lock screen with `wtype`, unlocks it through
PAM; the passwords come from a root-only file (`-k`), one line per test user, throwaway passwords of the test hosts.

Every cell keeps the lines the host logged while it ran as `host.log`; a cell that looked fine is a harness error when they
hold a seat daemon error, a DRM error, a PAM failure or a kernel `exited on signal` of a program of the row (`-M` names
another log source).

A cell reads `refused` only when the NVIDIA module logged a refusal during the cell (`-L` says how the
log is counted), or when the row declares a host rule in its `refusal` column (`host:` and an anchored regular
expression, for example the X server wrapper's "Only console users are allowed to run the X server") and the output
matches it while the driver logged nothing; the result line says which (`refused_by`, schema 3.0), and the ungranted
cell of such a row runs as a user who is not at the console. Any other failure is a harness error and turns the run red. The run has a total
budget (`-T`, on the wall clock from the start of `run.sh`; the test-boot step passes what is left of its dead-man timer less a reserve) and stops
cleanly, results kept, when the next cell could not finish inside it.

The baseline is the `results.jsonl` of a `-B` run on the stock driver, loaded as it is installed
(it has no seat policy, so no grant is made and the session user runs as a plain user). `-B -D DIR` also stores it as `DIR/<host>/<driver major>/baseline.jsonl`, and `-g DIR` finds the one
of this host and driver major. A baseline compares only inside one driver series: a baseline of
another driver major, or of another nvidia-drm state, is refused. A later
run is compared with it by `baseline.py`: any change for the session user or root is a
regression, and for the ungranted user only a refusal is a wanted change. `summary.py` marks each
cell expected or unexpected against the matrix (a crash, a hang and an unrestored console are
never expected; a missing package makes the run incomplete, not a pass). `--json` prints both
readings under their schemas. The hosts are arguments of whoever runs the kit; nothing in it
names one. See [app-compat-run(1)](man/app-compat-run.1).

The native-tools test boot runs the step after its probe rows when asked: `make-be.sh -A`
(optionally `-Q PROBE`, the program that grants and revokes the seat, and `-W FILE`, the credentials of the lock row, installed root only with mode 600; `wtype` is installed into the boot environment). It is off by default. The
build prints the dry run of the step, which lists the packages missing on the build host; the row
is `app-compat` (pass, fail, or not-available when a program is missing).

### The files of the kit

The runner is `tests/app-compat/run.sh`; everything else is what it reads or runs. A row is one
application of the matrix; a cell is one row run as one identity. A second GPU driver adds one
file under `drivers/` with the same names; the key of the DRM state in a result line is fixed by
the result schema, and the default is changed in `drivers/DEFAULT`.

| File | What it is |
|---|---|
| `tests/app-compat/run.sh` | the options, the phases and the cell loop |
| `tests/app-compat/matrix.tsv` | the applications and what is expected of each, as data |
| `tests/app-compat/summary.py` | the reading of a run against the matrix (`--json`, `--check-matrix`) |
| `tests/app-compat/baseline.py` | the comparison of a run with a baseline |
| `tests/app-compat/lib/words.sh` | the named values shared by the runner, the steps and the tests |
| `tests/app-compat/lib/driver.sh` | loads the words of the GPU driver under test |
| `tests/app-compat/lib/result.sh` | one result line and its escape |
| `tests/app-compat/lib/cell.sh` | one cell: one row as one identity |
| `tests/app-compat/lib/judge.sh` | the proof of a refusal and the pass signal of a row |
| `tests/app-compat/lib/plan.sh` | the dry run |
| `tests/app-compat/lib/host-facts.sh` | the driver version, its packages, the seat policy, the baseline series |
| `tests/app-compat/lib/preflight.sh` | what a run needs of the host, and which rows that blocks |
| `tests/app-compat/lib/prepare.sh` | the recipe of `run.sh -p` and the preflight report |
| `tests/app-compat/lib/credentials.sh` | the passwords of the lock row: read from a root-only file, handed to one cell |
| `tests/app-compat/lib/path-trust.sh` | the one check that a directory the run writes into (and its ancestors) can be trusted |
| `tests/app-compat/lib/hostlog.sh` | the host log window of a cell and what makes it a harness error |
| `tests/app-compat/lib/vt.sh` | the active VT, a free one, the switch that is waited for |
| `tests/app-compat/tools/vtsession.c` | runs a command as a console session on a VT (a new session, the VT as controlling terminal) |
| `tests/app-compat/lib/xwrapper.sh` | the X server wrapper requirement |
| `tests/app-compat/lib/xorg-config.sh` | the generated X server configuration and its placement |
| `tests/app-compat/lib/usage.txt` | the text of `run.sh -h` |
| `tests/app-compat/drivers/nvidia.sh` | the words of the NVIDIA driver: sysctls, nodes, the refusal log line, the X driver name |
| `tests/app-compat/drivers/DEFAULT` | the name of the driver file used when `APPC_DRIVER` is not set |
| `tests/app-compat/steps/find-drm-node.sh` | prints the DRM node of the card under test |
| `tests/app-compat/steps/with-sway.sh` | runs a command inside a sway session |
| `tests/app-compat/steps/with-wayfire.sh` | runs a command inside a wayfire session |
| `tests/app-compat/lib/compositor.sh` | the session the two compositor steps share |
| `tests/app-compat/steps/with-xorg.sh` | runs a command inside an X server |
| `tests/app-compat/steps/vt-return.sh` | the VT switch away and back |

### Preparing a test host

The programs of the matrix open the seat and the display, so the host has to be ready before the
first cell runs. The runner checks that before any cell (the dry run prints the same check), and a
row whose prerequisite is missing is not run, with the reason, instead of a harness error:

- **the NVIDIA DRM node**: the card the kernel names `nvidia-drm` (the sysctl `hw.dri.N.name`), found
  by `tests/app-compat/steps/find-drm-node.sh`; a card is never named by its PCI address;
- **the seat**: `seatd`, enabled in `rc.conf` and running (the Wayland rows open the seat);
- **the video group**: the user of the run is in the `video` group (every row runs as that user);
- **a free VT**: a terminal above `ttyv0` that is not the active one and that no process has open; the Wayland
  and X server cells run on it as a console session (`-V ttyvN` names it), and the console is switched to it and back;
- **the lock row**: `wtype` installed, and the credentials file (`-k`) with a line for the user of the run and one for
  root; the throwaway password of the test user is set with `pw usermod`;
- **the X server wrapper**: `/usr/local/etc/X11/Xwrapper.config` at its default (no `allowed_users` and no
  `needs_root_rights` line), as on a stock system: a user at a physical console may run the X server and
  nobody else (Xwrapper.config(5)); and the kit-owned directory `/usr/local/etc/X11/app-compat` for the generated
  configuration.

The X server row starts the server through the setuid wrapper `/usr/local/libexec/Xorg.wrap`. With
elevated privileges the server accepts only a `-config` path relative to its search directories
(`/usr/local/etc/X11` and `/etc/X11`), so the runner writes the generated configuration as
`/usr/local/etc/X11/app-compat/<run id>.<run token>.<row>.<identity>.conf` and passes that relative
name. The run token distinguishes concurrent runs with the same output basename, and the row and the
identity are made safe for a file name. The directory must be there, owned and writable by the user
that runs the kit (root for a run), and not writable by group or others; the runner removes the file
when the cell ends, also on a failure and on a signal. A runner that is not root and has no placement
base cannot give the setuid wrapper a relative path: the X server rows are then not run and the
report says why (only the test hooks keep the absolute path in the run directory).

`sh tests/app-compat/run.sh -p` prints the commands an operator runs to prepare a test host, and first names an X server
that a display manager started although its service is off in `rc.conf` (it holds a VT and the display), with the
command that stops the service. The
kit changes nothing: it only prints them. `USER` is the user of the run (`-u USER`), and the
commands change the system, so they are to be run in a root shell.

```sh
kldload nvidia-drm
pkg install -y seatd
sysrc seatd_enable=YES
service seatd start
pw groupmod video -m USER
install -d -m 0755 '/usr/local/etc/X11/app-compat'
chown "$(id -un)" '/usr/local/etc/X11/app-compat'
chmod 0755 '/usr/local/etc/X11/app-compat'
[ ! -e '/usr/local/etc/X11/Xwrapper.config' ] || sed -i '' -e '/^[[:space:]]*allowed_users[[:space:]]*=/d' -e '/^[[:space:]]*needs_root_rights[[:space:]]*=/d' '/usr/local/etc/X11/Xwrapper.config'
# what holds the terminals: fuser /dev/ttyv*
# a display manager X server that runs although its service is off holds one: service sddm onestop
# or give the run a terminal nobody has open: -V ttyvN
pkg install -y wtype
echo 'PASSWORD' | pw usermod USER -h 0
install -d -m 0755 '/usr/local/etc/app-compat'
( umask 077; printf '%s\n' 'USER:PASSWORD' 'root:ROOTPASSWORD' > '/usr/local/etc/app-compat/credentials' )
chown root:wheel '/usr/local/etc/app-compat/credentials'
chmod 600 '/usr/local/etc/app-compat/credentials'
```

## Native CUDA toolchain (cuda-native)

`lib/cuda-native/` holds the native CUDA
SDK tree that clang takes as `--cuda-path`. Its headers are written from the public CUDA
references and from what clang's CUDA runtime wrapper includes by name; no file of NVIDIA's CUDA
toolkit is used. The compiler is clang 21 or later with the NVPTX target. CloudBSD's base clang has it. On stock FreeBSD install `devel/llvm23` (`pkg install llvm23`); the SDK finds it at `/usr/local/llvm23`. The compiler must also recognize the CUDA version in the SDK headers.
The SDK looks for its clang in this order: `CUDA_NATIVE_CLANG` (a `clang++`), `/usr/bin/clang++` when it lists the `nvptx64` target, then the clang of the ports `llvm21`, `llvm22` and `llvm23`; `sh lib/cuda-native/mksdk.sh --check-clang` and `cuda-native-clang [--json]` say which one it is, and a refusal prints the remedy. Some clang versions need help that others do not, so each fix is probed and applied only when the clang needs it: `mksdk.sh` compiles a minimal CUDA file against the tree being built, once with the fix and once without, and decides from the result, never from a version table. The fixes are `limits_header` (`cuda_runtime.h` includes `limits.h` first, for a wrapper whose math header uses `INT_MAX` without `climits`; compiled out through the generated `cuda_native_config.h` when not needed), `texture_fetch_header` (the tree's own `texture_fetch_functions.h`, installed only for a wrapper that includes it) and `unknown_cuda_version` (`-Wno-unknown-cuda-version`, passed by `nvcc` only when the clang warns; a direct `clang++` that reports `[-Wunknown-cuda-version]` gets the flag added by hand). The tree belongs to the clang that built it: a header fix that is not needed is left out, so build the tree again when the clang changes. A clang whose probe cannot decide is refused with a message, never taken as not needing the fix. `sh lib/cuda-native/mksdk.sh --check-fixes` prints the answers without building a tree. `version.json` of a tree records the clang that built it (path, version, nvptx64 data layout, the architectures it accepted, the PTX version) and a `fixes` list with each fix, whether it is needed and the evidence of its probe (schema `cuda-native-version-3`; schema 2 stays in the tree). Test: `sh tests/cuda_native_fixes_test.sh`.
`sh lib/cuda-native/mklibs.sh obj/libs` builds the libraries the tree carries, in the order they depend on each other (libcuda, libcudart as a shared library and as `libcudart_static.a`, libcudadevrt), and `CUDA_NATIVE_LIBDIR=obj/libs sh lib/cuda-native/mksdk.sh obj/cuda-native` builds the tree and copies them into `lib64`; `mksdk.sh` refuses, with the command to run, when a library is missing. Then
`$(cuda-native-clang) -x cuda --cuda-path=obj/cuda-native --cuda-gpu-arch=sm_121 --cuda-device-only -S -o x.ptx x.cu`
emits PTX for the GB10, and `sm_120` emits it for the RTX 50 series (`sm_120a` and `sm_121a` work too).
`ptxas` (see below) and the `fatbinary` writer let clang fully compile and link against the real `libcudart`, and a launch goes through `libcuda` (the fake provider runs no device code; a GPU run goes through the compute interface of `libnvrm`); the libdevice math library is not there yet.
`fatbinary` is now a C program that collects the device images into one container of our own: LLVM's OffloadBinary layout, version 2, documented in `nvfatbin(5)`.
It bundles only our own cubins, so the device image of a `-emit-llvm` compile (an LLVM IR file) is refused with `not a cuda-native cubin`; use `-c` or `-o` to build an object or an executable.
Each member records its triple, its architecture, its format and the SHA-256 of its image, and a reader refuses any container that fails one of the checks `nvfatbin(5)` lists.
`cuda-objdump` lists the members as text or as JSON, takes one member out with `--extract`, and reads the container clang puts in an object file.
NVIDIA's fatbin and cubin formats are never read, parsed or imitated.
Man pages: `cuda-native-toolchain(7)`, `cuda-native-clang(1)`. Tests: `sh tests/cuda_native_toolchain_test.sh` and
`sh tests/cuda_native_fatbin_test.sh` (skip, with the remedy, without a clang 21 with NVPTX).

### ptxas, the PTX assembler

`bin/ptxas` (also `bin/nvptxas`) is a C program (`lib/cuda-native/ptxas/`) over `nvptx-compile`, the PTX compiler helper that `libcuda` also runs (`CUDA_NATIVE_PTX_COMPILER`, default `/usr/local/libexec/cuda-native/nvptx-compile`). It compiles the PTX clang writes for the chip named by `--gpu-name` and writes a cuda-native cubin: a header, the machine code the helper made of every kernel, and the PTX, so the device code is compiled when the program is built and the PTX is still there for a loader that meets another chip. The format is `nvptxas(5)` (`CUDA-NATIVE-CUBIN 2`).
`ptxas -v --gpu-name sm_120 -o k.cubin k.ptx` prints the registers, the shared memory and the local memory of every kernel; `ptxas --version` prints the `release 13.0, V13.0.N` line build systems and Triton read (`--version --json` gives the numbers). `-maxrregcount N` goes to a helper that has `--maxrregcount` and is refused, with the reason, when it has none. A PTX the helper refuses fails the build with the helper's words; `--ptx-only-on-refusal` (off by default) writes a cubin that holds the PTX alone and prints the refusal as a warning, so a program with one kernel the helper cannot lower yet still links and the runtime compiles that PTX at load.
`cuda-objdump k.cubin` lists the header, the digests and every kernel of a cubin (`--json`, `--jsonl`), and `--extract-ptx` and `--extract-code` write its two parts. The runtime loads the cubin of the fat binary whose architecture is the device's, else the PTX member, else refuses with the members it found (`cudaErrorNoKernelImageForDevice`).
Man pages: `nvptxas(1)`, `nvptxas(5)`, `cuda-objdump(1)`. Test: `sh tests/cuda_native_ptxas_test.sh` (a fixture helper that answers with the golden answer of the compiler of our Mesa fork, and a unit test of the cubin reader).

### libdevice, the device math library

`nvvm/libdevice/libdevice.10.bc` of the SDK tree is built from `lib/cuda-native/libdevice/` (one translation unit of parts, a directory per domain: `int/`, `convert/`, `fp64/`, `fp32/`) and defines all 430 `__nv_*` functions of clang 21's `__clang_cuda_libdevice_declares.h`, so every math, integer and conversion call of a kernel resolves: the exp, log, pow, trigonometric, hyperbolic, root, norm, error-function, gamma and Bessel families in float and double, the rounded add, mul, div, sqrt, fma and conversions, the integer and SIMD intrinsics, and the approximate `__expf`, `__logf`, `__sinf`, `__powf`, `__fdividef` forms. Each function is held to the maximum error the CUDA Math API documents; double precision is evaluated in double-double arithmetic and rounded once, and a float function is its double function rounded once (accurate, and slower than a hand-tuned single precision path; the approximate forms are the fast path). `atomicAdd` is a device-scope atomic (`atom.gpu.add`), as CUDA defines it.

The bitcode is built as plain C++ for `nvptx64`, not as CUDA, so it carries no `nvvm-reflect-ftz` module flag (the toolkit's carries none either). A CUDA device compile writes that flag with the merge behaviour Override, and the IR linker refuses two Override values that differ, so a flag of 0 in libdevice made every `-use_fast_math` compile (flag 1) fail at the device link. Without it the compile that links libdevice decides: `__nvvm_reflect("__CUDA_FTZ")` is 1 with `-use_fast_math` or `-fcuda-flush-denormals-to-zero` and 0 without, and both link. The libdevice functions themselves are written once and do not switch on the mode. Test: `sh tests/cuda_native_ftz_test.sh` (clang and `nvcc -ptx`, both modes).

`sh tests/libdevice_test.sh` builds the same sources as host C++ (`cuda_native_host_math.h` stands in for the PTX instructions), runs `tests/cuda-native/libdevice_ulp_test.cu` per domain (`--list`, `--domain NAME`, `--help`), one row per function with its maximum error in ulp against a quad precision reference and the bound, and checks that the library defines every declared name. The device half, `tests/cuda-native/libdevice_ulp_device.cu`, runs on the GPU and is the `libdevice-ulp` row of the test boot (`sh tests/libdevice_ulp_row.sh`). Man pages: `cuda-native-libdevice(7)`, `libdevice-ulp(1)`. The constant tables are generated by `tests/data/libdevice/mkconsts.py`. The host steps need a host C++ compiler whose `long double` has 113 mantissa bits (IEEE quad, as on arm64; amd64 has the narrower x87 type): `tests/libdevice_host_probe.sh` checks it, and where it fails the suite prints one reason line and counts every host step as skipped (not passed, not failed) while the device-side steps still run; a probe that cannot compile is an error.

### nvcc, the compiler driver

`bin/nvcc` of the SDK tree is a compiler driver written in C (`lib/cuda-native/nvcc/`). It turns an nvcc command line into clang command lines, so CMake (`CMAKE_CUDA_COMPILER=<sdk>/bin/nvcc`), PyTorch and llama.cpp can build CUDA programs on the SDK. Every option is one row of a table with a kind (phase, pass, map, host, ptxas, fatbin, accept, refuse); `nvcc --help` prints the table, and `nvcc(1)` documents each row under its kind. An option that is not in the table is refused, never guessed.
It runs the phases `-E`, `-M`, `-MM`, `-MD`, `-c`, `-ptx`, `-cubin`, `-fatbin` and the default link (static runtime: `-lcudadevrt -lcudart_static -lrt -lpthread -ldl`; `--cudart=shared|none` change it). `-arch`, `-gencode` (repeatable) and `-code` become `--cuda-gpu-arch` and `--cuda-include-ptx`; `-arch=native` asks `cuda-native-info --json` and refuses, with the reason, when there is no device. `-dc`, `-dlink` and `-rdc=true` are refused with the way out (`-rdc=false`). The SDK is found from the real path of `nvcc`, and the compiler is the clang of `cuda-native-clang`.
`nvcc -v` prints the record CMake parses (`#$ INCLUDES=`, `#$ SYSTEM_INCLUDES=`, `#$ LIBRARIES=`, `-arch compute_NN`, the host link line); `nvcc --version` prints the `release 13.0, V13.0.N` line PyTorch and CMake read, and `nvcc --version --json` prints the same as numbers (schema `nvcc-version-2`, with `"system":"BSD"` and `"product":"BSD Native CUDA compiler"`; line 1 reads `BSD Native CUDA compiler X` and line 2 `Compatible with: nvcc: NVIDIA (R) Cuda compiler driver`, the phrase CMake finds the vendor by). `cuda_runtime.h` gains the C++ forms of the Runtime API (`cudaMalloc<T>`, `cudaLaunchKernel<T>`, the symbol calls) from `include/cuda_native/runtime/templates.h`, and the tree gains `lib64/stubs/libcuda.so`. The tree carries the static archives `libcudadevrt.a` and `libcudart_static.a`, so a CMake project links with `-lcudadevrt -lcudart_static -lrt -lpthread -ldl` and nothing else (see [libcudart](#libcudart-native-cuda-runtime-api)); a mixed C++ and CUDA link takes `-lcudadevrt -lcudart` from the same `lib64`.
Man page: `nvcc(1)`. Test: `sh tests/cuda_native_nvcc_test.sh` (a recording fixture clang for every option row, then the real clang and the CMake project in `tests/cuda-native/cmake-project/`).

### clang++ and the offload link

A CUDA compile and link in one clang command is an offload link: clang 21 and later run `clang-linker-wrapper`, which comes with the clang's LLVM package (`llvm21` for the base clang 21; the base system has none). The SDK carries `libexec/cuda-native/offload/clang-linker-wrapper`, which runs that package's wrapper and names the package when it is missing, and the clang configuration `libexec/cuda-native/offload/clang.cfg` (`-B<CFGDIR>`), which puts it on clang's program path. `bin/nvcc` names that configuration on every clang command, and the SDK's `bin/clang++` runs the clang that built the tree with it (and with `-Wno-unknown-cuda-version`, since the SDK's CUDA 13.0 is newer than a clang 21 knows). CMake users who want clang as the CUDA compiler point `CMAKE_CUDA_COMPILER` at `<sdk>/bin/clang++` (with `CUDAToolkit_ROOT=<sdk>`) and need no flag. A bare `/usr/bin/clang++` reads no SDK configuration, so it still needs `-B<sdk>/libexec/cuda-native/offload`, in `CMAKE_CUDA_FLAGS` for CMake. Nothing is installed in a system directory. Man page: `cuda-native-toolchain(7)`.

### One libdevice per clang major

Bitcode belongs to the LLVM that wrote it: clang 23's nvptx64 data layout adds `i256:256` to clang 21's, and a clang links another major's libdevice only with a layout error. So `mksdk.sh` builds libdevice once per clang major, each with its own clang: the clang that builds the tree, then the base clang and the llvm21 to llvm23 port clangs that exist (`CUDA_NATIVE_LIBDEVICE_CLANGS` names others, `none` only the tree's own). They are installed as `nvvm/libdevice/<major>/libdevice.10.bc`. The tree's own is also `nvvm/libdevice/libdevice.10.bc`, where clang looks under `--cuda-path=<sdk>`. Each major has a `--cuda-path` view, `libexec/cuda-native/clang/<major>`, that holds that libdevice and the tree's headers and tools. `bin/nvcc` and `bin/clang++` give the clang they run (the tree's, or `CUDA_NATIVE_CLANG`) the view of its major, so the base clang 21 and the llvm23 clang both work with one SDK. A clang of a major the SDK has no libdevice for is refused by name, with the majors the SDK has. On the device side (the side that links libdevice), a bare clang of another built major given `--cuda-path=<sdk>` gets a warning from `cuda.h` that names the view of its major. The compile goes on as before, with clang's layout warning, and under `-Werror` it stops on the named warning instead of a layout error.

### Cooperative Groups, the pipeline primitives and NVML (what ggml-cuda includes)

The SDK tree carries three more public headers, written from the public CUDA references, so that the llama.cpp CUDA backend compiles against it:

- `<cooperative_groups.h>` and `<cooperative_groups/reduce.h>`: `this_thread_block()`, `this_grid()` (with `sync()`, a barrier on two words of device memory, correct when every block is resident, as a cooperative launch makes it, and for one grid-sync kernel in flight per translation unit), `tiled_partition<N>()` and `tiled_partition(group, n)`, `coalesced_threads()`, and `reduce()` with `plus`, `less`, `greater`, `bit_and`, `bit_or` and `bit_xor`; `labeled_partition`, `binary_partition`, `memcpy_async`, the scans and clusters are not provided and fail to compile.
- `<cuda_pipeline.h>` (`__pipeline_memcpy_async`, `__pipeline_commit`, `__pipeline_wait_prior`): `cp.async.ca` from sm_80, a synchronous copy below it; a size other than 4, 8 and 16 traps.
- `<nvml.h>` and `lib64/libnvidia-ml.so.1` (`lib/libnvidia-ml/`, `libnvidia-ml(3)`): `nvmlInit_v2`, `nvmlInitWithFlags`, `nvmlShutdown`, `nvmlErrorString`, the driver and NVML versions, the device count, a handle by index or by PCI bus id, the name and the brand, and the readings of `nvmlDeviceGetUtilizationRates`, `nvmlDeviceGetMemoryInfo`, `nvmlDeviceGetPowerState`, `nvmlDeviceGetEncoderUtilization`, `nvmlDeviceGetDecoderUtilization`, `nvmlDeviceGetPowerUsage`, `nvmlDeviceGetPowerManagementLimit`, `nvmlDeviceGetTemperature`, `nvmlDeviceGetTemperatureThreshold`, `nvmlDeviceGetClockInfo` and `nvmlDeviceGetPcieThroughput` (the list of `lib/libnvidia-ml/Version.map`), answered through `libnvrm` and refused with `NVML_ERROR_DRIVER_NOT_LOADED` when `libnvrm` or the driver is missing; every NVML call that is not in that list is not exported, so a program that looks it up with `dlsym` (ggml-cuda does) gets a null pointer.

### 8-bit and 4-bit floating point, CUB and the cuBLAS headers (what ggml-cuda includes next)

- `<cuda_fp8.h>`: `__nv_fp8_e4m3` and `__nv_fp8_e5m2` with their `x2` and `x4` types, `__nv_cvt_{double,float,halfraw,bfloat16raw}_to_fp8` and the pair forms, `__nv_cvt_fp8_to_halfraw` and `__nv_cvt_fp8x2_to_halfraw2`. A conversion rounds to nearest, ties to even, with `__NV_SATFINITE` (the constructors) or `__NV_NOSAT` (NaN for e4m3, infinity for e5m2). From sm_89 the saturating forms are `cvt.rn.satfinite.{e4m3x2,e5m2x2}` and `cvt.rn.f16x2.{e4m3x2,e5m2x2}`; the host, a device below sm_89, `__NV_NOSAT` and double take the exact software path. Not provided: arithmetic and comparison operators (fp8 is a storage format). Test: `sh tests/cuda_native_fp8_test.sh` (every code, every half and bfloat16 value and a binary32 sweep against a brute-force nearest-code reference, ties, NaN, infinity, saturation, subnormals, lane order, and the PTX of each form).
- `<cuda_fp4.h>`: `__nv_fp4_e2m1`, `__nv_fp4x2_e2m1`, `__nv_fp4x4_e2m1` (the first lane in the lowest nibble) and `__nv_cvt_{double,float,halfraw,bfloat16raw}_to_fp4` with the pair forms, each taking a `cudaRoundMode` (nearest, zero, +infinity, -infinity), and `__nv_cvt_fp4_to_halfraw` and `__nv_cvt_fp4x2_to_halfraw2`, which take the interpretation `__NV_E2M1`. The format has no infinity and no NaN: a conversion always saturates to plus or minus 6, and a NaN becomes +6. The PTX forms (`cvt.rn.satfinite.e2m1x2.f32`, `cvt.rn.f16x2.e2m1x2`) are used for round to nearest on the architecture-specific targets that have them (sm_100a, sm_101a, sm_103a, sm_110a, sm_120a, sm_121a); a plain sm_120, the host and the other roundings take the exact software path. Stochastic rounding is not provided. Test: `sh tests/cuda_native_fp4_test.sh`.
- `<cub/cub.cuh>`: a subset of CUB, written from its public documentation, that is what ggml-cuda calls (and `DeviceScan::ExclusiveSum`, which the radix sort is built on): `BlockScan::InclusiveSum`, `BlockLoad::Load` and `BlockStore::Store` (blocked arrangement), `DeviceReduce::Sum`, `DeviceScan::InclusiveSum` and `ExclusiveSum`, `DeviceRadixSort::SortPairs[Descending]`, `DeviceSegmentedRadixSort::SortPairs[Descending]` and `DeviceSegmentedSort::SortPairs[Descending]` (a stable radix sort over every bit). A call outside this list fails to compile. The `ALGORITHM` argument of `BlockScan`, `BlockLoad` and `BlockStore` is accepted and does not change the algorithm: a scan is the shared-memory scan, `BLOCK_LOAD_DIRECT` and `BLOCK_STORE_DIRECT` access memory directly, and every other load and store algorithm is the warp transpose (the striped arrangement is refused). The block primitives take a `TempStorage` (no default constructor); the device calls refuse a negative count, an invalid bit range and a storage smaller than the query with `cudaErrorInvalidValue`. The sorts are 4-bit-digit passes and are correct before they are fast. The CCCL version macros are not defined, so ggml-cuda takes its older path (no `DeviceTopK`, no `<cuda/iterator>`). Test: `sh tests/cuda_native_cub_test.sh` (every kernel compiled; the headers' own kernels run over a thread emulator on the host and compared with the standard library).
- `<cublas_v2.h>`, `<cublasLt.h>` and `<library_types.h>`: the headers of `lib/libcublas`, so CMake finds CUDA::cublas headers in the tree. Test: `sh tests/cuda_native_cublas_headers_test.sh`.
- `half`, `half2`, `nv_bfloat16` and `nv_bfloat162` (the short names of the half-precision types, in `<cuda_fp16.h>` and `<cuda_bf16.h>`) and `make_half2(x, y)` (x in the low lane; a float or an int argument converts as `__half` does, so it needs the half conversions that `__CUDA_NO_HALF_CONVERSIONS__` removes). Test: `sh tests/cuda_native_ggml_sdk_test.sh`.
- `__dp4a`, `__dp2a_lo` and `__dp2a_hi` (in `<cuda_runtime.h>`, `cuda_native/dp4a.h`), each for `int` (every lane signed) and `unsigned int`: the sum wraps in 32 bits. From sm_61 they are the `dp4a` and `dp2a` instructions; on the host and below sm_61 they are a software sum that gives the same answers. Unlike the toolkit's, they also compile in host code, where they use the software sum, so host code that calls them does not build against a real CUDA toolkit. `CUDA_NATIVE_DP4A_SOFTWARE` makes the device take the software form. Test: `sh tests/cuda_native_ggml_sdk_test.sh` (every byte and half edge and a random sweep against a reference; the PTX at sm_60, sm_61 and sm_120). The device with the software form forced is checked in its PTX only (no dp4a or dp2a instruction, four lane multiplies in a dp4a kernel and two in a dp2a kernel); it is not run, since the host has no GPU.
- `cudaGridDependencySynchronize()` and `cudaTriggerProgrammaticLaunchCompletion()` (device functions of `<cuda_runtime.h>`, `cuda_native/pdl.h`): programmatic dependent launch. From sm_90 they are `griddepcontrol.wait` and `griddepcontrol.launch_dependents`; below sm_90 they do nothing, so a dependent grid starts after the primary one completes (correct, not overlapped). A host function that calls one does not compile. Test: `sh tests/cuda_native_ggml_sdk_test.sh` (the PTX at sm_120, sm_90 and sm_80, and the refusal of a host caller). A grid asks for the overlap with the launch attribute `cudaLaunchAttributeProgrammaticStreamSerialization` (see `cudaLaunchKernelEx`); a grid launched without it gets no overlap, and the calls return at once.
- `cudaLaunchConfig_t`, `cudaLaunchAttribute` (an id and a 64-byte value union), `cudaLaunchAttributeValue`, `cudaLaunchAttributeID` (the 15 ids of the Runtime API reference, 0 to 14) and `cudaLaunchKernelExC` (`<cuda_runtime_api.h>`, `<driver_types.h>`): the declarations are the ones of `lib/libcudart` on the stream and launch branch, byte for byte, so the library and the headers agree. `cudaLaunchKernelEx(config, kernel, args...)` (`<cuda_runtime.h>`, C++) converts each argument to the parameter type of the kernel and calls `cudaLaunchKernelExC`; an argument count that is not the kernel's does not compile. The driver decides which attributes it takes: a launch that carries one it refuses comes back as the error of `cudaLaunchKernelExC` (`libcudart(3)`), so check the return value and drop the attribute. Test: `sh tests/cuda_native_ggml_sdk_test.sh` (the layout of the three structures, the ids, and what the template hands to the entry point, over an entry point that records its call).
- `cudaStreamWaitEvent(stream, event)` (the flags default to 0 in C++, as in the Runtime API reference), `cudaGraphInstantiate(&exec, graph)` (the CUDA 12 form, flags default 0) and the form with an error node and a log buffer, `cudaGraphInstantiate(&exec, graph, nullptr, nullptr, 0)` (`<cuda_runtime.h>`; no node is blamed and the log is empty), `cudaDeviceProp::sharedMemPerBlockOptin` (the driver's opt-in limit) and `cudaDeviceGetPCIBusId` (`"000f:01:00.0"`, from the three PCI attributes; libcudart defines it). `__nanosleep(ns)` (`cuda_native/nanosleep.h`, the `nanosleep.u32` instruction from sm_70; a device compile for an older architecture is refused with a message that says so) and `atomicOr` for `int`, `unsigned int` and `unsigned long long` (device scope, like `atomicAdd`).
- Declared only (a call is a link error that names the function; the list is `tests/data/declared_only.names`): `cudaHostAlloc` with `cudaHostAllocPortable`, `cudaHostAllocMapped`, `cudaHostAllocWriteCombined` and `cudaHostAllocDefault`, `cudaMallocManaged` with the `cudaMemAttach*` flags, the graph node queries `cudaGraphGetNodes`, `cudaGraphNodeGetType` (`cudaGraphNodeType`), `cudaGraphKernelNodeGetParams`, `cudaGraphKernelNodeSetParams` (`cudaKernelNodeParams`) and `cudaGraphKernelNodeGetAttribute`, and `cudaGraphExecUpdate` with `cudaGraphExecUpdateResultInfo`, `cudaGraphExecUpdateResult` and the error `cudaErrorGraphExecUpdateFailure` (910). Test: `sh tests/cuda_native_ggml_sdk_test.sh` (signatures, values and default arguments against the reference, the PTX of the device functions, the refusal below sm_70, and one failed link per declared-only name) and `sh tests/libcudart_test.sh` (the properties and the bus id on the fake device).

Building llama.cpp's CUDA backend takes the SDK's `bin/nvcc` as the CUDA compiler, since ggml-cuda adds nvcc flags to every compile (`-use_fast_math`, `-extended-lambda`, `-Xcompiler`): `cmake -DCMAKE_CUDA_COMPILER=<sdk>/bin/nvcc -DCMAKE_CUDA_ARCHITECTURES=120 -DGGML_CUDA=ON ...`; CMake identifies it as `NVIDIA 13.0.0 with host compiler Clang`, and ggml's `nvcc .c -Xcompiler --version` probe of the host compiler is answered by clang.
With `clang++` as the CUDA compiler CMake identifies it as `Clang` (ptxas assembles the module with no kernel that CMake compiles to identify it, so the compiler identification works on a host without `nvptx-compile`), but ggml-cuda's nvcc flags stop that build.
Tests: `sh tests/cuda_native_sdk_headers_test.sh` (every call of the Cooperative Groups and pipeline headers compiled to PTX with `-Wall -Werror` in C++14 and C++17 and each kernel checked for its instruction; the fallback copy run on the host byte by byte) and `sh tests/libnvidia_ml_test.sh` (the library opened as ggml-cuda opens it over a stand-in `libnvrm`).

## libcuda (native CUDA Driver API)

`lib/libcuda/` builds `libcuda.so.1` from NVIDIA's public API documentation, with 205 device, context, stream, event, memory, virtual memory, pointer, module, kernel attribute, launch, error, entry-point and native-query calls.
The default `nvrm` provider is the real GPU: it loads `libnvrm.so.1` when it is first used, discovers the devices through the resource manager and answers the device queries, the contexts, the allocations, the copies and the fills with what the resource manager says.
The CPU copies data through memory mappings. `cuMemcpyPeerAsync` waits for the current context’s stream and stages the transfer between the two contexts through a host buffer before returning. It does not require direct peer access.
`CUDA_NATIVE_BACKEND=fake` selects synthetic devices without hardware.
`CUDA_NATIVE_FAKE_PROFILE=gb206,gb10` selects both fake profiles; `CUDA_VISIBLE_DEVICES` filters and reorders them.
`cuda-native-info [--json | --jsonl | --schema]` reports versions and devices; its schema is under `lib/libcuda/schema/`.
The C/C++ header is `lib/cuda-native/sdk/include/cuda.h`; manuals are `libcuda(3)` and `cuda-native-info(1)`.
`tests/libcuda/cuda_mem_probe.c` is the probe of the next test boot: it creates a context, allocates video memory, copies a pattern in, copies it back, compares the bytes, fills the memory, frees it and destroys the context, on every GPU the library enumerates; the test-boot row `cuda-mem` runs it when the staged build carries it.
Status: kernels run on the real GPU through the compute interface of libnvrm (`nvrm_compute_*`, the resource manager's channel and the QMD); a libnvrm without that interface makes a launch answer `CUDA_ERROR_NOT_SUPPORTED` with the reason, and the fake provider runs nothing.
`cuCtxSynchronize` needs a context current on the thread (`CUDA_ERROR_INVALID_CONTEXT` otherwise). A provider that has stream and event support waits for its work on the default stream (the native provider waits for its compute queue; the fake provider waits for the events it still holds); a provider without it returns at once, because a launch of this library is synchronous and nothing is queued.
`tests/libcuda/cuda_launch_probe.c` (`cuda_launch_probe(1)`, `--json`, `--jsonl`, schema under `tests/libcuda/schema/`) is the probe of the test-boot row `cuda-native-launch`: it compiles a saxpy kernel (1M floats) and a shared-memory kernel with `bar.sync` using the staged `nvptx-compile`, loads and launches them through `libcuda.so.1` and checks every element; `tests/libcuda/build-cuda-stage.sh STAGEDIR COMPILER` builds libcuda and the probes and adds them and the compiler to a stage with their hashes.
`tests/libcuda/cuda_stream_vmm_probe.c` (`cuda_stream_vmm_probe(1)`, one JSON line per step, schema under `tests/libcuda/schema/`) is the probe of the test-boot row `cuda-stream-event-vmm`: it runs the same saxpy kernel on two streams ordered by an event (a dependent launch reads the output of the first stream, `cuEventElapsedTime` must be above zero), then through a mapped virtual memory range (`cuMemAddressReserve`, `cuMemCreate`, `cuMemMap`, `cuMemSetAccess`), checks every element, and unmaps, releases and frees; `build-cuda-stage.sh` stages it with the other files.
The default plan now includes `cuda-stream-event-vmm` even without the optional MT7925 switches. The synthetic pass and incomplete runs in `tests/data/native-tools-summary-default` cover this plan. The earlier captures keep their original plan.

The test-boot row `cuda-stream-event-vmm` runs `cuda_stream_vmm_probe` (two streams ordered by an event, then a virtual memory mapping, through `libcuda.so.1` on the real GPU) when the staged build carries it. The row is not-available when the stage lacks the probe, fails when the stage has the probe but lacks `libcuda.so.1` or `nvptx-compile`, and otherwise passes only when no step failed or was not run (`tests/native-tools-testboot/ROWS.md`).
Modules are PTX text or a cuda-native cubin (`nvptxas(5)`; a cubin for the chip brings the code the PTX compiler made at build time, so the helper is not asked at load): `cuModuleLoadData`, `cuModuleGetFunction`, `cuModuleGetGlobal` and `cuLaunchKernel` scan the PTX for the kernels, the layout of their `.param` lists and the module globals.
The code of the GPU comes from a helper program, the PTX compiler of our Mesa fork (PTX to NIR to NAK): `CUDA_NATIVE_PTX_COMPILER` names it, by default `/usr/local/libexec/cuda-native/nvptx-compile`; its contract is the header comment of `lib/libcuda/cuda_compiler.c`.
The fake provider runs no code: a launch is counted and handed to a test executor.
The nvrm provider calls the compute interface that libnvrm is to export (`lib/libcuda/cuda_nvrm_compute.h`); a libnvrm without it makes a module load answer `CUDA_ERROR_NOT_SUPPORTED`, and `cudaNativeFailureReason()` returns the reason.
`CUDA_NATIVE_PTX_TIMEOUT_MS` bounds the time the compiler helper gets (default two minutes).
Tests run against the git index, not the working tree: run `git add` first.
Run `TMPDIR=/path/to/existing/scratch sh tests/libcuda_test.sh`; the directory must already exist.
The suite runs the memory API against both providers, and the native provider against the scripted kernel of libnvrm (`tests/libcuda/nvrm_scripted_test.c`, with the scripted kernel of `tests/libnvrm`): no hardware and no loaded driver are needed.

## libcudart (native CUDA Runtime API)

`lib/libcudart/` builds `libcudart.so.13` and `libcudart_static.a` (the same objects): the CUDA Runtime API
surface a CUDA program calls, answered from `libcuda.so.1`. The header is
`lib/cuda-native/sdk/include/cuda_runtime_api.h`; the manual is `libcudart(3)`.

What the driver can do, the runtime does: the device count, the device of the thread, the primary
context of a device, the properties of a device, the versions, device memory (`cudaMalloc`, `cudaFree`,
`cudaMemcpy` host to device, device to host and device to device, `cudaMemset`, pinned host memory),
kernel launches, streams and events (`cudaStream*`, `cudaEvent*`: the handle of the driver is the handle of the
program, and a stream that waits for an event holds the launches, the copies and the fills queued behind it),
`cudaDeviceSynchronize`, `cudaDeviceGetAttribute`, `cudaSetDeviceFlags`, `cudaMemGetInfo`, `cudaMemcpy2D` and
its async form, the copy between devices through the host (`cudaMemcpyPeer`), and the error state of the thread. A launch loads the cubin of the
fat binary for the device, else its PTX, as a `libcuda` module on first use and runs `cuLaunchKernel`; `cudaLaunchKernel` and the
`<<<>>>` form of clang's CUDA mode take the same path. A launch failure, a timeout and an illegal address
are sticky until `cudaDeviceReset`. The attributes of a kernel (`cudaFuncGetAttributes`,
`cudaFuncSetAttribute`), its occupancy, the launch with attributes (`cudaLaunchKernelExC`), the
questions about a pointer (`cudaPointerGetAttributes`) and the registration of host memory
(`cudaHostRegister`, no page is locked) are the driver's. What the driver refuses is refused with its code
(`cudaErrorNotSupported` for what it does not implement), and `cudaNativeLastFailureReason()` (a
`const char *`, valid until the next failing call of the thread) names the call and the reason.
The runtime never reports a success it did not achieve, except that on the fake provider a launch succeeds without running device code. A copy between two host addresses is the
runtime's own work.

The soname of the runtime is `libcudart.so.13`, the name the Runtime API documents; the directory that
holds it also holds a `libcudart.so` link, so `-lcudart` finds the runtime there. The runtime reaches
the driver through one table of function pointers that `dlopen("libcuda.so.1")` fills the first time a
call needs the driver, so neither the library nor the archive names libcuda in a link line: a program
that links `libcudart_static.a` needs `-lrt -lpthread -ldl` and nothing else, and no object of the
runtime imports a `cu*` symbol. `CUDA_NATIVE_DRIVER_LIBRARY` names another driver library (a set-id
program never reads it); a driver that cannot be opened fails every call with the reason
`libcuda.so.1 not found` and what to do. The runtime looks beside itself first (`$ORIGIN`), so the
SDK tree's `lib64` finds its `libcuda.so.1` with no `LD_LIBRARY_PATH`.
`CUDA_NATIVE_STUB_TRACE` (`1` for standard error, or a file path) writes one JSON line per
registration and launch call, in the shape of `cuda-native-stub-trace-1.schema.json`.

`libcudadevrt.a` (`lib/cuda-native/libcudadevrt/`, `libcudadevrt(3)`) is the archive of the device
runtime that CMake's link line names: its version (text and numbers), the list of the device entry
points with the architecture each needs, and `cudaNativeDevrtBarrierBytes()`, the barrier word of a
cooperative launch. Device-side dynamic parallelism is not in it.

The registration contract of clang's CUDA mode is implemented: the fat binary, its kernels and the
host stub a launch names are kept, and `cudaNativeKernelHostStub()` looks a kernel up by its host
stub. Compile with `--cuda-gpu-arch=sm_120` (or your arch) so the fat binary carries the cubin for the device, and with `--cuda-include-ptx=sm_120` so it carries PTX as well, the image `libcuda` falls back to. On the fake provider the kernel runs no device code; a test executor plays the
GPU (`tests/libcudart/launch_test.c`: a vector add through the runtime, results compared).

The fat binary clang's CUDA driver writes (with this SDK's `fatbinary`) is LLVM's OffloadBinary
container, version 2 (`nvfatbin(5)`). The runtime reads it with the reader of the SDK, checks every offset
and size against the object that holds it, refuses a truncated, garbage, wrong-version or empty container
with a reason on stderr, skips a member of a triple other than `nvptx64-nvidia-cuda` (and says so when no PTX
is left), and loads the cubin member of the device, else the first PTX member. The older text container is still read (PTX only). The runtime needs
only libc and libthr: the digest of the members is its own SHA-256, and the driver is found by `dlopen`.
`tests/libcudart/offload_test.c` holds the parser cases, a fuzz loop (ASan and UBSan), four threads at
once (ASan and TSan) and the N versus 10N allocation check.

Tests run against the git index, not the working tree: run `git add` first.
Run `TMPDIR=/path/to/existing/scratch sh tests/libcudart_test.sh`; the directory must already exist.

`tests/libcuda_test.sh`, `tests/libcudart_test.sh` and `tests/libcublas_test.sh` run compiles and
units beside each other (`tests/par_frame.sh`): `LIBCUDA_TEST_JOBS`, `LIBCUDART_TEST_JOBS` and
`LIBCUBLAS_TEST_JOBS` name how many (default 8, never more than the CPUs, fewer when the load is high),
and the output is printed in the order of a run one after the other. The objects of the library are
made once for each compiler and set of flags (`tests/cc_cache.sh`), in the scratch directory of the run;
`CC_CACHE_SHARED_DIR` names a directory that later and simultaneous runs share, kept near
`CC_CACHE_MAX_MB` megabytes (default 2048; an object younger than five minutes is never removed, so it can stand above that while runs are active). `sh tests/cc_cache_test.sh` tests the cache.

## Native CUDA coverage

`docs/coverage/native-cuda.jsonl` is the inventory of what native CUDA has to cover: every PTX
instruction family, Driver and Runtime API call, cuBLAS and cuBLASLt entry point, cross-cutting feature
and feature-per-architecture cell, with a status each. It is one JSON object per line: a header, one
`section` per area (the public document and its version, as numbers), and one `item` per row. The
format is version 3.1. The inventory uses one schema file per major version, currently
`schema/native-cuda-coverage-3.schema.json`.

The statuses are `covered-tested` (a test of ours drives it), `covered-untested` (a test of ours drives
it as well, but no run on a device proves it), `implemented-untested` and `missing`; an entry point that is
exported but refuses its work is `missing`. A `covered-tested` row makes no claim about a device. A row carries the
evidence of a run on a card only when the table of that run in `tests/native-tools-testboot/device/runs/`
names its row ID with a pass; the evidence says the date, the card and the kit commit of the run, and no
row has it because another row ran. The one table in the tree is the GB10 test boot of 2026-12-22 (kit
commit 7beea01d, 159 rows listed with a pass, 151 with evidence, 8 excluded: 3 as above, and 5 whose exercise is not in the tree yet (four mma groups that need the recovered lowering changes, and `wait_external`, which needs the flag of the capture portion; see `runs/20261222-gb10.excluded`)). The run of 2026-12-22 reported passes. Its test programs were not committed at that time, so the exact code that ran is not recorded. These rows need a new run. The counts are made by one function (`device_runs.counts_line`) that `device/coverage_test.py`, `device/record_run.py` and this paragraph all use, and the checker refuses a README that does not hold its line; a run proves a row only in the state `proven`: not reported, with a record of its build in `runs/ID.build`, a line in the manifest, a kit commit that the repository knows and that holds the last change of the code, and programs built from a commit that holds the row. Rows that a run names, by state: proven by a run of committed code 0; reported by an old run 151; run without a record of its build 0; with no line in the manifest 0; run at a commit this repository does not know 0; changed after their run 0; built from a commit that lacks them 0; failed 0. The 12-22 run has no `runs/ID.build` and its output files were not kept. `device/record_run.py` writes the evidence into the inventory
and `device/coverage_test.py` checks it against the tables and the log of the run. `covered-tested` for
PTX means the CPU evaluator of the compiler suites, never a device. A kernel of ours has run on a GPU:
the saxpy and the shared-memory kernel of the 2026-12-15 test boot on the RTX 5060 Ti (sm_120), and the
rows that carry that run say so. A row is `covered-untested` when the fix of the nvrm provider of
2026-12-15 (9323754) changed the code it names (the events and the waits of the provider, the memory
of the virtual memory with the copies and the fills into it) and the test boot of 2026-12-15 ran before
that fix, or when it names the NVML subset of this tree, which has never run on a device at all. The
header lists those row IDs in `device_unproven_rows`. Every row names its tests as paths with a
scope (this tree, the openmesa suites, an unmerged branch) and the name of the test itself; a row whose
test lives outside this tree cannot be verified here, and the report prints how many of the covered
rows (both `covered-tested` and `covered-untested`) it verified. The minimum architecture (`min_sm`)
and the vLLM/PyTorch tags are taken from public references and not verified: `min_sm_verified` and
`vllm_tag_verified` say so on every row.

```sh
tools/coverage-report                                   # rows per area and status
tools/coverage-report --consumer llama.cpp --status missing   # what llama.cpp still needs
tools/coverage-report --json --area runtime_api         # for scripts (schema/coverage-report-2.schema.json)
tools/coverage-report --check                           # validate the inventory; exit 1 on a violation
```

The checker validates statuses and device evidence, resolves repository test names, checks C API test
bodies and external branch references, and checks for duplicate rows, duplicate IDs and missing area
sections. See `coverage-report(1)` for each rule and the fields to update. When work
closes a row, change its status and tests in the same commit; ids are never reused.
