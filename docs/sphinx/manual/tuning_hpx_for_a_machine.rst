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
wake a sleeping thread, and how the time a scheduler's idle worker threads poll
grows with the size of the pool. ``hpx_tune`` measures these properties on the
machine it runs on, derives the settings from them and writes them to an ini
file. An application started with that file (:option:`--hpx:config`) uses
the settings measured for the machine instead of |hpx|'s defaults.

The settings come in *areas*, each of which tunes one part of |hpx| and is
selected with an option of its own (``--idle``, :ref:`hpx_tune_idle`;
``--parcel``, :ref:`hpx_tune_parcel`). The
measurements and the rules are those of the ``tuning`` module
(:ref:`modules_tuning`); every setting comes from a rule over measurements,
and where a rule has nothing to go by, the file keeps |hpx|'s default and
says so.

.. note::

   ``hpx_tune`` is new. Its areas, options and the contents of its files may
   still change; the version of a file's format (``hpx.tuning.file_version``)
   stays ``1`` until they have settled.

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
   file_version = 1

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
       given more than once. The default is ``local-priority-fifo``.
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
settings have to be those of the section the runtime takes for it.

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
       the same node is rejected. The default is ``same-node``, and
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
     * The seconds after which a child is stopped (``600`` by default, ``0``
       for never), with the ``timeout`` command. Where it doesn't exist (and
       on Windows) the children run without a time limit.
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
