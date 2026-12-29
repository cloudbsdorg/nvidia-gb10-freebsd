/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_uvm.h - the system calls the native UVM transport makes, as a
 *   table, so the test suite can stand a scripted device node in front of it
 *   (not installed).
 */
#ifndef _NVRM_RM_UVM_H_
#define _NVRM_RM_UVM_H_

#include <sys/types.h>

#include <stddef.h>

typedef struct nvrm_uvm_sys {
	int	(*open)(const char *path, int flags);
	int	(*close)(int fd);
	int	(*ioctl)(int fd, unsigned long cmd, void *arg);
	void	*(*mmap)(void *addr, size_t len, int prot, int flags, int fd,
		    off_t off);
	int	(*munmap)(void *addr, size_t len);
} nvrm_uvm_sys;

extern const nvrm_uvm_sys nvrm_uvm_real_sys;

/* NULL restores the real system calls. */
void	nvrm_uvm_set_sys(const nvrm_uvm_sys *sys);

#endif
