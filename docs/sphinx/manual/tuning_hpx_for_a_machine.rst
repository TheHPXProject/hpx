..
    Copyright (c) 2026 TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _hpx_tune:

==========================
Tuning |hpx| for a machine
==========================

Some of |hpx|'s settings depend on the machine more than on the application:
how long the shortest sleep of the operating system lasts, what it costs to
wake a sleeping thread, how the time a scheduler's idle worker threads poll
grows with the size of the pool, what a parallel region of an executor costs,
and how fast a core copies data. ``hpx_tune`` measures these properties on the
machine it runs on, derives the settings from them and writes them to an ini
file. An application started with that file (:option:`--hpx:config`) uses
the settings measured for the machine instead of |hpx|'s defaults.

The settings come in *areas*, each of which tunes one part of |hpx| and is
selected with an option of its own (``--idle``, :ref:`hpx_tune_idle`;
``--chunk``, :ref:`hpx_tune_chunk`; ``--memory``, :ref:`hpx_tune_memory`;
``--parcel``, :ref:`hpx_tune_parcel`). The
measurements and the rules are those of the ``tuning`` module
(:ref:`modules_tuning`); every setting comes from a rule over measurements,
and where a rule has nothing to go by, the file keeps |hpx|'s default and
says so.

.. note::

   ``hpx_tune`` is new. Its areas, options and the contents of its files may
   still change; the version of a file's format (``hpx.tuning.file_version``)
   goes up when a change makes older files unreadable, and the runtime warns
   about a file of another version.

.. _hpx_tune_building:

Building ``hpx_tune``
=====================

``hpx_tune`` is built with the |cmake| option ``HPX_WITH_TUNING_TOOL=ON``
(``OFF`` by default), independently of ``HPX_WITH_TOOLS``. It is installed
with the other executables of |hpx| (``bin``). With ``HPX_WITH_TESTS=ON`` and
``HPX_WITH_TESTS_UNIT=ON`` its tests are built as well
(``tests.unit.tools.tuners``).

.. code-block:: shell-session

   $ cmake -DHPX_WITH_TUNING_TOOL=ON ...
   $ cmake --build . --target hpx_tune

.. _hpx_tune_running:

Running ``hpx_tune``
====================

``hpx_tune`` is run once on the machine the settings are for, with the build
of |hpx| the applications use, and again after a change of the machine, its
operating system, the compiler or |hpx|. It starts child processes that run
the |hpx| runtime, so it measures best on an otherwise idle machine. A run may
take several minutes, more with more areas, schedulers and pool sizes.

.. code-block:: shell-session

   $ hpx_tune --output=hpx-tuned.ini
   $ ./my_application --hpx:config=hpx-tuned.ini

Without an area option every area of the build is tuned. |hpx| doesn't read
the file, ``hpx-tuned.ini`` by default, on its own: it is passed to an
application with :option:`--hpx:config`, or written to, or copied to, one of
the files |hpx| loads at startup (see :ref:`loading_ini_files`), for instance
``.hpx.ini`` in the directory the applications are started in, to make its
settings their defaults.

.. list-table:: The general options of ``hpx_tune``

   * * ``--<area>``
     * Tune this area (for instance ``--idle``); may be given for more than
       one area. Without one, every area of the build is tuned.
   * * ``--output``, ``-o``
     * The ini file to write, ``hpx-tuned.ini`` by default.
   * * ``--report``
     * Also write every area's measurements to this JSON file (with
       ``--check``: the results of the checks).
   * * ``--check``
     * Measure nothing, and check a written file instead (see
       :ref:`hpx_tune_check`). Not together with ``--output``.
   * * ``--repeats``, ``-r``
     * How many times each measurement is repeated, ``21`` by default.
   * * ``--verbose``, ``-v``
     * Print the measurements.
   * * ``--help``, ``-h``
     * Print the options, those of every area of the build included.

The options of an area are described with the area.

.. _hpx_tune_file:

The file of tuned settings
==========================

A file written by ``hpx_tune`` starts with comments: when and by which build of
|hpx| it was written, what it was measured on, and measurements that are no
settings. Then come:

* ``[hpx.tuning]`` with ``file_version``, the version of the file's format
  (see :ref:`ini_hpx_tuning`);
* ``[hpx.tuning.fingerprint]``, what the settings were measured on: the
  processor, the numbers of sockets, NUMA domains, cores and processing units,
  the operating system, the version and build of |hpx|, the compiler, the
  standard library, and the versions of the libraries |hpx| uses, together
  with the entries the areas add;
* the sections of the areas, with a comment above each setting that gives
  the rule and the measurements it comes from.

An area that looks a setting up in a more specific section first (for instance
the section of a pool size) writes the setting there only if it differs from
the more general section's: a setting changed in the general section, or on
the command line, then holds for the more specific cases as well. For
instance, a file of the idle area for two schedulers (shortened):

.. code-block:: ini

   [hpx.tuning]
   # the version of this file's format
   file_version = 2

   [hpx.tuning.fingerprint]
   # every entry is compared with the host at startup, unless its comment says otherwise
   # for information, not compared
   host_name = node001
   cpu_model = Intel(R) Xeon(R) w7-3565X
   cores = 32
   pus = 64
   os_name = Windows
   hpx_version = 2.1.0
   # compared with the host by hpx_tune --check only
   hpx_build_type = release
   compiler = Microsoft Visual C++ 19.44
   # compared only where the host has it too
   library_hwloc = V2.11.0
   # compared with the host by hpx_tune --check only
   idle_timer_resolution_us = 15625

   [hpx.idle_tuning.local-priority-fifo.none]
   # shortest sleep 15726.5 us, rounded up to whole milliseconds (a coarse timer), under a timer
   #   resolution of 15625.0 us
   max_idle_backoff_time = 16000
   # shortest sleep 15726.5 us is longer than the default longest step (1000 us), a coarse timer; wake
   #   cost 28.7 us (HPX's default)
   min_idle_backoff_time = 50
   # the same for every pool size measured; ...
   fast_idle_cap_time = 0

   [hpx.idle_tuning.local-priority-tuned-fifo.static]
   max_idle_backoff_time = 16000
   min_idle_backoff_time = 50
   fast_idle_cap_time = 0

The file is an ordinary configuration file of |hpx|, so its values can be
edited, and a value given on the command line takes precedence over it. A
setting in an area's section, though, is found before the plain setting: to
change it on the command line, give the entry of that section (for the idle
area see :ref:`ini_hpx_idle_tuning`).

At startup, locality 0 compares the file's fingerprint with the host it runs
on and prints a warning if they differ, or if the file's format is newer than
this version of |hpx| knows; the settings are used anyway (see
:ref:`ini_hpx_tuning`, where ``hpx.tuning.check_fingerprint=0`` turns the
check off).

.. _hpx_tune_check:

Checking a file
===============

``hpx_tune --check=<file>`` measures nothing. It prints the file's version,
and each selected area checks that |hpx| applications started with the file
do what it says, in child processes started with
``--hpx:config=<file>``. It then compares the file's fingerprint with this
host, the entries that the startup check leaves out included (the commit and
build type of |hpx|, the full version of the compiler, the areas' entries).
A difference of the fingerprint is reported, but doesn't make the check
fail: the exit code is ``0`` if every area's check holds, ``1`` otherwise.
With ``--report`` the results are also written to a JSON file.

.. code-block:: shell-session

   $ hpx_tune --check=hpx-tuned.ini
   file version: 1 (this HPX knows the versions up to 1)
   idle: local-priority-fifo.none, ...: max_idle_backoff_time 16000, the row for any size says 16000
   ...
   check of hpx-tuned.ini: OK

.. _hpx_tune_areas:

The areas
=========

The areas below are those of |hpx| itself. A module of another repository
built with |hpx| can add an area of its own with the CMake function
``hpx_add_tuner_area``: its sources register the area with
``HPX_TUNE_REGISTER_AREA`` (see ``tools/tuners/area.hpp``) and are compiled
into ``hpx_tune``, which offers it as any other area:

.. code-block:: cmake

   hpx_add_tuner_area(tensix SOURCES tensix_area.cpp HEADERS tensix_area.hpp)

.. _hpx_tune_idle:

The idle area (``--idle``)
--------------------------

The idle area tunes the settings of :ref:`thread_scheduler_idle_backoff`:

``hpx.max_idle_backoff_time``
    The longest backoff step of an idle worker thread: the default, or the
    shortest sleep of the operating system if that is longer (rounded up to
    whole milliseconds for a coarse timer).

``hpx.min_idle_backoff_time``
    The time an idle worker thread spins instead of sleeping: the shortest
    sleep, at least the cost of a wake up, at most the longest step; with a
    coarse timer the default.

``hpx.fast_idle_cap_time``
    The cap of the fast idle rounds. It is measured for each pool size in
    child processes that run a pool of that size in fast idle mode, and
    written only where a pool has a slower state, in which most worker threads
    stay awake and poll slowly; otherwise the default (no cap) is kept.

``hpx.scheduler_tuner.adaptive-spin.wake_cost``
    For the ``adaptive-spin`` tuner of the ``local-priority-tuned-fifo``
    scheduler only: the measured cost of a wake up, the price of a wake up in
    the tuner's cost model (see :ref:`ini_hpx_scheduler_tuner`). The tuner
    decides by the ratio of this price to ``spin_weight`` alone, the longest
    spin that pays against one wake up, so the price written is kept so that
    the ratio lies between 200 and 400 microseconds: with a shorter one a
    worker that has stopped spinning keeps sleeping through idle periods a
    spin would have ended, with a longer one idle worker threads keep
    spinning where sleeping would save the time. The reason in the file
    gives the measured cost. It goes into the section of that scheduler and
    tuner, where it takes precedence over ``hpx.scheduler_tuner.adaptive-spin.wake_cost``.

``hpx.scheduler_tuner.adaptive-spin.spin_weight``
    For the ``adaptive-spin`` tuner only, as ``wake_cost``: the price of a
    microsecond of spinning against one of a wake up. The area times a fixed
    compute kernel on the first core with nothing else running, and with
    threads spinning as idle worker threads spin on one neighbouring core and
    on all other cores (where |hpx| places its worker threads, one per core);
    the weight is the larger slowdown that a one-sided rank test tells from
    the kernel's own variation (p below 0.05), at least ``0.1``. The kernel's
    SMT sibling is measured too and reported, not counted. Measured only when
    a configuration names ``adaptive-spin`` (a few seconds).

How the settings follow from the measurements is described in
:ref:`modules_tuning_rules`. The settings are written into
``hpx.idle_tuning`` (:ref:`ini_hpx_idle_tuning`), one section for each
scheduler and tuner for pools of any size. The cap goes into that section
where the pool sizes measured agree on it, otherwise into a section for each
pool size that holds only the cap. The area adds the resolution of the
system timer during the measurements to the fingerprint
(``idle_timer_resolution_us``, for information; it changes with the other
processes on Windows).

.. list-table:: The options of the idle area

   * * ``--configuration``, ``-c``
     * A scheduler and its tuner as ``<scheduler>[:<tuner>]``, named as
       :option:`--hpx:queuing` and ``hpx.scheduler_tuner`` name them; may be
       given more than once. The default is ``local-priority-fifo``. Only
       ``local-priority-tuned-fifo`` has a tuner; without one it gets the
       tuner the runtime gives it (``HPX_SCHEDULER_TUNER``, else
       ``static``), so that its section is the one its pools read. A tuner
       for another scheduler, or ``none`` for ``local-priority-tuned-fifo``,
       is an error.
   * * ``--pool-size``, ``-p``
     * A pool size in worker threads to measure the cap for; may be given
       more than once. The default is the number of cores of the machine, and
       on a machine with more than one NUMA domain or socket also that of its
       first NUMA domain and its first socket.
   * * ``--idle-runs``
     * The child processes per scheduler and pool size that measure the cap
       (``5`` by default); the one with the shortest runs of fast idle rounds
       gives it. ``0`` measures no cap.
   * * ``--idle-uncapped-runs``
     * The child processes per scheduler and pool size run without a cap, to
       see whether the pool has a slower state (``2`` by default). ``0``
       writes the cap without that check.

The check of the idle area starts, for each scheduler and tuner of the file, a
child process with two pools, one of a pool size that has a section of its own
in the file (if there is one) and one of a size that has none. Each pool's
settings have to be those of the section the runtime takes for it. Rows no
built-in tuner reads, such as ``none`` under ``local-priority-tuned-fifo`` or a
tuner under another scheduler, are reported as not checked.

.. _hpx_tune_chunk:

The chunk area (``--chunk``)
----------------------------

The chunk area tunes how ``task_size_chunk_size`` (see :ref:`task_sizes`)
chunks the loops of each executor of |hpx|: the minimal run time of a chunk,
and what running a loop on more cores costs. Both depend on how the executor
starts its chunks and on the number of its worker threads. The area times a
parallel loop with a trivial body and one chunk per index (``for_loop``) on
each executor, for several numbers of indices, in child processes that run a
pool of each pool size, and fits a loop's time as the cost of its region plus
a cost per chunk. The executors are ``parallel_executor``,
``fork_join_executor`` and ``suspending_fork_join_executor``, named as
``hpx.task_size_chunk_size`` names them (``parallel``, ``fork_join``,
``suspending_fork_join``); ``shared_suspending_fork_join_executor`` uses the
values of ``suspending_fork_join``. For each executor and pool size the area
writes:

``hpx.task_size_chunk_size.<executor>.min_chunk_time_us``
    The minimal run time of a chunk. ``parallel_executor`` keeps |hpx|'s
    default, and an executor whose region and chunks cost less gets a shorter
    one, in proportion to that cost. It is never shorter than what moving a
    loop from one core to two costs on the executor, so that a loop runs on
    two cores only where that pays.

``hpx.task_size_chunk_size.<executor>.start_cost_ns``
    The cost of starting the cores of a loop: twice the cost of a region on
    two worker threads. A loop that takes less than that on one core runs on
    the calling thread.

``hpx.task_size_chunk_size.<executor>.core_cost_ns``
    What each further worker thread adds to a region, from the costs of a
    region on two worker threads and on the whole pool. With it,
    ``task_size_chunk_size`` runs a loop on as many cores as the square root
    of its run time on one core over this cost. It is written only if it is
    above zero.

    The suspending fork-join executors have defaults of their own for this
    cost and the start cost, which any entry of theirs turns off (see
    :ref:`ini_hpx_task_size_chunk_size`). Where the area doesn't measure one
    of them for these executors, it writes their default in their section
    for all pool sizes, so that the file doesn't leave them with the global
    costs.

``hpx.task_size_chunk_size.<executor>.continuation_cost_ns``
    What a task that waits for another one costs: the time from the other
    task finishing to this one running, on a worker that is idle until then.
    The area times chains of tasks with a trivial body, each a continuation
    of the one before it on the executor (``future::then``), so that only
    one task is ready at any time, and fits a chain's time as a
    fixed cost plus a cost per task, the value written. Algorithms that run
    such chains get it from ``get_chunking_costs`` (``continuation_cost``).
    It is written for each executor, and only if it is above zero. Without it, an executor gets |hpx|'s default, measured on Linux.

How the settings follow from the region times is described in
:ref:`modules_tuning_chunk`. The settings are written into
``hpx.task_size_chunk_size`` (:ref:`ini_hpx_task_size_chunk_size`): into
``hpx.task_size_chunk_size.<executor>.<pool size>`` for each pool size
measured, and into ``hpx.task_size_chunk_size.<executor>`` with the values of
the largest pool size, for the pool sizes that weren't measured. A pool size's
section holds only the settings that differ from those of its executor's
section, and an executor's section only those that differ from |hpx|'s
defaults; ``parallel_executor``'s minimal run time is the default, so it isn't
written. The area adds nothing to the fingerprint.

The settings take effect for the loops that ``task_size_chunk_size`` chunks
and whose body has a task size (see :ref:`task_sizes`). Without
``HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS=ON`` these are only the loops that
pass ``task_size_chunk_size`` explicitly; the file's comments say which of
the two the build of |hpx| does.

.. list-table:: The options of the chunk area

   * * ``--chunk-pool-size``
     * A pool size in worker threads, one per core, to time the regions for;
       may be given more than once. The default is half a NUMA domain and the
       whole domains of the machine: a NUMA domain, a socket and the machine.
   * * ``--chunk-rule``
     * How the minimal run time of a chunk follows from the region times:
       ``fitted`` (the default) from the fitted cost of a region and of a
       chunk, or ``ratio`` from the times of a loop with as many indices as
       worker threads.
   * * ``--chunk-regions``
     * The loops timed together for one sample, ``2000`` by default.
   * * ``--chunk-chains``
     * The chains of continuations timed together for one sample, ``50`` by
       default.
   * * ``--chunk-runs``
     * The child processes that time the regions of each pool size, one after
       the other (``3`` by default); the median of their times is used.

The check of the chunk area starts, for each pool size that has a section of
its own in the file (else for the default pool sizes), a child process with a
pool of that size. Each executor's minimal run time
(``hpx::execution::experimental::get_chunking_costs``) has to be the one of
the section the runtime takes for it, ``task_size_chunk_size`` has to chunk a
loop by it and run it on the cores the executor's costs give it (one core for a
loop shorter than the cost of starting the cores, the square root of the loop's
time over the cost of a core with such a cost, else the cores that get chunks of
the minimal run time), and the executor's costs of a core, of starting the
cores and of a continuation have to be those of the file.

.. _hpx_tune_memory:

The memory area (``--memory``)
------------------------------

The memory area tunes the rates from which ``task_size_chunk_size`` derives
the run time of an iteration that moves data (see :ref:`task_sizes`). It
times a copy of half of a footprint to the other half, and a change of the
whole footprint in place (each element read, incremented and written back),
on one core of an otherwise idle machine, for a footprint in each level of
the caches (half of
the level, at most four times the level below) and one in memory (four times
the largest cache), in child processes with one worker thread on the first
processing unit, whose caches |hpx| takes. It writes:

``hpx.task_size_chunk_size.copy_bytes_per_ns_l<level>``
    The rate of the shared last level: the last cache level up to L3 above
    the first processing unit, if more than one core shares it.
    ``task_size_chunk_size`` takes it for a loop whose whole footprint fits
    that level or, if less than half of the cores the worker threads run on
    share it, the largest cache a core has to itself. The rates of the levels
    a core has to itself are timed too, but only written as comments and into
    the report, since ``task_size_chunk_size`` doesn't use them. Without a
    shared level, no level's rate is written.

``hpx.task_size_chunk_size.copy_bytes_per_ns_memory``
    The rate of memory, for a loop that doesn't take the rate of the shared
    level.

``hpx.task_size_chunk_size.copy_bytes_per_ns``
    The rate of memory as well, the rate of all data where the two entries
    above are missing.

``hpx.task_size_chunk_size.in_place_bytes_per_ns_l<level>`` and ``_memory``
    The rates at which a core changes data in place, in the shared last level
    and in memory, counted as for a copy (half of the bytes read and
    written), for loops that write the elements they read. Such a loop skips
    the read for ownership of a separate output, so in a shared cache and in
    memory it is faster than a copy of the same footprint.

A rate is the median of the child processes' rates, in whole bytes per
nanosecond, from 1 up to 4096. The settings are written into
``hpx.task_size_chunk_size`` (:ref:`ini_hpx_task_size_chunk_size`). The area
adds the size of each cache level up to L3 (``memory_cache_l<level>``) and
the size of a cache line (``memory_line_size``) to the fingerprint, compared
by ``hpx_tune --check`` only.

.. list-table:: The options of the memory area

   * * ``--memory-runs``
     * The child processes that time the copies and the changes in place,
       one after the other (``3``
       by default); the median of their rates is used.

The check of the memory area starts a child process with the file and one
worker thread on the first processing unit, which reads back the rate
``task_size_chunk_size`` uses for footprints of one byte, of the shared
level's size and of one byte more, and for one beyond any cache. Each rate has
to be the one of the file: the shared level's for a footprint that fits it,
otherwise that of memory, each else ``copy_bytes_per_ns``. The file's rates of
the other cache levels are reported as not used.

.. _hpx_tune_parcel:

The parcel area (``--parcel``)
------------------------------

The parcel area tunes whether the device conduit
(``hpx.parcel.device_conduit``, see :ref:`ini_hpx_parcel`) moves the large
chunks of host memory of the TCP and MPI parcelports, and from which size on.
It exists where |hpx| is built with networking. For each parcelport compiled
in, it measures round trips of host data between two localities, through the
parcelport alone and with the conduit moving the host chunks, each in a child
of two localities started with ``hpxrun.py``:

``hpx.parcel.<parcelport>.conduit_host_chunks``
    Whether the conduit moves the parcelport's host chunks: ``1`` if the
    conduit is faster from some size on, up to the largest size measured,
    ``0`` if it isn't faster at the largest size.

``hpx.parcel.conduit_host_threshold``
    The smallest host chunk the conduit moves: the largest of the sizes from
    which it is faster for the parcelports that get ``1``, at least the
    zero-copy threshold.

How the settings follow from the measurements is described in
:ref:`modules_parcel_tuning_rules`. A rule whose measurements are missing,
wrong, or didn't go through the conduit writes nothing, and |hpx|'s default
stays. The fastest configuration at each size is reported in the comments of
the file only: choosing the parcelport is left to the user.

The settings are measured for destinations on the same node and on other
nodes (``--placement``), which |hpx| looks up in
``hpx.parcel.<parcelport>.same_node``, ``hpx.parcel.<parcelport>.other_nodes``,
``hpx.parcel.same_node`` and ``hpx.parcel.other_nodes`` before the plain
settings. Where a setting has a value for both, the value for other nodes goes
into the plain setting, and the value for the same node into the section for
the same node only if it differs. Where only one destination class has a value
(the other wasn't measured, or its rule wrote nothing), the value goes into
the section of that class, and only if it differs from |hpx|'s default: the
other class keeps the default. For instance, a file of the parcel area in which
the conduit is faster for TCP between nodes only (shortened):

.. code-block:: ini

   [hpx.parcel.other_nodes]
   # the size from which the conduit is faster, tcp 524288
   conduit_host_threshold = 524288

   [hpx.parcel.tcp]
   # the conduit is faster from 512 KiB on, up to 64 MiB
   conduit_host_chunks = 1

   [hpx.parcel.tcp.same_node]
   # the conduit isn't faster at the largest size
   conduit_host_chunks = 0

   [hpx.parcel.mpi]
   # the conduit isn't faster at the largest size
   conduit_host_chunks = 0

The area adds to the fingerprint the parcelports and device conduits of the
build (``parcel_parcelports``, ``parcel_conduits``), the network adapters of
the node (``parcel_network``), and for the two-node placement the entries of
the other node that differ from this host's (``parcel_peer_<key>``); they are
compared by ``hpx_tune --check`` only. ``parcel_measured``, what was measured
by placement and parcelport, is for information.

.. list-table:: The options of the parcel area

   * * ``--parcel-configurations``
     * A parcelport to measure, ``tcp`` or ``mpi``; may be given more than
       once. The default is the parcelports compiled in.
   * * ``--placement``
     * ``same-node``, ``same-domain``, ``cross-domain`` or ``two-nodes``; may
       be given more than once. ``same-node`` measures every layout of the
       two localities on this node that the topology allows (both in the
       first NUMA domain, or one in each of the first two); the layouts
       place the localities on cores of the whole node, so inside a Slurm
       allocation the job and the step of the tool need all of the node's
       processing units. ``two-nodes`` needs a Slurm allocation of two
       nodes, a run wrapper that places the localities on two nodes
       (``--runwrapper``) or ``--launcher``; a child whose localities ran on
       the same node is rejected, and so is one with a locality that reports
       no host name (it can't be told apart). The default is ``same-node``, and
       ``two-nodes`` too inside a Slurm allocation of at least two nodes.
   * * ``--sizes``
     * The transfer sizes as ``<from>:<to>``, in bytes or with the suffixes
       ``K`` and ``M``: the powers of 2 between them (``1K:64M`` by default).
   * * ``--rounds``
     * The measured round trips per size and direction (``50`` by default).
   * * ``--passes``
     * How many times every configuration is measured, in a new random order
       each time (``3`` by default). At each size the rules use the median
       of the passes that agree within 10%, if they are a majority, and leave
       the size out otherwise.
   * * ``--seed``
     * The seed of the random order of the children (random by default; it is
       written into the comments of the file).
   * * ``--child-threads``
     * The worker threads per locality of a child (``4`` by default).
   * * ``--child-timeout``
     * The seconds after which a child and everything it started is stopped
       (``600`` by default, ``0`` for never). On POSIX systems the child's
       process group gets ``SIGTERM``, and ``SIGKILL`` if anything of it
       still runs 10 seconds later, or as soon as the child's output has
       ended and the child has exited; the child's output is then taken as
       it is, even if a process that left the group still holds it open or
       writes to it. The group is in the background of the tool's terminal:
       a child reads ``/dev/null`` instead of the terminal and ignores
       ``SIGTTOU``, so that reading or writing the terminal doesn't stop it
       (``--child-timeout 0`` keeps the child in the tool's group, with the
       tool's standard input). On Windows the job object the child runs in
       is terminated, which ends everything the child started at once (a
       child that can't be put into a job object, for instance because the
       tool runs in a job that forbids it, fails); the tool then takes what
       is in the pipe with a few more reads and the child's output as it is,
       also if a process outside the job still holds the pipe open and more
       output is still coming. What a child leaves running in its group or
       job when it exits is stopped as well, so that it doesn't overlap the
       next child.
   * * ``--hpxrun``
     * The ``hpxrun.py`` that starts the localities of a child. The default
       is the one of the build tree or of the installation.
   * * ``--runwrapper``
     * ``hpxrun.py``'s run wrapper: ``none`` (the processes on this node),
       ``srun`` or ``mpi``. The default is ``none`` for TCP on one node and
       ``srun`` otherwise inside a Slurm allocation, and ``none`` for TCP and
       ``mpi`` for MPI outside one.
   * * ``--wrapper-args-same-node``, ``--wrapper-args-two-nodes``
     * The arguments of ``srun`` for a child on one node and on two nodes;
       ``{threads}`` stands for ``--child-threads``, ``{cpus}`` for the
       larger of ``--child-threads`` and half the processing units of the
       node.
   * * ``--launcher``
     * Instead of ``hpxrun.py``: how to start a child of two localities,
       ``{}`` standing for its command line, ``{nodes}`` for the number of
       nodes, ``{threads}`` and ``{cpus}`` as above.
   * * ``--progress``
     * Print a line for every size a child has measured, while it runs.

The check of the parcel area starts, for each parcelport and placement, a
child of two localities with the file. It reports the settings its runtime
took and moves data of sizes below, at and above the threshold of the
placement's destination class (at most 64 MiB); the file holds if the data
goes through the device conduit where the settings say so and nowhere else, in
each direction. A check that can't move data on both sides of the threshold
fails. A file that turns host chunks through the conduit on, where this
build of |hpx| can't move them, fails the check.

.. _iteration_factors_file:

Iteration factors for a machine
===============================

|hpx| predicts what an iteration of a parallel algorithm on builtin types
costs from the bytes it reads and writes, the rate at which a core copies data
and a factor of the algorithm's loop. The factors are constants, so that they
cost nothing at runtime, and |hpx|'s own are a compromise between several
x86-64 and Arm cores. If the code runs on one kind of machine only, |hpx| can
be built with factors measured there. They aren't part of the file
``hpx_tune`` writes:

#. Build the benchmark ``task_size_single_loop_test`` with |hpx|'s own
   factors, in the configuration the applications will use
   (``HPX_WITH_TESTS_BENCHMARKS=ON``), and run it on the machine, at least
   four times for each executor the loops will run on, best on several
   nodes. A single run often shows gains that the next one doesn't have:

   .. code-block:: shell-session

      $ task_size_single_loop_test --rates --loops=all \
            --executor=shared_suspending_fork_join > sfj1.csv
      $ task_size_single_loop_test --rates --loops=all \
            --executor=parallel > parallel1.csv

#. Write the factors that make the loops faster to a file:

   .. code-block:: shell-session

      $ tools/iteration_factors.py --write=my_machine.cmake \
            my_machine=sfj1.csv my_machine=sfj2.csv ... \
            my_machine=parallel1.csv my_machine=parallel2.csv ...

   A factor for which the loops gain less than 3 percent (``--min-gain``), or
   on which fewer than three of four runs agree, stays as it is.

#. Configure |hpx| with ``HPX_WITH_ITERATION_FACTORS_FILE=my_machine.cmake``.

The file is a CMake script that can be edited and kept with the
configurations of a machine, for cross-compiling as well. Factors it doesn't
have keep |hpx|'s value. The configuration fails for a name |hpx| doesn't know
and for factors measured with another built-in copy rate than |hpx|'s. The
factors are installed with |hpx|'s headers, so that applications are compiled
with the same ones.

Measure again after changing the compiler or updating |hpx|: a factor belongs
to the loop the compiler made of an algorithm. A build with datapar kernels
measures the factors of the kernels (named ``..._kernel``), one without them
those of the element-wise loops.
