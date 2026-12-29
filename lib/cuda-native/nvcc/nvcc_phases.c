/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvcc_phases.c - plan and run the steps of each phase.  Every step is one
 * clang command (or one fatbinary command); a failed step ends the job with
 * the status of that program.
 *
 *   -E, -M, -MM    one clang per source, to the output or standard output
 *   -c             one clang per source
 *   -ptx, -cubin   one device-only clang for the one architecture
 *   -fatbin        a device-only clang per cubin and per PTX, then fatbinary
 *   (link)         a clang -c per source into a scratch directory, then a
 *                  clang that links the objects with the CUDA runtime
 */

#include <sys/stat.h>

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvcc.h"

/* The libraries of the static runtime, as the CMake modules expect them. */
static const char *const static_libs[] = {
	"-lcudadevrt", "-lcudart_static", "-lrt", "-lpthread", "-ldl", NULL
};
static const char *const shared_libs[] = { "-lcudart", "-lrt", "-lpthread", "-ldl", NULL };
#define DEFAULT_PROGRAM "a.out"
#define FATBINARY_NAME "fatbinary"
/* The SDK's clang configuration: it puts the SDK's offload tools
 * (clang-linker-wrapper) on clang's program path; see
 * cuda-native-toolchain(7). */
#define CLANG_CONFIG "libexec/cuda-native/offload/clang.cfg"
#define SCRATCH_TEMPLATE "nvcc.XXXXXX"
#define DEFAULT_TMPDIR "/tmp"

/* The scratch directory of a job and the files in it. */
struct scratch {
	char dir[4200];
	struct nvcc_strv files;
};

/* The path under the SDK, in a buffer.  Time: O(length). */
static const char *
sdk_path(const struct nvcc_env *env, const char *tail, char *buf, size_t size)
{
	snprintf(buf, size, "%s/%s", env->sdk, tail);
	return (buf);
}

int
nvcc_sdk_cccl(const struct nvcc_env *env, char *buf, size_t size)
{
	struct stat st;

	sdk_path(env, "include/cccl", buf, size);
	return (stat(buf, &st) == 0 && S_ISDIR(st.st_mode));
}

/*
 * The SDK's clang configuration, in a buffer.  A tree without the file is
 * broken: say which file and stop (exit 1), before anything is made.
 * Time: O(path length).  Space: O(1).
 */
static const char *
clang_config(const struct nvcc_env *env, char *buf, size_t size)
{
	sdk_path(env, CLANG_CONFIG, buf, size);
	if (access(buf, R_OK) != 0) {
		fflush(stdout);
		fprintf(stderr, "%s: the clang configuration of the SDK, %s, is missing; "
		    "build the SDK again with mksdk.sh\n", NVCC_TOOL, buf);
		exit(NVCC_EXIT_FAILED);
	}
	return (buf);
}

/*
 * The start of every clang command: the clang, then --config= the SDK's clang
 * configuration, so an offload link finds the SDK's clang-linker-wrapper.
 * Time: O(path length).  Space: O(1).
 */
static void
clang_head(const struct nvcc_env *env, struct nvcc_strv *cmd)
{
	char cfg[4300], arg[4400];

	snprintf(arg, sizeof(arg), "--config=%s", clang_config(env, cfg, sizeof(cfg)));
	nvcc_strv_add(cmd, env->clang);
	nvcc_strv_add(cmd, arg);
}

/* The defines only a CUDA source gets: nvcc's own identity. */
static void
cuda_defines(struct nvcc_strv *cmd)
{
	char text[64];

	nvcc_strv_add(cmd, "-D__NVCC__");
	snprintf(text, sizeof(text), "-D__CUDACC_VER_MAJOR__=%d", NVCC_CUDA_MAJOR);
	nvcc_strv_add(cmd, text);
	snprintf(text, sizeof(text), "-D__CUDACC_VER_MINOR__=%d", NVCC_CUDA_MINOR);
	nvcc_strv_add(cmd, text);
	snprintf(text, sizeof(text), "-D__CUDACC_VER_BUILD__=%d", NVCC_CUDA_BUILD);
	nvcc_strv_add(cmd, text);
}

/* --cuda-gpu-arch and --cuda-include-ptx for the job's architectures. */
static void
arch_args(const struct nvcc_archs *a, struct nvcc_strv *cmd)
{
	char text[64], arch[16];
	size_t i;

	for (i = 0; i < a->ncubin; i++) {
		nvcc_arch_text(a->cubin[i], arch, sizeof(arch));
		snprintf(text, sizeof(text), "--cuda-gpu-arch=sm_%s", arch);
		nvcc_strv_add(cmd, text);
	}
	for (i = 0; i < a->nptx; i++) {
		nvcc_arch_text(a->ptx[i], arch, sizeof(arch));
		snprintf(text, sizeof(text), "--cuda-include-ptx=sm_%s", arch);
		nvcc_strv_add(cmd, text);
	}
}

/* The -x of a source language. */
static const char *
lang_name(enum nvcc_lang lang)
{
	switch (lang) {
	case NVCC_LANG_CUDA:
		return ("cuda");
	case NVCC_LANG_C:
		return ("c");
	default:
		return ("c++");
	}
}

/*
 * The clang command for one source up to the phase flags: the language, for
 * CUDA the SDK, the identity and the architectures, then the include paths
 * and the options of the command line.  archs may be NULL for a command that
 * names its own architecture.
 * Time: O(options).  Space: O(options).
 */
static void
compile_cmd(const struct nvcc_job *job, const struct nvcc_env *env,
    const struct nvcc_input *in, const struct nvcc_archs *archs,
    struct nvcc_strv *cmd)
{
	char text[4300], cccl[4200], view[4300];
	const char *root = env->sdk;

	clang_head(env, cmd);
	nvcc_strv_add(cmd, "-x");
	nvcc_strv_add(cmd, lang_name(in->lang));
	if (in->lang == NVCC_LANG_CUDA) {
		/* The view of the clang's major: its --cuda-path and, so that
		 * cuda.h finds the guard of that major first, its include. */
		root = nvcc_cuda_path(env, view, sizeof(view));
		snprintf(text, sizeof(text), "--cuda-path=%s", root);
		nvcc_strv_add(cmd, text);
		if (nvcc_sdk_fix_needed(env, NVCC_FIX_UNKNOWN_VERSION))
			nvcc_strv_add(cmd, "-Wno-unknown-cuda-version");
		cuda_defines(cmd);
		if (archs != NULL)
			arch_args(archs, cmd);
	}
	snprintf(text, sizeof(text), "-I%s/include", root);
	nvcc_strv_add(cmd, text);
	if (nvcc_sdk_cccl(env, cccl, sizeof(cccl))) {
		nvcc_strv_add(cmd, "-isystem");
		nvcc_strv_add(cmd, cccl);
	}
	nvcc_strv_add_all(cmd, &job->common);
	nvcc_strv_add_all(cmd, &job->host);
	nvcc_strv_add_all(cmd, &job->asks);
}

/* Add the phase flags, an output and the input. */
static void
finish_cmd(struct nvcc_strv *cmd, const char *flags, const char *output, const char *input)
{
	if (flags != NULL && *flags != '\0')
		nvcc_strv_add_template(cmd, flags, NULL);
	if (output != NULL) {
		nvcc_strv_add(cmd, "-o");
		nvcc_strv_add(cmd, output);
	}
	nvcc_strv_add(cmd, input);
}

/* Run a built command and free it.  Time: O(run). */
static int
run_cmd(struct nvcc_strv *cmd, const struct nvcc_job *job)
{
	int rc = nvcc_step(cmd, job->verbose);

	nvcc_strv_free(cmd);
	return (rc);
}

/* The sources of a job: refuse an input that is not one. */
static void
require_sources(const struct nvcc_job *job, const char *phase)
{
	size_t i;

	for (i = 0; i < job->ninputs; i++)
		if (job->inputs[i].lang == NVCC_LANG_OBJECT)
			nvcc_fail("%s needs source files; %s is not one (give -x cu, c++ or c "
			    "for a file without a source suffix)", phase, job->inputs[i].path);
}

/* The base name of a path without its suffix, in a buffer. */
static const char *
base_of(const char *path, char *buf, size_t size)
{
	const char *slash = strrchr(path, '/'), *dot;

	snprintf(buf, size, "%s", slash != NULL ? slash + 1 : path);
	dot = strrchr(buf, '.');
	if (dot != NULL && dot != buf)
		buf[dot - buf] = '\0';
	return (buf);
}

/* -E, -M, -MM and -c: one clang per source. */
static int
run_each(const struct nvcc_job *job, const struct nvcc_env *env, const char *phase)
{
	size_t i;
	int rc;

	require_sources(job, phase);
	if (job->output != NULL && job->ninputs > 1)
		nvcc_fail("-o with several input files; compile them one at a time "
		    "or leave -o out");
	for (i = 0; i < job->ninputs; i++) {
		struct nvcc_strv cmd = { 0 };

		if (job->inputs[i].lang == NVCC_LANG_OBJECT)
			continue;
		compile_cmd(job, env, &job->inputs[i], &job->archs, &cmd);
		finish_cmd(&cmd, job->phase_text, job->output, job->inputs[i].path);
		rc = run_cmd(&cmd, job);
		if (rc != 0)
			return (rc);
	}
	return (0);
}

/* -ptx and -cubin: one device compile, to the output or <base>.<suffix>. */
static int
run_device(const struct nvcc_job *job, const struct nvcc_env *env, const char *suffix)
{
	struct nvcc_strv cmd = { 0 };
	char base[512], name[600];
	const char *out = job->output;

	require_sources(job, "-ptx and -cubin");
	if (job->ninputs != 1)
		nvcc_fail("this phase takes exactly one source file, not %zu", job->ninputs);
	if (job->archs.ncubin != 1)
		nvcc_fail("this phase builds for one architecture; give one -arch or one "
		    "-gencode (%zu are named)", job->archs.ncubin);
	if (out == NULL) {
		snprintf(name, sizeof(name), "%s.%s",
		    base_of(job->inputs[0].path, base, sizeof(base)), suffix);
		out = name;
	}
	compile_cmd(job, env, &job->inputs[0], &job->archs, &cmd);
	finish_cmd(&cmd, job->phase_text, out, job->inputs[0].path);
	return (run_cmd(&cmd, job));
}

/* Make the scratch directory.  Time: O(1). */
static void
scratch_make(struct scratch *sc)
{
	const char *tmp = getenv("TMPDIR");

	memset(sc, 0, sizeof(*sc));
	snprintf(sc->dir, sizeof(sc->dir), "%s/%s",
	    tmp != NULL && *tmp != '\0' ? tmp : DEFAULT_TMPDIR, SCRATCH_TEMPLATE);
	if (mkdtemp(sc->dir) == NULL)
		nvcc_fail("cannot make a scratch directory under %s; set TMPDIR to one "
		    "you can write", tmp != NULL && *tmp != '\0' ? tmp : DEFAULT_TMPDIR);
}

/* A path in the scratch directory, remembered for the cleanup. */
static const char *
scratch_file(struct scratch *sc, const char *name)
{
	char path[4400];

	snprintf(path, sizeof(path), "%s/%s", sc->dir, name);
	nvcc_strv_add(&sc->files, path);
	return (sc->files.v[sc->files.n - 1]);
}

/* Remove the files and the directory.  Time: O(files). */
static void
scratch_remove(struct scratch *sc)
{
	DIR *d = opendir(sc->dir);
	struct dirent *e;
	char path[4400];

	/* Everything in it goes, also a file a clang option made (-MD). */
	while (d != NULL && (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		snprintf(path, sizeof(path), "%s/%s", sc->dir, e->d_name);
		unlink(path);
	}
	if (d != NULL)
		closedir(d);
	rmdir(sc->dir);
	nvcc_strv_free(&sc->files);
}

/* One member of a fat binary: a device compile to a file in the scratch. */
static int
make_member(const struct nvcc_job *job, const struct nvcc_env *env,
    struct scratch *sc, unsigned arch, int ptx, const char **path)
{
	struct nvcc_strv cmd = { 0 };
	char name[64], gpu[64], text[16];

	nvcc_arch_text(arch, text, sizeof(text));
	snprintf(name, sizeof(name), ptx ? "compute_%s.ptx" : "sm_%s.cubin", text);
	snprintf(gpu, sizeof(gpu), "--cuda-gpu-arch=sm_%s", text);
	*path = scratch_file(sc, name);
	compile_cmd(job, env, &job->inputs[0], NULL, &cmd);
	nvcc_strv_add(&cmd, gpu);
	finish_cmd(&cmd, ptx ? "--cuda-device-only -S" : "--cuda-device-only -c", *path,
	    job->inputs[0].path);
	return (run_cmd(&cmd, job));
}

/* -fatbin: the members, then fatbinary. */
static int
run_fatbin(const struct nvcc_job *job, const struct nvcc_env *env)
{
	struct scratch sc;
	struct nvcc_strv fb = { 0 };
	char base[512], name[600], tool[4200], image[4800], text[16], cfgpath[4300];
	const char *path, *out = job->output;
	size_t i;
	int rc = 0;

	require_sources(job, "-fatbin");
	if (job->ninputs != 1)
		nvcc_fail("-fatbin takes exactly one source file, not %zu", job->ninputs);
	if (out == NULL) {
		snprintf(name, sizeof(name), "%s.fatbin",
		    base_of(job->inputs[0].path, base, sizeof(base)));
		out = name;
	}
	(void)clang_config(env, cfgpath, sizeof(cfgpath));
	scratch_make(&sc);
	nvcc_strv_add(&fb, sdk_path(env, "bin/" FATBINARY_NAME, tool, sizeof(tool)));
	nvcc_strv_add(&fb, "-64");
	nvcc_strv_add_all(&fb, &job->fatbin);
	nvcc_strv_add(&fb, "--create");
	nvcc_strv_add(&fb, out);
	for (i = 0; i < job->archs.ncubin && rc == 0; i++) {
		rc = make_member(job, env, &sc, job->archs.cubin[i], 0, &path);
		nvcc_arch_text(job->archs.cubin[i], text, sizeof(text));
		snprintf(image, sizeof(image), "--image3=kind=elf,sm=%s,file=%s",
		    text, path);
		nvcc_strv_add(&fb, image);
	}
	for (i = 0; i < job->archs.nptx && rc == 0; i++) {
		rc = make_member(job, env, &sc, job->archs.ptx[i], 1, &path);
		nvcc_arch_text(job->archs.ptx[i], text, sizeof(text));
		snprintf(image, sizeof(image), "--image3=kind=ptx,sm=%s,file=%s",
		    text, path);
		nvcc_strv_add(&fb, image);
	}
	if (rc == 0)
		rc = nvcc_step(&fb, job->verbose);
	nvcc_strv_free(&fb);
	scratch_remove(&sc);
	return (rc);
}

/* The libraries the link adds for the chosen runtime. */
static void
runtime_libs(const struct nvcc_job *job, const struct nvcc_env *env, struct nvcc_strv *cmd)
{
	const char *const *lib;
	char text[4300];

	snprintf(text, sizeof(text), "-L%s/lib64/stubs", env->sdk);
	nvcc_strv_add(cmd, text);
	snprintf(text, sizeof(text), "-L%s/lib64", env->sdk);
	nvcc_strv_add(cmd, text);
	if (job->cudart == NVCC_CUDART_NONE)
		return;
	if (job->cudart == NVCC_CUDART_SHARED) {
		snprintf(text, sizeof(text), "-Wl,-rpath,%s/lib64", env->sdk);
		nvcc_strv_add(cmd, text);
	}
	for (lib = job->cudart == NVCC_CUDART_SHARED ? shared_libs : static_libs;
	    *lib != NULL; lib++)
		nvcc_strv_add(cmd, *lib);
}

/*
 * The options of the command line that the link needs as well: the code
 * generation options (-fopenmp, -fsanitize=..., -flto) and -m64.
 * Time: O(words).  Space: O(1).
 */
static void
nvcc_strv_add_codegen(struct nvcc_strv *to, const struct nvcc_strv *common)
{
	size_t i;

	for (i = 0; i < common->n; i++)
		if (strncmp(common->v[i], "-f", 2) == 0 || strcmp(common->v[i], "-m64") == 0)
			nvcc_strv_add(to, common->v[i]);
}

/* The default build: compile each source, then link. */
static int
run_link(const struct nvcc_job *job, const struct nvcc_env *env)
{
	struct scratch sc;
	struct nvcc_strv link = { 0 };
	size_t i;
	int rc = 0;
	char name[64];
	const char *obj;

	clang_head(env, &link);
	scratch_make(&sc);
	nvcc_strv_add(&link, "-o");
	nvcc_strv_add(&link, job->output != NULL ? job->output : DEFAULT_PROGRAM);
	for (i = 0; i < job->ninputs && rc == 0; i++) {
		struct nvcc_strv cmd = { 0 };

		if (job->inputs[i].lang == NVCC_LANG_OBJECT) {
			nvcc_strv_add(&link, job->inputs[i].path);
			continue;
		}
		snprintf(name, sizeof(name), "%zu.o", i);
		obj = scratch_file(&sc, name);
		compile_cmd(job, env, &job->inputs[i], &job->archs, &cmd);
		finish_cmd(&cmd, "-c", obj, job->inputs[i].path);
		rc = run_cmd(&cmd, job);
		nvcc_strv_add(&link, obj);
	}
	if (rc == 0) {
		nvcc_strv_add_codegen(&link, &job->common);
		nvcc_strv_add_all(&link, &job->host);
		nvcc_strv_add_all(&link, &job->asks);
		nvcc_strv_add_all(&link, &job->linker);
		nvcc_strv_add_all(&link, &job->link);
		runtime_libs(job, env, &link);
		rc = nvcc_step(&link, job->verbose);
	}
	nvcc_strv_free(&link);
	scratch_remove(&sc);
	return (rc);
}

int
nvcc_run_job(const struct nvcc_job *job, const struct nvcc_env *env)
{
	switch (job->phase) {
	case NVCC_PHASE_PREPROCESS:
		return (run_each(job, env, "-E"));
	case NVCC_PHASE_DEPS:
		return (run_each(job, env, "-M"));
	case NVCC_PHASE_COMPILE:
		return (run_each(job, env, "-c"));
	case NVCC_PHASE_PTX:
		return (run_device(job, env, "ptx"));
	case NVCC_PHASE_CUBIN:
		return (run_device(job, env, "cubin"));
	case NVCC_PHASE_FATBIN:
		return (run_fatbin(job, env));
	default:
		return (run_link(job, env));
	}
}
