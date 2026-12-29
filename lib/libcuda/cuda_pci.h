/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_PCI_H_
#define CUDA_NATIVE_PCI_H_

#include <stdbool.h>
#include <stdint.h>

struct cuda_pci {
	unsigned domain, bus, slot, function;
};

/* PCI configuration addresses use five slot bits and three function bits. */
enum { CUDA_PCI_SLOT_MAX = 31, CUDA_PCI_FUNCTION_MAX = 7 };

/* Check provider values before narrowing them for the public address. */
static inline bool
cuda_pci_valid(uint64_t domain, uint64_t bus, uint64_t slot, uint64_t function)
{
	return (domain <= UINT16_MAX && bus <= UINT8_MAX &&
	    slot <= CUDA_PCI_SLOT_MAX && function <= CUDA_PCI_FUNCTION_MAX);
}

#endif
