# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

KMOD=vt_share
SRCS=vt_share.c vs_draw.c vs_firmware.c vs_output.c vs_rebuild.c vs_sysctl.c
SRCS+=vt_share_core.c vt_share_parse.c vt_share_format.c vt_share_select.c
SRCS+=vt_share_layout.c vt_share_blit.c vt_share_json.c
SRCS+=device_if.h bus_if.h pci_if.h opt_syscons.h opt_teken.h opt_splash.h
LD=/usr/bin/ld
OBJCOPY=/usr/bin/objcopy
SYSDIR?=/usr/src/sys

# What nvidia_console.ko (and any other provider) links against.  A kernel
# module keeps its other symbols local.
EXPORT_SYMS=	vt_share_output_register vt_share_output_park \
		vt_share_output_unpark vt_share_output_unregister \
		vt_share_firmware_live vsc_decimal vsc_version_parse \
		vsc_connector_char \
		vsc_gate_init vsc_gate_close vsc_gate_open vsc_gate_closed vsc_gate_submit

.include <bsd.kmod.mk>
