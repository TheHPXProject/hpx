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
selected with an option of its own (``--idle``, :ref:`hpx_tune_idle`). The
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
