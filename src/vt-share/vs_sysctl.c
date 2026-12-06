/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

static struct sysctl_oid *vs_share_node;

static uint32_t vs_version_major = VT_SHARE_VERSION_MAJOR;

static uint32_t vs_version_minor = VT_SHARE_VERSION_MINOR;

static uint32_t vs_version_patch = VT_SHARE_VERSION_PATCH;

static uint32_t vs_abi = VT_SHARE_ABI_VERSION;

static char vs_version[] = VT_SHARE_VERSION_STRING;

static int
vs_format_config(const struct vsc_config *config, int which, char *text,
    size_t size)
{

	switch ((enum vs_knob)which) {
	case VS_KNOB_MODE:
		return (vsc_format_mode(config, text, size));
	case VS_KNOB_OUTPUTS:
		return (vsc_format_outputs(config, text, size));
	case VS_KNOB_PRIMARY:
		return (vsc_format_primary(config, text, size));
	case VS_KNOB_SCALE:
		return (vsc_format_scale(config, text, size));
	case VS_KNOB_CANVAS:
		return (vsc_format_canvas(config, text, size));
	default:
		return (EINVAL);
	}
}

static int
vs_parse_config(struct vsc_config *config, int which, const char *text)
{

	switch ((enum vs_knob)which) {
	case VS_KNOB_MODE:
		return (vsc_parse_mode(config, text));
	case VS_KNOB_OUTPUTS:
		return (vsc_parse_outputs(config, text));
	case VS_KNOB_PRIMARY:
		return (vsc_parse_primary(config, text));
	case VS_KNOB_SCALE:
		return (vsc_parse_scale(config, text));
	case VS_KNOB_CANVAS:
		return (vsc_parse_canvas(config, text));
	default:
		return (EINVAL);
	}
}

/* The knob names, in the order of enum vs_knob. */
static const char *const vs_knob_names[] = {
	[VS_KNOB_MODE] = "mode",
	[VS_KNOB_OUTPUTS] = "outputs",
	[VS_KNOB_PRIMARY] = "primary",
	[VS_KNOB_SCALE] = "scale",
	[VS_KNOB_CANVAS] = "canvas"
};

static int
vs_sysctl_config(SYSCTL_HANDLER_ARGS)
{
	struct vt_share_softc *sc;
	struct vsc_config *candidate;
	char text[VS_TEXT_SIZE];
	int error, which;

	(void)arg1;
	which = (int)arg2;
	sc = &vs_softc;
	sx_slock(&sc->vs_lock);
	error = vs_format_config(&sc->vs_config, which, text, sizeof(text));
	sx_sunlock(&sc->vs_lock);
	if (error != 0)
		return (error);
	error = sysctl_handle_string(oidp, text, sizeof(text), req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	candidate = malloc(sizeof(*candidate), M_VT_SHARE, M_WAITOK);
	sx_xlock(&sc->vs_lock);
	*candidate = sc->vs_config;
	error = vs_parse_config(candidate, which, text);
	if (error != 0 && which == VS_KNOB_OUTPUTS) {
		char bad[VSC_ID_MAX];

		if (vsc_first_bad_output(text, bad, sizeof(bad)) != NULL)
			printf("vt_share: kern.vt.share.outputs: bad item \"%s\"; "
			    "see kern.vt.share.outputs_values\n", bad);
	}
	if (error != 0 && which != VS_KNOB_OUTPUTS)
		printf("vt_share: kern.vt.share.%s: refused \"%s\"; see "
		    "kern.vt.share.%s_values\n", vs_knob_names[which], text,
		    vs_knob_names[which]);
	if (error == 0 && !sc->vs_loaded) {
		printf("vt_share: write refused: vt_share is unloading; "
		    "nothing was applied; reload vt_share and write again\n");
		error = ENXIO;	/* an unload is under way: build nothing */
	}
	if (error == 0)
		error = vs_rebuild_locked(sc, candidate, 1);
	sx_xunlock(&sc->vs_lock);
	free(candidate, M_VT_SHARE);
	return (error);
}

static int
vs_sysctl_status(SYSCTL_HANDLER_ARGS)
{
	struct vt_share_softc *sc;
	struct sbuf *sb;
	int error;

	(void)arg1;
	(void)arg2;
	if (req->newptr != NULL)
		return (EPERM);
	sb = sbuf_new_auto();
	if (sb == NULL)
		return (ENOMEM);
	sc = &vs_softc;
	sx_xlock(&sc->vs_lock);
	sc->vs_nabsent = 0;
	vsc_absent(&sc->vs_config, sc->vs_core, sc->vs_noutputs, vs_absent_cb);
	error = vsc_status_json(sb, &sc->vs_config, sc->vs_core,
	    sc->vs_noutputs, sc->vs_cw, sc->vs_ch, sc->vs_absent,
	    sc->vs_nabsent);
	sx_xunlock(&sc->vs_lock);
	if (error == 0)
		error = sbuf_finish(sb);
	if (error == 0)
		error = SYSCTL_OUT(req, sbuf_data(sb), sbuf_len(sb));
	sbuf_delete(sb);
	return (error);
}

static void
vs_panic_pattern(struct vt_share_softc *sc)
{
	static const uint32_t colors[8] = {
		0x00000000, 0x00ff0000, 0x0000ff00, 0x000000ff,
		0x00ffff00, 0x00ff00ff, 0x0000ffff, 0x00ffffff
	};
	uint32_t *canvas;
	uint32_t x, y;

	canvas = (uint32_t *)sc->vs_canvas.fb_vbase;
	/* Time: O(canvas width * canvas height). Space: O(1). */
	for (y = 0; y < sc->vs_ch; y++) {
		for (x = 0; x < sc->vs_cw; x++)
			canvas[(size_t)y * sc->vs_cw + x] =
			    colors[(x * 8) / sc->vs_cw];
	}
}

static int
vs_sysctl_panic_test(SYSCTL_HANDLER_ARGS)
{
	struct vt_share_softc *sc;
	int error, value;

	(void)arg1;
	(void)arg2;
	value = 0;
	error = sysctl_handle_int(oidp, &value, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (value != 1)
		return (EINVAL);
	sc = &vs_softc;
	sx_xlock(&sc->vs_lock);
	if (!sc->vs_backend_held || sc->vs_canvas.fb_vbase == 0) {
		sx_xunlock(&sc->vs_lock);
		return (ENXIO);
	}
	vs_panic_pattern(sc);
	vs_blit_all(sc, 1, sc->vs_canvas.fb_cmap[TC_BLACK], 1);
	VT_LOCK(main_vd);
	main_vd->vd_flags |= VDF_INVALID;
	VT_UNLOCK(main_vd);
	sx_xunlock(&sc->vs_lock);
	return (0);
}

/*
 * The accepted words of each knob, published next to the knob as
 * <knob>_values (one value per knob; the list names every accepted word or
 * describes the accepted range).
 */
static const char vs_mode_values[] = "all primary list";

static const char vs_outputs_values[] =
    "empty or a comma separated list of at most "
    __XSTRING(VSC_MAX_OUTPUTS) " stable output ids";

static const char vs_primary_values[] = "firmware or one stable output id";

static const char vs_scale_values[] = "auto 1 to " __XSTRING(VSC_SCALE_MAX);

static const char vs_canvas_values[] =
    "auto primary or <width>x<height>, width 1 to "
    __XSTRING(VSC_CANVAS_MAX_WIDTH) ", height 1 to "
    __XSTRING(VSC_CANVAS_MAX_HEIGHT);

/* A loader tunable: its name, the parser shared with the sysctl, its words. */
struct vs_tunable {
	const char *name;
	int (*parse)(struct vsc_config *, const char *);
	const char *values;
};

static const struct vs_tunable vs_tunables[] = {
	{ "hw.console_share.mode", vsc_parse_mode, vs_mode_values },
	{ "hw.console_share.outputs", vsc_parse_outputs, vs_outputs_values },
	{ "hw.console_share.primary", vsc_parse_primary, vs_primary_values },
	{ "hw.console_share.scale", vsc_parse_scale, vs_scale_values },
	{ "hw.console_share.canvas", vsc_parse_canvas, vs_canvas_values }
};

void
vs_load_tunables(struct vt_share_softc *sc)
{
	char value[VS_TEXT_SIZE];
	unsigned int i;

	vsc_config_default(&sc->vs_config);
	/* Time: O(loader tunables). Space: O(1). */
	for (i = 0; i < nitems(vs_tunables); i++) {
		if (!TUNABLE_STR_FETCH(vs_tunables[i].name, value, sizeof(value)))
			continue;
		if (vs_tunables[i].parse(&sc->vs_config, value) != 0)
			printf("vt_share: invalid %s \"%s\" (accepted: %s); "
			    "using the default\n", vs_tunables[i].name, value,
			    vs_tunables[i].values);
	}
}

int
vs_sysctl_init(struct vt_share_softc *sc)
{
	struct sysctl_oid *vt_node;

	sysctl_ctx_init(&sc->vs_sysctl);
	vt_node = SYSCTL_ADD_NODE(&sc->vs_sysctl, SYSCTL_STATIC_CHILDREN(_kern),
	    OID_AUTO, "vt", CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, "vt console");
	if (vt_node == NULL)
		return (ENOMEM);
	vs_share_node = SYSCTL_ADD_NODE(&sc->vs_sysctl,
	    SYSCTL_CHILDREN(vt_node), OID_AUTO, "share",
	    CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, "console sharing");
	if (vs_share_node == NULL)
		return (ENOMEM);
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "mode", CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, VS_KNOB_MODE,
	    vs_sysctl_config, "A", "output selection mode");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "outputs", CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, VS_KNOB_OUTPUTS,
	    vs_sysctl_config, "A", "comma-separated output selection");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "primary", CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, VS_KNOB_PRIMARY,
	    vs_sysctl_config, "A", "primary stable output id");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "scale", CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, VS_KNOB_SCALE,
	    vs_sysctl_config, "A", "integer scale or auto");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "canvas", CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, VS_KNOB_CANVAS,
	    vs_sysctl_config, "A", "canvas size policy");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "mode_values", CTLFLAG_RD | CTLFLAG_MPSAFE, __DECONST(char *, vs_mode_values), 0,
	    "accepted values of mode");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "outputs_values", CTLFLAG_RD | CTLFLAG_MPSAFE, __DECONST(char *, vs_outputs_values), 0,
	    "accepted values of outputs");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "primary_values", CTLFLAG_RD | CTLFLAG_MPSAFE, __DECONST(char *, vs_primary_values), 0,
	    "accepted values of primary");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "scale_values", CTLFLAG_RD | CTLFLAG_MPSAFE, __DECONST(char *, vs_scale_values), 0,
	    "accepted values of scale");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "canvas_values", CTLFLAG_RD | CTLFLAG_MPSAFE, __DECONST(char *, vs_canvas_values), 0,
	    "accepted values of canvas");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "status", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, 0,
	    vs_sysctl_status, "A", "JSON status document");
	SYSCTL_ADD_STRING(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "version", CTLFLAG_RD | CTLFLAG_MPSAFE, vs_version, sizeof(vs_version),
	    "module version");
	SYSCTL_ADD_U32(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "version_major", CTLFLAG_RD | CTLFLAG_MPSAFE, &vs_version_major, 0,
	    "module major version");
	SYSCTL_ADD_U32(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "version_minor", CTLFLAG_RD | CTLFLAG_MPSAFE, &vs_version_minor, 0,
	    "module minor version");
	SYSCTL_ADD_U32(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "version_patch", CTLFLAG_RD | CTLFLAG_MPSAFE, &vs_version_patch, 0,
	    "module patch version");
	SYSCTL_ADD_U32(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "abi", CTLFLAG_RD | CTLFLAG_MPSAFE, &vs_abi, 0, "provider ABI version");
	SYSCTL_ADD_PROC(&sc->vs_sysctl, SYSCTL_CHILDREN(vs_share_node), OID_AUTO,
	    "panic_test", CTLTYPE_INT | CTLFLAG_WR | CTLFLAG_MPSAFE, NULL, 0,
	    vs_sysctl_panic_test, "I", "exercise the panic drawing path");
	return (0);
}
