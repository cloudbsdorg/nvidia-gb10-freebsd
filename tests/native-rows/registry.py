# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# registry.py - the provider registry of the native-rows harness (Track #2371).
#
# The core names no provider.  Every file in providers/ registers its own Provider when it is imported, and
# discover() imports them all, so a new provider is one new file and no edit here.  A provider says which
# requirement it can meet, on which layer it runs, and which rows it has; the runner runs a row under a
# deadline, reads its output through the row's own check, and (for a native row) fails the row when a Linux
# kernel module is loaded while it runs.

import importlib.util
import os
import re
import signal
import subprocess
import time

import rows

# the Linux layer in a kldstat listing: the Linuxulator and LinuxKPI modules, their file systems, and the drm-kmod
# drivers that run on them (the same names tests/native-tools-testboot/guard.sh refuses)
LINUX_LAYER_RE = re.compile(r"linux|(^|/)(lkpi|lindebugfs|linsysfs|linprocfs|drm|dmabuf|ttm|amdgpu|radeonkms|i915kms)")
# a launcher that runs Linux user libraries: a native row never runs through one
LINUX_LAUNCHERS = ("run-linux-cuda.sh", "run-nv-vulkan.sh", "ld-linux")
KERNEL_FILE = "kernel"
SCRIPT_SUFFIXES = (".sh", ".py")  # a script a row runs through sh or python needs no execute bit
KLDSTAT_COMMAND_VAR = "NATIVE_ROWS_KLDSTAT"
KLDSTAT_TIMEOUT_SECONDS = 30
KILL_GRACE_SECONDS = 5
TIMEOUT_RC = 124
START_FAILED_RC = 127
MILLISECONDS_PER_SECOND = 1000

_PROVIDERS = {}


class RegistryError(Exception):
    """A provider that breaks the rules of the registry."""


class RowSpec:
    """One row of a provider: what to run, how long it may take, what it needs and how its output is read."""

    def __init__(self, name, argv, timeout, check, needs=(), env=None):
        self.name, self.argv, self.timeout, self.check = name, list(argv), timeout, check
        self.needs, self.env = list(needs), dict(env or {})


class Provider:
    """A provider: a name, the layer it runs on, the requirement its rows serve, and a function that lists its rows
    for an environment."""

    def __init__(self, name, layer, requirement, rows_for):
        self.name, self.layer, self.requirement, self.rows_for = name, layer, requirement, rows_for


def register(provider):
    """Add a provider.  A name taken twice is refused here; a provider of the native layer whose rows go through a Linux
    launcher is refused by check_all, which the program runs for every command."""
    if provider.layer not in rows.LAYERS:
        raise RegistryError("provider %s: layer %r is not one of %s" % (provider.name, provider.layer, "/".join(rows.LAYERS)))
    if provider.name in _PROVIDERS:
        raise RegistryError("provider %s is registered twice" % provider.name)
    _PROVIDERS[provider.name] = provider
    return provider


def discover(directory):
    """Import every provider file of a directory, in name order.  A file that cannot be imported is an error that
    names the file: a provider that silently did not register would read as a requirement nobody tests."""
    try:
        names = sorted(os.listdir(directory))
    except OSError as exc:
        raise RegistryError("cannot read the provider directory %s: %s" % (directory, exc))
    for fname in names:
        if not fname.endswith(".py") or fname.startswith("_"):
            continue
        path = os.path.join(directory, fname)
        spec = importlib.util.spec_from_file_location("native_rows_provider_" + fname[:-3], path)
        module = importlib.util.module_from_spec(spec)
        try:
            spec.loader.exec_module(module)
        except Exception as exc:  # a broken provider file must name itself
            raise RegistryError("provider file %s: %s: %s" % (fname, type(exc).__name__, exc))
    return providers()


def providers():
    return [_PROVIDERS[k] for k in sorted(_PROVIDERS)]


def requirements():
    """Every native requirement the registered providers declare."""
    return sorted({p.requirement for p in providers()})


def rows_checked(provider, env):
    """The rows of a provider.  A native row that runs through a Linux launcher is refused, so a Linux run can
    never be written down with the native label."""
    out = provider.rows_for(env)
    if provider.layer == rows.LAYER_NATIVE:
        for spec in out:
            for word in spec.argv:
                if any(launcher in word for launcher in LINUX_LAUNCHERS):
                    raise RegistryError("native row %s runs through the Linux launcher %s" % (spec.name, word))
    return out


def check_all(env):
    """Check the rows of every registered provider (rows_checked): the program runs it for every command, so a native
    provider that goes through a Linux launcher is refused whatever the command."""
    for provider in providers():
        rows_checked(provider, env)


def which(env, name):
    """The first executable called name in the directories of NATIVE_ROWS_BIN, then PATH."""
    dirs = [d for d in env.get("NATIVE_ROWS_BIN", "").split(":") + env.get("PATH", "").split(":") if os.path.isabs(d)]
    for d in dirs:
        full = os.path.join(d, name)
        if os.path.isfile(full) and os.access(full, os.X_OK):
            return full
    return None


def linux_modules(listing):
    """The Linux-layer files, and the Linux-layer module records inside loaded files, of a kldstat -v listing.  The
    module records compiled into the kernel file itself (usb_linux, lkpi_iic ...) are not loaded files and are left
    alone; a record inside any other file is named with its file."""
    names, current = [], None
    for line in listing.splitlines():
        words = line.split()
        if len(words) >= 5 and words[0].isdigit() and words[1].isdigit() and words[2].startswith("0x"):
            current = words[4]
            name = current
        elif len(words) >= 2 and words[0].isdigit() and current is not None:
            name = "%s:%s" % (current, words[1])
        else:
            continue
        if current != KERNEL_FILE and LINUX_LAYER_RE.search(name.split(":")[-1]):
            names.append(name)
    return sorted(set(names))


def read_kld(env):
    """(modules, error): the Linux-layer modules loaded now, or why the listing could not be read."""
    argv = env.get(KLDSTAT_COMMAND_VAR, "kldstat -v").split()
    try:
        done = subprocess.run(argv, capture_output=True, text=True, errors="replace", timeout=KLDSTAT_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return [], "%s: %s" % (argv[0], exc)
    if done.returncode != 0 or not done.stdout.strip():
        return [], "%s exited %d and printed %s" % (argv[0], done.returncode, "nothing" if not done.stdout.strip() else "a listing")
    return linux_modules(done.stdout), None


def stop_group(proc):
    """Kill the process group of a row that passed its deadline and collect what it printed; a group that is already
    gone, or a descendant that keeps the pipe open, does not stop the run."""
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    try:
        out, _ = proc.communicate(timeout=KILL_GRACE_SECONDS)
    except subprocess.TimeoutExpired:
        out = "(output lost: a process of the row still holds the pipe)"
    return out or ""


def run_command(spec, env):
    """(rc, output): the row's command under its deadline; the whole process group is stopped at the deadline.  A
    program that cannot be started is rc 127 with the reason."""
    full = dict(env)
    full.update(spec.env)
    try:
        proc = subprocess.Popen(spec.argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                                env=full, start_new_session=True)
    except OSError as exc:
        return START_FAILED_RC, "cannot start %s: %s" % (spec.argv[0], exc)
    try:
        out, _ = proc.communicate(timeout=spec.timeout)
        return proc.returncode, out or ""
    except subprocess.TimeoutExpired:
        return TIMEOUT_RC, stop_group(proc) + "\n[stopped after %s s]" % spec.timeout


def available(env, need):
    """A need that is a path (it holds a /) is a file that exists and can run; a bare name is searched in
    NATIVE_ROWS_BIN and PATH only: the current directory is never searched."""
    if os.sep in need:
        return os.path.isfile(need) and (os.access(need, os.X_OK) or need.endswith(SCRIPT_SUFFIXES))
    return which(env, need) is not None


def run_row(provider, spec, env):
    """One row as a native-row/1 document.  A need that is missing is a skip that names it.  For a native row the
    Linux-layer modules are read before the program starts and after it ends: one loaded at either point makes the row
    a fail, whatever the program said.  A module loaded and unloaded again inside the row is not seen."""
    started = time.monotonic()

    def done(result, detail):
        return rows.make_row(spec.name, provider.layer, provider.name, provider.requirement, result, detail,
                             (time.monotonic() - started) * MILLISECONDS_PER_SECOND)

    missing = [n for n in spec.needs if not available(env, n)]
    if missing:
        return done(rows.RESULT_SKIP, "not available: %s (a program is searched in NATIVE_ROWS_BIN and PATH, a file "
                    "under NATIVE_ROWS_REPO, %s)" % (", ".join(missing), env.get("NATIVE_ROWS_REPO", "unset")))
    native = provider.layer == rows.LAYER_NATIVE
    before = []
    if native:
        before, err = read_kld(env)
        if err:
            return done(rows.RESULT_ERROR, "cannot read the loaded modules (%s): %s" % (KLDSTAT_COMMAND_VAR, err))
    rc, out = run_command(spec, env)
    result, detail = spec.check(rc, out)
    if native:
        after, err = read_kld(env)
        if err:
            return done(rows.RESULT_ERROR, "cannot read the loaded modules after the row (%s): %s" % (KLDSTAT_COMMAND_VAR, err))
        loaded = sorted({name.split(":")[0] for name in set(before) | set(after)})
        if loaded:
            return done(rows.RESULT_FAIL, "a Linux-layer module is loaded before or after a native row (%s); unload it "
                        "(kldunload) and run again; the program said: %s" % (", ".join(loaded), detail))
    return done(result, detail)


def exit_check(rc, out):
    """A row that passes when the program exits 0; the detail is the last line it printed."""
    tail = out.strip().splitlines()[-1] if out.strip() else "no output"
    if rc == 0:
        return rows.RESULT_PASS, tail
    return rows.RESULT_FAIL, "exit %d: %s" % (rc, tail)


def failed_lines(out):
    """The lines of a program's output that are FAIL or start with "FAIL ": the one rule of what a failed check looks
    like."""
    return [ln for ln in out.splitlines() if ln.strip() == "FAIL" or ln.startswith("FAIL ")]


def suite_check(rc, out):
    """The suite rule of scripts/run-suites.sh, without its tab clause: exit 0, no line that is or starts with FAIL, and at
    least one line that is ok or starts with "ok "."""
    lines = out.splitlines()
    failed = failed_lines(out)
    passed = [ln for ln in lines if ln.strip() == "ok" or ln.startswith("ok ")]
    if rc != 0 or failed:
        return rows.RESULT_FAIL, "exit %d, %d failed line(s)%s" % (rc, len(failed), (": " + failed[0]) if failed else "")
    if not passed:
        return rows.RESULT_FAIL, "exit 0 but no ok line: a suite that checked nothing is not a pass"
    return rows.RESULT_PASS, "%d ok line(s)" % len(passed)
