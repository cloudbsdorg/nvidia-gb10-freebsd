# libnvrm on the DGX Spark GB10: what to run and what comes back

The GB10 is a unified-memory machine: the GPU and the CPU share one memory, and there is no
Linux layer on it. libnvrm picks a *platform profile* for it from what the driver reports
(see "Platform profiles" in `nvrm_mem(3)`). We have no GB10 to run on, so the first run on the
machine settles what the library could only model. The probe is the same `chan_probe` the
native test-boot kit runs (`tests/libnvrm/chan_probe.c`); nothing here needs a Linux binary.

## Run

With the driver loaded (`kldload nvidia`) and libnvrm built or installed:

    nvrm-info --json > nvrm-info.json
    chan_probe > chan-auto.txt 2>&1; echo "rc=$?" >> chan-auto.txt
    NVRM_PLATFORM=unified chan_probe > chan-unified.txt 2>&1; echo "rc=$?" >> chan-unified.txt
    NVRM_PLATFORM=discrete chan_probe > chan-discrete.txt 2>&1; echo "rc=$?" >> chan-discrete.txt
    chan_probe --json > chan-auto.json

`chan_probe` in the test-boot kit (`tests/libnvrm/boot_nvrm_info.sh`) is the first run, without
`NVRM_PLATFORM`. The other two runs are the comparison. A run that fails is a result: send it
whole.

## What the first lines say

Each GPU prints three `platform` lines before the channel is created:

- the host page and whether `NVRM_PLATFORM` was set;
- `vram_size`, `bar1_size`, `soc` and `coherent_gpu_memory` as the driver reported them
  (`unknown` when it did not answer);
- where a 64 KiB `NVRM_MEM_VRAM` allocation went (video or system memory), its page size and the
  CPU attribute.

| What you see | What it means | What we change |
| --- | --- | --- |
| Automatic run picks system memory, channel and release pass | The profile rule matches the GB10 as modelled | Nothing: the `gb10` fake profile is right |
| Automatic run says video memory, `unified` passes | The driver reports the GB10 in a way the rule does not recognise (a size, a BAR1 size, soc 0) | The numbers on the `platform` lines go into the match rule |
| `bar1_size` is nonzero or `unknown` on the GB10 | The BAR1 rule cannot see it | A different property of the device decides |
| `create` fails with `map USERMODE` | The doorbell page is not mapped on the GPU device node on this machine | `usermode_desc` of the unified profile |
| `create` fails inside the RM allocation | A class or a parameter the GB10 does not take; the `alloc` lines say what the RM was given | The class table or the channel parameters |
| A memory allocation is refused with a page size | The GB10's RM lists other page sizes or hosts use another page | The page-size rule |
| `release` fails with the wait timed out | The GPU did not write the semaphore: the CPU or GPU side is not coherent as assumed | The profile's coherency, or a barrier |

## What the library assumes for the GB10 and has not seen on it

- System memory is mapped cached and is coherent with the GPU, so the ring, the release segments and
  the progress semaphore need no uncached mapping.
- The RM accepts `NV01_MEMORY_SYSTEM` allocations with the PCI location, cached, and the channel
  classes the generation table lists for the Blackwell family (`gpfifo`, compute, copy, 3D).
- The usermode (doorbell) object is allocated as a register page (not BAR1) and mapped on the
  GPU's own device node.
- The RM's framebuffer size may be reported as the whole memory (the RM treats all of it as
  "local"), so the size alone does not tell the machine from a discrete card.
- Compute capability is not in the library's table for this chip, so `nvrm-info` shows it as
  `family_unknown` with the raw SM version; the value on the machine fills the table.

Send back: `nvrm-info.json`, the three text outputs and `chan-auto.json`.
