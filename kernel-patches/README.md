# FreeBSD kernel patches for platforms with PCIe quirks (Ampere Altra first)

Three patches to the FreeBSD kernel source. You apply them to the source tree of the
FreeBSD you run, build a kernel, and boot it next to the stock one. Nothing here replaces
files on your system until you say so, and the stock kernel stays in `/boot/kernel`.

They are the platform quirk registry: a generic framework that decides, once at boot, which
workarounds the machine needs, and the two fixes that ask it. A fix asks for a quirk by its
bit and never for a platform, so another platform is one more directory and no change to a
fix. The Ampere Altra is the first platform.

| # | File | Adds | Switch |
|---|---|---|---|
| 1 | [`platform-quirks/01-registry.diff`](platform-quirks/01-registry.diff) | the framework in `sys/dev/platform_quirks`, the Ampere Altra identity, the boot line | `hw.platform.name`, `hw.platform.quirks`, `hw.platform.reason` (read-only) |
| 2 | [`pci/01-ecam-32bit-reads.diff`](pci/01-ecam-32bit-reads.diff) | PCIe configuration reads as aligned 32-bit reads where the platform needs them | none |
| 3 | [`memory/01-forced-device-mappings.diff`](memory/01-forced-device-mappings.diff) | Device-nGnRE kernel mappings of the PCIe windows, and the alignment fault fixup for them | `hw.platform.pcie_mappings`, `machdep.align_fixup` |

The order is in [`series`](series), and it is a stack: 2 and 3 need 1, and 3 changes files
that 2 changes, so apply them in that order (`apply.sh` does). Patches 2 and 3 do nothing
on a machine whose platform does not ask for them, and the registry does nothing on a
machine it does not know, so applying all three on any arm64 machine is safe. On amd64 and
the other architectures the platform code is not compiled in.

They change nothing on a machine the registry does not know. In particular they do not change
the stock LinuxKPI write-combining mapping of arm64 (`VM_MEMATTR_WRITE_COMBINING`, cacheable
write-through) or `memcpy_toio()` on other machines: the forced mappings and the aligned
accessors apply only where the platform asks for them. That is true of these patches on a
stock FreeBSD tree. The cloudbsd-src kernel differs: it follows Dave Cottlehuber's GB10 work and
maps every arm64 write-combining mapping (`pgprot_writecombine()`, `ioremap_wc()` and
`io_mapping_init_wc()`) as Normal non-cacheable on every platform, because the cacheable
write-through attribute is wrong for a PCIe BAR. On that kernel the Altra workaround still
turns the windows of the Altra into Device where the platform asks for it.

They are BSD-2-Clause, written for this project. They are not part of FreeBSD.

Contents:

- [How to apply](#how-to-apply), the whole walk-through, start to finish
- [With the helper script](#with-the-helper-script) (`apply.sh`)
- [The patches in detail](#the-patches-in-detail): what each one fixes, who needs it, the
  words of the switches, how to check it is active
- [Rebuild the GPU modules too](#rebuild-the-gpu-modules-against-the-patched-tree)
- [FreeBSD updates](#freebsd-updates-freebsd-update-and-pkgbase)
- [Tested on](#tested-on)
- [Troubleshooting](#troubleshooting)
- [Reference](#reference): the manual page and the tests


## How to apply

Everything is done as a normal user, except the lines that start with `doas`. If you use
`sudo`, write `sudo` where it says `doas`. The commands assume `sh` or `bash`; under `csh`
or `tcsh` run `sh` first.

The walk-through uses these paths. Change them if you like, but keep them the same in every
step:

```sh
SRC=$HOME/src/freebsd        # the FreeBSD source tree you will patch
OBJ=$HOME/obj                # where the build goes
KP=$HOME/nvidia-gb10-freebsd/kernel-patches   # this directory
```

If you do not have this repository yet:

```sh
git clone https://github.com/cloudbsdorg/nvidia-gb10-freebsd.git $HOME/nvidia-gb10-freebsd
```

You need `git` (`doas pkg install git`) and about 4 GB of disk for the source and the build.


### 1. Check whether you need them

You need them only on a platform the registry knows. Today that is the Ampere Altra and the
Altra Max. To find out whether this machine is one, look at the ACPI MCFG table:

```sh
doas acpidump -t | grep -A3 'MCFG:'
```

On an Ampere Altra this prints:

```
  MCFG: Length=140, Revision=1, Checksum=169,
	OEMID=Ampere, OEM Table ID=Altra, OEM Revision=0x1,
	Creator ID=AMP., Creator Revision=0x1000013
```

`OEMID=Ampere`, `OEM Table ID=Altra` and `OEM Revision=0x1` mean it is an Altra: apply all
three. The fields are compared over their full width, so a firmware that changes any one of
them is a near miss: it is not matched and gets no quirk until the variant has been checked
on hardware (the kernel says so in `hw.platform.reason`). If your machine is a near miss and
its PCIe devices show wrong IDs in `pciconf -lv`, [report the `acpidump`
lines above](#reporting-problems). On amd64 you need none of them.

Check the architecture too:

```sh
uname -m -p
```

```
arm64 aarch64
```


### 2. Get the source tree that matches your running kernel

The patched kernel must be built from the same FreeBSD version you run, so that your world,
your packages and your kernel modules keep matching. First find out what you run:

```sh
uname -v        # the build of the running kernel
uname -K        # its __FreeBSD_version
uname -U        # the __FreeBSD_version of your installed world (userland)
```

Example output on a 16.0-CURRENT snapshot:

```
FreeBSD 16.0-CURRENT #0 main-n283001-2cc3f14701c9: Thu Nov 19 04:10:00 UTC 2026     root@releng3.nyi.freebsd.org:/usr/obj/usr/src/arm64.aarch64/sys/GENERIC
1600031
1600031
```

`main` is the branch and the 12 hex digits after `n283001-` are the source commit. A
15-STABLE kernel shows `stable/15-n...-<commit>`; a release kernel shows, for example,
`FreeBSD 15.0-RELEASE releng/15.0-n281010-7aedc8de6446 GENERIC`. If `uname -K` and `uname -U` differ, your
world and kernel are already out of step: update first, then come back.

Save the branch and the commit:

```sh
BRANCH=$(uname -v | sed -nE 's/.*[ ](main|stable\/[0-9]+|releng\/[0-9]+\.[0-9]+)-.*/\1/p')
COMMIT=$(uname -v | sed -nE 's/.*[ ](main|stable\/[0-9]+|releng\/[0-9]+\.[0-9]+)-(n[0-9]+-)?([0-9a-f]{12}).*/\3/p')
echo "branch=$BRANCH commit=$COMMIT"
```

```
branch=main commit=2cc3f14701c9
```

If either one is empty, your kernel was not built from git with the usual version string
(for example a kernel you built yourself from an archive). Use the source you built it from,
or use way B below.

**Way A, git (recommended):** clone that branch without file history (fast and small), then
check out the exact commit:

```sh
mkdir -p $HOME/src
git clone --filter=blob:none --single-branch -b "$BRANCH" https://git.FreeBSD.org/src.git "$SRC"
git -C "$SRC" checkout "$COMMIT"
```

**Way B, src.txz:** for a FreeBSD **release** (for example 15.0-RELEASE), the release's
`src.txz` is the source of its kernel as shipped. It does not include later security
patches (`-p1`, `-p2` ...); if `freebsd-version -k` shows a `-p` level, use way A with the
`releng/` branch instead.

```sh
mkdir -p $HOME/src/txz
fetch -o $HOME/src.txz https://download.freebsd.org/releases/arm64/aarch64/15.0-RELEASE/src.txz
tar -xf $HOME/src.txz -C $HOME/src/txz        # it unpacks as usr/src/...
SRC=$HOME/src/txz/usr/src
ls "$SRC/sys/conf/newvers.sh"
```

With way B there is no git: the checks below use `param.h` only, and to take the patches
out later you use `apply.sh -R` (step 8).

For a 16.0-CURRENT snapshot, the `src.txz` next to the snapshot changes every week, so it
rarely matches the snapshot you installed; use way A.

**Check the tree:** the commit and the version must match what `uname` said.

```sh
git -C "$SRC" rev-parse --short=12 HEAD          # way A: must print the same as $COMMIT
grep '^#define[[:space:]]*__FreeBSD_version' "$SRC/sys/sys/param.h"   # must show uname -K
```

```
2cc3f14701c9
#define __FreeBSD_version 1600031
```


### 3. Apply the patches, in series order

The patches are a stack, so each one is checked against the result of the ones before it.
`apply.sh` does that on a scratch copy and changes nothing in the tree until every patch has
passed with no `failed` and no `fuzz` line:

```sh
sh "$KP/apply.sh" -n "$SRC"      # dry run: changes nothing
sh "$KP/apply.sh" "$SRC"         # apply all three, in series order
```

Check that nothing was rejected and see what changed:

```sh
find "$SRC" -name '*.rej'          # must print nothing
git -C "$SRC" status --short       # way A only
```

```
 M etc/mtree/BSD.tests.dist
 M share/man/man4/linuxkpi.4
 M share/man/man4/man4.aarch64/Makefile
 M sys/arm64/arm64/nexus.c
 M sys/arm64/arm64/trap.c
 M sys/compat/linuxkpi/common/include/linux/io-mapping.h
 M sys/compat/linuxkpi/common/include/linux/io.h
 M sys/compat/linuxkpi/common/include/linux/page.h
 M sys/compat/linuxkpi/common/src/linux_page.c
 M sys/conf/files.arm64
 M sys/dev/pci/pci_host_generic.c
 M sys/dev/pci/pci_host_generic.h
 M sys/dev/pci/pci_host_generic_acpi.c
 M tests/sys/Makefile
?? sys/arm64/ampere/
?? sys/dev/platform_quirks/
...
```

To apply only the first one or two, name them: `sh "$KP/apply.sh" "$SRC"
platform-quirks/01-registry.diff pci/01-ecam-32bit-reads.diff`. Patch 3 needs patch 1 (and
changes files that patch 2 changes, so apply it after 2 when you take both). The
[helper script](#with-the-helper-script) describes what it prints.


### 4. Build the kernel

As a normal user. `/usr/bin` goes first in `PATH`: with GNU `ld` from `/usr/local/bin`
(binutils) first, the kernel can link but its modules will not load.

```sh
cd "$SRC"
mkdir -p "$OBJ"
env PATH=/sbin:/bin:/usr/sbin:/usr/bin MAKEOBJDIRPREFIX="$OBJ" \
    make -j"$(sysctl -n hw.ncpu)" buildkernel KERNCONF=GENERIC
```

It ends with lines like these (the time depends on the machine; 168 seconds with 32 jobs on
a 128-core Altra):

```
--------------------------------------------------------------
>>> Kernel build for GENERIC completed on Sun Nov 22 07:05:18 UTC 2026
--------------------------------------------------------------
>>> Kernel(s)  GENERIC built in 168 seconds, ncpu: 128, make -j32
--------------------------------------------------------------
```

If you built a custom kernel configuration before, use its name instead of `GENERIC`.

### 5. Install it as `kernel.patched`, next to the stock kernel

`INSTKERNNAME` puts the new kernel and its modules in `/boot/kernel.patched`. `/boot/kernel`
stays as it is, so you can always boot the stock kernel again.

```sh
cd "$SRC"
doas env PATH=/sbin:/bin:/usr/sbin:/usr/bin MAKEOBJDIRPREFIX="$OBJ" \
    make installkernel KERNCONF=GENERIC INSTKERNNAME=kernel.patched
ls /boot/kernel.patched/kernel /boot/kernel.patched/linuxkpi.ko
```

```
/boot/kernel.patched/kernel	/boot/kernel.patched/linuxkpi.ko
```


### 6. Test it once with nextboot

`nextboot -k` boots `kernel.patched` for the **next boot only**. If it panics, hangs or does
not work, the boot after that is your stock kernel again. The two `-e` settings make a panic
reboot after 5 seconds instead of waiting in the debugger (16.0-CURRENT's GENERIC has the
debugger compiled in).

```sh
doas nextboot -k kernel.patched -e debug.debugger_on_panic=0 -e kern.panic_reboot_wait_time=5
doas shutdown -r now
```

If the machine hangs without a panic, power it off and on; it then comes up on the stock
kernel. For patch 3 to take effect in a GPU driver, the GPU modules must also be rebuilt
against the patched tree; see
[Rebuild the GPU modules](#rebuild-the-gpu-modules-against-the-patched-tree).


### 7. Check after the boot

The reboot started a new shell, so set the paths of the walk-through again first:

```sh
SRC=$HOME/src/freebsd OBJ=$HOME/obj KP=$HOME/nvidia-gb10-freebsd/kernel-patches
```

The patched kernel is running:

```sh
sysctl -n kern.bootfile
uname -v
```

```
/boot/kernel.patched/kernel
FreeBSD 16.0-CURRENT #0 main-n283001-2cc3f14701c9-dirty: Sun Nov 22 07:03:20 UTC 2026     you@host:/home/you/obj/home/you/src/freebsd/arm64.aarch64/sys/GENERIC
```

`-dirty` means "built from a tree with local changes": your patches.

On an **Ampere Altra** the registry named the platform, once, before any device attached:

```sh
dmesg | grep '^platform:'
sysctl hw.platform
```

```
platform: Ampere Altra: pcie_ecam_32bit_reads pcie_device_mappings align_fixup (Ampere Altra erratum 82288 (PCIE_65))
hw.platform.name: Ampere Altra
hw.platform.quirks: pcie_ecam_32bit_reads pcie_device_mappings align_fixup
hw.platform.reason: matched
```

The boot line comes before the first `pcib` line: the decision is made before the host
bridges attach. Then the two fixes of patch 3:

```sh
sysctl hw.platform.pcie_mappings hw.platform.pcie_mappings_values hw.platform.pcie_mappings_active
sysctl machdep.align_fixup machdep.align_fixup_values machdep.align_fixup_active machdep.align_fixup_count
```

```
hw.platform.pcie_mappings: auto
hw.platform.pcie_mappings_values: auto off on
hw.platform.pcie_mappings_active: on
machdep.align_fixup: auto
machdep.align_fixup_values: auto off on
machdep.align_fixup_active: on
machdep.align_fixup_count: 0
```

`auto` is the default: on where the platform needs it. `_active` is what is in effect.
`machdep.align_fixup_count` counts the kernel instructions the fixup has emulated; it grows
while a GPU driver works. Patch 2 has no switch: with it, every device behind a PCIe switch
shows up in `pciconf -lv` with its right IDs.

On **other machines** `hw.platform.name` is empty, `hw.platform.quirks` says `none`, both
`_active` sysctls are `off`, and the kernel prints no `platform:` line when it read the
tables and matched nothing.

Then load your GPU driver as you normally do and check that it works.


### 8. Make it the default, and how to go back

When you are happy with it, boot `kernel.patched` every time:

```sh
doas sysrc -f /boot/loader.conf kernel="kernel.patched"
```

```
kernel:  -> kernel.patched
```

**To go back to the stock kernel** for one boot: at the loader menu choose "Kernel" until it
shows `kernel`, or escape to the loader prompt and type `boot kernel`. To go back for good:

```sh
doas sysrc -f /boot/loader.conf -x kernel
doas shutdown -r now
```

After that boot, and only when the stock kernel is running (`sysctl -n kern.bootfile` shows
`/boot/kernel/kernel`), you can delete the patched one:

```sh
doas rm -rf /boot/kernel.patched
```

To take the patches back out of the source tree:

```sh
sh "$KP/apply.sh" -R "${SRC:?set SRC first}"
```

or, for a git tree, throw away every local change in it (the `${SRC:?}` stops the command
when `SRC` is not set, instead of running it in whatever repository you are in):

```sh
git -C "${SRC:?set SRC first}" checkout . && git -C "${SRC:?}" clean -fd
```

### 9. Redo it after every FreeBSD update

`kernel.patched` is built from one FreeBSD version. Before updating, select the stock kernel
and reboot, or update while the stock kernel is already running:

```sh
doas sysrc -f /boot/loader.conf -x kernel
```

After the update, repeat steps 2 to 8 for the new version and
[rebuild the GPU modules](#rebuild-the-gpu-modules-against-the-patched-tree).


## With the helper script

[`apply.sh`](apply.sh) does step 3 for you. It reads [`series`](series). The patches are a
stack, so it finds the ones that are already in the tree first (they are reported and
skipped, so running it twice is harmless), then checks each of the others against the result
of the ones before it, on a scratch copy of the files they name. It stops before changing
anything if a patch would be rejected, would only fit with fuzz, or would create a file that
is already there. It writes only inside the tree you give it, never `.orig` or `.rej` files,
and does not need root.

```sh
sh "$KP/apply.sh" -n "$SRC"      # dry run only: changes nothing
sh "$KP/apply.sh" "$SRC"         # apply all, in series order
sh "$KP/apply.sh" "$SRC" platform-quirks/01-registry.diff   # only some
sh "$KP/apply.sh" -R "$SRC"      # take them out again, last one first
```

A good run:

```
apply.sh: tree /home/you/src/freebsd (__FreeBSD_version 1600031)
apply.sh: platform-quirks/01-registry.diff               dry run ok
apply.sh: pci/01-ecam-32bit-reads.diff                   dry run ok
apply.sh: memory/01-forced-device-mappings.diff          dry run ok
apply.sh: platform-quirks/01-registry.diff               applied
apply.sh: pci/01-ecam-32bit-reads.diff                   applied
apply.sh: memory/01-forced-device-mappings.diff          applied
apply.sh: done
```

To take patches out, `-R` takes the top of the stack: with no names it takes all out, with
names they must be the top ones (`sh "$KP/apply.sh" -R "$SRC" memory/01-forced-device-mappings.diff`
takes out just the last). Set `TMPDIR` to a directory you can write and `-n` works on a
tree that is read-only.

A run that stops (here because the tree was already edited by hand):

```
apply.sh: pci/01-ecam-32bit-reads.diff                   DOES NOT APPLY
    Patching file sys/dev/pci/pci_host_generic.c using Plan A...
    Hunk #2 failed at 452.
    1 out of 2 hunks failed while patching sys/dev/pci/pci_host_generic.c
apply.sh: stopped before changing anything in /home/you/src/freebsd.
```

It warns, but goes on, when the tree's `__FreeBSD_version` is not the running kernel's
(`uname -K`). Exit status: 0 done or nothing to do, 1 a patch does not apply or the tree is
unusable, 2 a usage error. `sh apply.sh -h` prints the usage. Then continue with
[step 4](#4-build-the-kernel).

## The patches in detail

### Patch 1: the platform quirk registry

File: `platform-quirks/01-registry.diff`. The framework is `sys/dev/platform_quirks`: the
quirks and their names, the matcher, the registry, the decision, the boot line and the words
of a knob, each in a file of its own. The Ampere Altra is `sys/arm64/ampere/altra`, one file
for its identity and one for each kind of quirk; the files register in two linker sets, so a
platform is a directory of its own and one include line in `sys/conf/files.arm64`. What
depends on the architecture is in `sys/arm64/arm64/platform_quirks_machdep.c`. A platform is
recognised by the OEM fields of an ACPI table, by the SMBIOS system information or by the
`compatible` property of the device tree.

**The decision, once.** The quirks in effect are decided before any device below the root bus
attaches: on an ACPI boot when the arm64 nexus reports that the ACPI tables are usable, and on
a boot without ACPI by a system initialization that runs before the root bus is configured.
ACPICA is never called on a boot without ACPI. A platform that cannot be told apart is not a
platform that needs nothing: when the tables exist but cannot be read the decision fails safe,
the safety quirks are in effect, and `hw.platform.reason` says so.

**What you see.** `hw.platform.name`, `hw.platform.quirks` and `hw.platform.reason` (all
read-only) show the platform, the quirks in effect and the reason. The kernel prints one line
at boot when a platform was recognised, `platform: <the platform>: <the quirks in effect>
(<the references>)`, and nothing on a machine that was read and matched nothing. See
`platform_quirks(4)` in the patch and `share/doc/platform_quirks/platform_quirks.md`.

**Tests.** `tests/sys/platformquirks` (the matcher, the registration, the decision and its
races, the boot line, the identity providers and the words of a knob, on a made-up platform)
and `tests/sys/platformquirks/ampere/altra` (the identity of the Ampere Altra).

### Patch 2: PCIe configuration reads, 32 bits at a time

File: `pci/01-ecam-32bit-reads.diff`. Changes `sys/dev/pci/pci_host_generic*` and adds
`sys/dev/pci/pci_host_generic_quirks.h`.

**The problem.** Some platforms answer a PCIe configuration space read narrower than 32 bits
with wrong data. A device behind a PCIe switch then reads as device 0, class 0, and is never
attached: a GPU is missing, or it shows the wrong IDs in `pciconf -lv`.

**The fix.** Where the quirk `pcie_ecam_32bit_reads` is in effect, the driver reads every
configuration register as an aligned 32-bit read of the ECAM window and takes the bytes that
are wanted out of that dword. The writes of every width work and are left alone. The driver
asks the registry for the quirk by its bit and keeps no table of platforms of its own; the
Ampere Altra asks for it in `sys/arm64/ampere/altra/altra_pcie_host.c`. There is no switch.

**Tests.** `tests/sys/pci` (the byte lane, the table of the host bridges the driver knows and
the read path with and without the quirk) and `tests/sys/platformquirks/ampere/altra`. See
`share/doc/platform_quirks/pcie-ecam-32bit-reads.md`.

### Patch 3: forced device mappings and the alignment fault fixup

File: `memory/01-forced-device-mappings.diff`. Changes LinuxKPI (`linux/io.h`, `io-mapping.h`,
`page.h`, `linux_page.c`, the new `linux/pcie_mappings.h`), `sys/arm64/arm64/trap.c` and adds
the fixup (`sys/arm64/arm64/align_fixup*.{c,h}`).

**The problem.** On some platforms the PCIe root complex can generate wrong addresses for CPU
writes with a discontiguous set of byte enables, which Normal (write-combining) mappings
produce. A write to a device window can then go to the wrong address. On the Ampere Altra
this is erratum 82288.

**The fix.** Where the quirk `pcie_device_mappings` is in effect, LinuxKPI maps the
write-combining and uncached kernel mappings of a device window as Device-nGnRE instead of
Normal non-cacheable. A user mapping is not converted to Device, so a program does not get a
`SIGBUS` it would not get otherwise, and the pages of `vmap_pfn()` are not converted either.
Device memory faults on every unaligned access, so the aligned accessors are used where the
workaround is in effect, and the arm64 kernel emulates the alignment faults of
general-purpose register loads and stores and `DC ZVA` so that a driver's unaligned access
to a BAR does not panic the kernel. A fault from a vector or an atomic instruction still
panics.

**The words.** Both switches take a word, not a number, and each has a `_values` sysctl.
`auto` (the default) is on where the platform needs it; `on` is on whatever the platform
needs; `off` is refused where it is required.

| Knob | Kind | `auto` | `off` |
|---|---|---|---|
| `hw.platform.pcie_mappings` | loader tunable, read-only at run time | on where the quirk is in effect | refused where the quirk is in effect, said on the console at boot |
| `machdep.align_fixup` | loader tunable and sysctl | on where the platform needs it, or the forced mappings are in effect | `EBUSY` while required |

`hw.platform.pcie_mappings_active`, `machdep.align_fixup_active` and
`machdep.align_fixup_count` are read-only. The state of the quirks does not change under a
driver that has already mapped: the decision is made before any device attaches, and a
mapping that asks before the platform is known takes the safe answer, which is remembered.

**Tests.** `tests/sys/linuxkpi` (the memory attribute policy, the windows and the decision),
`tests/sys/alignfixup` (the instruction decoder, the emulator, the production rules and the
fixup with the quirks), `tests/sys/platformquirks` (the knobs and their rules) and
`tests/sys/platformquirks/ampere/altra`. See `share/doc/platform_quirks/pcie-device-mappings.md`,
`align_fixup(4)` and `linuxkpi(4)` in the patch.


## Rebuild the GPU modules against the patched tree

Patch 3 changes LinuxKPI header files that every drm-kmod module is compiled with
(`ioremap_wc()`, `io_mapping`, `pgprot_writecombine()`, `memcpy_toio()`). A module built
against the stock tree keeps the stock behaviour even on the patched kernel. So after step 5,
rebuild the GPU modules with the patched tree as their kernel source:

- **drm-kmod from ports** (amdgpu and the other drm-kmod drivers): build the port with
  `SRC_BASE` pointing at the patched tree, for example

  ```sh
  cd /usr/ports/graphics/drm-612-kmod     # or the drm-kmod version you use
  make SRC_BASE="$SRC" clean build
  doas make SRC_BASE="$SRC" deinstall reinstall
  ```

  The package from `pkg` was built against the stock tree and does not have the fix.
- **nvidia-drm from this repository:** build with `SYSDIR="$SRC/sys"` and the drm-kmod tree
  you built `drm.ko` from (`DRMKMODDIR=`); see the main README.
- **nvidia.ko** does not need a rebuild for these patches.

Patches 1 and 2 are in the kernel, which `installkernel` already put in
`/boot/kernel.patched`; they need no module rebuild.


## FreeBSD updates (freebsd-update and pkgbase)

The patches live in your source tree and in `/boot/kernel.patched`, nowhere else. Updates do
not know about them:

- **freebsd-update** (releases) installs the kernel into the directory of the **running**
  kernel. If you run `kernel.patched` when you update, the patched files are replaced by stock
  ones and the patches are gone. If you run the stock kernel, `kernel.patched` is left as it was
  and is now **older** than the rest of the system.
- **pkgbase** (`pkg upgrade` of the `FreeBSD-*` packages) updates `/boot/kernel` and leaves
  `/boot/kernel.patched` alone, which is then older than the rest of the system.
- **A new 16.0-CURRENT snapshot** or a `buildworld`/`installworld` of a newer tree: the same.

A kernel that is older than the world and the modules can fail to load modules (`kldload:
... Exec format error` or `KLD ... depends on kernel - not available or version mismatch`) or
misbehave. So after **every** update:

1. Boot the stock kernel (`doas sysrc -f /boot/loader.conf -x kernel`, reboot), or update while
   running it.
2. Update as usual.
3. Get the source of the new version (step 2), apply the patches (step 3), build and install
   `kernel.patched` again (steps 4 and 5), rebuild the GPU modules, test with nextboot (steps 6
   and 7), then make it the default again (step 8).


## Tested on

| FreeBSD | Commit | Applies | GENERIC buildkernel |
|---|---|---|---|
| 16.0-CURRENT (main), 2026-11 | `47f4884c3b25` | yes, no fuzz (the base the series was written on) | arm64 and amd64, no warnings in the patched files |

The series was booted on an Ampere Altra host: the three patches together (37 PCI devices,
the platform line before the first `pcib`, the forced mappings and the fixup in effect), and
the registry alone (34 PCI devices: the ASPEED VGA and two bridges need patch 2; no quirks, no
panic). The patches carry their own tests: 98 cases for the registry, 123 with the PCIe patch,
185 with the memory patch, all pass. A release branch was not checked separately; `apply.sh -n`
tells you in a second whether the patches fit. The `series` file records the same commit. None
of this is part of FreeBSD itself and none of it has been submitted there.


## Troubleshooting

**A patch does not apply (`Hunk #n failed`, `DOES NOT APPLY`).**

- The tree is not clean: `git -C "${SRC:?}" status` shows changes you made earlier, or an
  earlier attempt half applied a patch. Take the series out with
  `sh "$KP/apply.sh" -R "${SRC:?}"`, or reset a git tree with
  `git -C "${SRC:?}" checkout . && git -C "${SRC:?}" clean -fd` (this throws away all local
  changes), and start step 3 again.
- The tree is a FreeBSD version the patches were not checked on (see [Tested on](#tested-on)),
  for example a much older one. Check `$SRC/sys/sys/param.h` against `uname -K`. If it is the
  right version and still fails, the patch needs refreshing for it; [report it with the output
  of `apply.sh -n`](#reporting-problems).
- Never apply with fuzz (`patch -F 3` or a plain `patch` that reports `with fuzz`): in kernel
  code a hunk in the wrong place builds and breaks at run time.

**`already applied, skipped` for a patch you did not apply.** The tree already contains that
change, for example a tree from a vendor that carries it. That is fine.

**The build fails.**

- `ld: error: ... incompatible` or modules that build but will not load: GNU `ld` from
  `/usr/local/bin` was used. Use the `env PATH=/sbin:/bin:/usr/sbin:/usr/bin` of step 4.
- `make: don't know how to make ...` or a compiler that is too old for the tree: the tree is
  much newer than your system. Use the tree that matches your kernel (step 2), or build the
  toolchain first: `make -j"$(sysctl -n hw.ncpu)" kernel-toolchain`, then step 4 again.
- Out of disk space: the build needs about 3 GB under `$OBJ`.

**`installkernel` says permission denied.** It has to run as root (`doas` or `sudo`). Keep the
same `MAKEOBJDIRPREFIX` as for the build, or it will look for the build in the wrong place and
say `no kernel built`.

**The machine does not come back after the nextboot.** Power it off and on; the next boot is
the stock kernel. With a serial console or the BMC console you can watch the boot and read the
panic message. A panic in a GPU driver right after boot can also be the driver: boot the stock
kernel, disable loading the GPU driver (`kld_list` in `/etc/rc.conf`), then test the patched
kernel again and load the driver by hand with `doas kldload`.

**`sysctl: unknown oid 'hw.platform.name'` or `'machdep.align_fixup'`.** The running kernel is
not the patched one (`sysctl -n kern.bootfile`), or the patch that adds it (1 for
`hw.platform.*` except `pcie_mappings`, 3 for `machdep.align_fixup*` and
`hw.platform.pcie_mappings*`) was not applied before the build.

**An `_active` sysctl reads `off` on an Altra.** Read `sysctl hw.platform.reason` and the
`platform:` line in `dmesg`. `reason` is `matched` when the platform was recognised. Anything
else says why not: a firmware whose MCFG OEM fields differ (a near miss), tables that could
not be read (then the safety quirks are in effect and the reason says so), or a kernel
built without ACPI. `machdep.align_fixup=off` and `hw.platform.pcie_mappings=off` are refused
where the platform needs them (`sysctl: machdep.align_fixup=off: Device busy`); the console
says why and what to do.

**Still `Misaligned access from kernel space!` on an Altra.** Check `machdep.align_fixup_active`
is `on`. The fixup handles general-purpose register loads and stores and `DC ZVA` only; a
fault on a vector (SIMD) or atomic instruction still panics. [Report the panic message with
its backtrace and the `far` and `esr` lines printed before it](#reporting-problems).

**GPU still shows wrong pixels on an Altra with patch 3.** The drm-kmod modules were not rebuilt
against the patched tree; see [Rebuild the GPU modules](#rebuild-the-gpu-modules-against-the-patched-tree).

**Modules fail to load after a FreeBSD update.** `kernel.patched` is older than the system; see
[FreeBSD updates](#freebsd-updates-freebsd-update-and-pkgbase).


## Reporting problems

Open an issue at <https://github.com/cloudbsdorg/nvidia-gb10-freebsd/issues> with the output
named in the relevant troubleshooting entry above.

## Reference

- [`kernel-patches.7`](kernel-patches.7): manual page with the switches, sysctls and
  `apply.sh`. Read it with `man ./kernel-patches.7` from this directory.
- [`series`](series): the patch order and the FreeBSD commit the series was checked against.
- [`../tests/kernel_patches_test.sh`](../tests/kernel_patches_test.sh): checks the series, this
  README and the manual page against the patches, and tests `apply.sh` on a scratch tree; run
  by `make test`. `sh tests/kernel_patches_test.sh "$SRC"` also dry-runs the series against
  your tree.
- [`../tests/kernel_patches_platform_test.sh`](../tests/kernel_patches_platform_test.sh): builds
  and runs the registry tests of the series, on a made-up platform, in userland (it skips without
  `cc` and the ATF C library).
