..
    Copyright (C) 2007-2026 Hartmut Kaiser
    Copyright (C) 2011-2012 Bryce Adelstein-Lelbach

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _launching_and_configuring:

============================================
Launching and configuring |hpx| applications
============================================

.. _configuration:

Configuring |hpx| applications
==============================

All |hpx| applications can be configured using special command line options
and/or using special configuration files. This section describes the available
options, the configuration file format, and the algorithm used to locate
possible predefined configuration files. Additionally, this section describes the
defaults assumed if no external configuration information is supplied.

During startup any |hpx| application applies a predefined search pattern to
locate one or more configuration files. All found files will be read and merged
in the sequence they are found into one single internal database holding all
configuration properties. This database is used during the execution of the
application to configure different aspects of the runtime system.

In addition to the ini files, any application can supply its own configuration
files, which will be merged with the configuration database as well. Moreover,
the user can specify additional configuration parameters on the command line
when executing an application. The |hpx| runtime system will merge all command
line configuration options (see the description of the :option:`--hpx:ini`,
:option:`--hpx:config`, and :option:`--hpx:app-config` command line options).

.. _ini_format:

The |hpx| ini file format
-------------------------

All |hpx| applications can be configured using a special file format that is
similar to the well-known |ini_file_format|_. This is a structured text format
that allows users to group key/value pairs (properties) into sections. The basic element
contained in an ini file is the property. Every property has a name and a
value, delimited by an equal sign ``'='``. The name appears to the left of the
equal sign:

.. code-block:: ini

   name=value

The value may contain equal signs as only the first ``'='`` character
is interpreted as the delimiter between ``name`` and ``value``. Whitespace before
the name, after the value and immediately before and after the delimiting equal
sign is ignored. Whitespace inside the value is retained.

Properties may be grouped into arbitrarily named sections. The section name
appears on a line by itself, in square brackets. All properties after the section
declaration are associated with that section. There is no explicit "end of section"
delimiter; sections end at the next section declaration or the end of the file:

.. code-block:: ini

   [section]

In |hpx| sections can be nested. A nested section has a name composed of
all section names it is embedded in. The section names are concatenated using
a dot ``'.'``:

.. code-block:: ini

   [outer_section.inner_section]

Here, ``inner_section`` is logically nested within ``outer_section``.

It is possible to use the full section name concatenated with the property
name to refer to a particular property. For example, in:

.. code-block:: ini

    [a.b.c]
    d = e

the property value of ``d`` can be referred to as ``a.b.c.d=e``.

In |hpx| ini files can contain comments. Hash signs ``'#'`` at the beginning
of a line indicate a comment. All characters starting with ``'#'`` until the
end of the line are ignored.

If a property with the same name is reused inside a section, the second
occurrence of this property name will override the first occurrence (discard the
first value). Duplicate sections simply merge their properties together, as if
they occurred contiguously.

In |hpx| ini files a property value ``${FOO:default}`` will use the environmental
variable ``FOO`` to extract the actual value if it is set and ``default`` otherwise.
No default has to be specified. Therefore, ``${FOO}`` refers to the environmental
variable ``FOO``. If ``FOO`` is not set or empty, the overall expression will evaluate
to an empty string. A property value ``$[section.key:default]`` refers to the value
held by the property ``section.key`` if it exists and ``default`` otherwise. No
default has to be specified. Therefore ``$[section.key]`` refers to the property
``section.key``. If the property ``section.key`` is not set or empty, the overall
expression will evaluate to an empty string.

To write a literal ``${`` or ``$[`` in a property value, double the ``$``:
``$${FOO}`` reads as ``${FOO}`` and ``$$[section.key]`` as ``$[section.key]``,
and neither is expanded. Any other ``$``, including a ``$$`` that is not
followed by ``{`` or ``[``, is taken as it is.

.. note::

   Any property ``$[section.key:default]`` is evaluated whenever it is queried
   and not when the configuration data is initialized. This allows for lazy
   evaluation and relaxes initialization order of different sections. The only
   exception are recursive property values, e.g., values referring to the very
   key they are associated with. Those property values are evaluated at
   initialization time to avoid infinite recursion.

.. _config_defaults:

Built-in default configuration settings
---------------------------------------

During startup any |hpx| application applies a predefined search pattern to
locate one or more configuration files. All found files will be read and merged
in the sequence they are found into one single internal data structure holding
all configuration properties.

As a first step the internal configuration database is filled with a set of
default configuration properties. Those settings are described on a section
by section basis below.

.. note::

   You can print the default configuration settings used for an executable
   by specifying the command line option :option:`--hpx:dump-config`.

The ``system`` configuration section
....................................

.. code-block:: ini

   [system]
   pid = <process-id>
   prefix = <current prefix path of core HPX library>
   executable = <current prefix path of executable>

.. _ini_system:

.. list-table::

   * * Property
     * Description
   * * ``system.pid``
     * This is initialized to store the current OS-process id of the application
       instance.
   * * ``system.prefix``
     * This is initialized to the base directory |hpx| has been loaded from.
   * * ``system.executable_prefix``
     * This is initialized to the base directory the current executable has been
       loaded from.

The |hpx| configuration section
...............................

.. code-block:: ini

   [hpx]
   location = ${HPX_LOCATION:$[system.prefix]}
   component_path = $[hpx.location]/lib/hpx:$[system.executable_prefix]/lib/hpx:$[system.executable_prefix]/../lib/hpx
   master_ini_path = $[hpx.location]/share/hpx-<version>:$[system.executable_prefix]/share/hpx-<version>:$[system.executable_prefix]/../share/hpx-<version>
   ini_path = $[hpx.master_ini_path]/ini
   os_threads = 1
   cores = all
   localities = 1
   locality_name = ${HPX_LOCALITY_NAME}
   startup_timeout = ${HPX_STARTUP_TIMEOUT:-1.0}
   program_name =
   cmd_line =
   lock_detection = ${HPX_LOCK_DETECTION:0}
   throw_on_held_lock = ${HPX_THROW_ON_HELD_LOCK:1}
   minimal_deadlock_detection = <debug>
   spinlock_deadlock_detection = <debug>
   spinlock_deadlock_detection_limit = ${HPX_SPINLOCK_DEADLOCK_DETECTION_LIMIT:1000000}
   scheduler = local-priority-fifo
   numa_sensitive = 1
   max_background_threads = ${HPX_MAX_BACKGROUND_THREADS:$[hpx.os_threads]}
   polling_workers = ${HPX_POLLING_WORKERS:all}
   polling_refused_rounds = ${HPX_POLLING_REFUSED_ROUNDS:4}
   max_idle_loop_count = ${HPX_MAX_IDLE_LOOP_COUNT:<hpx_idle_loop_count_max>}
   max_busy_loop_count = ${HPX_MAX_BUSY_LOOP_COUNT:<hpx_busy_loop_count_max>}
   fast_idle_cap_time = ${HPX_FAST_IDLE_CAP_TIME:0}
   max_idle_backoff_time = ${HPX_MAX_IDLE_BACKOFF_TIME:<hpx_idle_backoff_time_max>}
   min_idle_backoff_time = ${HPX_MIN_IDLE_BACKOFF_TIME:<hpx_idle_backoff_time_min>}
   idle_backoff_steal_check_interval = ${HPX_IDLE_BACKOFF_STEAL_CHECK_INTERVAL:<hpx_idle_backoff_steal_check_interval>}
   idle_backoff_spin_round_pauses = ${HPX_IDLE_BACKOFF_SPIN_ROUND_PAUSES:16}
   idle_backoff_rounds_scale = ${HPX_IDLE_BACKOFF_ROUNDS_SCALE:0}
   default_scheduler_mode = ${HPX_DEFAULT_SCHEDULER_MODE}
   scheduler_tuner = ${HPX_SCHEDULER_TUNER:static}
   exception_verbosity = ${HPX_EXCEPTION_VERBOSITY:2}
   trace_depth = ${HPX_TRACE_DEPTH:20}
   handle_signals = ${HPX_HANDLE_SIGNALS:1}
   handle_failed_new = ${HPX_HANDLE_FAILED_NEW:1}
   use_itt_notify = ${HPX_HAVE_ITTNOTIFY:0}

   [hpx.stacks]
   small_size = ${HPX_SMALL_STACK_SIZE:<hpx_small_stack_size>}
   medium_size = ${HPX_MEDIUM_STACK_SIZE:<hpx_medium_stack_size>}
   large_size = ${HPX_LARGE_STACK_SIZE:<hpx_large_stack_size>}
   huge_size = ${HPX_HUGE_STACK_SIZE:<hpx_huge_stack_size>}
   use_guard_pages = ${HPX_THREAD_GUARD_PAGE:1}
   unbind_on_reset = ${HPX_STACKS_UNBIND_ON_RESET:3}
   keep_resident = ${HPX_STACKS_KEEP_RESIDENT:0}

.. _ini_hpx:

.. list-table::

   * * Property
     * Description
   * * ``hpx.location``
     * This is initialized to the id of the :term:`locality` this application
       instance is running on.
   * * ``hpx.component_path``
     * Duplicates are discarded.
       This property can refer to a list of directories separated by ``':'``
       (Linux, Android, and MacOS) or by ``';'`` (Windows).
   * * ``hpx.master_ini_path``
     * This is initialized to the list of default paths of the main hpx.ini
       configuration files. This property can refer to a list of directories
       separated by ``':'`` (Linux, Android, and MacOS) or using ``';'``
       (Windows).
   * * ``hpx.ini_path``
     * This is initialized to the default path where |hpx| will look for more
       ini configuration files. This property can refer to a list of directories
       separated by ``':'`` (Linux, Android, and MacOS) or using ``';'``
       (Windows).
   * * ``hpx.os_threads``
     * This setting reflects the number of OS threads used for running
       |hpx| threads. Defaults to number of detected cores (not hyperthreads/PUs).
   * * ``hpx.cores``
     * This setting reflects the number of cores used for running
       |hpx| threads. Defaults to number of detected cores (not hyperthreads/PUs).
   * * ``hpx.localities``
     * This setting reflects the number of localities the application is running
       on. Defaults to ``1``.
   * * ``hpx.locality_name``
     * The explicit name of this locality, under which the other localities
       find it with ``hpx::find_locality(name)``, and which
       ``hpx::get_locality_name()`` returns. A name belongs to one locality at a
       time: a locality whose name is taken doesn't start. The name is free
       again once its locality has disconnected or is found lost. Defaults to
       the value of the environment variable ``HPX_LOCALITY_NAME``, no name if
       that isn't set.
   * * ``hpx.startup_timeout``
     * How long a locality that connects to a running application may take to
       start, in seconds. If it isn't running by then, for instance because
       locality 0 was lost meanwhile, a message is written to ``stderr`` and
       the process ends with exit code ``70``, without shutting down the
       runtime. The time includes the startup functions, but not
       ``hpx_main``. If the start fails otherwise, it includes the shutdown that
       follows (with ``hpx::start``, until ``hpx::stop`` has returned). If the
       locality has registered already, the application still counts it, and
       doesn't end until it is removed with ``hpx::force_disconnect``, as any
       other lost locality. Other localities aren't limited. Defaults to the
       value of the environment variable ``HPX_STARTUP_TIMEOUT``, or to ``-1.0``
       (no limit) if that isn't set.
   * * ``hpx.program_name``
     * This setting reflects the program name of the application instance.
       Initialized from the command line ``argv[0]``.
   * * ``hpx.cmd_line``
     * This setting reflects the actual command line used to launch this
       application instance.
   * * ``hpx.lock_detection``
     * This setting verifies that no locks are being held while a |hpx| thread
       is suspended. This setting is applicable only if
       ``HPX_WITH_VERIFY_LOCKS`` is set during configuration in CMake.
   * * ``hpx.throw_on_held_lock``
     * This setting causes an exception if during lock detection at least one
       lock is being held while a |hpx| thread is suspended. This setting is
       applicable only if ``HPX_WITH_VERIFY_LOCKS`` is set during configuration
       in CMake. This setting has no effect if ``hpx.lock_detection=0``.
   * * ``hpx.minimal_deadlock_detection``
     * This setting enables support for minimal deadlock detection for
       |hpx| threads. By default this is set to ``1`` (for Debug builds) or to
       ``0`` (for Release, RelWithDebInfo, RelMinSize builds). This setting is
       effective only if ``HPX_WITH_THREAD_DEADLOCK_DETECTION`` is set during
       configuration in CMake.
   * * ``hpx.spinlock_deadlock_detection``
     * This setting verifies that spinlocks don't spin longer than specified
       using the ``hpx.spinlock_deadlock_detection_limit``. This setting is
       applicable only if ``HPX_WITH_SPINLOCK_DEADLOCK_DETECTION`` is set during
       configuration in CMake. By default this is set to ``1`` (for Debug
       builds) or to ``0`` (for Release, RelWithDebInfo, RelMinSize builds).
   * * ``hpx.spinlock_deadlock_detection_limit``
     * This setting specifies the upper limit of the allowed number of spins that
       spinlocks are allowed to perform. This setting is applicable only if
       ``HPX_WITH_SPINLOCK_DEADLOCK_DETECTION`` is set during configuration in
       CMake. By default this is set to ``1000000``.
   * * ``hpx.scheduler``
     * This setting defines the thread scheduling policy of the default thread
       pool, see :ref:`schedulers`. It is set by the command line option
       :option:`--hpx:queuing`. Defaults to ``local-priority-fifo``.
   * * ``hpx.numa_sensitive``
     * This setting controls how idle worker threads steal work across NUMA
       domains: ``0`` all worker threads may steal from other NUMA domains,
       ``1`` only the first worker thread of each NUMA domain steals from the
       nearest other NUMA domains, ``2`` no stealing across NUMA domains, see
       :ref:`thread_scheduler_numa`. It is set by the command line option
       :option:`--hpx:numa-sensitive`. Defaults to ``1``.
   * * ``hpx.max_background_threads``
     * This setting defines the number of worker threads in the scheduler that
       are used to execute background work (the worker threads with the
       smallest indices in each thread pool), see
       :ref:`thread_scheduler_background_work`. By default this is the number
       of worker threads (``hpx.os_threads``); ``0`` means all of them as
       well.
   * * ``hpx.polling_workers``
     * This setting chooses which worker threads may poll the network in
       their background work, for the parcelports that ask the scheduler:
       ``all`` (the default) lets every worker thread that does background
       work poll; a number ``N`` lets the first ``N`` worker threads of each
       thread pool poll; ``load`` lets one idle worker thread poll, which
       keeps that role when it finds work, until its next busy step of
       background work (after ``hpx.max_busy_loop_count`` tasks) or until it
       goes to sleep, and then hands it to the next idle worker thread, while
       busy worker threads poll in their background work only as long as no
       idle worker thread holds the role; ``load=k`` (``k`` greater than
       zero) lets up to ``k`` idle worker threads hold the role at once, and
       busy worker threads poll while fewer than ``k`` hold it. The
       schedulers ``local-priority-tuned-fifo`` and
       ``local-workrequesting-tuned-fifo`` make this a tunable setting of the
       same name: ``0`` for ``all`` and
       ``k`` for ``load=k`` (a tuner that changes it replaces a number ``N``
       of worker threads chosen here); their tuner part ``polling-rule``
       decides ``k`` while the scheduler runs (see
       :ref:`ini_hpx_scheduler_tuner`). A parcelport that lets only some
       worker threads progress it ignores the choice: the MPI parcelport
       with ``hpx.parcel.mpi.background_threads`` set or without
       multi-threaded MPI, the mailbox parcelports with
       ``worker_progress`` greater than one, and the LCI and LCW
       parcelports with more than one device (``ndevices``, two by
       default), where each worker thread drains its own device.
   * * ``hpx.polling_refused_rounds``
     * With ``hpx.polling_workers`` set to ``load`` or ``load=k``, an idle
       worker thread that asks for the polling role and is refused spins this
       many short rounds of pause instructions (16 each) before it goes on
       looking for work. A refused idle worker thread would otherwise go
       through its idle rounds faster than one that polls, and steal tasks
       that much more often, which moves them away from the caches they
       have warmed. ``0`` turns this off. By default this is ``4``.
   * * ``hpx.max_idle_loop_count``
     * This setting defines the number of consecutive scheduling loop
       iterations without work after which a worker thread goes to sleep (idle
       backoff). After half of it, idle worker threads steal staged tasks from
       any other worker thread. In fast idle mode a worker thread takes each
       step of the backoff after ``hpx.max_idle_loop_count / (1 +
       hpx.max_idle_loop_count / 1024)`` iterations, or with
       ``hpx.idle_backoff_rounds_scale`` set after about as many as the step
       lasts times that scale. See
       :ref:`thread_scheduler_configuration`. By default this is defined by the
       preprocessor constant ``HPX_IDLE_LOOP_COUNT_MAX`` (``200000``).
   * * ``hpx.max_busy_loop_count``
     * This setting defines the number of |hpx| threads a worker thread runs
       before it does background work in between, see
       :ref:`thread_scheduler_background_work`. By default this is defined by
       the preprocessor constant ``HPX_BUSY_LOOP_COUNT_MAX`` (``2000``).
   * * ``hpx.fast_idle_cap_time``
     * This setting caps, in fast idle mode, the time (in microseconds) an
       idle worker thread keeps polling the queues before its next idle
       backoff step. In fast idle mode a worker runs
       ``hpx.max_idle_loop_count / (1 + hpx.max_idle_loop_count / 1024)``
       rounds before each step, or, with ``hpx.idle_backoff_rounds_scale``
       set (for the ``local-priority-tuned-fifo`` and
       ``local-workrequesting-tuned-fifo`` schedulers), polls for
       about as long as the step lasts (1, 2, 4, ... microseconds, at most
       ``hpx.max_idle_backoff_time``) times the scale; a round gets slower
       when many worker threads are awake. A worker measures its rate of
       rounds
       (one clock read before and one after each backoff step, none while
       polling) and turns that time, at most this cap, into the number of
       rounds before its next step: fewer rounds if they are slow, and at
       least one. The time is a target, not a deadline: the rounds are
       counted, not timed, the runs before a worker has measured its rate
       run about 1024 rounds, and each later run takes its rate from the
       last measured one. A useful value lies above the time the rounds
       before a step take with few workers awake and below the time they
       take with most awake; it depends on the machine and the size of the
       pool. ``0``, the default, disables the cap. See
       :ref:`thread_scheduler_idle_backoff`.
   * * ``hpx.max_idle_backoff_time``
     * This setting defines the maximum time (in microseconds) for a worker
       thread to sleep after being idle for ``hpx.max_idle_loop_count``
       iterations, see :ref:`thread_scheduler_idle_backoff`. This setting is
       applicable only if ``HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF`` is set
       during configuration in |cmake|_. By default this is defined by the
       preprocessor constant ``HPX_IDLE_BACKOFF_TIME_MAX`` (``1000``).
   * * ``hpx.min_idle_backoff_time``
     * This setting defines the shortest idle backoff period (in
       microseconds) a worker thread sleeps for; shorter periods are spent
       spinning instead, since a timed wait lasts at least as long as the
       operating system takes to wake the thread up again, see
       :ref:`thread_scheduler_idle_backoff`. Values above
       ``hpx.max_idle_backoff_time`` make idle worker threads spin and never
       sleep. This setting is applicable only if
       ``HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF`` is set during configuration in
       |cmake|_. By default this is defined by the preprocessor constant
       ``HPX_IDLE_BACKOFF_TIME_MIN`` (``50``).
   * * ``hpx.idle_backoff_steal_check_interval``
     * This setting defines how often (in microseconds) a spinning worker
       thread looks at the queues it may steal from; it looks at its own
       queues in every round of the spin, see
       :ref:`thread_scheduler_idle_backoff`. This setting is applicable only if
       ``HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF`` is set during configuration in
       |cmake|_. By default this is defined by the preprocessor constant
       ``HPX_IDLE_BACKOFF_STEAL_CHECK_INTERVAL`` (``8``).
   * * ``hpx.idle_backoff_spin_round_pauses``
     * This setting defines the number of pause instructions of a round of the
       idle spin, also of the sentinel, of the ``local-priority-tuned-fifo``
       and ``local-workrequesting-tuned-fifo`` schedulers (the other
       schedulers use ``16``). The default is ``16``.
   * * ``hpx.idle_backoff_rounds_scale``
     * This setting scales the number of empty scheduling loop iterations a
       worker thread of the ``local-priority-tuned-fifo`` and
       ``local-workrequesting-tuned-fifo`` schedulers runs in fast idle mode
       before each step of its idle backoff: about as many as the step lasts
       (1, 2, 4, ... microseconds, at most ``hpx.max_idle_backoff_time``)
       times this value, for at most
       ``hpx.fast_idle_cap_time`` microseconds if that is set, and at most
       ``hpx.max_idle_loop_count / (1 + hpx.max_idle_loop_count / 1024)``.
       Each worker thread measures how many iterations it runs per
       microsecond over each run of them between two steps of the backoff.
       ``0``, the default, sets no scale: the worker runs
       ``hpx.max_idle_loop_count / (1 + hpx.max_idle_loop_count / 1024)``
       iterations before every step (for at most
       ``hpx.fast_idle_cap_time``), so that it keeps looking for work for
       some milliseconds before it sleeps, depending on the machine and the
       size of the pool; a scale makes it sleep sooner. Values are limited
       to ``0`` to ``8``. With ``hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale=1``
       the ``adaptive-spin`` tuner starts at ``1`` where the value is ``0``
       and chooses among ``0.125`` to ``8`` for each worker thread; without
       it the tuner leaves the value as configured (its performance counter,
       ``/scheduler/tuning/setting/idle-backoff-rounds-scale``, rounds the
       value to an integer). The other schedulers use ``0``. It has no effect
       in normal mode. This setting is applicable only if
       ``HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF`` is set during configuration in
       |cmake|_. The default is ``1``.
   * * ``hpx.scheduler_tuner``
     * This setting selects the parts of the tuner of the
       ``local-priority-tuned-fifo`` and ``local-workrequesting-tuned-fifo``
       schedulers, which decides the values of the settings in
       :ref:`ini_hpx_scheduler_policy` while the scheduler runs: a comma
       separated list of part names, in any order, each at most once; two
       parts can't decide the same setting. The default, ``static`` (no
       part), keeps the configured values; ``record`` keeps them as well and
       writes what the scheduler counted, and the settings, to a file;
       ``null`` runs an update every
       ``hpx.scheduler_tuner.period`` milliseconds that does nothing, which
       shows what the updates alone cost; ``adaptive-spin`` sets the idle
       spin time of each worker thread (``hpx.min_idle_backoff_time``) from
       how long its idle periods were; ``polling-rule`` sets how many worker
       threads may hold the polling role at once (``hpx.polling_workers``)
       from how often the holders are pulled away, see
       :ref:`ini_hpx_scheduler_tuner`. Other parts can be registered with
       ``hpx::threads::policies::register_scheduler_tuner_part``.
   * * ``hpx.default_scheduler_mode``
     * This setting defines the scheduler mode of the default thread pool as a
       number (the bitwise or of the values of
       :hpx:enum:`hpx::threads::policies::scheduler_mode`), see
       :ref:`thread_scheduler_modes`. If it is empty (the default),
       ``scheduler_mode::default_`` is used.
   * * ``hpx.exception_verbosity``
     * This setting defines the verbosity of exceptions. Valid values are
       integers. A setting of ``2`` or higher prints all available information.
       A setting of ``1`` leaves out the build configuration and environment
       variables. A setting of ``0`` or lower prints only the description of the
       thrown exception and the file name, function, and line number where the
       exception was thrown. The default value is ``2`` or the value of the
       environment variable ``HPX_EXCEPTION_VERBOSITY``.
   * * ``hpx.trace_depth``
     * This setting defines the number of stack-levels printed in generated
       stack backtraces. This defaults to ``20``, but can be changed using the
       cmake ``HPX_WITH_THREAD_BACKTRACE_DEPTH`` configuration setting.
   * * ``hpx.handle_signals``
     * This setting defines whether HPX will register signal handlers that will
       print the configuration information (stack backtrace, system information,
       etc.) whenever a signal is raised. The default is ``1``. Setting this
       value to ``0`` can be useful in cases when generating a core-dump on
       segmentation faults or similar signals is desired.
   * * ``hpx.handle_failed_new``
     * This setting defines whether HPX will register a handler for failed
       allocationsthat will print the configuration information
       (stack backtrace, system information, etc.) whenever an allocation fails.
       The default is ``1``. Setting this value to ``0`` can be useful in cases
       when generating a core-dump on segmentation faults or similar signals
       is desired.
   * * ``hpx.use_itt_notify``
     * This setting defines whether |hpx| sends events to the |ittnotify|
       at runtime. The default is ``0`` (off), and can be changed with the
       environment variable ``HPX_HAVE_ITTNOTIFY``. Set it to ``1``, for
       example with ``--hpx:ini=hpx.use_itt_notify=1``, to record events.
       Only present when |hpx| was built with
       :option:`HPX_WITH_ITTNOTIFY`\ ``=ON``. See :ref:`profiling_with_itt`.
   * * ``hpx.stacks.small_size``
     * This is initialized to the small stack size to be used by |hpx| threads.
       Set by default to the value of the compile time preprocessor constant
       ``HPX_SMALL_STACK_SIZE`` (defaults to ``0x8000``). This value is used for
       all |hpx| threads by default, except for the thread running ``hpx_main``
       (which runs on a large stack).
   * * ``hpx.stacks.medium_size``
     * This is initialized to the medium stack size to be used by |hpx| threads.
       Set by default to the value of the compile time preprocessor constant
       ``HPX_MEDIUM_STACK_SIZE`` (defaults to ``0x20000``).
   * * ``hpx.stacks.large_size``
     * This is initialized to the large stack size to be used by |hpx| threads.
       Set by default to the value of the compile time preprocessor constant
       ``HPX_LARGE_STACK_SIZE`` (defaults to ``0x200000``). This setting is used
       by default for the thread running ``hpx_main`` only.
   * * ``hpx.stacks.huge_size``
     * This is initialized to the huge stack size to be used by |hpx| threads.
       Set by default to the value of the compile time preprocessor constant
       ``HPX_HUGE_STACK_SIZE`` (defaults to ``0x2000000``).
   * * ``hpx.stacks.use_guard_pages``
     * This entry controls whether the coroutine library will generate stack
       guard pages or not. This entry is applicable on Linux only and only if
       the ``HPX_USE_GENERIC_COROUTINE_CONTEXT`` option is not enabled and the
       ``HPX_WITH_THREAD_GUARD_PAGE`` is set to 1 while configuring the build
       system. It is set by default to ``1``.
   * * ``hpx.stacks.unbind_on_reset``
     * Controls how recycled mmap'd coroutine stacks are advised when an HPX
       thread terminates (Linux/FreeBSD with ``HPX_WITH_THREAD_STACK_MMAP=ON``;
       not used on Apple Silicon, which allocates stacks via ``calloc``).
       ``0`` never advises (pages stay resident). ``1`` uses ``MADV_FREE`` when
       available, otherwise keeps pages resident; this avoids the cross-CPU TLB
       shootdowns caused by ``MADV_DONTNEED`` on recursive fork-join workloads
       (see :hpx-issue:`6793`). ``2`` restores the legacy ``MADV_DONTNEED``
       behaviour. ``3`` (default) takes the advice off the thread's path: when
       a thread that went below the resident part ends, its stack is only
       marked, and a worker thread that has been idle long enough to clean up
       terminated threads advises the marked stacks of its queues with
       ``MADV_FREE`` (a few at a time, stopping as soon as it has work again).
       Recycling a thread then costs what it costs in mode ``0``, and the
       memory is given back when the program is idle; a program that is never
       idle keeps its stacks resident, as in mode ``0``. "Idle long enough"
       means ``hpx.max_idle_loop_count`` rounds without work in a row, or in
       fast idle mode the fewer rounds after which a worker thread takes the
       next step of its idle backoff (see ``hpx.max_idle_loop_count``). Each
       worker thread advises only the stacks of its own queues: a worker thread
       that always gets work again before that many rounds have passed, for
       instance from frequent timers or a thread that polls, never advises its
       stacks. Without ``MADV_FREE``, mode ``3`` never advises. Before |hpx|
       2.1.0 the default was ``1``; set it to keep advising each stack when its
       thread ends, for instance where workers are rarely idle and the stacks
       should still be given back.
       Modes ``0``, ``1`` and ``3`` do **not** guarantee that recycled stack
       pages are zero-filled before reuse: with ``MADV_FREE``, prior contents
       remain visible until the kernel actually reclaims the page (and mode
       ``0`` never discards them). That can expose leftover stack data from one
       HPX thread to a later HPX thread that reuses the same stack in the same
       process. On Linux, ``MADV_DONTNEED`` (mode ``2``) faults in fresh zero
       pages on next touch. FreeBSD's ``MADV_DONTNEED`` only lowers page
       priority and does **not** scrub residual stack data; ``MADV_FREE`` is
       not a substitute for that guarantee either. Even on Linux, mode ``2``
       does not sanitize the entire stack: the resident part (see
       ``hpx.stacks.keep_resident``) is excluded, a clean
       watermark skips advice, and failed advice leaves old contents in place
       for reuse. Do not rely on any stack recycling mode to scrub secrets;
       clear sensitive data explicitly before its lifetime ends.
   * * ``hpx.stacks.keep_resident``
     * The number of bytes at the top of a recycled stack that are never
       advised by ``hpx.stacks.unbind_on_reset``, rounded up to whole pages.
       The default, ``0``, keeps one page. The check that decides whether a
       stack is advised at all looks at the bottom of this part: a thread
       that stays within it costs nothing when it is recycled, and for a
       deeper thread only the pages below it are advised. Each stack in the
       thread pools keeps at least this part resident (this value rounded up
       to whole pages, at least one page); other pages can stay resident as
       well, for instance with ``MADV_FREE`` until the kernel reclaims them.
       Negative values are treated as ``0``.
       Larger values help where ``madvise`` and the page faults after it are
       expensive (some RISC-V systems, for instance).

The ``hpx.tracing`` configuration section
.........................................

.. code-block:: ini

   [hpx.tracing]
   sample_rate = ${HPX_TRACING_SAMPLE_RATE:1}
   enabled = ${HPX_TRACING_ENABLED:1}
   background_work = ${HPX_TRACING_BACKGROUND_WORK:1}

.. _ini_hpx_tracing:

.. list-table::

   * * Property
     * Description
   * * ``hpx.tracing.sample_rate``
     * 1-in-N sampling rate for the per-task lifecycle events on Tracy
       builds. Initialized from the CMake option
       :option:`HPX_WITH_TRACING_SAMPLE_RATE` (default ``1``, every task
       sampled). Values below 1 are clamped to 1. Applied at
       ``init_global_data`` time; can also be updated from user code via
       ``hpx::threads::set_tracing_sample_rate(int)``, in which case each
       worker abandons its current countdown and starts a fresh one on
       the next task creation. Only present on Tracy builds
       (``HPX_WITH_TRACY=ON``).
   * * ``hpx.tracing.enabled``
     * Set this to ``0`` so that |hpx| records nothing, even while a profiler is
       connected. Zones then only cost the test of a flag. The program can
       change it while it runs with ``hpx::tracing::enable_tracing(bool)``, for
       instance to record only what comes after its startup. The profiler can
       connect at any time. After disabling, tasks and locks that are being
       recorded are recorded until they end. The default is ``1``. Only present on Tracy builds
       (``HPX_WITH_TRACY=ON``).
   * * ``hpx.tracing.background_work``
     * Set this to ``0`` to leave the rounds in which a worker polls out of a
       Tracy recording: the zones named ``hpx::background_work`` and the
       messages that the task ``background_work`` executes and yields. A worker
       without other work does millions of rounds. The parcels it receives or
       sends then still have their zones. The default is ``1``.
       ``hpx::tracing::trace_background_work(bool)`` changes it
       while the program runs. Only present on Tracy builds
       (``HPX_WITH_TRACY=ON``).

The ``hpx.cuda`` configuration section
......................................

.. code-block:: ini

   [hpx.cuda]
   polling_pool = ${HPX_CUDA_POLLING_POOL:}

.. _ini_hpx_cuda:

.. list-table::

   * * Property
     * Description
   * * ``hpx.cuda.polling_pool``
     * The thread pool that polls for the completion of the work |hpx|
       waits for on a GPU (for instance through
       ``hpx::cuda::experimental::get_future_with_event``), empty (the
       default) for the first pool. The polling is enabled on this pool the
       first time it is needed and stays enabled until the runtime stops;
       ``hpx::cuda::experimental::set_polling_pool`` moves it to another
       pool. Only present when |hpx| was built with CUDA or HIP.

The ``hpx.hip`` configuration section
.....................................

.. code-block:: ini

   [hpx.hip]
   warmup = ${HPX_HIP_WARMUP:current}

.. _ini_hpx_hip:

.. list-table::

   * * Property
     * Description
   * * ``hpx.hip.warmup``
     * The devices whose internal HIP runtime kernels are built when the
       runtime starts, before ``hpx_main`` runs: ``none``, ``current`` (the
       default: the device current on the runtime's threads, normally device
       ``0``) or ``all`` (all visible devices). The HIP runtime builds these
       kernels on the thread that first uses a device (a kernel launch, a
       copy, a memset), which needs more stack than |hpx| threads have by
       default (``hpx.stacks.small_size``); without the warm-up, a task that
       is the first to use a device crashes with a stack overflow. The
       warm-up runs as a pre-startup function on the thread that later runs
       ``hpx_main``, which has a large stack (``hpx.stacks.large_size``), and
       takes about two seconds per device. Only present when |hpx| was built
       with HIP.

The ``hpx.mpi`` configuration section
.....................................

.. code-block:: ini

   [hpx.mpi]
   polling_pool = ${HPX_MPI_POLLING_POOL:}

.. _ini_hpx_mpi:

.. list-table::

   * * Property
     * Description
   * * ``hpx.mpi.polling_pool``
     * The thread pool that polls for the completion of MPI requests (for
       instance those waited for through
       ``hpx::mpi::experimental::get_future``), empty (the default) for the
       first pool. The polling is enabled on this pool the first time it is
       needed and stays enabled until the runtime stops;
       ``hpx::mpi::experimental::set_polling_pool`` moves it to another pool.
       Only present when |hpx| was built with asynchronous MPI support
       (``HPX_WITH_ASYNC_MPI=ON``).

The ``hpx.sycl`` configuration section
......................................

.. code-block:: ini

   [hpx.sycl]
   polling_pool = ${HPX_SYCL_POLLING_POOL:}

.. _ini_hpx_sycl:

.. list-table::

   * * Property
     * Description
   * * ``hpx.sycl.polling_pool``
     * The thread pool that polls for the completion of SYCL events (for
       instance those waited for through
       ``hpx::sycl::experimental::get_future``), empty (the default) for the
       first pool. The polling is enabled on this pool the first time it is
       needed and stays enabled until the runtime stops;
       ``hpx::sycl::experimental::set_polling_pool`` moves it to another pool.
       Only present when |hpx| was built with SYCL.

The ``hpx.threadpools`` configuration section
.............................................

.. code-block:: ini

   [hpx.threadpools]
   io_pool_size = ${HPX_NUM_IO_POOL_SIZE:2}
   parcel_pool_size = ${HPX_NUM_PARCEL_POOL_SIZE:2}
   timer_pool_size = ${HPX_NUM_TIMER_POOL_SIZE:2}

.. _ini_hpx_thread_pools:

.. list-table::

   * * Property
     * Description
   * * ``hpx.threadpools.io_pool_size``
     * The value of this property defines the number of OS threads created for
       the internal I/O thread pool.
   * * ``hpx.threadpools.parcel_pool_size``
     * The value of this property defines the number of OS threads created for
       the internal parcel thread pool.
   * * ``hpx.threadpools.timer_pool_size``
     * The value of this property defines the number of OS threads created for
       the internal timer thread pool.

The ``hpx.scheduler_policy`` configuration section
..................................................

These settings are used by the ``local-priority-tuned-fifo`` and
``local-workrequesting-tuned-fifo`` schedulers only (see :ref:`schedulers`).
Together with ``hpx.max_idle_backoff_time``, ``hpx.min_idle_backoff_time``,
``hpx.idle_backoff_steal_check_interval``,
``hpx.idle_backoff_spin_round_pauses``, ``hpx.idle_backoff_rounds_scale`` and
``hpx.fast_idle_cap_time`` they are the tunable settings of their
rules, which their tuner (``hpx.scheduler_tuner``) may change while they run.
At their defaults the schedulers apply their wake rules to threads of every
size, also to unsized ones and to threads made pending again (see
:ref:`thread_scheduler_wake_up`); with ``wake_one_max_size = small``,
``wake_one_unsized = 0`` and ``wake_target_only_max_size = large`` the
``local-priority-tuned-fifo`` scheduler decides like the local priority
scheduler for new threads. The ``local-workrequesting-tuned-fifo`` scheduler
ignores whether idle worker threads spin (``wake_if_nobody_spins`` applies
always) and doesn't use ``free_pass_after_wake``. Their current values are
performance counters
(see :ref:`scheduler_tuning_setting_performance_counters`).

.. code-block:: ini

   [hpx.scheduler_policy]
   wake_one_max_size = ${HPX_SCHEDULER_POLICY_WAKE_ONE_MAX_SIZE:large}
   wake_one_unsized = ${HPX_SCHEDULER_POLICY_WAKE_ONE_UNSIZED:1}
   wake_target_only = ${HPX_SCHEDULER_POLICY_WAKE_TARGET_ONLY:1}
   wake_target_only_max_size = ${HPX_SCHEDULER_POLICY_WAKE_TARGET_ONLY_MAX_SIZE:small}
   wake_if_nobody_spins = ${HPX_SCHEDULER_POLICY_WAKE_IF_NOBODY_SPINS:1}
   wake_one_unless_placed_by_caller = ${HPX_SCHEDULER_POLICY_WAKE_ONE_UNLESS_PLACED_BY_CALLER:1}
   free_pass_after_wake = ${HPX_SCHEDULER_POLICY_FREE_PASS_AFTER_WAKE:1}
   idle_sentinel = ${HPX_SCHEDULER_POLICY_IDLE_SENTINEL:1}

.. _ini_hpx_scheduler_policy:

.. list-table::

   * * Property
     * Description
   * * ``hpx.scheduler_policy.wake_one_max_size``
     * New threads up to this size (``nano``, ``small``, ``medium`` or
       ``large``, see :ref:`task_sizes`) wake up at most one sleeping worker
       thread; larger threads wake up the sleeping worker threads as before.
       The default, ``large``, applies the rules to threads of every size.
       ``unknown`` turns this off, also for unsized threads. The tuner may
       change it (in its ``attach`` or ``update``) while the scheduler runs; a
       thread created at the same time may still be handled with the previous
       value. A tuner sees the sizes as numbers in their order, from ``0``
       (``unknown``) to ``4`` (``large``). Threads made pending again (for
       instance after waiting for a future) are handled as new threads of
       their size.
   * * ``hpx.scheduler_policy.wake_one_unsized``
     * If ``1`` (the default), unsized threads are handled as those up to
       ``hpx.scheduler_policy.wake_one_max_size``; if ``0``, they wake up the
       sleeping worker threads as before. Read when the scheduler is created;
       a tuner can't change it. With ``hpx.scheduler_tuner=adaptive-spin``
       keep it at ``1``: that tuner lets idle worker threads sleep at once,
       and with ``0`` every unsized thread restarts the backoff of all of
       them, which made a fine-grained distributed program about 45% slower
       at 64 worker threads per locality.
   * * ``hpx.scheduler_policy.wake_target_only``
     * If ``1``, such a thread placed on another worker thread wakes up only
       that worker thread, and only if it sleeps.
   * * ``hpx.scheduler_policy.wake_target_only_max_size``
     * If ``wake_target_only`` is ``1``, it holds for such threads up to this
       size (names as for ``wake_one_max_size``, default ``small``). A larger
       one placed on another worker thread that is awake wakes up one other
       sleeping worker thread instead, which may steal it: the worker thread
       it was placed on may be busy for a while. ``large`` turns this off.
   * * ``hpx.scheduler_policy.wake_if_nobody_spins``
     * If ``1``, a worker thread that places such a thread on itself wakes up
       a sleeping worker thread when no idle worker thread spins.
   * * ``hpx.scheduler_policy.wake_one_unless_placed_by_caller``
     * If ``1``, such a thread that round-robin or NUMA placement put on the
       creating worker thread wakes up a sleeping worker thread.
   * * ``hpx.scheduler_policy.free_pass_after_wake``
     * If ``1``, a worker thread woken up by new work may steal once without
       the early minima (see :ref:`thread_scheduler_pending_steal`).
   * * ``hpx.scheduler_policy.idle_sentinel``
     * If ``1`` (the default), an idle worker thread that would sleep spins
       through its backoff period instead, as the sentinel, if no other
       worker thread of the pool does (see
       :ref:`thread_scheduler_idle_backoff`). New work is then found within a
       round of the spin instead of after a wake up, but the sentinel keeps
       one processing unit busy while the pool is idle. If ``0``, idle worker
       threads sleep. With
       ``hpx.scheduler_tuner.adaptive-spin.tune_sentinel=1`` the
       ``adaptive-spin`` tuner changes it while the scheduler runs. The other
       schedulers always have a sentinel.

The ``hpx.scheduler_tuner`` configuration section
.................................................

These settings are read by the ``record``, ``adaptive-spin`` and
``polling-rule`` tuner parts of the ``local-priority-tuned-fifo`` and
``local-workrequesting-tuned-fifo`` schedulers (for instance
``hpx.scheduler_tuner=adaptive-spin,polling-rule``) when the scheduler of a
thread pool is created. A part with entries of its own reads them from a
section named after it (``hpx.scheduler_tuner.adaptive-spin`` and
``hpx.scheduler_tuner.polling-rule``, see below). A tuner part registered by
an application does the same; as its entries have no defaults, they are set
with a ``!`` after the key, for instance
``--hpx:ini=hpx.scheduler_tuner.my-part.my_setting!=1``.

.. code-block:: ini

   [hpx.scheduler_tuner]
   period = ${HPX_SCHEDULER_TUNER_PERIOD:100}
   columns = ${HPX_SCHEDULER_TUNER_COLUMNS:deltas}
   record = ${HPX_SCHEDULER_TUNER_RECORD}

   [hpx.scheduler_tuner.adaptive-spin]
   wake_cost = ${HPX_SCHEDULER_TUNER_ADAPTIVE_SPIN_WAKE_COST}
   spin_weight = ${HPX_SCHEDULER_TUNER_ADAPTIVE_SPIN_SPIN_WEIGHT:0.25}
   max_age = ${HPX_SCHEDULER_TUNER_ADAPTIVE_SPIN_MAX_AGE:0}
   tune_rounds_scale = ${HPX_SCHEDULER_TUNER_ADAPTIVE_SPIN_TUNE_ROUNDS_SCALE:0}
   tune_sentinel = ${HPX_SCHEDULER_TUNER_ADAPTIVE_SPIN_TUNE_SENTINEL:0}

   [hpx.scheduler_tuner.polling-rule]
   period = ${HPX_SCHEDULER_TUNER_POLLING_RULE_PERIOD:10}
   window = ${HPX_SCHEDULER_TUNER_POLLING_RULE_WINDOW:4}
   busy = ${HPX_SCHEDULER_TUNER_POLLING_RULE_BUSY:0.75}
   free = ${HPX_SCHEDULER_TUNER_POLLING_RULE_FREE:0.9}
   target = ${HPX_SCHEDULER_TUNER_POLLING_RULE_TARGET:2}
   max = ${HPX_SCHEDULER_TUNER_POLLING_RULE_MAX:0}
   lower_after = ${HPX_SCHEDULER_TUNER_POLLING_RULE_LOWER_AFTER:4}

.. _ini_hpx_scheduler_tuner:

.. list-table::

   * * Property
     * Description
   * * ``hpx.scheduler_tuner.period``
     * The time between two updates of the spin times (``adaptive-spin``),
       or between two rows of the file (``record``, if no other part updates
       more often), in milliseconds (greater than ``0``). The default is
       ``100``.
   * * ``hpx.scheduler_tuner.columns``
     * ``deltas`` (the default) writes the counts since the previous row,
       ``totals`` the counts since the start.
   * * ``hpx.scheduler_tuner.record``
     * The prefix of the CSV file the ``record`` part writes,
       ``<record>-<pool>.csv`` in the current directory, named after the
       thread pool, created anew when the scheduler is created. If set, the
       ``record`` part is added to the tuner selected with
       ``hpx.scheduler_tuner``: it writes its rows after each update of the
       tuner (every ``hpx.scheduler_tuner.period`` milliseconds for a tuner
       without other parts with a period), with the values of the settings as
       the other parts decided them. If empty (the default), the ``record``
       part writes ``scheduler-tuning-<pool>.csv`` when it is selected with
       ``hpx.scheduler_tuner``.
   * * ``hpx.scheduler_tuner.adaptive-spin.wake_cost``
     * ``adaptive-spin``: what it costs to wake up a sleeping worker thread,
       in microseconds (at least ``0``). If empty (the default) or ``0``, the
       spin time each worker thread was configured with
       (``hpx.min_idle_backoff_time``), which is meant to be about as long as
       a sleep lasts at least.
   * * ``hpx.scheduler_tuner.adaptive-spin.spin_weight``
     * ``adaptive-spin``: what a microsecond of spinning costs against one of
       waking up (at least ``0``). The default is ``0.25``: a busy core loses
       little to its neighbours spinning, so a microsecond spun costs less
       than one spent waking a worker thread up. Larger values spin less,
       smaller ones more; at ``1`` a spin longer than the wake cost never
       pays, which can leave worker threads sleeping at once where each idle
       period is on the path of the program.
   * * ``hpx.scheduler_tuner.adaptive-spin.max_age``
     * ``adaptive-spin``: if greater than ``0``, the tuner halves the counts
       of a worker thread only when it has seen 16 new idle periods of it,
       and decides its spin time then, instead of at every update; the
       longest time in whole milliseconds a worker thread collects them
       before its counts are halved without a decision and it starts
       collecting again. With few idle periods per worker thread, for
       instance with many worker threads, the tuner then can still decide,
       later, for a worker thread that has 16 new idle periods within that
       time; a longer time lets more worker threads get there, but doesn't
       guarantee it. The default is ``0``: halved at every update.
   * * ``hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale``
     * ``adaptive-spin``: if ``1``, the tuner also chooses
       ``hpx.idle_backoff_rounds_scale`` for each worker thread in fast idle
       mode, starting at ``1`` where it is ``0``. On a mostly idle pool that
       saves more CPU time (on a 32-core machine 91% of ``static``'s against
       61% without it), but the shorter scheduling loop iterations send the
       idle worker threads through the backoff steps, where they steal more
       and may sleep at once, which made a fine-grained distributed program
       11% slower at 64 worker threads per locality. The default is ``0``:
       the tuner leaves the scale as configured and chooses the spin time
       only.
   * * ``hpx.scheduler_tuner.adaptive-spin.tune_sentinel``
     * ``adaptive-spin``: if ``1``, the tuner also decides whether the pool
       has a sentinel (``hpx.scheduler_policy.idle_sentinel``). At every
       update it weighs the time the sentinel spun
       (``sentinel_spun_<step>``, at ``spin_weight`` per microsecond) against
       the wake ups its finds saved (``sentinel_found_work_<step>``, at
       ``wake_cost`` each), summed over the worker threads of the pool. It
       turns the sentinel off once the saving was less than 95% of the cost
       in 4 updates in a row, and then turns it on for one update every 16
       updates: if it paid in that update, it stays on, otherwise it is
       turned off again. Like fast idle mode, it weighs processor time, not
       latency: where the sentinel spins long for each task it finds, for
       instance tasks a few milliseconds apart, it is turned off, and such a
       task waits for a worker thread to wake up. The default is ``0``: the
       tuner leaves the sentinel as configured.
   * * ``hpx.scheduler_tuner.polling-rule.period``
     * ``polling-rule``: the time between two of its updates, in
       milliseconds (greater than ``0``). The default is ``10``; the margins
       below are counts per update, so they go with this period.
   * * ``hpx.scheduler_tuner.polling-rule.window``
     * ``polling-rule``: the number of updates it sums up before it decides
       (at least ``1``). The default is ``4``.
   * * ``hpx.scheduler_tuner.polling-rule.busy``
     * ``polling-rule``: the polls of the network per holder and update, in
       the polls of a free holder, below which the holders' tasks keep them
       from polling (at least ``0``). The default is ``0.75``.
   * * ``hpx.scheduler_tuner.polling-rule.free``
     * ``polling-rule``: the polls per holder and update, in the polls of a
       free holder, from which the holders wait for the network, so that
       fewer of them suffice (more than
       ``hpx.scheduler_tuner.polling-rule.busy``). The default is ``0.9``.
   * * ``hpx.scheduler_tuner.polling-rule.target``
     * ``polling-rule``: how often the holders together poll at least per
       update, in the polls of a free holder (at least ``0``). The default
       is ``2``.
   * * ``hpx.scheduler_tuner.polling-rule.max``
     * ``polling-rule``: the most worker threads it lets hold the role at
       once. If ``0`` (the default), the number of worker threads of the
       pool that do background work (see ``hpx.max_background_threads``).
   * * ``hpx.scheduler_tuner.polling-rule.lower_after``
     * ``polling-rule``: the windows in a row that have to ask for fewer
       holders of the polling role before it lowers their number (at least
       ``1``). The default is ``4``.

The ``polling-rule`` part decides ``k`` of ``load=k`` (``hpx.polling_workers``)
for the ``local-priority-tuned-fifo`` and ``local-workrequesting-tuned-fifo``
schedulers. It starts at ``k`` of a
``load=k`` configuration, otherwise at ``1``, and raises ``k`` up to its
largest ``k`` (the worker threads that do background work, or
``polling-rule.max``); with the part, the rule
decides ``k`` whatever ``hpx.polling_workers`` chose. Every update it reads
how often the holders polled the network since the last one (a holder keeps
the role while it runs tasks and polls between them, and hands it on at its
next busy step or before it sleeps) and how many workers hold the role;
nothing on the paths where the scheduler decides, and no clock. The polls per
update of a free holder, one that runs no tasks, are the most polls per
holder and update it has seen in a window in which a worker held the role at
every update. Once per window, if at least
``k`` workers held the role in three quarters of the updates, and each holder polled less than
``polling-rule.busy`` times as often as a free holder and all of them together
less than ``polling-rule.target`` times as often (their tasks keep them from
polling), it raises ``k`` in one step to the holders that poll
``polling-rule.target`` times as often as a free holder at the polls of each
now. It lowers ``k`` by one if each holder polled at least
``polling-rule.free`` times as often as a free holder (they wait for the
network), or if one holder fewer would still poll ``polling-rule.target``
times as often: fewer pollers cost less contention in the parcelports. It
lowers only after ``polling-rule.lower_after`` windows in a row asked for it,
so that short phases with free holders, as between the steps of a program,
keep the holders. Otherwise ``k`` stays; with fewer idle workers than ``k``,
``k`` limits nothing. The margins come from counts of communication-bound and
latency-bound programs on 16 worker threads per locality: where one holder is
best it polled about 9,000 times per 10 ms update; where four holders were
best (a latency-bound stencil) one holder polled 3,500 to 4,100 times and
four 18,000 to 20,000 times together.

The ``adaptive-spin`` tuner chooses, for each worker thread, how many of its
backoff steps (of 1, 2, 4, ... microseconds) it spins through before it
sleeps and, in fast idle mode with ``hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale``,
how many empty scheduling loop iterations it runs before each step
(``hpx.idle_backoff_rounds_scale``), and, with
``hpx.scheduler_tuner.adaptive-spin.tune_sentinel``, whether the pool has a
sentinel (``hpx.scheduler_policy.idle_sentinel``). Every period it adds
the new counts of ``spin_found_work_<step>``, ``woken_up_<step>``,
``sentinel_found_work_<step>`` and ``rounds_found_work_<step>`` (see below),
the idle periods that ended in each step or in the iterations before it, to
its halved earlier ones, and picks the setting with the lowest expected cost.
It walks the time line of an idle worker thread up to where each period ended:
the time it is awake in the steps it spins through costs ``spin_weight`` per
microsecond, and every step it sleeps in costs ``wake_cost``, whether a
notification or the end of the step ends the sleep. The iterations before a
step are part of that time only with
``hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale=1`` in fast idle mode; then, of
settings that cost the same, it picks the one with the fewest iterations, as
these read the queues of every other worker thread. Otherwise they are left
out, as in normal mode. It changes
the settings of a worker thread only after it has seen at least 16 idle
periods of it, and only to a setting that is cheaper by more than a
twentieth, so that noise doesn't make it flip. It spins for at most 10 steps
(about a millisecond), and never longer than ``hpx.max_idle_backoff_time``, as
a worker thread sleeps only once a step lasts as long as its spin time. In
normal mode a worker thread takes each backoff step
only after ``hpx.max_idle_loop_count`` empty iterations, which are not part of
the model; with many such iterations, idle periods end after few steps and
the tuner keeps spinning. The source of the tuner
(``libs/core/threading_base/src/tuners/adaptive_spin_tuner.cpp``) describes
how it works in detail.
Spinning for about as long as blocking costs, and choosing the spin from the
waiting times seen so far, follows A. R. Karlin, K. Li, M. S. Manasse and
S. Owicki, *Empirical studies of competitive spinning for a shared-memory
multiprocessor*, SOSP 1991, and B.-H. Lim and A. Agarwal, *Waiting algorithms
for synchronization in large-scale multiprocessors*, ACM Transactions on
Computer Systems 11(3), 1993; counting the idle periods in bins instead of
timing them follows the ``teo`` idle governor of Linux.

Every period the tuner writes one row for each worker thread of the pool and
one for the threads from outside the pool (``external``). A row has the time in
milliseconds since the tuner was created (``ms``), the pool (``pool``), the
worker thread (``worker``), the counters, and the values of the tunable
settings the worker thread decided with (named after their configuration
entries; empty for ``external``). The counters are written while they are
counted, so a row is approximate. The scheduler keeps them as 32-bit numbers
that wrap around; the tuner writes the differences between its readings, and
adds them up for ``totals``, so neither wraps, as long as no counter advances by
``2^32`` or more between two readings (a period too long for a busy pool loses
counts). The update only formats the rows, as it runs on a worker thread: they
reach the file at most once a second, written by a thread of the I/O pool, and
the last ones when the scheduler is destroyed. They are (and are available as
performance counters too, see :ref:`scheduler_tuning_performance_counters`):

.. _scheduler_tuning_counters:

.. list-table::

   * * Counters
     * Description
   * * ``created_<size>``
     * Threads created, by task size (``unknown``, ``nano``, ``small``,
       ``medium``, ``large``, see :ref:`task_sizes`).
   * * ``run_<size>``
     * Threads handed to a worker thread to run, by task size.
   * * ``wake_none``, ``wake_target_if_sleeping``, ``wake_one``, ``wake_all``
     * What the scheduler decided to wake up for a new thread up to
       ``hpx.scheduler_policy.wake_one_max_size`` (or without a size, see
       ``hpx.scheduler_policy.wake_one_unsized``), or for such a thread made
       pending again.
   * * ``wake_by_creator``
     * New threads above that size (or without a size if
       ``hpx.scheduler_policy.wake_one_unsized`` is ``0``), for which the
       creator wakes up sleeping worker threads as before.
   * * ``woke_sleeper``
     * Decisions to wake up a worker thread that found one asleep.
   * * ``sleeper_woken_while_spinning``, ``sleeper_woken_with_sentinel``
     * New threads that woke up the sleeping worker thread they were queued
       for while another idle worker thread spun, or while the sentinel spun.
   * * ``idle_spin_own_work``, ``idle_spin_work_to_steal``,
       ``idle_spin_ran_out``, ``idle_sentinel``, ``idle_work_before_wait``,
       ``idle_wait_notified``, ``idle_wait_timed_out``
     * How the idle periods of the worker threads ended: while spinning, work
       was found in its own queues or work to steal, or the spin ran out; it
       spun as the sentinel; work was found before it waited; its wait was
       ended by a notification or ran out (see
       :ref:`thread_scheduler_idle_backoff`).
   * * ``spin_found_work_<step>``, ``going_to_sleep_<step>``,
       ``woken_up_<step>``, ``sentinel_found_work_<step>``,
       ``rounds_found_work_<step>``, ``sentinel_spun_<step>``
     * By the step of the idle backoff (``0`` to ``10``; the steps last 1, 2,
       4, ... microseconds, and ``10`` also counts the later steps): a spin
       through the step found work, a worker thread went to sleep for the
       step, a notification woke up a worker thread that slept for it, the
       sentinel, spinning through the step instead of sleeping, found work,
       in fast idle mode a worker thread found work in the empty scheduling
       loop iterations before the step, and a worker thread spun through the
       step as the sentinel, whether or not it found work. An
       idle period that ended in step ``i`` below ``10`` lasted, nominally,
       about ``2^i - 1`` to ``2^(i+1) - 1`` microseconds, one that ended in
       step ``10`` at least about ``2^10 - 1``. The steps are counted, not
       timed, with one exception: a worker thread of a tuned scheduler
       without a spin sleeps for the longest
       step at once, so ``going_to_sleep_<step>`` counts the step it went to
       sleep in, while ``woken_up_<step>``, ``sentinel_found_work_<step>``
       and ``sentinel_spun_<step>`` count the step its idle period would have
       ended in by the time it lasted; the two can name different steps for
       the same sleep.
   * * ``stolen_<size>``
     * Threads stolen from the pending queues of other worker threads, by
       task size.
   * * ``steal_staged``
     * Steals from the staged queues of other worker threads that got tasks.
   * * ``steal_request_sent``, ``steal_request_answered``,
       ``steal_request_forwarded``, ``steal_request_failed``,
       ``steal_request_withdrawn``, ``steal_request_woke_sleeper``
     * The steal requests of the ``local-workrequesting-tuned-fifo`` scheduler
       (``0`` for other schedulers): new ones sent, answered with tasks, and
       passed on (or restarted with other victims), those that came back to
       their sender while it had no work (``failed``) or had work again
       (``withdrawn``), and those sent or passed on to a sleeping worker
       thread, which was woken up for them (``woke_sleeper``, counted by the
       worker thread that sent or passed them on; it is woken up only while
       there is work in the pool).
   * * ``steal_tasks_sent``, ``steal_tasks_received``,
       ``steal_answers_received``
     * The tasks in the answers to steal requests, counted by the sender and the
       receiver, and the answers received.

The ``hpx.idle_tuning`` configuration section
..............................................

The entries of this section give the idle settings of a thread pool by its
scheduler, the scheduler's tuner and the pool's number of worker threads, for
instance values measured for a machine by ``hpx_tune`` (see :ref:`hpx_tune`).
A pool takes the entries of
``hpx.idle_tuning.<scheduler>.<tuner>.<number of workers>``, else those of
``hpx.idle_tuning.<scheduler>.<tuner>``, else ``hpx.max_idle_backoff_time``,
``hpx.min_idle_backoff_time`` and ``hpx.fast_idle_cap_time``, setting by
setting; for the ``local-priority-tuned-fifo`` and
``local-workrequesting-tuned-fifo`` schedulers also their starting
``hpx.idle_backoff_rounds_scale`` and their tuner's entries
(``hpx.scheduler_tuner.<key>``). The scheduler is named as
:option:`--hpx:queuing` names it; the tuner is ``adaptive-spin`` for the
``local-priority-tuned-fifo`` and ``local-workrequesting-tuned-fifo``
schedulers if that is one of the parts of ``hpx.scheduler_tuner``, whatever
the others, ``static`` otherwise, and ``none`` for all other schedulers. The
section is empty by default, so that every pool uses the plain settings. Values
that are not a number or are negative are ignored. The entries are usually
given in a configuration file (:option:`--hpx:config`); on the command line
they are new entries and need the ``!`` that forces one, for instance
``--hpx:ini=hpx.idle_tuning.local-priority-fifo.none.min_idle_backoff_time!=60``.

.. code-block:: ini

   [hpx.idle_tuning.local-priority-fifo.none]
   max_idle_backoff_time = 1000
   min_idle_backoff_time = 50

   [hpx.idle_tuning.local-priority-fifo.none.32]
   min_idle_backoff_time = 60

.. _ini_hpx_idle_tuning:

.. list-table::

   * * Property
     * Description
   * * ``hpx.idle_tuning.<scheduler>.<tuner>[.<number of workers>].max_idle_backoff_time``
     * The value of this property replaces ``hpx.max_idle_backoff_time`` for the
       pools it applies to.
   * * ``hpx.idle_tuning.<scheduler>.<tuner>[.<number of workers>].min_idle_backoff_time``
     * The value of this property replaces ``hpx.min_idle_backoff_time`` for the
       pools it applies to.
   * * ``hpx.idle_tuning.<scheduler>.<tuner>[.<number of workers>].fast_idle_cap_time``
     * The value of this property replaces ``hpx.fast_idle_cap_time`` for the
       pools it applies to.
   * * ``hpx.idle_tuning.<tuned scheduler>.<tuner>[.<number of workers>].idle_backoff_rounds_scale``
     * The value of this property replaces ``hpx.idle_backoff_rounds_scale``
       for the pools of ``local-priority-tuned-fifo`` or
       ``local-workrequesting-tuned-fifo`` it applies to: the scale the tuner
       starts from. A value
       that isn't a number is an error.
   * * ``hpx.idle_tuning.<tuned scheduler>.<tuner>[.<number of workers>].<key>``
     * The value of this property replaces ``hpx.scheduler_tuner.<key>`` for
       the tuner of the pools of ``local-priority-tuned-fifo`` or
       ``local-workrequesting-tuned-fifo`` it applies to, for instance
       ``adaptive-spin.wake_cost`` and ``adaptive-spin.spin_weight`` of the
       ``adaptive-spin`` tuner (see
       :ref:`ini_hpx_scheduler_tuner`). Unlike the other entries it is taken
       as it is written, so a value the tuner can't read is an error.

The ``hpx.tuning`` configuration section
........................................

A file of tuned settings written by ``hpx_tune`` (see :ref:`hpx_tune`) records
what it was measured on in its section ``[hpx.tuning.fingerprint]``: the
processor, the numbers of sockets, NUMA domains, cores and processing units,
the operating system, the version and build of |hpx|, the compiler, and the
versions of the libraries |hpx| uses (Boost, hwloc, MPI, ...). At startup
locality 0 compares these entries with the host it runs on, once for the
application, except the commit and build type of |hpx| and the compiler's full
version, which only ``hpx_tune --check`` compares (a rebuild of the same
version of |hpx|, or with a patch release of the compiler, keeps the
settings), and the host's name, which is recorded for information only; a
library is compared only where both the file and the host have it. If any of
them differs, it prints a warning to the standard error stream that lists the
differences, and uses the settings anyway. The file also records the version
of its format in ``hpx.tuning.file_version``.

.. code-block:: ini

   [hpx.tuning]
   check_fingerprint = 1

.. _ini_hpx_tuning:

.. list-table::

   * * Property
     * Description
   * * ``hpx.tuning.check_fingerprint``
     * If ``0``, the runtime doesn't compare a configuration's
       ``[hpx.tuning.fingerprint]`` with the host. The default is ``1``.
   * * ``hpx.tuning.file_version``
     * The version of the format of a file of tuned settings, written by
       ``hpx_tune``. If it is newer than this version of |hpx| knows, the
       runtime prints a warning at startup (on locality 0) and ignores what it
       doesn't know of the file; if it is older, it prints a warning that
       settings that moved since aren't read. A file of tuned settings sets it; it has no
       default.
   * * ``hpx.tuning.fingerprint.<entry>``
     * What the tuned settings were measured on, written by ``hpx_tune``, one
       entry each (``cpu_model``, ``cores``, ``hpx_version`` and others).

The ``hpx.thread_queue`` configuration section
..............................................

.. important::

   These settings control internal values used by the thread scheduling queues
   in the |hpx| scheduler. You should not modify these settings unless you know
   exactly what you are doing. :ref:`thread_scheduler_configuration` explains
   how they work together.

.. code-block:: ini

   [hpx.thread_queue]
   max_thread_count = ${HPX_THREAD_QUEUE_MAX_THREAD_COUNT:1000}
   min_tasks_to_steal_pending = ${HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_PENDING:0}
   min_tasks_to_steal_staged = ${HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_STAGED:0}
   min_tasks_to_steal_pending_early = ${HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_PENDING_EARLY:4}
   min_tasks_to_steal_staged_early = ${HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_STAGED_EARLY:10}
   idle_loop_count_steal_staged = ${HPX_IDLE_LOOP_COUNT_STEAL_STAGED:30}
   min_add_new_count = ${HPX_THREAD_QUEUE_MIN_ADD_NEW_COUNT:10}
   max_add_new_count = ${HPX_THREAD_QUEUE_MAX_ADD_NEW_COUNT:10}
   min_delete_count = ${HPX_THREAD_QUEUE_MIN_DELETE_COUNT:10}
   max_delete_count = ${HPX_THREAD_QUEUE_MAX_DELETE_COUNT:1000}
   max_terminated_threads = ${HPX_THREAD_QUEUE_MAX_TERMINATED_THREADS:100}
   init_threads_count = ${HPX_THREAD_QUEUE_INIT_THREADS_COUNT:10}
   cached_threads_count = ${HPX_THREAD_QUEUE_CACHED_THREADS_COUNT:1000}

.. _ini_hpx_thread_queue:

.. list-table::

   * * Property
     * Description
   * * ``hpx.thread_queue.max_thread_count``
     * The value of this property limits the number of |hpx| threads a queue
       converts staged tasks into, see :ref:`thread_scheduler_conversion`. A
       queue without pending threads always converts at least
       ``hpx.thread_queue.min_add_new_count`` tasks. ``0`` removes the limit.
   * * ``hpx.thread_queue.min_tasks_to_steal_pending``
     * The value of this property defines the number of pending |hpx| threads
       that have to be available before other worker threads are allowed to
       steal them. The default is to allow stealing always. Values larger than
       ``1`` can leave threads queued behind a long running |hpx| thread
       indefinitely, see :ref:`thread_scheduler_pending_steal`.
   * * ``hpx.thread_queue.min_tasks_to_steal_pending_early``
     * The value of this property defines the number of pending |hpx| threads
       that have to be available before other worker threads are allowed to
       steal them (local priority queue scheduler only, normal priority
       threads only, not in fast idle mode). This avoids that all idle worker
       threads contend on the few threads a worker has just converted. The
       minimum is ignored for a worker that doesn't get to its few threads.
       ``0`` turns this off. See :ref:`thread_scheduler_pending_steal`.
   * * ``hpx.thread_queue.min_tasks_to_steal_staged``
     * The value of this property defines the number of staged |hpx| tasks that
       need to be available before other worker threads are allowed to steal
       them. The default is to allow stealing always. A worker thread always
       converts its own staged tasks.
   * * ``hpx.thread_queue.idle_loop_count_steal_staged``
     * The value of this property defines the idle-loop counter value after
       which a worker thread starts stealing staged |hpx| tasks from other
       worker threads (local priority queue and work-requesting schedulers
       only; values above ``hpx.max_idle_loop_count / 2`` are limited to it).
       The counter advances once per empty scheduling loop iteration. In fast
       idle mode each iteration counts as ``1 + hpx.max_idle_loop_count /
       1024`` of them against this threshold until the worker thread takes the
       first step of its idle backoff, so a small threshold may be passed in
       one iteration, and a worker thread that has backed off is past it (and
       past ``hpx.max_idle_loop_count / 2``).
       The local and shared priority schedulers steal staged tasks right away.
       The local priority queue scheduler bypasses this threshold in fast idle
       mode because it steals directly while scanning victim queues. A
       work-requesting scheduler instead carries the threshold result in its
       request, so in fast idle mode it is passed sooner but not bypassed. See
       :ref:`thread_scheduler_staged_steal`.
   * * ``hpx.thread_queue.min_tasks_to_steal_staged_early``
     * The value of this property defines the number of staged |hpx| tasks that
       need to be available before other worker threads are allowed to steal
       them (local priority queue and work-requesting schedulers only). Fast
       idle mode disables this minimum for the local priority queue scheduler,
       but not for work-requesting schedulers. Leaving a few staged tasks to
       the worker thread they were placed on keeps them close to the data in
       that core's caches. The minimum is ignored for a worker that doesn't get
       to its few staged tasks. See :ref:`thread_scheduler_staged_steal`.
   * * ``hpx.thread_queue.min_add_new_count``
     * The value of this property defines the minimal number of staged tasks
       converted into |hpx| threads at a time, see
       :ref:`thread_scheduler_conversion`. It is limited to
       ``hpx.thread_queue.max_add_new_count``.
   * * ``hpx.thread_queue.max_add_new_count``
     * The value of this property defines the maximal number of staged tasks
       converted into |hpx| threads at a time, both when a worker thread
       converts its own tasks and when it steals staged tasks.
   * * ``hpx.thread_queue.min_delete_count``
     * The value of this property defines the minimal number of terminated
       |hpx| threads to clean up at a time, see
       :ref:`thread_scheduler_recycling`. It is limited to
       ``hpx.thread_queue.max_delete_count``.
   * * ``hpx.thread_queue.max_delete_count``
     * The value of this property defines the maximal number of terminated
       |hpx| threads to clean up at a time.
   * * ``hpx.thread_queue.max_terminated_threads``
     * The value of this property defines the number of terminated |hpx|
       threads in a queue above which all of them are cleaned up.
   * * ``hpx.thread_queue.init_threads_count``
     * The value of this property defines the number of |hpx| thread objects
       each queue creates when its worker thread starts.
   * * ``hpx.thread_queue.cached_threads_count``
     * The value of this property defines the maximal number of cleaned up
       |hpx| thread objects each queue keeps for reuse per stack size.

The ``hpx.task_size_chunk_size`` configuration section
......................................................

The entries of this section replace the defaults of the executor parameters
``hpx::execution::experimental::task_size_chunk_size``, see
:ref:`task_sizes`, for instance with the values the benchmark
``task_size_chunk_size_sweep_test`` prints for a machine, or with those
``hpx_tune`` measures for it (see :ref:`hpx_tune_chunk` and
:ref:`hpx_tune_memory`). They are empty by default, which stands for the
defaults compiled into |hpx|.

Their numbers are read like all numbers of the configuration, with the
conversions of the C library, which follow the locale set for numbers
(``LC_NUMERIC``), the C locale unless the application sets another. A
fraction is written with a decimal point, as in the C locale (``2.5``). An
application that sets a locale whose decimal separator is not a point (for
instance with ``std::setlocale``) before |hpx| reads its configuration has
the entries with a fraction ignored, as values that are not numbers; it
should set that locale only after |hpx| has started.

.. code-block:: ini

   [hpx.task_size_chunk_size]
   min_chunk_time_us = ${HPX_TASK_SIZE_CHUNK_SIZE_MIN_CHUNK_TIME_US}
   chunks_per_core = ${HPX_TASK_SIZE_CHUNK_SIZE_CHUNKS_PER_CORE}
   copy_bytes_per_ns = ${HPX_TASK_SIZE_CHUNK_SIZE_COPY_BYTES_PER_NS}
   copy_bytes_per_ns_l1 = ${HPX_TASK_SIZE_CHUNK_SIZE_COPY_BYTES_PER_NS_L1}
   copy_bytes_per_ns_l2 = ${HPX_TASK_SIZE_CHUNK_SIZE_COPY_BYTES_PER_NS_L2}
   copy_bytes_per_ns_l3 = ${HPX_TASK_SIZE_CHUNK_SIZE_COPY_BYTES_PER_NS_L3}
   copy_bytes_per_ns_memory = ${HPX_TASK_SIZE_CHUNK_SIZE_COPY_BYTES_PER_NS_MEMORY}
   in_place_bytes_per_ns_l1 = ${HPX_TASK_SIZE_CHUNK_SIZE_IN_PLACE_BYTES_PER_NS_L1}
   in_place_bytes_per_ns_l2 = ${HPX_TASK_SIZE_CHUNK_SIZE_IN_PLACE_BYTES_PER_NS_L2}
   in_place_bytes_per_ns_l3 = ${HPX_TASK_SIZE_CHUNK_SIZE_IN_PLACE_BYTES_PER_NS_L3}
   in_place_bytes_per_ns_memory = ${HPX_TASK_SIZE_CHUNK_SIZE_IN_PLACE_BYTES_PER_NS_MEMORY}
   min_iteration_time_ps = ${HPX_TASK_SIZE_CHUNK_SIZE_MIN_ITERATION_TIME_PS}
   core_cost_ns = ${HPX_TASK_SIZE_CHUNK_SIZE_CORE_COST_NS}
   start_cost_ns = ${HPX_TASK_SIZE_CHUNK_SIZE_START_COST_NS}
   continuation_cost_ns = ${HPX_TASK_SIZE_CHUNK_SIZE_CONTINUATION_COST_NS}

.. _ini_hpx_task_size_chunk_size:

.. list-table::

   * * Property
     * Description
   * * ``hpx.task_size_chunk_size.min_chunk_time_us``
     * The value of this property defines the minimal run time of a chunk, in
       microseconds, up to ``1000000`` (one second). The default is ``2.5``,
       and ``1`` for the suspending fork-join executors (see
       ``hpx.task_size_chunk_size.<executor>.core_cost_ns`` below).
   * * ``hpx.task_size_chunk_size.chunks_per_core``
     * The value of this property defines the number of chunks each core gets
       for load balancing, from ``1`` up to ``1024``. The default is ``8``.
   * * ``hpx.task_size_chunk_size.copy_bytes_per_ns``
     * The value of this property defines the number of bytes a core copies in
       a nanosecond, from ``1`` up to ``4096``, each byte read and written. The
       algorithms that copy, move, fill, swap or reverse builtin elements, and
       those that call a builtin arithmetic function object or comparison
       (``std::plus``, ``std::less`` and the like) on them, derive the run time of an iteration from it, from
       the bytes the iteration reads and writes (see :ref:`task_sizes`). The
       default is ``16``, about the rate for data that is not in the caches.
   * * ``hpx.task_size_chunk_size.copy_bytes_per_ns_l1``,
       ``hpx.task_size_chunk_size.copy_bytes_per_ns_l2``,
       ``hpx.task_size_chunk_size.copy_bytes_per_ns_l3``
     * The value of each of these properties defines the number of bytes a
       core copies in a nanosecond, from ``1`` up to ``4096``, if the data
       is in the cache of that level. The run time of a loop takes the rate
       of the last level (the cache above the first processing unit, if at
       least half of the cores the worker threads run on share it) if the
       whole loop's data fits that cache. Where each few cores have a last
       level of their own, as on many AMD processors, most of the data of a
       larger pool is in the caches of other cores, as slow to reach as
       memory: there, only loops whose whole data fits the largest cache a
       core has to itself take the rate of the last level.
       The rates of the levels a core has to itself (``_l1`` and ``_l2`` on
       most machines) are accepted but not used: a loop's data is in them
       only if the same cores touched it last, which a loop doesn't know, and
       with their rate a loop over data that other cores wrote would run on
       too few cores. Empty by default: such data is copied at
       ``copy_bytes_per_ns``.
   * * ``hpx.task_size_chunk_size.copy_bytes_per_ns_memory``
     * The value of this property defines the number of bytes a core copies in
       a nanosecond, from ``1`` up to ``4096``, for loops that don't take the
       rate of the last level. Empty by default: such data is copied at
       ``copy_bytes_per_ns``. Without this entry and the one of the last
       level, ``copy_bytes_per_ns`` is the rate for all data.
   * * ``hpx.task_size_chunk_size.in_place_bytes_per_ns_l1``,
       ``hpx.task_size_chunk_size.in_place_bytes_per_ns_l2``,
       ``hpx.task_size_chunk_size.in_place_bytes_per_ns_l3``,
       ``hpx.task_size_chunk_size.in_place_bytes_per_ns_memory``
     * The value of each of these properties defines the number of bytes a
       core changes in place in a nanosecond, from ``1`` up to ``4096``, each
       byte read and written back (counted as for a copy, so that the rates
       compare), if the data is in the cache of that level or, for
       ``_memory``, in memory. The run time of a loop that writes the
       elements it reads (``replace``, ``reverse``,
       ``swap_ranges``, ``transform`` into its input) takes this rate instead
       of the copy rate: such a loop skips the read for ownership of a
       separate output and runs faster than a copy where the data is in a
       shared cache or in memory. The level is picked as for the copy rates,
       by the bytes the loop touches, and only the rates of the last level
       and of memory are used. Empty by default: such data is changed at the
       copy rate of the same level.
   * * ``hpx.task_size_chunk_size.min_iteration_time_ps``
     * The value of this property defines the minimal run time, in
       picoseconds, up to ``1000000``, of an iteration that calls a builtin
       arithmetic function object or comparison on the elements it reads and
       writes, whatever the time of its bytes (a loop over chars is not
       faster than one cycle per element). Empty by default: an iteration has
       the run time of its bytes.
   * * ``hpx.task_size_chunk_size.core_cost_ns``
     * The value of this property defines what each core a loop runs on
       costs it, in nanoseconds, up to ``1000000``. If it is set, a loop runs
       on as many cores as the square root of its run time on one core over
       this cost (up to all of them); the minimal run time of a chunk then
       only limits the size of the chunks. Empty by default: a loop gets a
       core for each ``chunks_per_core`` chunks of the minimal run time,
       except on ``parallel_executor``, which uses ``710``, and on the
       suspending fork-join executors, which use ``230`` (see
       ``hpx.task_size_chunk_size.<executor>.core_cost_ns`` below).
   * * ``hpx.task_size_chunk_size.start_cost_ns``
     * The value of this property defines what starting the cores of a loop
       costs it (waking the workers, starting the parallel region), in
       nanoseconds, up to ``1000000``. A loop whose run time on one core is
       shorter runs on the calling thread. Empty by default: no such limit,
       except on ``parallel_executor``, which uses ``12000``, and on the
       suspending fork-join executors, which use ``3000`` (see
       ``hpx.task_size_chunk_size.<executor>.core_cost_ns`` below).
   * * ``hpx.task_size_chunk_size.continuation_cost_ns``
     * The value of this property defines what a task that waits for another
       one costs beyond its work, in nanoseconds, up to ``1000000``: the time
       from the other task finishing to this one running on a worker that
       is idle until then (waking the worker, scheduling the task). An
       algorithm that runs a chain of such tasks (each started by the
       previous one) compares the chain's length times this cost with the
       time it saves by running the tasks on more than one core. It is
       returned by ``get_chunking_costs`` as ``continuation_cost``. Empty or
       ``0`` by default, which stands for the defaults compiled into |hpx|,
       measured on Linux: ``3800`` for ``parallel_executor``, which wakes
       another worker for a continuation, and ``350`` for the fork-join
       executors, which run it on the thread that finished the task before
       it, and for other executors; ``hpx_tune`` measures the value of a machine (see
       :ref:`hpx_tune_chunk`). A ``0`` in the entries of an executor below
       stands for the more general value as well.
   * * ``hpx.task_size_chunk_size.<executor>.min_chunk_time_us``
     * The value of this property defines the minimal run time of a chunk, in
       microseconds, for the loops of one executor, in place of
       ``hpx.task_size_chunk_size.min_chunk_time_us``. ``<executor>`` is
       ``parallel`` for ``parallel_executor``, ``fork_join`` for
       ``fork_join_executor`` and ``suspending_fork_join`` for
       ``suspending_fork_join_executor`` and
       ``shared_suspending_fork_join_executor`` (which uses the entries of
       ``parallel`` for the loops it runs through a ``parallel_executor``,
       while its shared instance runs another loop). Not set by default.
   * * ``hpx.task_size_chunk_size.<executor>.<pool size>.min_chunk_time_us``
     * The value of this property defines the minimal run time of a chunk, in
       microseconds, for the loops of one executor that runs on ``<pool size>``
       worker threads, in place of the entry above. Not set by default.
   * * ``hpx.task_size_chunk_size.<executor>.core_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.start_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.continuation_cost_ns``
     * The values of these properties define the cost of a core, the cost
       of starting the cores and the cost of a continuation, in
       nanoseconds, for one executor (with the names of
       ``<executor>.min_chunk_time_us``), in place of
       ``hpx.task_size_chunk_size.core_cost_ns``,
       ``hpx.task_size_chunk_size.start_cost_ns`` and
       ``hpx.task_size_chunk_size.continuation_cost_ns``. They depend on the
       executor, the number of its worker threads and the operating system;
       ``hpx_tune`` measures them (see :ref:`hpx_tune_chunk`). Not set by
       default. Without any entry of ``parallel`` or ``suspending_fork_join``
       for the minimal run time of a chunk, the cost of a core or the cost
       of starting the cores, these executors use defaults of their own,
       measured on Linux, each in place of the general property only while
       that is not set (the general core and start costs count as not set
       when they are empty or ``0``; an explicit minimal run time of ``0``
       counts as set): ``parallel_executor`` a core cost of ``710`` and a
       start cost of ``12000`` nanoseconds, the suspending fork-join
       executors a minimal run time of ``1`` microsecond, a core cost of
       ``230`` and a start cost of ``3000`` nanoseconds. The worker threads
       of the suspending fork-join executors wait for the next loop, so
       starting them costs less than starting the tasks of
       ``parallel_executor``. With one of these entries
       (as ``hpx_tune`` writes them), the general properties and their
       defaults apply to the values it doesn't set. Executors of modules
       outside the core library may register defaults of their own (with
       ``register_executor_kind_defaults``), which apply in the same way.
       Those of an executor that runs its chunks on a device (an
       accelerator) apply instead of the general properties, which describe
       the host, each where no entry of the executor sets the value.
   * * ``hpx.task_size_chunk_size.<executor>.<pool size>.core_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.<pool size>.start_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.<pool size>.continuation_cost_ns``
     * The values of these properties define the same costs for one executor
       that runs on ``<pool size>`` worker threads, in place of the entries
       above. Not set by default.
   * * ``hpx.task_size_chunk_size.<executor>.<composition>.min_chunk_time_us``,
       ``hpx.task_size_chunk_size.<executor>.<composition>.core_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.<composition>.start_cost_ns``,
       ``hpx.task_size_chunk_size.<executor>.<composition>.continuation_cost_ns``
     * The values of these properties define the same values for one
       executor whose worker threads run on cores of the given kinds, for
       processors with cores of more than one kind (for instance
       performance and efficiency cores). ``<composition>`` lists the number
       of worker threads on cores of each kind as ``<number>k<kind>``,
       joined by ``_``: ``5k0_5k1`` for 5 worker threads on cores of kind 0
       and 5 on cores of kind 1, ``10k1`` for 10 on cores of kind 1. The
       kinds are those of the topology, from 0 for the most energy
       efficient where it can rank them. An executor whose pool has the
       given composition uses these values in place of those for its number
       of worker threads, whatever the pool is called: the values describe
       the cores, not the application's pools. On a machine whose cores
       are all of one kind, no ``<composition>`` is written: such values
       are given as the entries for ``<pool size>``, and entries for a
       ``<composition>`` are ignored there. Not set by default.
   * * ``hpx.task_size_chunk_size.<executor>.cores_by_work_us``,
       ``hpx.task_size_chunk_size.<executor>.<pool size>.cores_by_work_us``,
       ``hpx.task_size_chunk_size.<executor>.<composition>.cores_by_work_us``
     * The value of these properties is a table of the number of cores a
       loop gets on one executor by its work, the run time of the loop on
       one core: ``<work in us>:<cores>`` breakpoints separated by commas,
       in strictly increasing work, taken in whole picoseconds. A loop gets
       the cores of the last breakpoint at or below its work, one core below
       the first, at most as many as the executor has. For instance, ``2:2,8:4,32:16`` runs a
       loop of less than 2 us on one core, one of 2 to 8 us on two cores,
       one of 8 to 32 us on four and longer ones on 16. The table replaces
       the number of cores computed from the costs above; it is looked up
       like them, for the executor's composition, else its number of worker
       threads, else for all numbers. The table describes ordinary loops.
       ``inclusive_scan`` and ``exclusive_scan`` pay 700 ns more for each
       core, so they get fewer cores, with a table as well as without one: if
       the executor has a cost of a core (``core_cost_ns``), their work is
       multiplied by that cost over the cost plus 700 ns before it is looked
       up (a table that gives longer loops fewer cores can give them more
       cores). A value that is not such a table is ignored. Not set by
       default.

The ``hpx.sensors`` configuration section
............................................

These settings are for the performance counters ``/sensors/power`` (see
:ref:`its description <power_sensor_counter>`) and ``/sensors/energy`` (see
:ref:`its description <energy_sensor_counter>`), which are available on Linux
only. Normally none of them has to be set.

.. code-block:: ini

    [hpx.sensors]
    path = /sys

    [hpx.sensors.max_power]
    <device> = <watts>

.. _ini_hpx_sensors:

.. list-table::

   * * Property
     * Description
   * * ``hpx.sensors.path``
     * The directory where Linux shows its devices. The sensors for the power
       are looked for in ``class/hwmon`` there, the events for the energy of the
       processors in ``bus/event_source/devices/power``. The default is
       ``/sys``. Another one is mainly useful for tests.
   * * ``hpx.sensors.max_power.<device>``
     * A device that has failed can show an impossibly high value, and reading
       from it may be harmful. If a number of watts is set for a device, a value
       above it is invalid, and the process doesn't read the sensor again after
       the first time that it doesn't get a valid value in time. Other
       processes, for instance other localities on the same machine, can still
       read it, and so can a new start of the application, or a counter created
       after the device got another directory. ``<device>`` is the name of the
       device or of its directory in ``/sys/class/hwmon``. The limit holds
       whichever of the two names the counter uses; if both have one, the lower
       one counts. The setting is used when a counter is created, so it has no
       effect on counters that exist already. It is taken from the configuration
       of the :term:`locality` that has the device. ``/statistics`` counters go
       on with the values they have. ``0`` means no limit, which is the default
       for all devices but ``blackhole``, for which it is ``600``. Only a
       setting for the name ``blackhole`` can raise or remove that one. A name
       with a dot in it needs the full key, it can't be used in a section.

|hpx| doesn't know these settings before it has loaded the component that uses
them. So on the command line they need ``!=`` instead of ``=``, as in
``--hpx:ini=hpx.sensors.max_power.amdgpu!=300``. A misspelt name is not noticed
then. The log of |hpx| tells the limit when a counter is created (level
``info``), and why a sensor isn't read any more (level ``warning``).

The ``hpx.components`` configuration section
............................................

.. code-block:: ini

    [hpx.components]
    load_external = ${HPX_LOAD_EXTERNAL_COMPONENTS:1}

.. _ini_hpx_components:

.. list-table::

   * * Property
     * Description
   * * ``hpx.components.load_external``
     * This entry defines whether external components will be loaded on this
       :term:`locality`. This entry is normally set to ``1``, and usually there is
       no need to directly change this value. It is automatically set to ``0`` for
       a dedicated :term:`AGAS` server :term:`locality`.

Additionally, the section ``hpx.components`` will be populated with the
information gathered from all found components. The information loaded for each
of the components will contain at least the following properties:

.. code-block:: ini

    [hpx.components.<component_instance_name>]
    name = <component_name>
    path = <full_path_of_the_component_module>
    enabled = $[hpx.components.load_external]

.. _ini_hpx_components_custom:

.. list-table::

   * * Property
     * Description
   * * ``hpx.components.<component_instance_name>.name``
     * This is the name of a component, usually the same as the second argument
       to the macro used while registering the component with
       :c:macro:`HPX_REGISTER_COMPONENT`. Set by the component factory.
   * * ``hpx.components.<component_instance_name>.path``
     * This is either the full path file name of the component module or the
       directory the component module is located in. In this case, the component
       module name will be derived from the property
       ``hpx.components.<component_instance_name>.name``. Set by the component
       factory.
   * * ``hpx.components.<component_instance_name>.enabled``
     * This setting explicitly enables or disables the component. This is an
       optional property. |Hpx| assumes that the component is enabled if it is
       not defined.

The value for ``<component_instance_name>`` is usually the same as for the
corresponding ``name`` property. However, generally it can be defined to any
arbitrary instance name. It is used to distinguish between different ini
sections, one for each component.

The ``hpx.parcel`` configuration section
........................................

.. code-block:: ini

    [hpx.parcel]
    address = ${HPX_PARCEL_SERVER_ADDRESS:<hpx_initial_ip_address>}
    port = ${HPX_PARCEL_SERVER_PORT:<hpx_initial_ip_port>}
    bootstrap = ${HPX_PARCEL_BOOTSTRAP:<hpx_parcel_bootstrap>}
    max_connections = ${HPX_PARCEL_MAX_CONNECTIONS:<hpx_parcel_max_connections>}
    max_connections_per_locality = ${HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY:<hpx_parcel_max_connections_per_locality>}
    max_message_size = ${HPX_PARCEL_MAX_MESSAGE_SIZE:<hpx_parcel_max_message_size>}
    max_outbound_message_size = ${HPX_PARCEL_MAX_OUTBOUND_MESSAGE_SIZE:<hpx_parcel_max_outbound_message_size>}
    array_optimization = ${HPX_PARCEL_ARRAY_OPTIMIZATION:1}
    zero_copy_optimization = ${HPX_PARCEL_ZERO_COPY_OPTIMIZATION:$[hpx.parcel.array_optimization]}
    zero_copy_receive_optimization = ${HPX_PARCEL_ZERO_COPY_RECEIVE_OPTIMIZATION:$[hpx.parcel.array_optimization]}
    async_serialization = ${HPX_PARCEL_ASYNC_SERIALIZATION:1}
    fast_path = ${HPX_PARCEL_FAST_PATH:-1}
    message_handlers = ${HPX_PARCEL_MESSAGE_HANDLERS:0}
    device_conduit = ${HPX_PARCEL_DEVICE_CONDUIT:auto}
    conduit_host_chunks = ${HPX_PARCEL_CONDUIT_HOST_CHUNKS:1}
    conduit_host_threshold = ${HPX_PARCEL_CONDUIT_HOST_THRESHOLD:1048576}

.. _ini_hpx_parcel:

.. list-table::

   * * Property
     * Description
   * * ``hpx.parcel.address``
     * This property defines the default IP address to be used for the :term:`parcel`
       layer to listen to. This IP address will be used as long as no other
       values are specified (for instance, using the :option:`--hpx:hpx` command
       line option). The expected format is any valid IP address or domain name
       format that can be resolved into an IP address. The default depends on
       the compile time preprocessor constant ``HPX_INITIAL_IP_ADDRESS``
       (``"127.0.0.1"``). A :term:`locality` that is reachable on several
       networks can be given a comma separated list of addresses (for instance,
       ``accel-host,lan-host``) for the TCP parcelport, see
       :ref:`tcp_multiple_addresses`.
   * * ``hpx.parcel.port``
     * This property defines the default IP port to be used for the :term:`parcel` layer
       to listen to. This IP port will be used as long as no other values are
       specified (for instance using the :option:`--hpx:hpx` command line
       option). The default depends on the compile time preprocessor
       constant ``HPX_INITIAL_IP_PORT`` (``7910``).
   * * ``hpx.parcel.bootstrap``
     * This property defines which parcelport type should be used during
       application bootstrap. The default depends on the compile time
       preprocessor constant ``HPX_PARCEL_BOOTSTRAP`` (``"tcp"``).
   * * ``hpx.parcel.max_connections``
     * This property defines how many network connections between different
       localities are overall kept alive by each :term:`locality`. The
       default depends on the compile time preprocessor constant
       ``HPX_PARCEL_MAX_CONNECTIONS`` (``512``).
   * * ``hpx.parcel.max_connections_per_locality``
     * This property defines the maximum number of network connections that one
       :term:`locality` will open to another :term:`locality`. The default depends
       on the compile time preprocessor constant
       ``HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY`` (``4``).
   * * ``hpx.parcel.max_message_size``
     * This property defines the maximum allowed message size that will be
       transferrable through the :term:`parcel` layer. The default depends on the
       compile time preprocessor constant ``HPX_PARCEL_MAX_MESSAGE_SIZE``
       (``1000000000`` bytes).
   * * ``hpx.parcel.max_outbound_message_size``
     * This property defines the maximum allowed outbound coalesced message size
       that will be transferrable through the parcel layer. The default depends
       on the compile time preprocessor constant
       ``HPX_PARCEL_MAX_OUTBOUND_MESSAGE_SIZE`` (``1000000`` bytes).
   * * ``hpx.parcel.array_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       array optimizations during serialization of :term:`parcel` data. The default is
       ``1``. If |hpx| was configured with
       ``HPX_SERIALIZATION_WITH_ALL_TYPES_ARE_BITWISE_SERIALIZABLE=ON``, array
       optimizations can't be disabled; a value of ``0`` disables the zero copy
       optimizations only.
   * * ``hpx.parcel.zero_copy_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations during serialization of :term:`parcel` data. The default
       is the same value as set for ``hpx.parcel.array_optimization``.
   * * ``hpx.parcel.zero_copy_receive_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations on the receiving end during de-serialization of
       :term:`parcel` data. The default is the same value as set for
       ``hpx.parcel.zero_copy_optimization``.
   * * ``hpx.parcel.zero_copy_serialization_threshold``
     * This property defines the threshold value (in bytes) starting at which the
       serialization layer will apply zero-copy optimizations for serialized
       entities. The default value is defined by the preprocessor constant
       ``HPX_ZERO_COPY_SERIALIZATION_THRESHOLD``.
   * * ``hpx.parcel.async_serialization``
     * This property defines whether this :term:`locality` is allowed to spawn a
       new thread for serialization (this is both for encoding and decoding
       parcels). The default is ``1``.
   * * ``hpx.parcel.device_conduit``
     * This property selects the device conduit that moves the zero-copy chunks
       of device memory of :term:`parcel`\ s between localities below the
       parcelports (for instance ``ucx`` or ``nccl``, if compiled in), or
       ``none``. A :term:`locality` uses one device conduit at a time, for all
       its parcelports and all destinations: several conduits compiled in
       are alternatives, of which this property selects one at startup. Each
       :term:`locality` publishes the name of its conduit with
       its endpoints; device data goes through the conduit only to localities
       that use the same one, otherwise through the parcelport. The default,
       ``auto``, selects ``ucx`` where |hpx| is built with the UCX device
       conduit (``HPX_WITH_DEVICE_CONDUIT_UCX``) and does not use MPI in the
       process (as the MPI parcelport does; a process can't use two UCX
       libraries, and the MPI parcelport moves device memory itself), and
       ``none`` otherwise. If the conduit selected this way can't start, the
       :term:`locality` continues without one.
   * * ``hpx.parcel.conduit_host_chunks``
     * This property defines whether the device conduit also moves zero-copy
       chunks of host memory of at least ``hpx.parcel.conduit_host_threshold``
       bytes, for objects that accept their data after their de-serialization
       (arrays, for instance ``std::vector`` and ``serialize_buffer`` of
       bitwise serializable types), if the conduit moves host memory (``ucx``
       does). It is set per parcelport with
       ``hpx.parcel.<parcelport>.conduit_host_chunks`` (defaulting to this
       value) and published with the parcelport's endpoint (only where the
       parcelport also receives zero-copy chunks, see
       ``hpx.parcel.zero_copy_receive_optimization``: the data then arrives
       after the de-serialization, as zero-copy chunks do): a sender uses the
       conduit for host chunks only to destinations whose endpoint for the same
       parcelport says they receive them that way, and once the conduit has
       found that it reaches the destination (until then, and if it doesn't,
       the parcelport moves them). For destinations on the same node and on
       other nodes the parcelport's value can differ:
       ``hpx.parcel.<parcelport>.same_node.conduit_host_chunks`` and
       ``hpx.parcel.<parcelport>.other_nodes.conduit_host_chunks`` (both
       defaulting to ``hpx.parcel.<parcelport>.conduit_host_chunks``); each
       :term:`locality` publishes its node with its endpoints, and both sides
       use their value for the class the other one is in. Useful for the TCP
       parcelport on networks the conduit can use directly (RDMA). The
       default is ``1``: with the default device conduit (``auto``, ``ucx``
       unless |hpx| uses MPI), large host chunks go through UCX. Conduits
       that move device memory only (``nccl``) ignore it. ``hpx_tune`` measures
       it for the TCP and MPI parcelports of a machine (see
       :ref:`hpx_tune_parcel`).
   * * ``hpx.parcel.conduit_host_threshold``
     * This property defines the smallest chunk of host memory (in bytes) the
       device conduit moves if ``hpx.parcel.conduit_host_chunks`` is set; the
       same for all parcelports. ``hpx.parcel.same_node.conduit_host_threshold``
       and ``hpx.parcel.other_nodes.conduit_host_threshold`` (both defaulting
       to this value) set it for destinations on the sender's node and on
       other nodes. The default is ``1048576``. ``hpx_tune`` measures it for
       a machine (see :ref:`hpx_tune_parcel`).
   * * ``hpx.parcel.fast_path``
     * This property defines which parcels a parcelport that sends parcels
       immediately (MPI with ``sendimm=1`` in its section, LCI, LCW, GASNet,
       OpenSHMEM) encodes in one pass, without the preprocessing pass, if the
       destination can take the :term:`parcel` now and the parcel has no
       serialization filter: ``-1`` those whose arguments need no
       preprocessing pass (``hpx::traits::needs_preprocessing``), ``1``
       every parcel, ``0`` none (every parcel takes both passes).
       A parcel with a value that needs the preprocessing pass (a managed
       ``id_type``, a future or ``task_group`` that is not ready, data the
       device conduit (``hpx.parcel.device_conduit``) moves to the
       destination or would move once it is ready to, the device memory of
       a ``thrust::device_vector`` a host copy is made of) stops that encode
       and takes the usual path; the work of the stopped encode is lost. A
       save function of a user type that relies on the preprocessing pass
       must call ``ar.defer_to_preprocessing()`` before any side effect and,
       if it returns ``true``, return without saving anything.
       The default is ``-1``.
   * * ``hpx.parcel.message_handlers``
     * This property defines whether message handlers are loaded. The default is
       ``0``.
   * * ``hpx.parcel.max_background_threads``
     * This property defines how many cores should be used to perform background
       operations. The default is ``-1`` (all cores).

The following settings relate to the TCP/IP parcelport.

.. code-block:: ini

   [hpx.parcel.tcp]
   enable = ${HPX_HAVE_PARCELPORT_TCP:$[hpx.parcel.enabled]}
   array_optimization = ${HPX_PARCEL_TCP_ARRAY_OPTIMIZATION:$[hpx.parcel.array_optimization]}
   zero_copy_optimization = ${HPX_PARCEL_TCP_ZERO_COPY_OPTIMIZATION:$[hpx.parcel.zero_copy_optimization]}
   zero_copy_receive_optimization = ${HPX_PARCEL_TCP_ZERO_COPY_RECEIVE_OPTIMIZATION:$[hpx.parcel.zero_copy_receive_optimization]}
   zero_copy_serialization_threshold =  ${HPX_PARCEL_TCP_ZERO_COPY_SERIALIZATION_THRESHOLD:$[hpx.parcel.zero_copy_serialization_threshold]}
   async_serialization = ${HPX_PARCEL_TCP_ASYNC_SERIALIZATION:$[hpx.parcel.async_serialization]}
   parcel_pool_size = ${HPX_PARCEL_TCP_PARCEL_POOL_SIZE:$[hpx.threadpools.parcel_pool_size]}
   max_connections =  ${HPX_PARCEL_TCP_MAX_CONNECTIONS:$[hpx.parcel.max_connections]}
   max_connections_per_locality = ${HPX_PARCEL_TCP_MAX_CONNECTIONS_PER_LOCALITY:$[hpx.parcel.max_connections_per_locality]}
   max_message_size =  ${HPX_PARCEL_TCP_MAX_MESSAGE_SIZE:$[hpx.parcel.max_message_size]}
   max_outbound_message_size =  ${HPX_PARCEL_TCP_MAX_OUTBOUND_MESSAGE_SIZE:$[hpx.parcel.max_outbound_message_size]}
   max_background_threads =  ${HPX_PARCEL_TCP_MAX_BACKGROUND_THREADS:$[hpx.parcel.max_background_threads]}
   connect_timeout = ${HPX_PARCEL_TCP_CONNECT_TIMEOUT:10000}
   flush_timeout = ${HPX_PARCEL_TCP_FLUSH_TIMEOUT:30000}

.. _ini_hpx_parcel_tcp:

.. list-table::

   * * Property
     * Description
   * * ``hpx.parcel.tcp.enable``
     * Enables the use of the default TCP parcelport. Note that the initial
       bootstrap of the overall |hpx| application will be performed using the
       default TCP connections. This parcelport is enabled by default. This will
       be disabled only if MPI is enabled (see below).
   * * ``hpx.parcel.tcp.array_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       array optimizations in the TCP/IP parcelport during serialization of
       parcel data. The default is the same value as set for
       ``hpx.parcel.array_optimization``.
   * * ``hpx.parcel.tcp.zero_copy_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations during serialization of
       parcel data. The default is the same value as set for
       ``hpx.parcel.zero_copy_optimization``.
   * * ``hpx.parcel.tcp.zero_copy_receive_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations on the receiving end in the TCP/IP parcelport during
       de-serialization of :term:`parcel` data. The default is the same value as set
       for ``hpx.parcel.zero_copy_optimization``.
   * * ``hpx.parcel.tcp.zero_copy_serialization_threshold``
     * This property defines the threshold value (in bytes) starting at which the
       serialization layer will apply zero-copy optimizations for serialized
       entities. The default is the same value as set for
       ``hpx.parcel.zero_copy_serialization_threshold``.
   * * ``hpx.parcel.tcp.async_serialization``
     * This property defines whether this :term:`locality` is allowed to spawn a
       new thread for serialization in the TCP/IP parcelport (this is both for
       encoding and decoding parcels). The default is the same value as set for
       ``hpx.parcel.async_serialization``.
   * * ``hpx.parcel.tcp.parcel_pool_size``
     * The value of this property defines the number of OS threads created for
       the internal parcel thread pool of the TCP :term:`parcel` port. The default is
       taken from ``hpx.threadpools.parcel_pool_size``.
   * * ``hpx.parcel.tcp.max_connections``
     * This property defines how many network connections between different
       localities are overall kept alive by each :term:`locality`. The
       default is taken from ``hpx.parcel.max_connections``.
   * * ``hpx.parcel.tcp.max_connections_per_locality``
     * This property defines the maximum number of network connections that one
       :term:`locality` will open to another :term:`locality`. The default is
       taken from ``hpx.parcel.max_connections_per_locality``.
   * * ``hpx.parcel.tcp.max_message_size``
     * This property defines the maximum allowed message size that will be
       transferrable through the :term:`parcel` layer. The default is taken from
       ``hpx.parcel.max_message_size``.
   * * ``hpx.parcel.tcp.max_outbound_message_size``
     * This property defines the maximum allowed outbound coalesced message size
       that will be transferrable through the :term:`parcel` layer. The default is
       taken from ``hpx.parcel.max_outbound_connections``.
   * * ``hpx.parcel.tcp.max_background_threads``
     * This property defines how many cores should be used to perform background
       operations. The default is taken from ``hpx.parcel.max_background_threads``.
   * * ``hpx.parcel.tcp.connect_timeout``
     * This property defines the time limit (in milliseconds) of one attempt to
       connect to a :term:`locality` that has several addresses (see
       :ref:`tcp_multiple_addresses`): the addresses that have not answered
       when it expires count as unreachable. ``0`` leaves the time limit to the
       operating system. It does not apply to localities with a single address,
       which are connected to as before. The default is ``10000``.
   * * ``hpx.parcel.tcp.flush_timeout``
     * Maximum time, in milliseconds, to wait for TCP parcels to finish during
       parcelport shutdown. At the deadline, the parcelport cancels outstanding
       writes and acknowledgement waits and fails queued parcels. A write
       handler that already completed retains its result. The default is
       30000 milliseconds. Values above 600000 milliseconds are limited to
       600000. Set the value to 0 to wait without a deadline.

The following settings relate to the MPI parcelport. These settings take effect
only if the compile time constant ``HPX_HAVE_PARCELPORT_MPI`` is set (the
equivalent CMake variable is ``HPX_WITH_PARCELPORT_MPI`` and has to be set to
``ON``).

.. code-block:: ini

   [hpx.parcel.mpi]
   enable = ${HPX_HAVE_PARCELPORT_MPI:$[hpx.parcel.enabled]}
   env = ${HPX_HAVE_PARCELPORT_MPI_ENV:MV2_COMM_WORLD_RANK,PMI_RANK,OMPI_COMM_WORLD_SIZE,ALPS_APP_PE,PALS_NODEID}
   multithreaded = ${HPX_HAVE_PARCELPORT_MPI_MULTITHREADED:1}
   rank = <MPI_rank>
   processor_name = <MPI_processor_name>
   array_optimization = ${HPX_HAVE_PARCEL_MPI_ARRAY_OPTIMIZATION:$[hpx.parcel.array_optimization]}
   zero_copy_optimization = ${HPX_HAVE_PARCEL_MPI_ZERO_COPY_OPTIMIZATION:$[hpx.parcel.zero_copy_optimization]}
   zero_copy_receive_optimization = ${HPX_HAVE_PARCEL_MPI_ZERO_COPY_RECEIVE_OPTIMIZATION:$[hpx.parcel.zero_copy_receive_optimization]}
   zero_copy_serialization_threshold =  ${HPX_PARCEL_MPI_ZERO_COPY_SERIALIZATION_THRESHOLD:$[hpx.parcel.zero_copy_serialization_threshold]}
   use_io_pool = ${HPX_HAVE_PARCEL_MPI_USE_IO_POOL:$1}
   async_serialization = ${HPX_HAVE_PARCEL_MPI_ASYNC_SERIALIZATION:$[hpx.parcel.async_serialization]}
   parcel_pool_size = ${HPX_HAVE_PARCEL_MPI_PARCEL_POOL_SIZE:$[hpx.threadpools.parcel_pool_size]}
   max_connections =  ${HPX_HAVE_PARCEL_MPI_MAX_CONNECTIONS:$[hpx.parcel.max_connections]}
   max_connections_per_locality = ${HPX_HAVE_PARCEL_MPI_MAX_CONNECTIONS_PER_LOCALITY:$[hpx.parcel.max_connections_per_locality]}
   max_message_size =  ${HPX_HAVE_PARCEL_MPI_MAX_MESSAGE_SIZE:$[hpx.parcel.max_message_size]}
   max_outbound_message_size =  ${HPX_HAVE_PARCEL_MPI_MAX_OUTBOUND_MESSAGE_SIZE:$[hpx.parcel.max_outbound_message_size]}
   max_background_threads =  ${HPX_PARCEL_MPI_MAX_BACKGROUND_THREADS:$[hpx.parcel.max_background_threads]}
   sendimm = ${HPX_HAVE_PARCELPORT_MPI_SENDIMM:0}
   ack_handshake = 0
   flush_timeout = ${HPX_HAVE_PARCELPORT_MPI_FLUSH_TIMEOUT:30000}
   max_header_receives = ${HPX_HAVE_PARCELPORT_MPI_MAX_HEADER_RECEIVES:0}
   device_memory = ${HPX_HAVE_PARCELPORT_MPI_DEVICE_MEMORY:1}
   send_device_memory = ${HPX_HAVE_PARCELPORT_MPI_SEND_DEVICE_MEMORY:1}
   receive_device_memory = ${HPX_HAVE_PARCELPORT_MPI_RECEIVE_DEVICE_MEMORY:1}

.. _ini_hpx_parcel_mpi:

.. list-table::

   * * Property
     * Description
   * * ``hpx.parcel.mpi.enable``
     * Enables the use of the MPI parcelport. |hpx| tries to detect if the
       application was started within a parallel MPI environment. If the
       detection was successful, the MPI parcelport is enabled by default. To
       explicitly disable the MPI parcelport, set to 0. Note that the initial
       bootstrap of the overall |hpx| application will be performed using MPI as
       well.
   * * ``hpx.parcel.mpi.env``
     * This property influences which environment variables (separated by commas)
       will be analyzed to find out whether the application was invoked by MPI.
   * * ``hpx.parcel.mpi.multithreaded``
     * This property is used to determine what threading mode to use when
       initializing MPI. If this setting is ``0``, |hpx| will initialize MPI with
       ``MPI_THREAD_SINGLE``. If the value is not equal to ``0``, |hpx| will
       initialize MPI with ``MPI_THREAD_MULTI``.
   * * ``hpx.parcel.mpi.rank``
     * This property will be initialized to the MPI rank of the
       :term:`locality`.
   * * ``hpx.parcel.mpi.processor_name``
     * This property will be initialized to the MPI processor name of the
       :term:`locality`.
   * * ``hpx.parcel.mpi.array_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       array optimizations in the MPI parcelport during serialization of
       :term:`parcel` data. The default is the same value as set for
       ``hpx.parcel.array_optimization``.
   * * ``hpx.parcel.mpi.zero_copy_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations in the MPI parcelport during serialization of
       parcel data. The default is the same value as set for
       ``hpx.parcel.zero_copy_optimization``.
   * * ``hpx.parcel.mpi.zero_copy_receive_optimization``
     * This property defines whether this :term:`locality` is allowed to utilize
       zero copy optimizations on the receiving end in the MPI parcelport during
       de-serialization of :term:`parcel` data. The default is the same value as
       set for ``hpx.parcel.zero_copy_optimization``.
   * * ``hpx.parcel.mpi.zero_copy_serialization_threshold``
     * This property defines the threshold value (in bytes) starting at which the
       serialization layer will apply zero-copy optimizations for serialized
       entities. The default is the same value as set for
       ``hpx.parcel.zero_copy_serialization_threshold``.
   * * ``hpx.parcel.mpi.use_io_pool``
     * This property can be set to run the progress thread inside of |hpx| threads
       instead of a separate thread pool. The default is ``1``.
   * * ``hpx.parcel.mpi.async_serialization``
     * This property defines whether this :term:`locality` is allowed to spawn a
       new thread for serialization in the MPI parcelport (this is both for
       encoding and decoding parcels). The default is the same value as set for
       ``hpx.parcel.async_serialization``.
   * * ``hpx.parcel.mpi.parcel_pool_size``
     * The value of this property defines the number of OS threads created for
       the internal parcel thread pool of the MPI :term:`parcel` port. The default is
       taken from ``hpx.threadpools.parcel_pool_size``.
   * * ``hpx.parcel.mpi.max_connections``
     * This property defines how many network connections between different
       localities are overall kept alive by each :term:`locality`. The
       default is taken from ``hpx.parcel.max_connections``.
   * * ``hpx.parcel.mpi.max_connections_per_locality``
     * This property defines the maximum number of network connections that one
       :term:`locality` will open to another :term:`locality`. The default is
       taken from ``hpx.parcel.max_connections_per_locality``.
   * * ``hpx.parcel.mpi.max_message_size``
     * This property defines the maximum allowed message size that will be
       transferrable through the :term:`parcel` layer. The default is taken from
       ``hpx.parcel.max_message_size``.
   * * ``hpx.parcel.mpi.max_outbound_message_size``
     * This property defines the maximum allowed outbound coalesced message size
       that will be transferrable through the :term:`parcel` layer. The default is
       taken from ``hpx.parcel.max_outbound_connections``.
   * * ``hpx.parcel.mpi.max_background_threads``
     * This property defines how many cores should be used to perform background
       operations. The default is taken from ``hpx.parcel.max_background_threads``.
   * * ``hpx.parcel.mpi.sendimm``
     * This property makes the MPI parcelport send each parcel as soon as it
       is put, encoded in one pass where possible, instead of queuing the
       parcels and sending them over the connections of its cache. The
       one-pass encode starts with a buffer as large as what fits into the
       header message (``hpx.parcel.mpi.zero_copy_serialization_threshold``
       less the header's fixed part), so that a parcel sent in one message
       doesn't have to grow it. The default is taken from
       ``HPX_HAVE_PARCELPORT_MPI_SENDIMM`` (``0`` if not defined).
   * * ``hpx.parcel.mpi.ack_handshake``
     * This property enables acknowledgement handshakes for parcels
       transmitted via MPI to serialize delivery and avoid race conditions
       in multithreaded MPI environments. The default is 0 (disabled).
   * * ``hpx.parcel.mpi.flush_timeout``
     * Maximum time, in milliseconds, to wait for parcels during parcelport
       shutdown while no send completes, e.g. because another :term:`locality`
       has stopped responding. After that the parcelport fails the queued
       parcels and doesn't wait for the messages being sent anymore. The
       :term:`locality` still can't exit until all others have stopped as well:
       most MPI launchers end the whole application if one of its processes
       exits early. The default is 30000 milliseconds. Values above 600000
       milliseconds are limited to 600000. Set the value to 0 to wait without a
       deadline.
   * * ``hpx.parcel.mpi.max_header_receives``
     * This property defines the number of concurrent MPI wildcard receive
       buffers pre-posted for incoming parcel headers. The default is taken
       from ``HPX_HAVE_PARCELPORT_MPI_MAX_HEADER_RECEIVES`` (``0`` if not
       defined). A value of ``0`` automatically sizes the pool based on the
       communicator size: ``min(64, max(16, 2 * communicator_size))``.
   * * ``hpx.parcel.mpi.device_memory``
     * This property defines whether the MPI parcelport sends and receives
       device (GPU) memory directly, if the MPI library supports it (CUDA- or
       ROCm-aware MPI, see ``HPX_WITH_PARCELPORT_CUDA_SUPPORT`` and
       ``HPX_WITH_PARCELPORT_HIP_SUPPORT``). Otherwise device data is staged
       through pinned host memory. The default is ``1``.
   * * ``hpx.parcel.mpi.send_device_memory``
     * This property defines whether the MPI parcelport sends device memory
       directly (if ``hpx.parcel.mpi.device_memory`` allows it). Set it to
       ``0`` on systems where the network card reads device memory much slower
       than host memory (e.g. if it is not attached to the same PCIe switch as
       the GPU): the data is then copied to pinned host memory first. The
       default is ``1``.
   * * ``hpx.parcel.mpi.receive_device_memory``
     * This property defines whether the MPI parcelport receives into device
       memory directly (if ``hpx.parcel.mpi.device_memory`` allows it),
       whatever memory the sender sent the data from. The default is ``1``.

The following settings relate to the OpenSHMEM parcelport. These settings take
effect only if the compile time constant ``HPX_HAVE_PARCELPORT_OPENSHMEM`` is set
(the equivalent CMake variable is ``HPX_WITH_PARCELPORT_OPENSHMEM`` and has to be
set to ``ON``). See :ref:`openshmem_pp_settings` for their description.

.. code-block:: ini

   [hpx.parcel.openshmem]
   enable = $[hpx.parcel.enable]
   mtu = ${HPX_HAVE_PARCELPORT_OPENSHMEM_MTU:<hpx_with_parcelport_openshmem_mtu>}
   slots = ${HPX_HAVE_PARCELPORT_OPENSHMEM_SLOTS:<hpx_with_parcelport_openshmem_slots>}
   symmetric_memory_size = 268435456
   stop_timeout = 30
   flush_timeout = 30000
   checksum = 1
   uniform_check = 1
   scan_window = 8
   worker_progress = 1
   sendimm = 1
   remote_delivery = 0
   progress_interval = 16
   io_pool_size = 2

.. _tcp_multiple_addresses:

Localities on several networks
..............................

A host can be attached to more than one network, for instance to a LAN and to
a separate network that connects it to accelerator nodes. If the
:term:`locality` running there is to be reached from localities started on
machines of either network, it has to be reachable under more than one
address. For the TCP parcelport, ``hpx.parcel.address`` (and with it
:option:`--hpx:hpx`), as well as ``hpx.agas.address`` (:option:`--hpx:agas`,
``HPX_AGAS_SERVER_ADDRESS``), accept a comma separated list of addresses or
host names. All addresses share one port, which may be given once at the end
of the list:

.. code-block:: shell-session

   $ ./app --hpx:hpx=accel-host,lan-host:7910 --hpx:expect-connecting-localities

A :term:`locality` that is given a single address behaves exactly as it always
did: it listens on that address only, and that address is the one it
advertises.

A :term:`locality` that is given several addresses listens on all network
interfaces (on the IPv4 wildcard address, or on the IPv6 one, which accepts
IPv4 connections as well, if one of the addresses is an IPv6 address). It
advertises the list it was given, so the list must contain only addresses
under which the host can be reached. Make sure that the port isn't reachable
from networks it shouldn't be reached from, for instance with a firewall.

Another :term:`locality` that connects to it tries all of its addresses at the
same time and uses whichever connection is established first. An address that
can't be reached from there (because it belongs to a network the connecting
host isn't attached to) doesn't delay the connection. The address that worked
is tried first, and alone, the next time a connection to the same
:term:`locality` is made; if that fails, all addresses are tried again. An
attempt is limited by ``hpx.parcel.tcp.connect_timeout``. As for a single
address, a refused connection is retried for a while (the destination may
still be starting); addresses that did not answer within the time limit are
not tried again in the same attempt. With ``hpx.enable_fault_tolerance``, a
destination is reported as gone only if none of its addresses could be
reached.

A :term:`locality` started with
``hpx::components::process::launch_connecting_locality`` gets the list of the
launching :term:`locality` in ``HPX_AGAS_SERVER_ADDRESS``, so it can connect to
it from either network.

Localities that use lists of addresses can't exchange messages with localities
built with an older version of |hpx|: the serialized form of a TCP
:term:`locality` address has changed.

The ``hpx.agas`` configuration section
......................................

.. code-block:: ini

   [hpx.agas]
   address = ${HPX_AGAS_SERVER_ADDRESS:<hpx_initial_ip_address>}
   port = ${HPX_AGAS_SERVER_PORT:<hpx_initial_ip_port>}
   service_mode = hosted
   dedicated_server = 0
   max_pending_refcnt_requests = ${HPX_AGAS_MAX_PENDING_REFCNT_REQUESTS:<hpx_initial_agas_max_pending_refcnt_requests>}
   use_caching = ${HPX_AGAS_USE_CACHING:1}
   use_range_caching = ${HPX_AGAS_USE_RANGE_CACHING:1}
   local_cache_size = ${HPX_AGAS_LOCAL_CACHE_SIZE:<hpx_agas_local_cache_size>}
   rpc_timeout = ${HPX_AGAS_RPC_TIMEOUT:60000}

.. REVIEW regarding hpx.agas.address and hpx.agas.port: Technically, I believe
   --hpx:agas sets this parameter, this may need to be reworded.

.. _ini_hpx_agas:

.. list-table::

   * * Property
     * Description
   * * ``hpx.agas.address``
     * This property defines the default IP address to be used for the
       :term:`AGAS` root server. This IP address will be used as long as no
       other values are specified (for instance, using the :option:`--hpx:agas`
       command line option). The expected format is any valid IP address or
       domain name format that can be resolved into an IP address. The default
       depends on the compile time preprocessor constant
       ``HPX_INITIAL_IP_ADDRESS`` (``"127.0.0.1"``). If the :term:`AGAS` root
       server is reachable on several networks, this is a comma separated list
       of its addresses, see :ref:`tcp_multiple_addresses`.
   * * ``hpx.agas.port``
     * This property defines the default IP port to be used for the :term:`AGAS`
       root server. This IP port will be used as long as no other values are
       specified (for instance, using the :option:`--hpx:agas` command line
       option). The default depends on the compile time preprocessor constant
       ``HPX_INITIAL_IP_PORT`` (``7009``).
   * * ``hpx.agas.service_mode``
     * This property specifies what type of :term:`AGAS` service is running on
       this :term:`locality`. Currently, two modes exist. The :term:`locality`
       that acts as the :term:`AGAS` server runs in ``bootstrap`` mode. All other
       localities are in ``hosted`` mode.
   * * ``hpx.agas.dedicated_server``
     * This property specifies whether the :term:`AGAS` server is exclusively
       running :term:`AGAS` services and not hosting any application components.
       It is a boolean value. Set to ``1`` if
       :option:`--hpx:run-agas-server-only` is present.
   * * ``hpx.agas.max_pending_refcnt_requests``
     * This property defines the number of reference counting requests
       (increments or decrements) to buffer. The default depends on the compile
       time preprocessor constant
       ``HPX_INITIAL_AGAS_MAX_PENDING_REFCNT_REQUESTS`` (``4096``).
   * * ``hpx.agas.use_caching``
     * This property specifies whether a software address translation cache is
       used. It is a boolean value. Defaults to ``1``.
   * * ``hpx.agas.use_range_caching``
     * This property specifies whether range-based caching is used by the
       software address translation cache. This property is ignored if
       `hpx.agas.use_caching` is false. It is a boolean value. Defaults to ``1``.
   * * ``hpx.agas.local_cache_size``
     * This property defines the size of the software address translation cache
       for :term:`AGAS` services. This property is ignored
       if ``hpx.agas.use_caching`` is false. Note that if
       ``hpx.agas.use_range_caching`` is true, this size will refer to the
       maximum number of ranges stored in the cache, not the number of entries
       spanned by the cache. The default depends on the compile time
       preprocessor constant ``HPX_AGAS_LOCAL_CACHE_SIZE`` (``4096``).
   * * ``hpx.agas.rpc_timeout``
     * This property specifies the timeout (in milliseconds) for :term:`AGAS`
       RPC requests. Defaults to ``60000`` ms. This property can be configured
       at startup (e.g., ``--hpx:ini=hpx.agas.rpc_timeout=val``), set through
       the ``HPX_AGAS_RPC_TIMEOUT`` environment variable, or updated at
       runtime via the atomic setter ``hpx::agas::set_rpc_timeout()``.

The ``hpx.supervision`` configuration section
.............................................

This section exists only if |hpx| was built with ``HPX_WITH_SUPERVISION=ON``.

.. code-block:: ini

   [hpx.supervision]
   failure_detection_timeout = ${HPX_SUPERVISION_FAILURE_DETECTION_TIMEOUT:60000}

.. _ini_hpx_supervision:

.. list-table::

   * * Property
     * Description
   * * ``hpx.supervision.failure_detection_timeout``
     * This property specifies the poll timeout (in milliseconds) of the
       supervision failure detector. A locality sends a heartbeat every fourth
       of it, and a peer that stays silent is fenced after about twice the
       timeout. It is also the default timeout of
       ``hpx::supervision::await_terminal()``. All localities should use the
       same value. Raise it if a locality can be busy for longer than the
       default, for instance with long computations on |hpx| threads that
       don't yield. Values that aren't positive integers are ignored, and the
       default is used instead, and values above a day (``86400000`` ms) are
       used as a day. Defaults to ``60000`` ms. This property can be
       configured at startup (e.g.,
       ``--hpx:ini=hpx.supervision.failure_detection_timeout=val``), set
       through the ``HPX_SUPERVISION_FAILURE_DETECTION_TIMEOUT`` environment
       variable, or changed at runtime on the calling locality with
       ``hpx::supervision::set_failure_detection_timeout()``. See
       :ref:`supervision_failure_detection_timeout` for details.

The ``hpx.termination_detection`` configuration section
.......................................................

.. code-block:: ini

   [hpx.termination_detection]
   send_timeout = ${HPX_TERMINATION_DETECTION_SEND_TIMEOUT:}

.. _ini_hpx_termination_detection:

.. list-table::

   * * Property
     * Description
   * * ``hpx.termination_detection.send_timeout``
     * This property specifies the time limit (in milliseconds) the
       distributed termination detection, which runs when the runtime shuts
       down, starts with for handing its token to another locality. A send
       that doesn't complete in time counts as failed, and the token is
       handed to the next locality instead. Not all parcelports report a
       failed send, so without a limit the termination detection could wait
       for a locality that is gone. As the locality may only be slow, such a
       probe is unsuccessful, and termination detection asks the locality
       again in its next probe. The same holds for a send that fails for any
       reason other than the locality being gone (disconnected, or no longer
       known to :term:`AGAS`). After every probe in which a send timed out,
       the limit doubles for the next probe, up to the value of
       ``hpx.agas.rpc_timeout`` (a starting value above that is kept as it
       is), so that termination detection completes also over links that
       are consistently slower than the starting value. After two probes in
       a row without a timed-out send, the limit goes back to its starting
       value.
       The time the locality that started termination detection waits for its
       token to come back is derived from the current limit as well. If its
       probes are unsuccessful for longer than the starting value, it also
       looks for localities that connected late and are lost by now, and
       removes those for which the parcelport reported this twice in a row
       (only if |hpx| was configured with ``HPX_WITH_FORCE_DISCONNECT=ON``). A
       locality that doesn't answer at all is not removed, and can still keep
       the runtime from shutting down. Valid
       values are ``1`` to ``86400000``, other values are rejected. By
       default, the property is not set (empty), and the limit starts at the
       value of ``hpx.agas.rpc_timeout`` divided by ``16`` (``3750`` ms with
       the default of ``hpx.agas.rpc_timeout``). This property can be
       configured at startup (e.g.,
       ``--hpx:ini=hpx.termination_detection.send_timeout=val``) or set
       through the ``HPX_TERMINATION_DETECTION_SEND_TIMEOUT`` environment
       variable.

The ``hpx.commandline`` configuration section
.............................................

The following table lists the definition of all pre-defined command line option
shortcuts. For more information about commandline options, see the section
:ref:`commandline`.

.. code-block:: ini

   [hpx.commandline]
   aliasing = ${HPX_COMMANDLINE_ALIASING:1}
   allow_unknown = ${HPX_COMMANDLINE_ALLOW_UNKNOWN:0}

   [hpx.commandline.aliases]
   -a = --hpx:agas
   -c = --hpx:console
   -h = --hpx:help
   -I = --hpx:ini
   -l = --hpx:localities
   -p = --hpx:app-config
   -q = --hpx:queuing
   -r = --hpx:run-agas-server
   -t = --hpx:threads
   -v = --hpx:version
   -w = --hpx:worker
   -x = --hpx:hpx
   -0 = --hpx:node=0
   -1 = --hpx:node=1
   -2 = --hpx:node=2
   -3 = --hpx:node=3
   -4 = --hpx:node=4
   -5 = --hpx:node=5
   -6 = --hpx:node=6
   -7 = --hpx:node=7
   -8 = --hpx:node=8
   -9 = --hpx:node=9

.. note::

  The short options listed above are disabled by default if the application
  is built using ``#include <hpx/hpx_main.hpp>``. See :ref:`minimal` for more
  information.
  The rationale behind this is that in this case the user's application may
  handle its own command line options, since |hpx| passes all unknown options
  to ``main()``. Short options like ``-t`` are prone to create ambiguities regarding
  what the application will support.
  Hence, the user should instead rely on the corresponding long options like
  ``--hpx:threads`` in such a case.

.. _ini_hpx_shortuts:

.. list-table::

   * * Property
     * Description
   * * ``hpx.commandline.aliasing``
     * Enable command line aliases as defined in the section
       ``hpx.commandline.aliases`` (see below). Defaults to ``1``.
   * * ``hpx.commandline.allow_unknown``
     * Allow for unknown command line options to be passed through to
       ``hpx_main()`` Defaults to ``0``.
   * * ``hpx.commandline.aliases.-a``
     * On the commandline ``-a`` expands to: :option:`--hpx:agas`.
   * * ``hpx.commandline.aliases.-c``
     * On the commandline ``-c`` expands to: :option:`--hpx:console`.
   * * ``hpx.commandline.aliases.-h``
     * On the commandline ``-h`` expands to: :option:`--hpx:help`.
   * * ``hpx.commandline.aliases.--help``
     * On the commandline ``--help`` expands to: :option:`--hpx:help`.
   * * ``hpx.commandline.aliases.-I``
     * On the commandline ``-I`` expands to: :option:`--hpx:ini`.
   * * ``hpx.commandline.aliases.-l``
     * On the commandline ``-l`` expands to: :option:`--hpx:localities`.
   * * ``hpx.commandline.aliases.-p``
     * On the commandline ``-p`` expands to: :option:`--hpx:app-config`.
   * * ``hpx.commandline.aliases.-q``
     * On the commandline ``-q`` expands to: :option:`--hpx:queuing`.
   * * ``hpx.commandline.aliases.-r``
     * On the commandline ``-r`` expands to: :option:`--hpx:run-agas-server`.
   * * ``hpx.commandline.aliases.-t``
     * On the commandline ``-t`` expands to: :option:`--hpx:threads`.
   * * ``hpx.commandline.aliases.-v``
     * On the commandline ``-v`` expands to: :option:`--hpx:version`.
   * * ``hpx.commandline.aliases.--version``
     * On the commandline ``--version`` expands to: :option:`--hpx:version`.
   * * ``hpx.commandline.aliases.-w``
     * On the commandline ``-w`` expands to: :option:`--hpx:worker`.
   * * ``hpx.commandline.aliases.-x``
     * On the commandline ``-x`` expands to: :option:`--hpx:hpx`.
   * * ``hpx.commandline.aliases.-0``
     * On the commandline ``-0`` expands to: :option:`--hpx:node`\ ``=0``.
   * * ``hpx.commandline.aliases.-1``
     * On the commandline ``-1`` expands to: :option:`--hpx:node`\ ``=1``.
   * * ``hpx.commandline.aliases.-2``
     * On the commandline ``-2`` expands to: :option:`--hpx:node`\ ``=2``.
   * * ``hpx.commandline.aliases.-3``
     * On the commandline ``-3`` expands to: :option:`--hpx:node`\ ``=3``.
   * * ``hpx.commandline.aliases.-4``
     * On the commandline ``-4`` expands to: :option:`--hpx:node`\ ``=4``.
   * * ``hpx.commandline.aliases.-5``
     * On the commandline ``-5`` expands to: :option:`--hpx:node`\ ``=5``.
   * * ``hpx.commandline.aliases.-6``
     * On the commandline ``-6`` expands to: :option:`--hpx:node`\ ``=6``.
   * * ``hpx.commandline.aliases.-7``
     * On the commandline ``-7`` expands to: :option:`--hpx:node`\ ``=7``.
   * * ``hpx.commandline.aliases.-8``
     * On the commandline ``-8`` expands to: :option:`--hpx:node`\ ``=8``.
   * * ``hpx.commandline.aliases.-9``
     * On the commandline ``-9`` expands to: :option:`--hpx:node`\ ``=9``.

.. _loading_ini_files:

Loading INI files
-----------------

During startup and after the internal database has been initialized as
described in the section :ref:`config_defaults`, |hpx| will try to locate and
load additional ini files to be used as a source for configuration properties.
This allows for a wide spectrum of additional customization possibilities by
the user and system administrators. The sequence of locations where |hpx|
will try loading the ini files is well defined and documented in this section.
All ini files found are merged into the internal configuration database.
The merge operation itself conforms to the rules as described in the section
:ref:`ini_format`.

#. Load all component shared libraries found in the directories specified by the
   property ``hpx.component_path`` and retrieve their default configuration
   information (see section :ref:`loading_components` for more details). This
   property can refer to a list of directories separated by ``':'`` (Linux,
   Android, and MacOS) or by ``';'`` (Windows).
#. Load all files named ``hpx.ini`` in the directories referenced by the property
   ``hpx.master_ini_path`` This property can refer to a list of directories
   separated by ``':'`` (Linux, Android, and MacOS) or by ``';'`` (Windows).
#. Load a file named ``.hpx.ini`` in the current working directory, e.g., the
   directory the application was invoked from.
#. Load a file referenced by the environment variable ``HPX_INI``. This variable
   is expected to provide the full path name of the ini configuration file (if
   any).
#. Load a file named ``/etc/hpx.ini``. This lookup is done on non-Windows systems
   only.
#. Load a file named ``.hpx.ini`` in the home directory of the current user,
   e.g., the directory referenced by the environment variable ``HOME``.
#. Load a file named ``.hpx.ini`` in the directory referenced by the environment
   variable ``PWD``.
#. Load the file specified on the command line using the option
   :option:`--hpx:config`.
#. Load all properties specified on the command line using the option
   :option:`--hpx:ini`. The properties will be added to the database in the
   same sequence as they are specified on the command line. The format for those
   options is, for instance, :option:`--hpx:ini`\ ``=hpx.default_stack_size=0x4000``. In
   addition to the explicit command line options, this will set the following
   properties as implied from other settings:

   * ``hpx.parcel.address`` and ``hpx.parcel.port`` as set by
     :option:`--hpx:hpx`
   * ``hpx.agas.address``, ``hpx.agas.port`` and ``hpx.agas.service_mode`` as
     set by :option:`--hpx:agas`
   * ``hpx.program_name`` and ``hpx.cmd_line`` will be derived from the actual
     command line
   * ``hpx.os_threads`` and ``hpx.localities`` as set by
      :option:`--hpx:threads` and :option:`--hpx:localities`
   * ``hpx.runtime_mode`` will be derived from any explicit
     :option:`--hpx:console`, :option:`--hpx:worker`, or :option:`--hpx:connect`,
     or it will be derived from other settings, such as :option:`--hpx:node`
     ``=0``, which implies :option:`--hpx:console`.
#. Load files based on the pattern ``*.ini`` in all directories listed by the
   property ``hpx.ini_path``. All files found during this search will be merged.
   The property ``hpx.ini_path`` can hold a list of directories separated by
   ``':'`` (on Linux or Mac) or ``';'`` (on Windows).
#. Load the file specified on the command line using the option
   :option:`--hpx:app-config`. Note that this file will be merged as the content
   for a top level section ``[application]``.

.. note::

   Any changes made to the configuration database caused by one of the steps
   will influence the loading process for all subsequent steps. For instance, if
   one of the ini files loaded changes the property ``hpx.ini_path``, this will
   influence the directories searched in step 9 as described above.

.. important::

   The |hpx| core library will verify that all configuration settings specified
   on the command line (using the :option:`--hpx:ini` option) will be checked
   for validity. That means that the library will accept only *known*
   configuration settings. This is to protect the user from unintentional typos
   while specifying those settings. This behavior can be overwritten by
   appending a ``'!'`` to the configuration key, thus forcing the setting to be
   entered into the configuration database. For instance: :option:`--hpx:ini`\
   ``=hpx.foo! = 1``

If any of the environment variables or files listed above are not found, the
corresponding loading step will be silently skipped.

.. _loading_components:

Loading components
==================

|hpx| relies on loading application specific components during the runtime of an
application. Moreover, |hpx| comes with a set of preinstalled components
supporting basic functionalities useful for almost every application. Any
component in |hpx| is loaded from a shared library, where any of the shared
libraries can contain more than one component type. During startup, |hpx| tries
to locate all available components (e.g., their corresponding shared libraries)
and creates an internal component registry for later use. This section describes
the algorithm used by |hpx| to locate all relevant shared libraries on a system.
As described, this algorithm is customizable by the configuration properties
loaded from the ini files (see section :ref:`loading_ini_files`).

Loading components is a two-stage process. First |hpx| tries to locate all
component shared libraries, loads those, and generates a default configuration
section in the internal configuration database for each component found. For
each found component the following information is generated:

.. code-block:: ini

    [hpx.components.<component_instance_name>]
    name = <name_of_shared_library>
    path = $[component_path]
    enabled = $[hpx.components.load_external]
    default = 1

The values in this section correspond to the expected configuration information
for a component as described in the section :ref:`config_defaults`.

In order to locate component shared libraries, |hpx| will try loading all
shared libraries (files with the platform specific extension of a shared
library, Linux: ``*.so``, Windows: ``*.dll``, MacOS: ``*.dylib`` found in the
directory referenced by the ini property ``hpx.component_path``).

This first step corresponds to step 1) during the process of filling the
internal configuration database with default information as described in section
:ref:`loading_ini_files`.

After all of the configuration information has been loaded, |hpx| performs the
second step in terms of loading components. During this step, |hpx| scans all
existing configuration sections
``[hpx.component.<some_component_instance_name>]`` and instantiates a special
factory object for each of the successfully located and loaded components.
During the application's life time, these factory objects are responsible for
creating new and discarding old instances of the component they are associated with.
This step is performed after step 11) of the process of filling the internal
configuration database with default information as described in section
:ref:`loading_ini_files`.

.. _component_example:

Application specific component example
--------------------------------------

This section assumes there is a simple application component that exposes
one member function as a component action. The header file ``app_server.hpp``
declares the C++ type to be exposed as a component. This type has a member
function ``print_greeting()``, which is exposed as an action
``print_greeting_action``. We assume the source files for this example are
located in a directory referenced by ``$APP_ROOT``:

.. code-block:: c++

   // file: $APP_ROOT/app_server.hpp
   #include <hpx/hpx.hpp>
   #include <hpx/include/iostreams.hpp>

   namespace app
   {
       // Define a simple component exposing one action 'print_greeting'
       class HPX_COMPONENT_EXPORT server
         : public hpx::components::component_base<server>
       {
           void print_greeting ()
           {
               hpx::cout << "Hey, how are you?\n" << std::flush;
           }

           // Component actions need to be declared, this also defines the
           // type 'print_greeting_action' representing the action.
           HPX_DEFINE_COMPONENT_ACTION(server, print_greeting, print_greeting_action);
       };
   }

   // Declare boilerplate code required for each of the component actions.
   HPX_REGISTER_ACTION_DECLARATION(app::server::print_greeting_action);

The corresponding source file contains mainly macro invocations that define the
boilerplate code needed for |hpx| to function properly:

.. code-block:: c++

   // file: $APP_ROOT/app_server.cpp
   #include "app_server.hpp"

   // Define boilerplate required once per component module.
   HPX_REGISTER_COMPONENT_MODULE();

   // Define factory object associated with our component of type 'app::server'.
   HPX_REGISTER_COMPONENT(app::server, app_server);

   // Define boilerplate code required for each of the component actions. Use the
   // same argument as used for HPX_REGISTER_ACTION_DECLARATION above.
   HPX_REGISTER_ACTION(app::server::print_greeting_action);

The following gives an example of how the component can be used. Here, one
instance of the ``app::server`` component is created on the current :term:`locality` and
the exposed action ``print_greeting_action`` is invoked using the global id of the
newly created instance. Note that no special code is required to delete the
component instance after it is not needed anymore. It will be deleted
automatically when its last reference goes out of scope (shown in the example below at
the closing brace of the block surrounding the code):

.. code-block:: c++

   // file: $APP_ROOT/use_app_server_example.cpp
   #include <hpx/hpx_init.hpp>
   #include "app_server.hpp"

   int hpx_main()
   {
       {
           // Create an instance of the app_server component on the current locality.
           hpx::naming:id_type app_server_instance =
               hpx::create_component<app::server>(hpx::find_here());

           // Create an instance of the action 'print_greeting_action'.
           app::server::print_greeting_action print_greeting;

           // Invoke the action 'print_greeting' on the newly created component.
           print_greeting(app_server_instance);
       }
       return hpx::finalize();
   }

   int main(int argc, char* argv[])
   {
       return hpx::init(argc, argv);
   }

In order to make sure that the application will be able to use the component
``app::server``, special configuration information must be passed to |hpx|. The
simplest way to allow |hpx| to 'find' the component is to provide special ini
configuration files that add the necessary information to the internal
configuration database. The component should have a special ini file containing
the information specific to the component ``app_server``.

.. code-block:: ini

    # file: $APP_ROOT/app_server.ini
    [hpx.components.app_server]
    name = app_server
    path = $APP_LOCATION/

Here, ``$APP_LOCATION`` is the directory where the (binary) component shared
library is located. |hpx| will attempt to load the shared library from there.
The section name ``hpx.components.app_server`` reflects the instance name of the
component (``app_server`` is an arbitrary, but unique name). The property value
for ``hpx.components.app_server.name`` should be the same as used for the second
argument to the macro :c:macro:`HPX_REGISTER_COMPONENT` above.

Additionally, a file ``.hpx.ini``, which could be located in the current working
directory (see step 3 as described in the section :ref:`loading_ini_files`), can
be used to add to the ini search path for components:

.. code-block:: ini

    # file: $PWD/.hpx.ini
    [hpx]
    ini_path = $[hpx.ini_path]:$APP_ROOT/

This assumes that the above ini file specific to the component is located in
the directory ``$APP_ROOT``.

.. note::

   It is possible to reference the defined property from inside its value. |hpx|
   will gracefully use the previous value of ``hpx.ini_path`` for the reference
   on the right hand side and assign the overall (now expanded) value to the
   property.

.. _logging:

Logging
=======

|hpx| uses a sophisticated logging framework, allowing users to follow in detail
what operations have been performed inside the |hpx| library in what sequence.
This information proves to be very useful for diagnosing problems or just for
improving the understanding of what is happening in |hpx| as a consequence of
invoking |hpx| API functionality.

Default logging
---------------

Enabling default logging is a simple process. The detailed description in the
remainder of this section explains different ways to customize the defaults.
Default logging can be enabled by using one of the following:

* A command line switch :option:`--hpx:debug-hpx-log`, which will enable
  logging to the console terminal.
* The command line switch :option:`--hpx:debug-hpx-log`\ ``=<filename>``, which
  enables logging to a given file ``<filename>``.
* Setting an environment variable ``HPX_LOGLEVEL=<loglevel>`` while running the
  |hpx| application. In this case ``<loglevel>`` should be a number between (or
  equal to) ``1`` and ``5`` where ``1`` means minimal logging and ``5`` causes
  all available messages to be logged. When setting the environment variable, the logs
  will be written to a file named ``hpx.<PID>.lo`` in the current working
  directory, where ``<PID>`` is the process id of the console instance of the
  application.

Customizing logging
-------------------

Generally, logging can be customized either using environment variable settings
or using by an ini configuration file. Logging is generated in several
categories, each of which can be customized independently. All customizable
configuration parameters have reasonable defaults, allowing for the use of logging
without any additional configuration effort. The following table lists the
available categories.

.. list-table:: Logging categories

   * * Category
     * Category shortcut
     * Information to be generated
     * Environment variable
   * * General
     * None
     * Logging information generated by different subsystems of |hpx|, such as
       thread-manager, parcel layer, LCOs, etc.
     * ``HPX_LOGLEVEL``
   * * :term:`AGAS`
     * ``AGAS``
     * Logging output generated by the :term:`AGAS` subsystem
     * ``HPX_AGAS_LOGLEVEL``
   * * Application
     * ``APP``
     * Logging generated by applications.
     * ``HPX_APP_LOGLEVEL``

By default, all logging output is redirected to the console instance of an
application, where it is collected and written to a file, one file for each
logging category.

Each logging category can be customized at two levels. The parameters for each
are stored in the ini configuration sections ``hpx.logging.CATEGORY`` and
``hpx.logging.console.CATEGORY`` (where ``CATEGORY`` is the category shortcut as
listed in the table above). The former influences logging at the source
:term:`locality` and the latter modifies the logging behaviour for each of the
categories at the console instance of an application.

Levels
------

All |hpx| logging output has seven different logging levels. These levels can
be set explicitly or through environment variables in the main |hpx| ini file
as shown below. The logging levels and their associated integral values are
shown in the table below, ordered from most verbose to least verbose. By
default, all |hpx| logs are set to 0, e.g., all logging output is disabled by
default.

.. table:: Logging levels

   ============= ==============
   Logging level Integral value
   ============= ==============
   ``<debug>``   ``5``
   ``<info>``    ``4``
   ``<warning>`` ``3``
   ``<error>``   ``2``
   ``<fatal>``   ``1``
   No logging    ``0``
   ============= ==============


.. tip::

   The easiest way to enable logging output is to set the environment variable
   corresponding to the logging category to an integral value as described in
   the table above. For instance, setting ``HPX_LOGLEVEL=5`` will enable full
   logging output for the general category. Please note that the syntax and
   means of setting environment variables varies between operating systems.

Configuration
-------------

Logs will be saved to destinations as configured by the user. By default,
logging output is saved on the console instance of an application to
``hpx.<CATEGORY>.<PID>.lo`` (where ``CATEGORY`` and ``PID>`` are placeholders
for the category shortcut and the OS process id). The output for the general
logging category is saved to ``hpx.<PID>.log``. The default settings for the
general logging category are shown here (the syntax is described in the section
:ref:`ini_format`):

.. code-block:: ini

    [hpx.logging]
    level = ${HPX_LOGLEVEL:0}
    destination = ${HPX_LOGDESTINATION:console}
    format = ${HPX_LOGFORMAT:(T%locality%/%hpxthread%.%hpxphase%/%hpxcomponent%) P%parentloc%/%hpxparent%.%hpxparentphase% %time%($hh:$mm.$ss.$mili) [%idx%]|\\n}

The logging level is taken from the environment variable ``HPX_LOGLEVEL`` and
defaults to zero, e.g., no logging. The default logging destination is read from
the environment variable ``HPX_LOGDESTINATION`` On any of the localities it
defaults to ``console``, which redirects all generated logging output to the
console instance of an application. The following table lists the possible
destinations for any logging output. It is possible to specify more than one
destination separated by whitespace.

.. list-table:: Logging destinations

   * * Logging destination
     * Description
   * * file(``<filename>``)
     * Directs all output to a file with the given <filename>.
   * * cout
     * Directs all output to the local standard output of the application
       instance on this :term:`locality`.
   * * cerr
     * Directs all output to the local standard error output of the application
       instance on this :term:`locality`.
   * * console
     * Directs all output to the console instance of the application. The console
       instance has its logging destinations configured separately.
   * * android_log
     * Directs all output to the (Android) system log (available on Android
       systems only).

The logging format is read from the environment variable ``HPX_LOGFORMAT``, and
it defaults to a complex format description. This format consists of several
placeholder fields (for instance ``%locality%``), which will be replaced by
concrete values when the logging output is generated. All other information is
transferred verbatim to the output. The table below describes the available
field placeholders. The separator character ``|`` separates the logging message
prefix formatted as shown and the actual log message which will replace the
separator.

.. list-table:: Available field placeholders

   * * Name
     * Description
   * * :term:`locality`
     * The id of the :term:`locality` on which the logging message was
       generated.
   * * hpxthread
     * The id of the |hpx| thread generating this logging output.
   * * hpxphase
     * The phase [#]_ of the |hpx| thread generating this logging output.
   * * hpxcomponent
     * The local virtual address of the component which the current |hpx| thread
       is accessing.
   * * parentloc
     * The id of the :term:`locality` where the |hpx| thread was running that
       initiated the current |hpx| thread. The current |hpx| thread is
       generating this logging output.
   * * hpxparent
     * The id of the |hpx| thread that initiated the current |hpx| thread. The
       current |hpx| thread is generating this logging output.
   * * hpxparentphase
     * The phase of the |hpx| thread when it initiated the current |hpx| thread.
       The current |hpx| thread is generating this logging output.
   * * time
     * The time stamp for this logging outputline as generated by the source
       :term:`locality`.
   * * idx
     * The sequence number of the logging output line as generated on the source
       :term:`locality`.
   * * osthread
     * The sequence number of the OS thread that executes the current
       |hpx| thread.

.. note::

   Not all of the field placeholder may be expanded for all generated logging
   output. If no value is available for a particular field, it is replaced with a
   sequence of ``'-'`` characters.

Here is an example line from a logging output generated by one of the |hpx|
examples (please note that this is generated on a single line, without a line
break):

.. code-block:: text

   (T00000000/0000000002d46f90.01/00000000009ebc10) P--------/0000000002d46f80.02 17:49.37.320 [000000000000004d]
       <info>  [RT] successfully created component {0000000100ff0001, 0000000000030002} of type: component_barrier[7(3)]

The default settings for the general logging category on the console is shown
here:

.. code-block:: ini

   [hpx.logging.console]
   level = ${HPX_LOGLEVEL:$[hpx.logging.level]}
   destination = ${HPX_CONSOLE_LOGDESTINATION:file(hpx.$[system.pid].log)}
   format = ${HPX_CONSOLE_LOGFORMAT:|}

These settings define how the logging is customized once the logging output is
received by the console instance of an application. The logging level is read
from the environment variable ``HPX_LOGLEVEL`` (as set for the console instance
of the application). The level defaults to the same values as the corresponding
settings in the general logging configuration shown before. The destination on
the console instance is set to be a file that's name is generated based on its
OS process id. Setting the environment variable ``HPX_CONSOLE_LOGDESTINATION``
allows customization of the naming scheme for the output file. The logging
format is set to leave the original logging output unchanged, as received from
one of the localities the application runs on.

.. _commandline:

|hpx| Command Line Options
==========================

The predefined command line options for any application using
:hpx:func:`hpx::init` are described in the following subsections.

.. todo:: Proofread the options.

|hpx| options (allowed on command line only)
--------------------------------------------

.. option:: --hpx:help

   Print out program usage (default: this message). Possible values: ``full``
   (additionally prints options from components).

.. option:: --hpx:version

   Print out |hpx| version and copyright information.

.. option:: --hpx:info

   Print out |hpx| configuration information.

.. option:: --hpx:options-file arg

   Specify a file containing command line options (alternatively: @filepath).

|hpx| options (additionally allowed in an options file)
-------------------------------------------------------

.. option:: --hpx:worker

   Run this instance in worker mode.

.. option:: --hpx:console

   Run this instance in console mode.

.. option:: --hpx:connect

   Run this instance in worker mode, but connecting late.

.. option:: --hpx:run-agas-server

   Run :term:`AGAS` server as part of this runtime instance.

.. option:: --hpx:run-hpx-main

   Run the hpx_main function, regardless of :term:`locality` mode.

.. option:: --hpx:hpx arg

   The IP address the |hpx| parcelport is listening on, expected format:
   ``address:port`` (default: ``127.0.0.1:7910``). A :term:`locality` that is
   reachable on several networks is given a comma separated list of addresses
   that share one port, ``address1,address2:port`` (see
   :ref:`tcp_multiple_addresses`).

.. option:: --hpx:agas arg

   The IP address the :term:`AGAS` root server is running on, expected format:
   ``address:port`` (default: ``127.0.0.1:7910``). If it is reachable on
   several networks, a comma separated list of its addresses that share one
   port, ``address1,address2:port``.

.. option:: --hpx:run-agas-server-only

   Run only the :term:`AGAS` server.

.. option:: --hpx:nodefile arg

   The file name of a node file to use (list of nodes, one node name per line
   and core).

.. option:: --hpx:nodes arg

   The (space separated) list of the nodes to use (usually this is extracted
   from a node file).

.. option:: --hpx:endnodes

   This can be used to end the list of nodes specified using the option
   :option:`--hpx:nodes`.

.. option:: --hpx:ifsuffix arg

   Suffix to append to host names in order to resolve them to the proper network
   interconnect.

.. option:: --hpx:ifprefix arg

   Prefix to prepend to host names in order to resolve them to the proper
   network interconnect.

.. option:: --hpx:iftransform arg

   Sed-style search and replace (``s/search/replace/``) used to transform host
   names to the proper network interconnect.

.. option:: --hpx:force_ipv4

   Network hostnames will be resolved to ipv4 addresses instead of using the
   first resolved endpoint. This is especially useful on Windows where the
   local hostname will resolve to an ipv6 address while remote network hostnames
   are commonly resolved to ipv4 addresses.

.. option:: --hpx:localities arg

   The number of localities to wait for at application startup (default: ``1``).

.. option:: --hpx:node arg

   Number of the node this :term:`locality` is run on (must be unique).

.. option:: --hpx:ignore-batch-env

   Ignore batch environment variables.

.. option:: --hpx:expect-connecting-localities

   This :term:`locality` expects other localities to dynamically connect (this
   is implied if the number of initial localities is larger than 1).

.. option:: --hpx:pu-offset

   The first processing unit this instance of |hpx| should be run on (default:
   ``0``).

.. option:: --hpx:pu-step

   The step between used processing unit numbers for this instance of |hpx|
   (default: ``1``).

.. option:: --hpx:threads arg

   The number of operating system threads to spawn for this |hpx|
   :term:`locality`. Possible values are: numeric values ``1``, ``2``, ``3`` and
   so on, ``all`` (which spawns one thread per processing unit, includes
   hyperthreads), or ``cores`` (which spawns one thread per core) (default:
   ``cores``).

.. option:: --hpx:cores arg

   The number of cores to utilize for this |hpx| :term:`locality` (default:
   ``all``, i.e., the number of cores is based on the number of threads
   :option:`--hpx:threads` assuming :option:`--hpx:bind`\ ``=compact``.

.. option:: --hpx:affinity arg

   The affinity domain the OS threads will be confined to, possible values:
   ``pu``, ``core``, ``numa``, ``machine`` (default: ``pu``).

.. option:: --hpx:bind arg

   The detailed affinity description for the OS threads, see :ref:`details` for
   a detailed description of possible values. Do not use with
   :option:`--hpx:pu-step`, :option:`--hpx:pu-offset` or
   :option:`--hpx:affinity` options. :option:`--hpx:bind`\ ``=none`` disables
   defining thread affinities.

.. option:: --hpx:use-process-mask

   Use the process mask to restrict available hardware resources (implies
   :option:`--hpx:ignore-batch-env`).

.. option:: --hpx:print-bind

   Print to the console the bit masks calculated from the arguments specified to
   all :option:`--hpx:bind` options.

.. option:: --hpx:queuing arg

   The queue scheduling policy to use. Options are ``local``,
   ``local-priority-fifo``, ``local-priority-fifo-double``,
   ``local-priority-lifo``, ``local-priority-tuned-fifo``, ``static``,
   ``static-priority``,
   ``abp-priority-fifo``,
   ``local-workrequesting-fifo``, ``local-workrequesting-lifo``,
   ``local-workrequesting-mc``, ``local-workrequesting-tuned-fifo``, and
   ``abp-priority-lifo``
   (default: ``local-priority-fifo``).

   .. note::

      The ``local`` scheduler ignores all thread priorities, including
      ``thread_priority::bound`` and ``thread_priority::initially_bound``,
      which then only determine the initial placement of a thread.

.. option:: --hpx:high-priority-threads arg

   The number of operating system threads maintaining a high priority queue
   (default: number of OS threads), valid for :option:`--hpx:queuing`\
   ``=local-priority-fifo``, :option:`--hpx:queuing`\
   ``=local-priority-fifo-double``, :option:`--hpx:queuing`\
   ``=local-priority-lifo``, :option:`--hpx:queuing`\
   ``=local-priority-tuned-fifo``, :option:`--hpx:queuing`\ ``=static-priority``,
   :option:`--hpx:queuing`\ ``=local-workrequesting-fifo``,
   :option:`--hpx:queuing`\ ``=local-workrequesting-lifo``,
   :option:`--hpx:queuing`\ ``=local-workrequesting-mc``,
   :option:`--hpx:queuing`\ ``=local-workrequesting-tuned-fifo``,
   :option:`--hpx:queuing`\ ``=abp-priority-fifo``, and
   :option:`--hpx:queuing`\ ``=abp-priority-lifo`` only.

.. option:: --hpx:numa-sensitive [arg]

   Controls NUMA-sensitive work stealing. The default and the value used when
   the option is given without an argument are both ``1``. For the local,
   local-priority, ABP-priority, and local-workrequesting schedulers the allowed
   values are:

   * ``0``: all workers may steal across NUMA domains;
   * ``1``: only boundary workers may steal from the nearest NUMA domains;
   * ``2``: workers may not steal across NUMA domains.

   The static, static-priority, and shared-priority schedulers do not distinguish
   boundary workers. They allow cross-domain stealing for levels ``0`` and ``1``
   and disable it for level ``2``.


|hpx| configuration options
---------------------------

.. option:: --hpx:app-config arg

   Load the specified application configuration (ini) file.

.. option:: --hpx:config arg

   Load the specified |hpx| configuration (ini) file.

.. option:: --hpx:ini arg

   Add a configuration definition to the default runtime configuration.

.. option:: --hpx:exit

   Exit after configuring the runtime.

|hpx| debugging options
-----------------------

.. option:: --hpx:list-symbolic-names

   List all registered symbolic names after startup.

.. option:: --hpx:list-component-types

   List all dynamic component types after startup.

.. option:: --hpx:dump-config-initial

   Print the initial runtime configuration.

.. option:: --hpx:dump-config

   Print the final runtime configuration.

.. option:: --hpx:debug-hpx-log [arg]

   Enable all messages on the |hpx| log channel and send all |hpx| logs to the
   target destination (default: ``cout``).

.. option:: --hpx:debug-agas-log [arg]

   Enable all messages on the :term:`AGAS` log channel and send all :term:`AGAS`
   logs to the target destination (default: ``cout``).

.. option:: --hpx:debug-parcel-log [arg]

   Enable all messages on the parcel transport log channel and send all parcel
   transport logs to the target destination (default: ``cout``).

.. option:: --hpx:debug-timing-log [arg]

   Enable all messages on the timing log channel and send all timing logs to the
   target destination (default: ``cout``).

.. option:: --hpx:debug-app-log [arg]

   Enable all messages on the application log channel and send all application
   logs to the target destination (default: ``cout``).

.. option:: --hpx:debug-clp

   Debug command line processing.

.. option:: --hpx:attach-debugger arg

   Wait for a debugger to be attached, possible arg values: ``startup`` or
   ``exception`` (default: ``startup``)

|hpx| options related to performance counters
---------------------------------------------

.. option:: --hpx:print-counter

   Print the specified performance counter either repeatedly and/or at the times
   specified by :option:`--hpx:print-counter-at` (see also option
   :option:`--hpx:print-counter-interval`).

.. option:: --hpx:print-counter-reset

   Print the specified performance counter either repeatedly and/or at the times
   specified by :option:`--hpx:print-counter-at`. Reset the counter after the
   value is queried (see also option :option:`--hpx:print-counter-interval`).

.. option:: --hpx:print-counter-interval

   Print the performance counter(s) specified with :option:`--hpx:print-counter`
   repeatedly after the time interval (specified in milliseconds), (default:
   ``0``, which means print once at shutdown).

.. option:: --hpx:print-counter-destination

   Print the performance counter(s) specified with :option:`--hpx:print-counter` to
   the given file (default: ``console``).

.. option:: --hpx:list-counters

   List the names of all registered performance counters, possible values:
   ``minimal`` (prints counter name skeletons), ``full`` (prints all available
   counter names).

.. option:: --hpx:list-counter-infos

   List the description of all registered performance counters, possible values:
   ``minimal`` (prints info for counter name skeletons), ``full`` (prints all
   available counter infos).

.. option:: --hpx:print-counter-format

   Print the performance counter(s) specified with :option:`--hpx:print-counter`.
   Possible formats in CSV include a format with a header or without any header (see option
   :option:`--hpx:no-csv-header`). Possible values: ``csv`` (prints counter
   values in CSV format with full names as header), ``csv-short`` (prints
   counter values in CSV format with short names provided with
   :option:`--hpx:print-counter` as :option:`--hpx:print-counter`
   ``shortname, full-countername``

.. option:: --hpx:no-csv-header

   Print the performance counter(s) specified with :option:`--hpx:print-counter`
   and ``csv`` or ``csv-short`` format specified with
   :option:`--hpx:print-counter-format` without header.

.. option:: --hpx:print-counter-at arg

   Print the performance counter(s) specified with :option:`--hpx:print-counter`
   (or :option:`--hpx:print-counter-reset`) at the given point in time, possible
   argument values: ``startup``, ``shutdown`` (default), ``noshutdown``.

.. option:: --hpx:reset-counters

   Reset all performance counter(s) specified with :option:`--hpx:print-counter`
   after they have been evaluated.

.. option:: --hpx:print-counters-locally

   Each :term:`locality` prints only its own local counters. If this is used
   with :option:`--hpx:print-counter-destination`\ ``=<file>``, the code will
   append a ``".<locality_id>"`` to the file name in order to avoid clashes
   between localities.

Command line argument shortcuts
-------------------------------

Additionally, the following shortcuts are available from every |hpx|
application.

.. table:: Predefined command line option shortcuts

   =============== ======================
   Shortcut option Equivalent long option
   =============== ======================
   ``-a``          :option:`--hpx:agas`
   ``-c``          :option:`--hpx:console`
   ``-h``          :option:`--hpx:help`
   ``-I``          :option:`--hpx:ini`
   ``-l``          :option:`--hpx:localities`
   ``-p``          :option:`--hpx:app-config`
   ``-q``          :option:`--hpx:queuing`
   ``-r``          :option:`--hpx:run-agas-server`
   ``-t``          :option:`--hpx:threads`
   ``-v``          :option:`--hpx:version`
   ``-w``          :option:`--hpx:worker`
   ``-x``          :option:`--hpx:hpx`
   ``-0``          :option:`--hpx:node`\ ``=0``
   ``-1``          :option:`--hpx:node`\ ``=1``
   ``-2``          :option:`--hpx:node`\ ``=2``
   ``-3``          :option:`--hpx:node`\ ``=3``
   ``-4``          :option:`--hpx:node`\ ``=4``
   ``-5``          :option:`--hpx:node`\ ``=5``
   ``-6``          :option:`--hpx:node`\ ``=6``
   ``-7``          :option:`--hpx:node`\ ``=7``
   ``-8``          :option:`--hpx:node`\ ``=8``
   ``-9``          :option:`--hpx:node`\ ``=9``
   =============== ======================

.. note::

  The short options listed above are disabled by default if the application
  is built using ``#include <hpx/hpx_main.hpp>``. See :ref:`minimal` for more
  information.
  The rationale behind this is that in this case the user's application may
  handle its own command line options, since |hpx| passes all unknown options
  to ``main()``. Short options like ``-t`` are prone to create ambiguities regarding
  what the application will support.
  Hence, the user should instead rely on the corresponding long options like
  ``--hpx:threads`` in such a case.

It is possible to define your own shortcut options. In fact, all of the
shortcuts listed above are pre-defined using the technique described here. Also,
it is possible to redefine any of the pre-defined shortcuts to expand
differently as well.

Shortcut options are obtained from the internal configuration database. They are
stored as key-value properties in a special properties section named
``hpx.commandline``. You can define your own shortcuts by adding the
corresponding definitions to one of the ini configuration files as described
in the section :ref:`configuration`. For instance, in order to define a command
line shortcut ``--p``, which should expand to ``-hpx:print-counter``, the
following configuration information needs to be added to one of the ini
configuration files:

.. code-block:: ini

   [hpx.commandline.aliases]
   --pc = --hpx:print-counter

.. note::

   Any arguments for shortcut options passed on the command line are retained
   and passed as arguments to the corresponding expanded option. For instance,
   given the definition above, the command line option:

   .. code-block:: bash

      --pc=/threads{locality#0/total}/count/cumulative

   would be expanded to:

   .. code-block:: bash

      --hpx:print-counter=/threads{locality#0/total}/count/cumulative

.. important::

   Any shortcut option should either start with a single ``'-'`` or with two
   ``'--'`` characters. Shortcuts starting with a single ``'-'`` are interpreted
   as short options (i.e., everything after the first character following the
   ``'-'`` is treated as the argument). Shortcuts starting with ``'--'`` are
   interpreted as long options. No other shortcut formats are supported.

Specifying options for single localities only
---------------------------------------------

For runs involving more than one :term:`locality`, it is sometimes desirable to
supply specific command line options to single localities only. When the |hpx|
application is launched using a scheduler (like PBS; for more details see
section :ref:`unix_pbs`), specifying dedicated command line options for single
localities may be desirable. For this reason all of the command line options
that have the general format ``--hpx:<some_key>`` can be used in a more general
form: ``--hpx:<N>:<some_key>``, where <N> is the number of the :term:`locality`
this command line option will be applied to; all other localities will simply
ignore the option. For instance, the following PBS script passes the option
:option:`--hpx:pu-offset`\ ``=4`` to the :term:`locality` ``'1'`` only.

.. code-block:: bash

   #!/bin/bash
   #
   #PBS -l nodes=2:ppn=4

   APP_PATH=~/packages/hpx/bin/hello_world_distributed
   APP_OPTIONS=

   pbsdsh -u $APP_PATH $APP_OPTIONS --hpx:1:pu-offset=4 --hpx:nodes=`cat $PBS_NODEFILE`

.. caution::

   If the first application specific argument (inside ``$APP_OPTIONS``) is a
   non-option (i.e., does not start with a ``-`` or a ``--``), then it must be
   placed before the option :option:`--hpx:nodes`, which, in this case,
   should be the last option on the command line.

   Alternatively, use the option :option:`--hpx:endnodes` to explicitly
   mark the end of the list of node names:

   .. code-block:: shell-session

      $ pbsdsh -u $APP_PATH --hpx:1:pu-offset=4 --hpx:nodes=`cat $PBS_NODEFILE` --hpx:endnodes $APP_OPTIONS

.. _details:

More details about |hpx| command line options
---------------------------------------------

This section documents the following list of the command line options in more
detail:

* :ref:`bind`

.. _bind:

The command line option :option:`--hpx:bind`
............................................

This command line option allows one to specify the required affinity of the
|hpx| worker threads to the underlying processing units. As a result the worker
threads will run only on the processing units identified by the corresponding
bind specification. The affinity settings are to be specified using
:option:`--hpx:bind`\ ``=<BINDINGS>``, where ``<BINDINGS>`` have to be formatted as
described below.

In addition to the syntax described below, one can use :option:`--hpx:bind`\
``=none`` to disable all binding of any threads to a particular core. This is
mostly supported for debugging purposes.

The specified affinities refer to specific regions within a machine hardware
topology. In order to understand the hardware topology of a particular machine,
it may be useful to run the lstopo tool, which is part of |hwloc|, to see the
reported topology tree. Seeing and understanding a topology tree will definitely
help in understanding the concepts that are discussed below.

Affinities can be specified using hwloc tuples. Tuples of hwloc *objects* and
associated *indexes* can be specified in the form ``object:index``,
``object:index-index`` or ``object:index,...,index``. Hwloc objects
represent types of mapped items in a topology tree. Possible values for
objects are ``socket``, ``numanode``, ``core`` and ``pu`` (processing unit).
Indexes are non-negative integers that specify a unique physical object in a
topology tree using its logical sequence number.

Chaining multiple tuples together in the more general form
``object1:index1[.object2:index2[...]]`` is permissible. While the first tuple's
object may appear anywhere in the topology, the Nth tuple's object must have a
shallower topology depth than the (N+1)th tuple's object. Put simply: as you
move right in a tuple chain, objects must go deeper in the topology tree.
Indexes specified in chained tuples are relative to the scope of the parent
object. For example, ``socket:0.core:1`` refers to the second core in the first
socket (all indices are zero based).

Multiple affinities can be specified using several :option:`--hpx:bind` command
line options or by appending several affinities separated by a ``';'``. By
default, if multiple affinities are specified, they are added.

.. If prefixed with``"~"`` the given affinity will be cleared instead of added
   to the current list of locations. If prefixed with``"x"`` the given location
   will be and'ed instead of added to the current list. If prefixed with ``"^"``
   the given location will be xor'ed.

``"all"`` is a special affinity consisting in the entire current topology.

.. note::

   All "names" in an affinity specification, such as ``thread``, ``socket``,
   ``numanode``, ``pu`` or ``all``, can be abbreviated. Thus, the affinity
   specification ``threads:0-3=socket:0.core:1.pu:1`` is fully equivalent to its
   shortened form ``t:0-3=s:0.c:1.p:1``.

Here is a full grammar describing the possible format of mappings:

.. productionlist::
   mappings: `distribution` | `mapping` (";" `mapping`)*
   distribution: "compact" | "scatter" | "balanced" | "numa-balanced"
   mapping: `thread_spec` "=" `pu_specs`
   thread_spec: "thread:" `range_specs`
   pu_specs: `pu_spec` ("." `pu_spec`)*
   pu_spec: `type` ":" `range_specs` | "~" `pu_spec`
   range_specs: `range_spec` ("," `range_spec`)*
   range_spec: int | int "-" int | "all"
   type: "socket" | "numanode" | "core" | "pu"

The following example assumes a system with at least 4 cores, where each core
has more than 1 processing unit (hardware threads). Running
``hello_world_distributed`` with 4 OS threads (on 4 processing units), where
each of those threads is bound to the first processing unit of each of the
cores, can be achieved by invoking:

.. code-block:: shell-session

   $ hello_world_distributed -t4 --hpx:bind=thread:0-3=core:0-3.pu:0

Here, ``thread:0-3`` specifies the OS threads used to define affinity
bindings, and ``core:0-3.pu:`` defines that for each of the cores (``core:0-3``)
only their first processing unit ``pu:0`` should be used.

.. note::

   The command line option :option:`--hpx:print-bind` can be used to print the
   bitmasks generated from the affinity mappings as specified with
   :option:`--hpx:bind`. For instance, on a system with hyperthreading enabled
   (i.e. 2 processing units per core), the command line:

   .. code-block:: shell-session

      $ hello_world_distributed -t4 --hpx:bind=thread:0-3=core:0-3.pu:0 --hpx:print-bind

   will cause this output to be printed:

   .. code-block:: text

      0: PU L#0(P#0), Core L#0, Socket L#0, Node L#0(P#0)
      1: PU L#2(P#2), Core L#1, Socket L#0, Node L#0(P#0)
      2: PU L#4(P#4), Core L#2, Socket L#0, Node L#0(P#0)
      3: PU L#6(P#6), Core L#3, Socket L#0, Node L#0(P#0)

   where each bit in the bitmasks corresponds to a processing unit the listed
   worker thread will be bound to run on.

The difference between the four possible predefined distribution schemes
(``compact``, ``scatter``, ``balanced`` and ``numa-balanced``) is best explained
with an example. Imagine that we have a system with 4 cores and 4 hardware
threads per core on 2 sockets. If we place 8 threads the assignments produced by
the ``compact``, ``scatter``, ``balanced`` and ``numa-balanced`` types are shown
in the figure below. Notice that ``compact`` does not fully utilize all the
cores in the system. For this reason it is recommended that applications are run
using the ``scatter`` or ``balanced``/``numa-balanced`` options in most cases.

.. _commandline_affinities:

.. figure:: ../_static/images/affinities.png

   Schematic of thread affinity type distributions.

In addition to the predefined distributions it is possible to restrict the
resources used by |hpx| to the process CPU mask. The CPU mask is typically set
by e.g. |mpi|_ and batch environments. Using the command line option
:option:`--hpx:use-process-mask` makes |hpx| act as if only the processing units
in the CPU mask are available for use by |hpx|. The number of threads is
automatically determined from the CPU mask. The number of threads can still be
changed manually using this option, but only to a number less than or equal to
the number of processing units in the CPU mask. The option
:option:`--hpx:print-bind` is useful in conjunction with
:option:`--hpx:use-process-mask` to make sure threads are placed as expected.

.. [#] The phase of a |hpx|-thread counts how often this thread has been
       activated.
