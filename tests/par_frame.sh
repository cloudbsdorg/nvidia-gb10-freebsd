# shellcheck shell=sh
# shellcheck shell=sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# par_frame.sh - what the suites that build test programs from the sources of a
# library share: the objects of the library made once for each set of flags, and
# jobs that run beside each other.  Sourced, not run, by libcuda_test.sh and
# libcudart_test.sh, after W (the scratch directory of the run), HERE (the
# directory of the suite), PAR_LIB_SRCS (the sources of the library, with their
# paths) and PAR_SKIP_DIR (the directory of the tests) are set.
#
# library, so that it reaches the counts of the calls: the same sources are
# needed for each program and each mutant.  The compiler cc_cache.sh, put in
# needed for each program and each mutant.  The compiler cc_cache.sh, put in
# front of PATH, puts an object in their place: the object of a source of the
# library depends on the flags of the compile (the include directories by the
# content of their headers), on the content of the source and on the headers
# that sit next to it, and is made once, in a directory of this run.  A mutant
# that changes one file makes one object; the others are the ones every program
# uses.  A command with no source of the library, or with -c, -E or -S, is the
# compiler as it was.
#   PAR_JOBS_REQUEST (the suite sets it from its own variable, LIBCUDA_TEST_JOBS
#   or LIBCUDART_TEST_JOBS) is how many compiles and tests run at the same
#   time: the default is the number named below, never more than the machine
#   has CPUs, and fewer when the load is high.
JOBS_DEFAULT=8
LOAD_LIMIT=32
JOBS=${PAR_JOBS_REQUEST:-$JOBS_DEFAULT}
case $JOBS in ''|*[!0-9]*|0) JOBS=$JOBS_DEFAULT ;; esac
_ncpu=`sysctl -n hw.ncpu 2>/dev/null` || _ncpu=1
[ "$JOBS" -le "$_ncpu" ] || JOBS=$_ncpu
_load=`sysctl -n vm.loadavg 2>/dev/null | awk '{ printf "%d", $2 }'`
if [ -n "$_load" ] && [ "$((LOAD_LIMIT - _load - 1))" -lt "$JOBS" ]; then
	JOBS=$((LOAD_LIMIT - _load - 1))
	[ "$JOBS" -ge 1 ] || JOBS=1
fi
# The directory of the objects is private to the run (in its scratch directory,
# removed at its end) unless CC_CACHE_SHARED_DIR names another place, which
# suites of later runs, or of other runs at the same time, use too.  A named
# directory is kept to CC_CACHE_MAX_MB megabytes (default CACHE_MAX_MB_DEFAULT):
# when a run starts and when it ends, the objects that were used longest ago are
# removed until the size is below the limit, and what a killed compile left
# behind is removed when it is old (cc_cache.sh holds the limits of age).  An
# object younger than a few minutes is never removed, and a run takes a hard link to the
# objects it uses, so that two suites on one directory never lose an object
# under a running link.
CACHE_MAX_MB_DEFAULT=2048
cc_cache_prune() {	# cc_cache_prune DIR MAX_MB (the work is cc_cache.sh's)
	CC_CACHE_DIR=$1 sh "$HERE/cc_cache.sh" --cc-cache-prune "$2"
}
cc_cache_finish() {	# the end of the run: a directory that was named is kept to its limit
	[ -z "$CC_CACHE_SHARED_DIR" ] || cc_cache_prune "$CC_CACHE_DIR" "$CC_CACHE_MAX_MB"
}
CC_CACHE_REAL=`command -v cc`
if [ -n "${CC_CACHE_SHARED_DIR:-}" ]; then
	CC_CACHE_DIR=$CC_CACHE_SHARED_DIR
	CC_CACHE_MAX_MB=${CC_CACHE_MAX_MB:-$CACHE_MAX_MB_DEFAULT}
	case $CC_CACHE_MAX_MB in ''|*[!0-9]*|0) CC_CACHE_MAX_MB=$CACHE_MAX_MB_DEFAULT ;; esac
else
	CC_CACHE_DIR=$W/objcache
fi
CC_CACHE_NAMES=" "
for _f in $PAR_LIB_SRCS; do CC_CACHE_NAMES="$CC_CACHE_NAMES$(basename "$_f") "; done
CC_CACHE_SKIP=$PAR_SKIP_DIR
CC_CACHE_FANOUT=$JOBS
export CC_CACHE_REAL CC_CACHE_DIR CC_CACHE_NAMES CC_CACHE_SKIP CC_CACHE_FANOUT
mkdir -p "$CC_CACHE_DIR" "$W/ccwrap" &&
    cp "$HERE/cc_cache.sh" "$W/ccwrap/cc" && chmod 755 "$W/ccwrap/cc" || exit 99
[ -z "${CC_CACHE_SHARED_DIR:-}" ] || cc_cache_prune "$CC_CACHE_DIR" "$CC_CACHE_MAX_MB"
PATH="$W/ccwrap:$PATH"
export PATH


# ---- jobs: units that do not depend on each other run beside each other -----
# job NAME COMMAND [ARG ...] starts the command in the background, in a process
# group of its own, with its own counts (the ok, FAIL and skip lines of the
# command are counted in the job), and the main program goes on.  The output is
# put together in the order of the start, as if the units ran one after the
# other: the main program writes the stretch between two jobs to a file, the
# job writes its own, and a printer process, which holds the terminal, prints the
# stretches and the jobs in the order of the list, as far as the first of them
# has ended (a stretch that is still written is printed as it grows).  So the
# output of the suite is the output of a run one after the other and two runs
# can be compared line by line.  The counts of the jobs are added at jobs_flush,
# which the main program calls before it prints its summary.  A job that dies
# (killed, or an exit of its own) is a FAIL line, in its place.  At most $JOBS
# run at a time.  The main program holds no descriptor for the terminal, only
# the printer does, so that a program the suite starts sees the descriptors it
# always saw.
JOBDIR=$W/jobs
mkdir -p "$JOBDIR"
JOB_SEQ=0
SEG_N=0
JOB_ORDER=	# the jobs that were started: n:pid:name
JOB_PRINTER=	# the pid of the printer, empty before the first job
job_printer() {	# the printer: runs with the terminal as its output
	_pi=1 _po=0
	while :; do
		_pitem=`sed -n "${_pi}p" "$JOBDIR/order"`
		if [ -z "$_pitem" ]; then
			[ -f "$JOBDIR/closed" ] && return 0
			sleep 0.2
			continue
		fi
		_pn=${_pitem#?:}
		case $_pitem in
		S:*)
			_pf=$JOBDIR/seg.$_pn
			_pnext=`sed -n "$((_pi + 1))p" "$JOBDIR/order"`
			_pclosed=0
			if [ -n "$_pnext" ] || [ -f "$JOBDIR/closed" ]; then _pclosed=1; fi
			_psz=`wc -c <"$_pf"`
			if [ "$_psz" -gt "$_po" ]; then
				tail -c +$((_po + 1)) "$_pf" | head -c $((_psz - _po))
				_po=$_psz
			fi
			if [ "$_pclosed" -eq 1 ]; then
				# whatever was written between the size and the close
				_psz=`wc -c <"$_pf"`
				[ "$_psz" -le "$_po" ] || tail -c +$((_po + 1)) "$_pf"
				rm -f "$_pf"
				_pi=$((_pi + 1)) _po=0
			else
				sleep 0.2
			fi ;;
		J:*)
			if [ -f "$JOBDIR/$_pn.end" ]; then
				cat "$JOBDIR/$_pn.out"
				_pi=$((_pi + 1))
			else
				sleep 0.2
			fi ;;
		esac
	done
}
job_ended() {	# job_ended N: the job has ended
	[ -f "$JOBDIR/$1.end" ]
}
job_active() {	# the number of jobs that run now
	_ja=0
	for _je in $JOB_ORDER; do
		job_ended "${_je%%:*}" || _ja=$((_ja + 1))
	done
	echo "$_ja"
}
job() {	# job NAME COMMAND [ARG ...]
	_jnew=`printf '%s' "$1" | tr ' :' '__'`
	shift
	while [ "`job_active`" -ge "$JOBS" ]; do
		for _je in $JOB_ORDER; do
			job_ended "${_je%%:*}" && continue
			_jq=${_je#*:}
			wait "${_jq%%:*}" 2>/dev/null
			break
		done
	done
	JOB_SEQ=$((JOB_SEQ + 1))
	_jn=$JOB_SEQ
	if [ -z "$JOB_PRINTER" ]; then
		# the first job: the printer takes the terminal, the main program moves to a file
		: >"$JOBDIR/order"
		job_printer &
		JOB_PRINTER=$!
		SEG_N=$((SEG_N + 1))
		: >"$JOBDIR/seg.$SEG_N"
		echo "S:$SEG_N" >>"$JOBDIR/order"
		exec >"$JOBDIR/seg.$SEG_N" 2>&1
		_jq=$SEG_N
	fi
	set -m
	(
		CC_CACHE_FANOUT=1
		export CC_CACHE_FANOUT
		JOBTAG=$_jn
		PASS=0
		FAIL=0
		SKIP=0
		_jfinish() {
			if [ ! -f "$JOBDIR/$JOBTAG.cnt" ]; then
				printf 'FAIL job %s died before it finished\n' "$_jnew"
				echo "0 1 0" >"$JOBDIR/$JOBTAG.cnt"
			fi
			touch "$JOBDIR/$JOBTAG.end"
		}
		trap _jfinish EXIT
		"$@"
		printf '%d %d %d\n' "$PASS" "$FAIL" "$SKIP" >"$JOBDIR/$JOBTAG.cnt.tmp" &&
		    mv "$JOBDIR/$JOBTAG.cnt.tmp" "$JOBDIR/$JOBTAG.cnt"
	) >"$JOBDIR/$_jn.out" 2>&1 &
	_jpid=$!
	set +m
	JOB_ORDER="$JOB_ORDER $_jn:$_jpid:$_jnew"
	# the job comes next in the output, and a new stretch of the main program after it
	SEG_N=$((SEG_N + 1))
	: >"$JOBDIR/seg.$SEG_N"
	printf 'J:%d\nS:%d\n' "$_jn" "$SEG_N" >>"$JOBDIR/order"
	exec >"$JOBDIR/seg.$SEG_N" 2>&1
}
job_wait_last() {	# wait for the job that was started last (its pid is the last of the list)
	for _je in $JOB_ORDER; do _jlast=${_je#*:}; done
	[ -z "${_jlast:-}" ] || wait "${_jlast%%:*}" 2>/dev/null
	return 0
}
jobs_flush_main() { :; }
jobs_flush() {	# wait for every job and add its counts
	[ -z "$JOBTAG" ] || return 0
	for _je in $JOB_ORDER; do
		_jn=${_je%%:*}
		_jq=${_je#*:}
		_jp=${_jq%%:*}
		wait "$_jp" 2>/dev/null
		if ! job_ended "$_jn"; then
			# killed: it could not say so itself
			printf 'FAIL job %s died before it finished\n' "${_jq#*:}" >>"$JOBDIR/$_jn.out"
			[ -f "$JOBDIR/$_jn.cnt" ] || echo "0 1 0" >"$JOBDIR/$_jn.cnt"
			touch "$JOBDIR/$_jn.end"
		fi
		read -r _jpass _jfail _jskip <"$JOBDIR/$_jn.cnt"
		PASS=$((PASS + _jpass))
		FAIL=$((FAIL + _jfail))
		SKIP=$((SKIP + _jskip))
	done
	JOB_ORDER=
}
jobs_close() {	# the end of the main program: the printer prints what is left and ends
	[ -z "$JOBTAG" ] || return 0
	[ -n "$JOB_PRINTER" ] || return 0
	touch "$JOBDIR/closed"
	wait "$JOB_PRINTER" 2>/dev/null
	JOB_PRINTER=
}
jobs_kill() {	# the end of the run, or an interrupt: no job is left behind
	[ -z "$JOBTAG" ] || return 0
	# first the request to end (what a job holds is then removed by its own traps), then the end
	if [ -n "$JOB_ORDER" ]; then
		for _je in $JOB_ORDER; do
			_jq=${_je#*:}
			kill -TERM -- "-${_jq%%:*}" 2>/dev/null
		done
		sleep 1
	fi
	for _je in $JOB_ORDER; do
		_jq=${_je#*:}
		kill -KILL -- "-${_jq%%:*}" 2>/dev/null
	done
	for _je in $JOB_ORDER; do
		job_ended "${_je%%:*}" || touch "$JOBDIR/${_je%%:*}.end"
	done
	JOB_ORDER=
	jobs_close
	cc_cache_finish
}
