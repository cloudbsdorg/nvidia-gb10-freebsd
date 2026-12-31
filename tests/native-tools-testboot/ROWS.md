# Native-tools test boot: rows and files

. This one-shot boot environment measures the NVIDIA card with native FreeBSD tools only.
It loads no Linuxulator module and no LinuxKPI module, and it runs no Linux binary, until every
native row and env-after are recorded. Only then may the optional `wifi-mt7925` row load LinuxKPI.

## Staged test kernel

Pass `-k DIR -H LIST` to `make-be.sh` for a flat kernel directory and an
independent BSD SHA256 list with names such as `./kernel/kernel`. Keep
`-K` for Mesa NVK. The builder verifies the entire directory before cloning,
copies verified bytes to a new `/boot/kernel.test` in the clone and checks
the copy. Direct module aliases to listed files become regular files.
The inherited `/boot/kernel` stays in place.

Pass the same `-H LIST` to `check-be.sh`. It requires a single
`kernel="kernel.test"` selection, exact file membership and hashes, and
checks the selected kernel with `config -x` for `KDB_UNATTENDED`,
`SW_WATCHDOG` and `sbsa_wdt`. Both scripts use Python 3 on the build host.

## MT7925 driver rows

Two optional rows run after `env-after` and `env-after-delta`: `bt-mt7925` first and `wifi-mt7925`
last of all, because mt76 is the riskiest load of the run. A panic in either leaves the native
and CUDA rows already on disk. A row is planned only when `make-be.sh` set its switch in
rc.conf.d (`-B`: `nvidia_native_tools_testboot_bt="YES"`, `-w`: `nvidia_native_tools_testboot_wifi="YES"`).
The one-shot writes the planned optional rows to `planned-optional.txt` before anything runs, and
`summarize.py` adds them to the plan before `done`. A boot built without `-B` and `-w` has the
plan and the verdict it had before these rows existed. The names both rows share with `make-be.sh` and `check-be.sh`
are in `guard.sh` (`GUARD_BT_*`, `GUARD_WIFI_*`).

- `make-be.sh -B BTDIR` stages the ng_ubt module(s) and `BT_RAM_CODE_MT7925_1_1_hdr.bin`
  in `/boot/modules.nvnative-test/bt`. `BTDIR/SHA256.txt` uses the kit's format and lists every
  file; the modules load in its order. Each file must equal its hash. Each module must be an ELF
  with no Linux-layer dependency and no undefined Linux symbol, linked by LLD. The module names
  join the clone's `devmatch_blocklist`, so the stock ng_ubt does not take the device first.
 puts 13d3:3630 on ng_ubt's ignore list until a MediaTek firmware loader exists, so the
  firmware image is hashed and recorded, never installed. `GUARD_BT_FW_DIR`
  (`/boot/firmware/mediatek/mt7925`) is a named TODO for that future loader row.
- `make-be.sh -k KERNELDIR -H LIST -w WIFIDIR` stages `mt76_core.ko` and `if_mt7925.ko` in
  `/boot/modules.nvnative-test/wifi`. `WIFIDIR/SHA256SUMS` (`<64 hex>  <name>`) lists exactly
  them, and each must equal its line. Every dependency a module declares (MODULE_DEPEND, read by
  `kldxref -d -v`: kernel, linuxkpi, linuxkpi_wlan, mt76_core) must be exported by a file of
  kernel.test, or of the stage for mt76_core, in a version within the declared range. Nothing is
  loaded to find this out. These modules do not depend on the kernel configuration: the GB10TEST
  build is byte-identical to the GENERIC one, so no build stamp could tell them apart. `-w`
  needs `-k`. `linuxkpi_wlan` comes from kernel.test. The base must carry the Wi-Fi firmware of
  pkg `wifi-firmware-mt76-kmod-mt7925` in `/boot/firmware/mediatek/mt7925`.
- `check-be.sh` checks both directories in the clone again: exact contents, hashes, modes, the
  native modules, the dependencies against the clone's kernel.test and the firmware. It also checks
  that the rc script calls the rows after env-after, with Wi-Fi last.

## Before the first row

The loader selects a plain swap dump provider and enables SBSA attachment
and panic on WS0. Before /etc/rc, the init_rc supervisor asks for the longest
first stage the driver accepts, from 2048 seconds down by halves to 8, and checks
the hardware offset against the counter frequency. The FreeBSD framework rounds the
request up to a power of two in nanoseconds: 2048 seconds become 2^41 ns (about 2199
seconds) on a frame with a 48-bit offset; a 32-bit offset at 25 MHz holds 171 s, so the
request is 128 seconds, a stage of 2^37 ns (137 s) with the reset one stage later (275 s).
A stage shorter than the 30-minute test is fed by a feeder the supervisor starts (every
third of the stage). The choice, the stage, the reset time and the registers the driver
reports are in `watchdog.plan` of the run directory.
A failed check requests a quick reboot. Before sysctl and fsck,
`nvidia_native_watchdog` repeats the request.
A failure this early goes to the console and may leave no results directory.

After cleanvar and before FILESYSTEMS, kld, devmatch and LOGIN,
`nvidia_native_deadman` confirms shutdown, refreshes SBSA and records the
PID, start time and minutes in `/var/run/nvidia_native_deadman/pending`.
LOGIN rechecks that process before the last pat. A failed pat or readback
at LOGIN writes a failing `watchdog` row and inhibits loads. The original
shutdown budget stays in force. With `watchdogd_enable="NO"`, a stuck test
cannot keep refreshing. The driver can still feed a stall before initial
handoff if kernel callouts continue running.

## What the boot environment is

- `nvidia-native-tools-test-YYYYMMDD-N`, cloned from the normal boot environment by default. Use `-b` to select a different base.
- In the clone, `make-be.sh` sets `linux_enable="NO"` and strips amdgpu, drm, nvidia and every
  `*linux*` entry from `kld_list`. It also blocks those drivers in devmatch, through rc.conf and
  the loader kenv. The AMD card therefore has no driver during this boot, and the console stays
  on the EFI frame buffer.
- The base may keep an `etc/rc.conf.d/kld` that only appends modules to the kit's `kld_list`
  (`kld_list="${kld_list} nmdm"` on an Altra host) as long as none of them is a module the kit refuses
  (`guard_kld_fragment`); any other `kld`, `linux` or `devmatch` fragment is refused. A `kernel=` line of the
  base's loader files is removed when `-k` stages `kernel.test`, so the clone selects exactly one kernel.
- `kld_list` is not the only loader: an enabled rc.d service loads a module by itself when it has
  a `required_modules` entry (`drm_ready` loads `amdgpu`), and the hwprobe service loads the KMS
  driver of the card it finds. So `make-be.sh` reads every rc script of the clone, expands the
  `required_modules` of each with the values of the script itself and of the rc.conf of the service
  (`drm_ready_modules`), turns off
  every service that is enabled and loads one of the forbidden drivers (`drm_ready_enable="NO"`),
  and sets `cloudbsd_hwprobe_command="probe"` (the probe then writes its report and loads no
  driver). A service whose `rcvar` or whose modules cannot be read is refused, not ignored: a
  service that is not read is a service that is not known. `check-be.sh` refuses a clone that still
  has such a service enabled, and names the service and the module; it also refuses a devd rule
  that loads a driver by itself, or that starts a service which loads one (`service X onestart`
  runs the service even when its `rcvar` is `NO`). `make-be.sh` refuses a base with such a devd
  rule: devd runs it when the device appears, and the kit cannot make it safe.
- `/boot/modules.nvnative-test` holds a build of nvidia-gb10-freebsd main without the Linux dependency:
  `nvidia_gsp_ga10x_fw.ko`, `nvidia.ko` and `nvidia-modeset.ko`, plus `nvrm-info`,
  `libnvrm.so.1`, `mem_probe`, `chan_probe` and `launch_probe`. `make-be.sh` and `check-be.sh` refuse a module
  that depends on `linux*`, `drm*` or `dmabuf`, or that has undefined `linux_`, `lkpi_` or
  `linuxkpi_` symbols.

## Statuses

| status | meaning |
|---|---|
| pass, fail | the row ran natively and passed or failed |
| error | the row could not look; it counts as a failure, never as "found nothing" |
| info | a record, not a check. A planned check row (anything but done) that records info is an error |
| needs-linux | the tool needs the Linuxulator; the evidence is in the detail |
| needs-linuxkpi | the tool needs LinuxKPI or drm-kmod; the evidence is in the detail |
| not-available | the native tool or its evidence does not exist yet |
| not-run | the row was not reached: an earlier row failed. Either the rc script records it, or `summarize.py` fills it in for a planned row the run never wrote. A planned row that is missing while no row failed is an error |

A static row's evidence file may only say needs-linux, needs-linuxkpi or not-available: any other
status there is recorded as an error.

`summary.json` (schema `native-tools-summary/1`, `native-tools-summary.schema.json`) lists every
planned row with its status. It carries two verdicts:

- `native_verdict` covers the native rows that ran. It is fail when any of them failed or hit an
  error. The LinuxKPI rows (`linuxkpi_rows`: `wifi-mt7925`) are not native rows; a failure of one
  is in `failed_rows` and fails `verdict`.
- `verdict` covers the whole plan: fail when `native_verdict` is fail or the run did not finish,
  incomplete when any planned row is skipped, and pass only when every planned row passed.

## Rows, in order

| row | what |
|---|---|
| deadman | the early `shutdown -r +30` is still pending. No second timer is started. Failure blocks loads |
| panic-settings | `kern.panic_reboot_wait_time=5`, `debug.debugger_on_panic=0`, `debug.trace_on_panic=1` and `kern.powercycle_on_panic=1` match loader.conf and sysctl.conf on live readback |
| linux-enable | `linux_enable` is NO |
| env-before | the no-Linux guard (`guard.sh`) before anything is loaded. No loaded kld file other than the kernel may have a Linux-layer name: one containing `linux`, or with a part that starts with `lkpi`, `lindebugfs`, `linsysfs`, `linprocfs`, `drm`, `dmabuf`, `ttm`, `amdgpu`, `radeonkms` or `i915kms`. No loaded file other than the kernel may hold a module record of such a name. `compat.linux` must be an unknown oid. The listing must name `kernel`. A failure names the loader it can see (the loader list, an rc.d service with a `required_modules` entry, a devd hotplug rule) and points at `check-be.sh`; when it cannot see a loader it says so instead of naming one. The clone's `devmatch_blocklist` (in `rc.conf` and in the `loader.conf` kenv) names every module of the clone's `/boot/kernel` and `/boot/modules` that depends on the Linux layer, so devmatch cannot load one of them by itself: on 2026-11-25 it loaded `if_rtw89.ko` of a Wi-Fi card in the host, which pulled in `linuxkpi_wlan.ko`, and the guard failed the boot at this row |
| env-before-kernel-records, env-loaded-kernel-records, env-after-kernel-records | info: the Linux-layer module records compiled into the kernel file itself, such as `uhub/usb_linux`, `lkpi_iic/iicbus` and `pci/lkpi_mlx5_core_pci_table` on the stock kernel. They are not loaded files and never fail the guard; the ko-native rows make sure nothing loaded uses them. `tests/data/native-tools-env-before-20261122T072752Z.kldstat` is a real listing with them |
| hash-* | each staged file (`nvidia_gsp_ga10x_fw.ko`, `nvidia.ko`, `nvidia-modeset.ko`, `nvrm-info`, `libnvrm.so.1`, `mem_probe`, `chan_probe`, `launch_probe`) equals its full sha256 |
| gb10smmu-detect, hash-gb10smmu.ko, ko-native-gb10smmu, load-gb10smmu, gb10smmu-missing, iommu-conflict | GB10 only, decided when the kit runs from `pciconf -l` (vendor 0x10de, device 0x2e12; no flag). `gb10smmu-detect` (info) says whether the machine is a GB10. On a GB10: `hash-gb10smmu.ko` and `ko-native-gb10smmu` check the staged module like the others, and `load-gb10smmu` loads it before the firmware module and nvidia.ko, because the SMMU in front of the GPU must be programmed first. `gb10smmu-missing` (fail) is a GB10 whose stage has no gb10smmu.ko; `iommu-conflict` (fail) is a boot with the in-kernel IOMMU (kernel booted from `kernel.iommu`, or `hw.iommu.dma=1`), which programs the same SMMU. Either failure loads nothing. `make-be.sh` also refuses a clone whose loader.conf selects the in-kernel IOMMU when the stage carries gb10smmu.ko |
| ko-native-nvidia, ko-native-nvidia-modeset | before loading, three checks. (1) The module declares no Linux-layer dependency (kldxref -d -v; same names as env-before). (2) It has no undefined `linux_`, `lkpi_` or `linuxkpi_` symbol (nm -u). (3) It imports no symbol that the `linuxkpi*.ko` and `lindebugfs.ko` beside the running kernel define, whatever its name (`__start_set_*` and `__stop_set_*` excepted). fail when one is found; error when kldxref or nm could not read a file. Either way, the module is not loaded |
| load-*, load | the GSP firmware first, then `nvidia.ko` and `nvidia-modeset.ko`, as root and by full path |
| rm-msg | the RM's own rule for its debug messages (`hw.nvidia.registry.RmMsg`, the kernel environment, read by the driver when it attaches) is in place before the driver is loaded: the rule is a comma-separated list of file names or function names of the RM, matched as a substring, and the channel and the fifo are what this kit asks about (`nvidia_native_tools_testboot_rm_msg`, default `chan,Chan,fifo,Fifo`). The rule is on for this boot only and off by default everywhere else. What the RM prints depends on what its build has compiled in |
| rm-msg-off | this run's rule is gone again after the probes: the value that was in the kernel environment before the run is put back (or there is none), on every way out of the run, so an administrator's value is never lost and a value another administrator puts there while the run is going is left alone. The next load of the driver in this boot is quiet |
| env-loaded | the guard again; the listing must name `nvidia.ko` and `nvidia-modeset.ko` |
| gpu-node, root-open, gpu-verify | `gpu-detect.sh` (vendored from uvm-bsd) picks the card by PCI class, vendor and driver parent, never by `/dev/nvidia0`; root opens the node once; the driver confirms the opened node is the chosen card |
| gpu-detect-native | `gpu-detect.sh` ran under `ktrace -i -t cn`. Every file it executed (`pciconf`, `sysctl`, `awk` and the rest) must be FreeBSD-native, nothing may call kldload or kldunload, and no module may appear |
| nvidiactl-open, modeset-open | root opens `/dev/nvidiactl` and `/dev/nvidia-modeset` |
| nvrm-info | `tests/libnvrm/boot_nvrm_info.sh` runs `nvrm-info` (libnvrm, RM-direct) in every mode against the driver and compares it with sysctl (`hw.nvidia`, `dev.nvidia`), pciconf and what the board is (`make-be.sh -V -R -S`): the nominal VRAM and the most the driver may reserve (the reported VRAM must lie in nominal less reserve .. nominal), and the compute capability (compared with `compute_capability_major/minor`, not the RM's SM numbering). Per GPU: the uuid, found through the `dev.nvidia.<unit>.pci_bus_id` of the device's PCI location (a malformed one FAILs and `%location` is tried), must equal `hw.nvidia.gpus.<unit>.uuid` and `dev.nvidia.<unit>.uuid` (the latter required when the unit was found through `pci_bus_id`; a unit found only through `%location` needs only `hw.nvidia.gpus.<unit>.uuid`); `versions.driver` integers must equal `hw.nvidia.version_major/_minor/_patch` with `hw.nvidia.version_available` 1 and the string equal to the SOURCES tag, and `running_rm_version` must equal it (`tests/libnvrm/boot_compare.py`). BAR1 must match the PCI memory BAR at offset 0x14. A BAR0-only layout passes when RM reports an SoC with zero VRAM and zero BAR1. The kernel log of the whole run, the lines of the driver and of the RM, is in `dmesg-nvrm.txt`: the capture in `boot_nvrm_info.sh` is after the probes that script runs, and the capture in the recorder is after everything, so the reason a refusal gave is in it; the state before the probes is in `dmesg-nvrm-before.txt` |
| nvrm-info-native | the row ran under `ktrace -i -t cn`. Every file that a successful execve ran (the image and its interpreters) must be a FreeBSD-branded ELF or a #! script, at an absolute path that still exists; a relative or vanished path is an error. Any kldload or kldunload call fails the row |
| nvrm-info-no-new-module | no module appeared while it ran |
| nvrm-s2-memory | `mem_probe` (`tests/libnvrm/mem_probe.c`) on every GPU: client with CPU mapping, VA, video and system memory, GPU and CPU mappings, pattern, export/import, nothing left; pass/fail from its exit; detail = distinct GPU ordinals on success or the FAIL lines on failure |
| nvrm-s3-channel | `chan_probe` (`tests/libnvrm/chan_probe.c`) on every GPU: a compute GPFIFO channel; a semaphore release the GPU writes into a memory object of the probe (the release is seen: the payload comes back); the latency of a thousand releases (p50, p99 and max in nanoseconds); a stress loop of `nvidia_native_tools_testboot_chan_stress` releases (default 100000, `make-be.sh -c`) that may run `nvidia_native_tools_testboot_chan_stress_seconds` seconds (default 300, `make-be.sh -C`); both are numbers and are refused with a leading zero, and then the channel row is not run; the isolation: a push at an address that is not mapped kills one channel while the other one keeps releasing; nothing left behind; pass/fail from the exit; detail = the latency line and the stress line of the probe, or its FAIL lines |
| nvrm-s4-launch | `launch_probe` (`tests/libnvrm/launch_probe.c`) on every GPU: a compute GPFIFO channel and a compute context (`nvrm_compute_*`); a kernel that `nvptx-compile` compiled from PTX (one thread stores a constant to a global address; both are parameters, at 0x20 of constant buffer 0) launched with its program in system memory (`launch_sys`) and in video memory (`launch_vid`): the launch's point is waited for and the word the GPU wrote is read back; a grid of 8 blocks of 64 threads; a thousand launches in a row with their latency (p50, p99 and max in nanoseconds); a launch at an unmapped program address that kills one channel while the other one keeps launching; nothing left behind; pass/fail from the exit; detail = the `launch_sys` line, the `launch_vid` line and the latency line, or the FAIL lines, each with the word read and the word wanted, the channel's state and error, the ring and the QMD |
| nvk-nvrm-vulkan | the staged NVK build with `tests/libnvrm/boot_nvrm_info.sh`: `vulkaninfo --summary` through its ICD must list an NVK device, the device probe (`nvk-nvrm-probe`) must make a device, and the compute dispatch (`nvk-nvrm-compute`: a Vulkan compute shader writes 3 * i + 7 into a host-visible buffer, the fence completes, the buffer is read back) must write the buffer, and the draw test (`nvk-nvrm-draw`: a triangle, a full-screen quad and a depth test, each through a render pass and through dynamic rendering, into an offscreen 64 x 64 image that is copied to a host-visible buffer and checked pixel by pixel) must make the right images; pass/fail from those steps; a failure holds its full reason: the step, its VkResult, the probe's reason and the driver's own log lines (the libnvrm call and the RM status); detail = the PASS lines, or the FAIL lines; not-available when no build was staged; the whole outputs are `nvk_vulkaninfo.txt`, `nvk_probe.jsonl` and `nvk_compute.jsonl` and `nvk_draw.jsonl` in `nvrm-info/` |
| cuda-mem | the memory API of the native CUDA library (`libcuda.so.1`) on the real GPU: `cuda_mem_probe` creates a context, allocates device memory, checks the memory total (managed system memory for an RM SoC with zero VRAM), copies a pattern in, copies it back, compares the bytes, fills the memory, frees it and destroys the context, on every GPU the library enumerates. The probe and the library are optional in the staged build: with them the row runs the probe (pass when every step passed), without them the row is not-available and says that the native CUDA library is not staged |
| cuda-native-launch | a CUDA program compiled by our compiler, loaded and launched through our libcuda on the real GPU, with no Linux layer: `cuda_launch_probe` (tests/libcuda) compiles three PTX kernels with the staged `nvptx-compile` (`saxpy`: out[i] = a * in[i] + b over 1M floats; `revblock`: each block of 256 threads reverses its tile through shared memory between `bar.sync` barriers; `privarr`: every thread of a grid that fills all SMs writes a pattern of its own into a private 1 KiB array in local memory, waits at a `bar.sync` and sums the array back, so two threads that share a local address show as a wrong sum, and `cuFuncGetAttribute(LOCAL_SIZE_BYTES)` must report at least 1 KiB), loads them with cuInit, cuDeviceGet, cuCtxCreate and cuModuleLoadData, finds them with cuModuleGetFunction, copies with cuMemAlloc and cuMemcpyHtoD, launches with cuLaunchKernel, waits with cuCtxSynchronize, reads back with cuMemcpyDtoH and checks every element; the run is traced like nvrm-info (every file that ran is a FreeBSD-branded ELF, nothing calls kldload, the trace shows `nvptx-compile` ran, no module appears). pass only when the probe exited 0, printed no FAIL and no NOTRUN line, and printed the PASS line of the check of the data of all three kernels; a launch that was accepted and a result that was not checked is not a pass. **fail, never a skip,** when the staged build lacks `libcuda.so.1`, `cuda_launch_probe` or `nvptx-compile` (the detail names the missing files) or when a staged file is not the hash of the list; detail = the PASS lines of the launches and checks and the compiler line, or the reasons. The whole output is `cuda-native-launch.out` (the exec report is `cuda-native-launch.execs`) |
| cuda-stream-event-vmm | two streams, an event dependency and a virtual memory mapping run through our libcuda on the real GPU, with no Linux layer: `cuda_stream_vmm_probe` (tests/libcuda) runs the same `saxpy` kernel (compiled by the staged `nvptx-compile`) on two streams made with cuStreamCreate (`in -> outA` on A, `in -> outB` on B), records an event on A (cuEventRecord) and makes B wait for it (cuStreamWaitEvent), runs a dependent saxpy on B that reads `outA` (`outA -> outC`: a wait that did not hold shows as wrong data), waits with cuEventSynchronize, requires cuEventElapsedTime from the first event to the last to be above zero, synchronizes both streams and checks every element of the three outputs; then reserves address space (cuMemAddressReserve), creates physical memory (cuMemCreate), maps it (cuMemMap), sets read-write access (cuMemSetAccess), runs saxpy so that it writes through the mapped address, reads the result back with cuMemcpyDtoH and checks every element, then unmaps, releases and frees (cuMemUnmap, cuMemRelease, cuMemAddressFree). The output is one JSON line per step and a summary line (`tests/libcuda/schema/cuda-stream-vmm-probe-1.schema.json`); the run is traced like cuda-native-launch (every file that ran is a FreeBSD-branded ELF, nothing calls kldload, the trace shows `nvptx-compile` ran, no module appears). pass only when the probe exited 0, no step failed and none was not run, the summary line is there and the steps elapsed, wait, launch_dependent, verify_a, verify_b, verify_dependent (streams) and map, access, verify, free (vmm) passed: a launch that was accepted and a result that was not checked is not a pass. **not-available** when the staged build carries no `cuda_stream_vmm_probe` (a stage built before the probe existed); **fail, never a skip,** when the probe is staged without `libcuda.so.1` or `nvptx-compile` (the detail names the missing files; `make-be.sh` refuses such a stage, and the probe goes with `cuda_launch_probe`, `libcuda.so.1` and `nvptx-compile`: all four or none of the three launch files with the stream probe left out) or a staged file is not the hash of the list; detail = the elapsed time and the PASS lines of the checks, or the reasons. The whole output is `cuda-stream-event-vmm.out` (the exec report is `cuda-stream-event-vmm.execs`) |
| ptx-card-result | not a planned row: an info row for the compiler's card programs, written when the stage carries `nvptx_card_runner`, `ptx-card.tar` and `compiler-manifest.json` (with `libcuda.so.1`, `libnvrm.so.1` and `nvptx-compile`, all hashed). It runs after the rows that prove a launch (`cuda-native-launch`, `cuda-stream-event-vmm`, `device-cuda-rows`). The compiler's results are a directory of their own, `ptx-card/`, judged by themselves: `programs.txt` (the plan, written before the run) and `report.json` from the compiler's `tests/card/run.sh` (`makes the programs with the staged nvptx-compile, runs them through the staged libcuda on the real GPU, compares them with the host model`), and `run.json` and `build.json` written by the kit: the full compiler tip of `compiler-manifest.json` and the SHA-256 of `nvptx-compile`, `nvptx_card_runner`, `libcuda.so.1` and `libnvrm.so.1`, measured before anything runs and compared with that manifest (a file that is not in it: no `build.json`, the programs are not started). `landctl card-run record cloudbsdorg/openmesa TIP $RUN/ptx-card` reads that directory. The driver's own results hold only this info row (`pass:`, `fail:`, `incomplete:` or `not started:` and the reason): a failed card program never fails the driver's record, and a failed driver row never fails the compiler's. The deadline is `_ptx_card_timeout` (600 s). The output is `ptx-card.out` and `ptx-card/` |
| uvm-ioctl-suite, uvm-owner-probe, uvm-owner-race | `make-be.sh -u` classifies the supplied `nvidia-uvm.ko`. A module that declares MODULE_DEPEND on linux64elf (linux on amd64) and linux_common, and registers a Linux ioctl handler, is needs-linux (needs-linuxkpi for LinuxKPI); it is never installed. With no module the rows are not-available. A NATIVE module (no Linux or LinuxKPI dependency, no undefined Linux symbol) is staged with its test programs (`-t`: `uvm_ioctl_test`, `uvm_owner_probe`, `uvm_owner_race` of the same nvidia-uvm-freebsd commit, built natively) in `/boot/modules.nvnative-test/uvm` with a hash list, and the rows run at boot: hash and no-Linux check (`ko-native-nvidia-uvm`), `kldload` after nvidia.ko (`load-nvidia-uvm`), `/dev/nvidia-uvm` (`uvm-node`), `env-uvm-loaded` and `env-uvm-delta` (nvidia-uvm is the only thing that appeared). `uvm-ioctl-suite`: `uvm_ioctl_test` as the user nobody in the group that owns the RM nodes (read from the node; `-g`/`chroot -g`; the node modes stay 0660; row `uvm-node-group`, which fails closed, runs no uvm row and loads nothing when the group is gid 0, wheel, kmem, sys, operator or tty, or is not one of `_node_groups`, default `video`; the suite proves the arguments of `chroot`, the refusals of the row prove the real drop) (traced: every file that ran is a FreeBSD-branded ELF, no kldload; no module appeared), pass on exit 0 and a summary line with no failed check. `uvm-owner-probe`: `uvm_owner_probe -j -g <node group> -d <the chosen GPU node>` (traced; both users take the node group), pass on exit 0, no row not ok, at least one refusal row and one owner row, every refusal row `refusal:true` (the program's own check of status 0x1B) and no owner row refused; the row fails when RmValidateClientData is set (the refusals would mean nothing). `uvm-owner-race`: `uvm_owner_race -j -g <node group> -t <seconds>` (`_uvm_race_seconds`, 20, not traced: millions of calls), five loops reported, none failed, none vacuous; it is not started while another process holds /dev/nvidiactl. Every program runs under a deadline (`_probe_timeout`; the race: 5 x seconds + `_probe_timeout`). `_probe_timeout` is checked once, when the run starts, to be a plain decimal number from 1 to 86400, and only the checked value reaches `timeout(1)` for a program (the unload alone uses a fixed 120 s when it is refused). `timeout(1)` reads `0`, `00`, `0s`, `0.0` and `nan` as no limit: a bad value (also an empty one) fails every row that would run a program under it (`cuda-native-launch`, `cuda-stream-event-vmm`, the three uvm rows, the probe rows of `nvrm-info`), the program is not started, and the run ends with the return. The race seconds are checked before the arithmetic and a bad value fails the race row only: a value that is not a number, a value that is out of range and a value with a leading zero are three faults, and the row says which one it is. A hang is a fail that says it was stopped. A signal cannot stop a kernel wait that does not take signals, so an unload stuck in one is not stopped by its deadline: the dead-man timer is the backstop. The probe and the race start as root (the ioctl suite runs as `nobody`). A number here has no leading zero: the shell's arithmetic reads `08` as an octal constant, `08` is not a valid one (the arithmetic would end the run), and `010` is the wrong number (10 written as octal is 8), so a value with a leading zero is refused like any other number that is not usable, and the row says the value has a leading zero rather than calling it out of range. The same rule is in `make-be.sh`, which refuses `-T 08` and the other numeric options before the value is written to `rc.conf.d`, and in the group of the RM nodes: a group number with a leading zero is refused before it can be given to an unprivileged test user. A missing or changed program, or a module that is not its hash, is a failed row that names the file. Then `uvm-leftovers` (no thread in nvcobusy, no panic, assertion, witness or ownership-bug line in the new kernel messages), `uvm-unload` (`kldunload nvidia-uvm` under its own `_probe_timeout` deadline, the one unload of the recorder; a stopped unload is a fail and the run goes on to the return) and `env-uvm-unloaded-delta` (the module listing equals env-loaded again) |
| prime-import | `make-be.sh -d` classifies the supplied `nvidia-drm.ko`; a drm-kmod module is needs-linuxkpi. With no module the row is not-available |
| render-uapi | not-available: main has the header and documents only |
| env-after, env-after-delta | the guard a last time, and no module new since env-loaded |
| bt-mt7925 | optional (`make-be.sh -B`), after env-after. The staged files and native modules are checked again (the stage must hold `ng_ubt.ko`; every check, the already-loaded one included, runs before the first load), and the ugen device of 13d3:3630 must be listed by `usbconfig` before the load (the positive control). The modules are loaded in list order, the row waits `_settle` seconds (5), and the dmesg delta, taken after the last step (the ugen check), must hold no ubt attach line and no HCI_Reset status 0x0c ("Command Disallowed") line. The ugen device must still be listed; a `usbconfig` stopped at the deadline, before or after the load, is a fail that says "timed out", and one that exits non-zero is a fail that says "usbconfig failed: <status> <message>"; neither is a missing device. Then every file that is loaded and was not loaded before the row is unloaded, the last loaded first, and the module listing must equal the one before the row. Every load and unload runs under the probe deadline, after a running row; a step stopped at the deadline is a fail that says "timed out". The firmware image is recorded as present, with its sha256, and not installed. A module of the same name that is already loaded is not replaced, and nothing is unloaded |
| wifi-mt7925 | opt-in (`make-be.sh -w`), the last row: LinuxKPI, so it runs only after every native row and env-after. The dependencies are checked again against the running kernel's directory and the firmware against `GUARD_WIFI_FW_DIR`. Then `linuxkpi_wlan` (by name, from kernel.test), `mt76_core.ko` and `if_mt7925.ko` are loaded. The device is the new name in `net.wlan.devices` that has an attach line in the dmesg delta; it is never guessed. Then `ifconfig wlan0 create wlandev <device>`, one `ifconfig wlan0 up scan` (reported as the networks after its header line; a scan that heard none fails the row unless `nvidia_native_tools_testboot_wifi_empty_ok` is YES); the dmesg delta after the scan must have no firmware error; `ifconfig wlan0 destroy`; then every file that is loaded and was not loaded before the row is unloaded, the last loaded first (`linuxkpi`, which `linuxkpi_wlan` pulls in, included), each under the probe deadline after a running row. `summarize.py` lists it in `linuxkpi_rows`: its failure fails the run, never `native_verdict`. Not planned without `-w` |
| `app-compat` | opt-in (`make-be.sh -A` with optionally `-Q` and `-W`, off by default; not a planned row, so a run without it reads as before): the application compatibility kit (`tests/app-compat`) runs real display and GPU programs as an ungranted video-group user, as the granted session user (the probe of `-Q` grants and revokes the seat) and as root, after the probe rows. pass when every cell is as the matrix expects; not-available when a program or package is missing (the run is incomplete); fail otherwise, the detail naming the unexpected cells. The results are `app-compat/results.jsonl` and `app-compat/summary.json`, the table is `app-compat.out` |
| done | the run finished |

## Files of a run

The run is written to `/var/db/nvidia-native-tools-test/<stamp>/` in the boot environment. It is
then copied to the copy-out directory, by default
`${GB10_WORK:-$HOME/work/gb10}/logs/native-tools-testboot/<stamp>/`. A run holds:

- `results.jsonl`: one `{"row","status","detail"}` per line.
- `summary.json` and `summary.txt`: the reading. The last line of `summary.txt` is PASS, FAIL or
  INCOMPLETE.
- `gpu-detect.json` and `gpu-verify.json`.
- `nvrm-info/`: `nvrm-info.json`, `nvrm-info.jsonl`, `results.txt`, `mem_probe.txt` (the whole output of the
  memory probe), `chan_probe.txt` and `chan_probe.json` (the whole output of the channel probe and its JSON
  document), `launch_probe.txt` and `launch_probe.json` (the same for the launch probe), and the sysctl and pciconf captures.
- `nvrm-info.kdump` and `nvrm-info.execs`: the trace and every executed file with its brand.
- `env-*.kldstat` and `env-*.compat-linux`, plus `dmesg-*.txt` and `rc.log`.
- `testboot-return.txt`, and `rc.log` again with the return in it: they are copied after the
  return. When the return reboots, the reboot may come first, and the full copies then stay in
  `/var/db/nvidia-native-tools-test/<stamp>/` of the test boot environment.

The copy is made as root into a new 0700 directory. Root refuses a copy-out path with a
symbolic link in it, enters the new directory and compares its physical path before writing.

The copied run belongs to the person who built the boot environment: `make-be.sh` records that
user as `nvidia_native_tools_testboot_owner` (`DOAS_USER`, else `SUDO_USER`, else the owner of
the copy-out parent directory; root is refused there), and the one-shot gives the copy to them
after the copy: the directory becomes 0700 and the files 0600, so the results are readable by
that user (and by root) only. The owner must be a user of the boot environment and must not be
root in it: the one-shot gives the copy with `chown(8)`, which fails for a name the boot
environment does not know. The hand-over happens once, at the end, when nothing else writes into
the copy: the directory is entered and compared with the one the copy made, and only the regular
files it holds are given away.

## Build, check, arm

```sh
sudo sh tests/native-tools-testboot/make-be.sh -n N          # dry run: built, checked, not armed
sudo sh tests/native-tools-testboot/check-be.sh nvidia-native-tools-test-YYYYMMDD-N
sudo bectl activate -t nvidia-native-tools-test-YYYYMMDD-N   # arms the boot: the host REBOOTS into it at the next restart
```

Arm the boot environment after check-be.sh passes and other work on the host has finished.
After the test run, the kit reboots into the normal boot environment selected with `-N` (default `cloudbsd-current`).

`sh tests/native_tools_kit_test.sh` tests the guard, the reading rule, `make-be.sh`, `check-be.sh`
and a foreground run of the rc one-shot with stubbed system commands. It needs no root and no
boot.

### device-cuda-rows

After the CUDA probes, run each distinct program and argument in the
checksummed device-cuda-rows.txt manifest under the probe timeout.
Each line names a coverage ID, a device program and an optional argument.
device-cuda-rows.tsv records the ID, pass or fail and the output filename.
Rows sharing a program and argument share its result. A failure leaves
later probes enabled. Without a manifest the row is unavailable.

From the repository root, run under the build guard with PAYLOAD set
to an absolute directory containing the arm64 libcuda.so.1, libcudart.so.13,
libcublas.so.13, libcublasLt.so.13, libnvrm.so.1 and nvptx-compile.
Build both BLAS libraries with `CUDA_NATIVE_SDK` set and `CB_SCALAR_PTX=yes`.
This produces sm_120 and sm_121 images. Each kernel must use zero bytes of
per-thread local memory because the launch path has no local memory area.

    python3 tests/libcublas/native_images_test.py "$PAYLOAD"
    sh tests/native-tools-testboot/device/build.sh
    python3 tests/native-tools-testboot/device/coverage_test.py
    sh tests/native-tools-testboot/device_runs_check_test.sh
    sh tests/native-tools-testboot/coherence_fault_test.sh
    sh tests/native-tools-testboot/build_guard_test.sh
    python3 tests/native-tools-testboot/device/add_run_test.py
    python3 tests/native-tools-testboot/device/record_run_failures_test.py
    sh tests/native-tools-testboot/device_cuda_rows_test.sh

`device/build.sh` refuses a tree that has a change that is not committed, or a file that is not tracked, under
`tests/native-tools-testboot/device` or `tests/libcublas` (`device/build-guard.sh`; a tree on which git does not
answer is refused too), and writes `$PAYLOAD/device-build.tsv`: the full commit and the SHA-256 of each device
program, of the manifest and of the libraries. The stage and the clone check that record
(`guard_device_build`), the row `device-cuda-rows` refuses to run without it and copies it into the results
(`device-build.tsv` beside `device-cuda-rows.tsv`); keep it as `device/runs/ID.build` when a run is recorded, and
`coverage_test.py` counts a row as proven by a run of committed code only for a run that has it.

Include the resulting programs, manifest and `device-build.tsv` in the stage checksum list.

A run goes into `device/runs/` with `python3 tests/native-tools-testboot/device/add_run.py RESULTS_DIR ID DATE CARD BOOT_ENV KIT_REVISION`
(RESULTS_DIR is the directory the kit wrote its results to).  It records the run WHOLE, whatever its rows say, because a run that
fails is the run that is wanted in the tree: `runs/ID.tsv` has one line for every row of the manifest (pass, fail, missing when its output
is not there, interrupted when the run ended while it ran, skipped, notreached), `runs/ID.log`, `runs/ID.build`, `runs/ID.compiler`, the
directory `runs/ID/` with every `.out` file (the outputs of the failed rows too), and a line of `runs/runs.tsv`.  A run whose kit row
never ended (panic, reboot by the dead-man) is recorded too, with `incomplete=ROW` in the sixth field of its line (ROW the last row it
reached); it needs the manifest the kit copied into its results.  Refused, because nothing can be trusted then: no build record (or one
without the full revision), a compiler that is not the pin (compiler-pin.tsv), a name in use, a date before the last run, a run in which
no row was reached.  `coverage_test.py` reads a run back and refuses (other than for a run marked reported) a pass or a failure whose output
is not in `runs/ID/`, a pass whose output does not end with the kit's `exit 0`, and a log that does not fit its table.  Then run
`record_run.py` and `coverage_test.py`.  `record_run.py` promotes a row only on a passed row with its output and a matching record of the
build; a failure takes back the promotion that an older run gave to the same row on the same card (the card field of runs.tsv is the card
generation: a failure on one card takes back nothing of another), says so in the evidence of the row with both runs, puts the row back on
the header's list of unproven rows, and prints both runs.  A run for which no record of each row and no output is kept is a pass that names no evidence.

What a run proves of a row is ONE decision, `device_runs.proof_states`, and the state of a row is one of: `proven` (the run is not marked
reported, it kept the record of its build, the row has a line in the manifest, the repository knows the kit commit and that commit holds
the last change of the code the row names, and the programs were built from a commit that holds the row's line and the build script),
`reported` (the run is marked reported), `no-build`, `no-line`, `unknown-kit`, `changed` (the code changed after the run),
`not-at-build`, and `failed`.  Only `proven` promotes.  `record_run.py` promotes by it, `coverage_test.py` checks the header's list of
unproven rows by it (the covered-untested rows that are not `proven`), the counts of the README are one line made from it
(`device_runs.counts_line`, which the checker prints and the README must hold), and the sentence an evidence text carries for a state is
made from the state.  A row that is not `proven` cannot have `min_sm_verified`.  `proof_agreement_test.py` puts one row in each state and
shows that the four agree.

A program that ends with status 77 (`device_target.h`: an exercise of another generation than the card's) is recorded by the kit row as
`skipped` in `device-cuda-rows.tsv`, by name, and it is not a failure.


The compiler is part of the build.  A stage that carries `nvptx-compile` carries `compiler-build.tsv` beside it, written by the step
that builds the compiler with `device/compiler-record.sh BINARY COMMIT` (the line `openmesa<TAB>` and the full openmesa commit, then
the SHA-256 and `nvptx-compile`), and `tests/native-tools-testboot/compiler-pin.tsv` (the line `openmesa<TAB>` and the full commit)
names the commit the card tip is run with.  `device/build.sh` (build-guard.sh), the stage check of `make-be.sh`, the clone check of
`check-be.sh` and the row device-cuda-rows refuse a compiler with no record, with a hash that is not the binary's, or whose commit is not
the pin; `device-build.tsv` then has the second line `openmesa<TAB>COMMIT`, and the results carry `compiler-build.tsv`.  Add
`compiler-build.tsv` to the stage checksum list.  The record is the word of the step that built the compiler: the kit checks that it
is whole, that it fits the binary and that it names the pin; the record alone is a file, so the kit also ASKS THE BINARY: `nvptx-compile
--version` prints its own commit, whether the tree it was built from had changes, and where the commit came from (`git`, a build option
`nvptx-commit`, or unknown), and the compiler is accepted only when it says the commit of the pin, `modified: no` and `source: git`
(`guard_compiler_answer`, `guard_compiler_record`).  A compiler without `--version`, one built from a changed tree, one built from an
unpacked archive (its commit is the word of a build option, the changes are unknown) and one whose commit is not the pin are refused
by every check: the build (`build-guard.sh`, `compiler-record.sh`), the stage (`make-be.sh`) and the clone (`check-be.sh`) end with an
error, and the row device-cuda-rows compares with the pin that the kit carries (`compiler-pin.tsv`, installed beside `guard.sh`), not
with the record of the device programs.  `compiler-record.sh` writes no record when the binary does not say the commit or when the
hash cannot be made.  `compiler_version_test.sh` runs the cases on real compilers (`NVPTX_PINNED`, `NVPTX_MODIFIED`, `NVPTX_ARCHIVE`,
`NVPTX_OLD`); a binary that is not given is a skip (status 3), never a pass.
A pass means the indicated case passed on this boot. It covers the
specific inputs in the probe and does not certify every instruction form,
other SM versions or the architecture and application feature matrices.
