# Runbook: a cloudbsd-src boot environment with the native NVIDIA driver on a DGX Spark (GB10)

This is the recipe that was run on the GB10 host first and is meant to be repeated on every other
Spark. It builds on the Ampere Altra host (the arm64 builder), prepares a new boot environment on the Spark,
stops before activation, and then runs one test boot through the native-tools kit
(`tests/native-tools-testboot`). Nothing here loads a module on the running system, activates
a boot environment, or reboots.

Names: `SPARK` is the host (the GB10 host), `SRC` the cloudbsd-src worktree, `OBJ` the object
directory, `OUT` a scratch directory outside both, `DATE` the day as YYYYMMDD, `BE` the new
boot environment `cloudbsd-src-dch-gb10-DATE`.

## 0. Rules for every step

- One build at a time on the Ampere Altra host, `-j` from `hw.ncpu` lowered so that the one-minute load stays
  at or below 32 (`/sbin/sysctl -n vm.loadavg hw.ncpu`).
- `/usr/bin` ahead of `/usr/local/bin` in `PATH`. A module linked with binutils' GNU `ld`
  builds and does not load. Check every `.ko` with `readelf -p .comment x.ko | grep 'Linker: LLD'`.
- The running boot environment is never written to. Everything goes into the clone.
- A kernel is smoke-booted in an arm64 VM (bhyve through vmm on the Ampere Altra host) before the real test
  boot, unless the owner waives that for the host.
- The BE is named for what it tests.

## 1. The source

Branch `agent/2576-the GB10 host-src` of cloudbsdorg/cloudbsd-src (or its successor): main, plus the
whole of Dave Cottlehuber's `feature/dgx-spark` merged unchanged, plus our fixes on top. The
kernel version string carries the commit (`uname -v`).

## 2. Build world and the kernels on the Ampere Altra host

```sh
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export MAKEOBJDIRPREFIX=<OBJ>
cd <SRC>
A="TARGET=arm64 TARGET_ARCH=aarch64"
# -j comes from hw.ncpu: a quarter of it (at least 1, at most 32) keeps the one-minute load at or below 32
J=$(( $(/sbin/sysctl -n hw.ncpu) / 4 )); [ "$J" -ge 1 ] || J=1; [ "$J" -le 32 ] || J=32
make -j$J $A buildworld
make -j$J $A KERNCONF=GENERIC buildkernel
make -j$J $A KERNCONF=GENERIC-IOMMU-NODEBUG buildkernel
```

Count `warning:` in each log; the number is 0 or each warning is named in the report.
`GENERIC` is the kernel the native driver is built for and tested with first: its
`gb10smmu.ko` programs the SMMU in front of the GPU. `GENERIC-IOMMU-NODEBUG` is Dave
Cottlehuber's DGX kernel (SMMUv3 and busdma IOMMU in the kernel; boot it with
`hw.iommu.dma=1`). It is installed beside the first as `/boot/kernel.iommu` and is never
combined with `gb10smmu.ko`.

## 3. Stage the install tree as a normal user

```sh
STAGE=<OUT>/stage
B="$A DESTDIR=$STAGE -DNO_ROOT -DDB_FROM_SRC"
make $B installworld
make $B distribution
make $B KERNCONF=GENERIC installkernel
make $B KERNCONF=GENERIC-IOMMU-NODEBUG INSTKERNNAME=kernel.iommu installkernel
cd $STAGE
tar -czf <OUT>/cloudbsd-src-stage.tgz --exclude './etc' --exclude './etc/*' @METALOG
tar -czf <OUT>/cloudbsd-src-etc.tgz ./etc
```

The first tarball carries modes and owners from the METALOG and no `/etc`. The second is
for the manual merge in step 6. Print the sums now and keep them for step 6:

```sh
/sbin/sha256 <OUT>/cloudbsd-src-stage.tgz <OUT>/cloudbsd-src-etc.tgz
```

## 4. Build the NVIDIA stage against this kernel tree

The modules must match the kernel's `__FreeBSD_version`, so they are built against `SRC/sys`.
Use a private work root so that the build does not share `build/` with another agent. In a
checkout of nvidia-gb10-freebsd main (or the branch under test):

```sh
export GB10_WORK=<OUT>/gb10work       # logs/ and build/ inside; sources/ is a link to the shared copy
export SYSDIR=<SRC>/sys
sh scripts/build-rm-cores.sh $GB10_WORK          # the RM cores; it empties build/
sh scripts/prepare-tree.sh
env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT sh scripts/build-shim.sh
sh scripts/build-firmware.sh
env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT sh scripts/build-shim.sh --module=nvidia-modeset
sh scripts/build-gb10smmu.sh
# libnvrm, nvrm-info and the probes (the object directories must exist, or make builds in the checkout):
OL=$GB10_WORK/build/obj-lib; OI=$GB10_WORK/build/obj-info; S=$GB10_WORK/logs/native-tools/stage
mkdir -p $OL $OI $S
MAKEOBJDIR=$OL OGKM=$GB10_WORK/sources/open-gpu-kernel-modules-580.178.04 make -C lib/libnvrm
MAKEOBJDIR=$OI LIBNVRM_OBJ=$OL make -C lib/libnvrm/nvrm-info
cp $GB10_WORK/build/tree/nvidia/nvidia.ko $GB10_WORK/build/tree/nvidia-modeset/nvidia-modeset.ko \
   $GB10_WORK/build/tree/firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko $GB10_WORK/build/gb10smmu.ko \
   $OL/libnvrm.so.1 $OI/nvrm-info $S/
sh tests/libnvrm/build-probes.sh $OL $S
# SHA256.txt: one line per file, the eight of the kit and gb10smmu.ko ...
(cd $S && for f in nvidia_gsp_ga10x_fw.ko nvidia.ko nvidia-modeset.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe gb10smmu.ko; do /sbin/sha256 $f; done > SHA256.txt)
# ... then the CUDA files, which add their four lines (the compiler is the nvptx-compile of the Mesa fork build):
sh tests/libcuda/build-cuda-stage.sh $S <nvptx-compile binary> $GB10_WORK/build/obj-cuda
```

Then `nvidia-uvm.ko` and its tests from cloudbsdorg/uvm-bsd main (it holds Dave Cottlehuber's
no-video-memory GB10 change) against the same `SYSDIR`, with the base linker:

```sh
make build-native SYSDIR=<SRC>/sys
cc -O2 -std=gnu11 -I sys -I tests/ioctl -o <tests dir>/uvm_ioctl_test tests/ioctl/uvm_ioctl_test.c -lpthread   # and uvm_owner_probe, uvm_owner_race
```

Write `SHA256.txt` in the tests dir with `/sbin/sha256` (`SHA256 (name) = <64 hex>`, three lines;
the GNU form `<hex>  <name>` is refused). Check the LLD stamp of every `.ko`.

### What `--dry-run` does

`make-be.sh --dry-run` (the default) is a dry run of the activation, not of the build: it
clones the base BE with `bectl create`, mounts it, installs and checks everything, leaves the
new BE unmounted and not armed, and prints "built, NOT armed". The BE stays on disk for the
manager's `bectl activate -t`. A failed run removes the half-built BE and says why; a run that
ends without a reason line is a defect: rerun it as `sh -x make-be.sh ...` and read the last
command of the trace.

## 5. Copy to the Spark

`scp` the two tarballs, the stage directory, `gb10smmu.ko`, `nvidia-uvm.ko`, the uvm tests
and `git archive` of the nvidia-gb10-freebsd commit to the Spark's home directory.

## 6. Prepare the boot environment on the Spark (doas)

```sh
doas bectl create -e default cloudbsd-src-dch-gb10-DATE
doas mkdir -p /mnt/be-gb10
doas bectl mount cloudbsd-src-dch-gb10-DATE /mnt/be-gb10
mount | grep -q ' /mnt/be-gb10 ' || exit 1        # never run the next lines on the running root
/sbin/sha256 cloudbsd-src-stage.tgz cloudbsd-src-etc.tgz    # compare with the sums printed on the Ampere Altra host
doas chflags -R noschg,nouchg /mnt/be-gb10      # a pkgbase install sets schg on libc, init, su ...
doas tar -xpf cloudbsd-src-stage.tgz -C /mnt/be-gb10
```

Without the `chflags` line tar fails with "Can't unlink already-existing object" on libc, init,
login, su and others.

`/etc` is merged by hand, never replaced. Unpack `cloudbsd-src-etc.tgz` into a scratch
directory and `doas diff -rq` it against `/mnt/be-gb10/etc`. Files that differ only because
the host edited them (`rc.conf`, `passwd`, `group`, `ssh`, `resolv.conf`, `fstab`) stay. Take
only what the new source adds (on the GB10 host: `rc.d/netdump`, the netdump lines of
`defaults/rc.conf`, `mtree/BSD.tests.dist`), copy those with `doas cp -p`, and `doas chown
root:wheel` them.

The BE came from pkgbase and now holds files that no longer match the package database. It is
a test environment and is never upgraded with `pkg`.

Check it and leave it unmounted and not activated:

```sh
strings /mnt/be-gb10/boot/kernel/kernel | grep -m1 '^FreeBSD 16'      # the cloudbsd-src commit
ls /mnt/be-gb10/boot/kernel/kernel /mnt/be-gb10/boot/kernel.iommu/kernel
strings /mnt/be-gb10/boot/kernel/kernel | grep -c sbsa_wdt      # built in (std.arm); not 0
doas bectl umount cloudbsd-src-dch-gb10-DATE
```

## 7. The native-tools test BE (a clone of the BE, with the driver)

`tests/native-tools-testboot/make-be.sh` clones a named BE and installs the driver stage into
`/boot/modules.nvnative-test`, with the dead-man timer, the return to the normal BE and the
checks. It needs `git` and `python3` on the running system, root, and a checkout of the kit
commit. `doas pkg install git` writes to the running BE: this is the one exception to "the
running BE is never written to", and it is a package install, not a boot or a load. The GB10 is a unified-memory part: `-V 0` (no video memory,
`-R` is not used), `-S 12.1` (compute capability).

```sh
doas sh tests/native-tools-testboot/make-be.sh -N default -b cloudbsd-src-dch-gb10-DATE \
    -m <stage dir> -u <nvidia-uvm.ko> -t <uvm tests dir> -V 0 -S 12.1 --dry-run
```

`--dry-run` builds and checks the clone and arms nothing; it is the default.

## 8. The activation (the manager's step)

After the arm64 VM smoke boot passed, or the owner waived it for the host:

```sh
doas bectl activate -t nvidia-native-tools-test-DATE-1
```

`-t` is a one-boot activation: the next reboot after that boot returns to `default`. To boot
the BE of step 6 alone, without the driver, use `doas bectl activate -t cloudbsd-src-dch-gb10-DATE`.
The kernel `kernel.iommu` is selected at the loader prompt (`set kernel=kernel.iommu`) and
needs `hw.iommu.dma=1`; do not load `gb10smmu.ko` with it.

## 9. What to expect and check

At boot: the GPU is `GB20B [GB10]`, `10de:2e12`, at `pci15:1:0:0` behind `pcib11`
(`10de:22d1`), class `0300`. Until a driver attaches it is `vgapci0` with the EFI frame
buffer. In the test BE `nvidia.ko` is not in `kld_list`: the kit's rc one-shot loads the
firmware module, `nvidia.ko` and `nvidia-modeset.ko`. On a GB10 the SMMU in front of the GPU
must be programmed before `nvidia.ko` loads (README, "gb10smmu"): the kit stages
`gb10smmu.ko` (built by `scripts/build-gb10smmu.sh`; `make-be.sh` takes it from the stage as an
optional file) and the one-shot loads it first when `pciconf -l` lists `10de:2e12` at run time
(rows `gb10smmu-detect`, `hash-gb10smmu.ko`, `ko-native-gb10smmu`, `load-gb10smmu`). A GB10
whose stage has no `gb10smmu.ko` (row `gb10smmu-missing`) or that boots the in-kernel IOMMU
(row `iommu-conflict`) loads nothing. `make-be.sh` refuses a clone whose `loader.conf`
selects `kernel.iommu` or `hw.iommu.dma=1` when the stage carries `gb10smmu.ko`. Check:

1. `uname -v` names the cloudbsd-src commit; `kenv | grep nvidia` shows
   `hw.nvidia.registry.EnableGpuFirmware=1`.
2. `dmesg | grep -i -E 'nvidia|gb10smmu|sbsa_wdt'`: the SMMU module programs the SMMU of the
   GPU, an `nvidia` unit attaches at `10de:2e12`, and `sbsa_wdt0` attaches (it is built into
   GENERIC now).
3. Device nodes: find the units of the GPU by its PCI id, never by a fixed number (it changes with
   the slot and the load order): `pciconf -l | sed -n 's/^nvidia\([0-9][0-9]*\)@.*vendor=0x10de device=0x2e12.*/\1/p'`
   prints one number per GPU of that id and nothing when the driver is not attached to one.
   For each number `N`, `sysctl dev.nvidia.N.pci_bus_id` confirms the bus id and
   `ls -l /dev/nvidiactl /dev/nvidiaN /dev/nvidia-modeset` shows its nodes.
4. `nvrm-info --json` (the native enumeration): one GPU, `10de:2e12`, compute capability
   12.1, no video memory (unified), `versions.driver` equal to `hw.nvidia.version_*`.
5. The native monitor `gpu-smi` (README, "gpu-smi") instead of Linux `nvidia-smi`.
6. The kit rows (`summary.json`, `native-tools-summary/1`): `nvrm-s2-memory`, `nvrm-s3-channel`,
   `nvrm-s4-launch`, `cuda-mem` and `cuda-native-launch` (a CUDA program compiled by our
   compiler and launched through our libcuda), and with `-u`: `uvm-ioctl-suite`,
   `uvm-owner-probe`, `uvm-owner-race`. A correct run ends `incomplete` (rows that need Linux
   are `needs-linux`); any `fail` or `error` is a defect.
7. `dmesg | grep sbsa_wdt` shows the watchdog attached, and `watchdogd` is running: GB10
   firmware resets the machine about twenty minutes after boot when nothing adopts the
   watchdog. Never stop `watchdogd` while the GPU is loaded.
8. After the run: the one-shot returns to the normal BE (`bectl list` shows `default` as
   `NR`); copy `<copy-out>/summary.json` and the logs.

Never unload the GPU modules, `nvidia-drm` least of all: a new driver build means a new BE
and a reboot.

## 10. What the first run on the GB10 host taught

- Use `/sbin/sha256` for every hash list: a `sha256` from `/usr/local/bin` prints the GNU
  layout (`<hex>  <name>`), not the `SHA256 (<name>) = <hex>` layout the kit reads. The stage's
  `SHA256.txt` of the first hand-off lacked the `gb10smmu.ko` line for that reason; the kit
  refuses a list with the wrong number of lines.
- A kernel module has OS/ABI System V (`SVR4` to `brandelf`), like `nvidia.ko`. The kit's brand
  check applies to programs and libraries only; a `.ko` is checked by its dependencies, its
  undefined symbols and the `Linker: LLD` stamp of its `.comment` section (`make-be.sh` and
  `check-be.sh` run `guard_ko_linker`; the dry run stopped on the brand check before the fix).
- `make-be.sh` runs as root from a git checkout of the kit commit. Root refuses a checkout it
  does not own: give it `safe.directory` through the environment, e.g.
  `GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0=<checkout>`, rather than
  editing root's git config.
- Packages installed in the running BE after the clone (git, python) are not in the clone.
  Install what the clone needs into the clone, or clone after installing.
- `gb10smmu.ko` refuses to attach without `gb10smmu.mode` ("MOD_LOAD error 22"). `make-be.sh` writes
  `gb10smmu.mode="2"` (identity, the mode gb10smmu(4) says the GB10 needs; 1 is the trap mode)
  into the clone's `loader.conf` when the stage carries the module, and `check-be.sh` checks it.
- A `loader.conf` value is a kenv string and the kernel ignores one over 127 bytes ("WARNING: too
  long kenv string, ignoring ..."). The kit's `devmatch_blocklist` was 164 bytes before any module of
  the clone was added, so the loader copy of it was ignored on 20 of the 24 the Ampere Altra host test boots and on
  the first the GB10 host boot. The list in `rc.conf` has no such limit and is the one `rc.d/devmatch`
  reads (it joins both), so the block held; the loader copy now holds the leading words that fit
  and `check-be.sh` fails a clone with any loader value over the limit.
- The cloudbsd-src BE is the permanent BE on the GB10 host, not a throwaway: it carries the sbsa_wdt
  fix that stops the firmware watchdog reset about twenty minutes after boot. The recipe is
  therefore also the way a Spark is updated; keep the previous BE until the new one has run.
