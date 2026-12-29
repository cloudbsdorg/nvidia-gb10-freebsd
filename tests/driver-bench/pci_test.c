// SPDX-License-Identifier: BSD-2-Clause
#define main benchmark_main
#include "cuda.c"
#undef main
#include <assert.h>

int main(void)
{
	struct pci_match_conf m = gpu_match(1, 2, 3, 4);
	assert(m.pc_sel.pc_domain == 1 && m.pc_sel.pc_bus == 2);
	assert(m.pc_sel.pc_dev == 3 && m.pc_sel.pc_func == 4);
	assert(m.pc_vendor == 0x10de);
	assert(m.flags == (PCI_GETCONF_MATCH_DOMAIN | PCI_GETCONF_MATCH_BUS |
	    PCI_GETCONF_MATCH_DEV | PCI_GETCONF_MATCH_FUNC | PCI_GETCONF_MATCH_VENDOR));
}
