..
    Copyright (C) 2007-2026 Hartmut Kaiser

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _hpx_2_1_0:

==================
|hpx| V2.1.0 (TBD)
==================

|hpx| V2.1.0 is a release about performance, and it brings most of it to
existing code without changes. The parallel algorithms choose the number of
cores and the size of their chunks from the work a loop does, and run on a new
executor that starts loops faster. Many of them now use SIMD instructions on
their own, also with the policies ``seq`` and ``par``. The schedulers place,
wake up, and suspend threads with less overhead, and the new tool ``hpx_tune``
measures a machine and writes the settings that suit it. The network layer
spends less work on each remote call, can move GPU memory directly between
localities, and has a new parcelport for OpenSHMEM and a rewritten one for
GASNet-EX.

Applications that run for a long time or on changing sets of nodes benefit from
a runtime that copes better with localities that join, leave, or fail, from
explicit names of localities, from checkpoints of whole component storages, and
from launching new localities on other hosts. The sections below describe the
new features. Please read the section on breaking changes before upgrading.

The release contains more than 850 merged pull requests. We are grateful to
everyone who contributed code, documentation, tests, bug reports, and reviews.

Faster parallel loops by default
================================

- The number of cores a parallel loop uses and the size of its chunks are now
  derived from the amount of work of the loop's body
  (``hpx::execution::experimental::task_size_chunk_size``). Small loops use few
  cores, or run on the calling thread, instead of paying for tasks that cost
  more than the work they do. |hpx| knows the size of the common function
  objects; annotate a function of your own to give its size, see
  :ref:`task_sizes` (:hpx-pr:`8529`).
- The new ``suspending_fork_join_executor`` keeps its worker threads from one
  loop to the next, as ``fork_join_executor`` does, but they suspend after a
  short time without work, so other work can use the cores between two loops
  (:hpx-pr:`8247`). ``shared_suspending_fork_join_executor`` can be used from
  several threads at the same time (:hpx-pr:`8490`) and is now the default
  executor of ``par`` and ``par_unseq`` (:hpx-pr:`8529`).
- The steps of the scan algorithms run as one graph of dependent jobs instead of
  separate rounds of tasks, and small scans run in a single pass
  (:hpx-pr:`8567`).

Vectorized algorithms
=====================

If |hpx| is built with a backend for the data-parallel algorithms, many
algorithms now use SIMD instructions with the policies ``seq`` and ``par`` as
well, not only with ``simd`` and ``par_simd``. Such a backend is now selected by
default where the standard library provides one (see Breaking changes below).
The algorithms do this only for contiguous ranges of arithmetic types and for
operations |hpx| knows, such as ``std::plus<>`` or ``std::less<>``. All other
calls run as before.

- Among the algorithms that do this are ``reduce`` and ``transform_reduce``
  (:hpx-pr:`8656`), ``transform`` (:hpx-pr:`8705`), the scans of integers
  (:hpx-pr:`8877`), ``merge`` (:hpx-pr:`8363`), ``equal`` and ``mismatch``
  (:hpx-pr:`8392`), the ``find`` and ``search`` families (:hpx-pr:`8393`,
  :hpx-pr:`8394`, :hpx-pr:`8395`, :hpx-pr:`8921`), ``min_element`` and
  ``max_element`` (:hpx-pr:`8396`), ``count`` and ``count_if`` (:hpx-pr:`8927`),
  ``fill`` (:hpx-pr:`8429`), ``replace`` (:hpx-pr:`8436`), ``unique``
  (:hpx-pr:`8511`), and ``adjacent_difference`` (:hpx-pr:`8564`).
- The new function ``hpx::simd_safe`` marks a function object of your own as
  safe to be called with packs of values, so that these algorithms can vectorize
  it as well (:hpx-pr:`8656`):

  .. code-block:: c++

     auto square = hpx::simd_safe([](auto x) { return x * x; });
     hpx::transform_reduce(hpx::execution::par, v.begin(), v.end(), 0.0,
         std::plus<>{}, square);

- ``hpx::sort`` was reimplemented. It uses an in-place parallel radix sort for
  arithmetic types sorted with ``std::less`` or ``std::greater``, and an
  in-place parallel sample sort for everything else (:hpx-pr:`8470`). The new
  algorithm ``hpx::radix_sort`` sorts by integral keys (:hpx-pr:`7810`).

Scheduling
==========

- The default scheduler uses the size of a new task to decide how many sleeping
  worker threads to wake up. A small task wakes up at most one of them instead
  of all, and idle workers spin for a short time before they sleep
  (:hpx-pr:`8018`).
- Suspending a thread with a timeout no longer creates helper threads, which
  makes ``hpx::this_thread::sleep_for`` and all timed waits cheaper
  (:hpx-pr:`8210`).
- The work-requesting schedulers use a lock-free channel for their steal
  requests (:hpx-pr:`7957`), steal high priority work (:hpx-pr:`7778`), and
  follow the NUMA settings and hints (:hpx-pr:`7779`, :hpx-pr:`7780`).
- The new scheduler ``local-priority-tuned-fifo`` exposes its rules as settings,
  which a tuner can change while the application runs (:hpx-pr:`8035`). The
  tuner ``adaptive-spin`` adapts the time idle workers spin to the application
  (:hpx-pr:`8402`). See :ref:`ini_hpx_scheduler_policy` and
  :ref:`ini_hpx_scheduler_tuner`.

Tuning |hpx| for a machine
==========================

The new tool ``hpx_tune`` measures the machine it runs on and writes a
configuration file with settings for the idle behavior of the schedulers, the
costs the parallel algorithms use to choose their chunks, the speed of the
memory, and the transfer of large messages (:hpx-pr:`8294`, :hpx-pr:`8317`,
:hpx-pr:`8321`). Applications use the file with ``--hpx:config``. Build the tool
with ``HPX_WITH_TUNING_TOOL=ON``, see :ref:`hpx_tune`.

Networking
==========

- The new OpenSHMEM parcelport (``HPX_WITH_PARCELPORT_OPENSHMEM=ON``) sends
  parcels with one-sided communication (:hpx-pr:`7519`), see
  :ref:`using_the_openshmem_parcelport`. The GASNet parcelport was rewritten for
  GASNet-EX (:hpx-pr:`7655`), see :ref:`using_the_gasnet_parcelport`. Both share
  the new module ``parcelport_mailbox``, on which parcelports for other
  libraries can be built that write to the memory of other localities
  (:hpx-pr:`8641`).
- A remote call needs less work on the sending side. Parcels whose arguments
  don't need a preprocessing pass are encoded in a single pass by the
  parcelports that send immediately (:hpx-pr:`8235`, :hpx-pr:`8923`), the
  message buffer is allocated once in its final size (:hpx-pr:`8904`), and the
  destination of parcels is cached (:hpx-pr:`8661`).
- Data in the memory of a GPU can be sent and received directly where the
  hardware and the libraries support it: by the MPI parcelport with a CUDA- or
  ROCm-aware MPI library (:hpx-pr:`8137`), or by a device conduit, which moves
  the data independently of the parcelport in use (:hpx-pr:`8165`). There are
  device conduits based on UCX (``HPX_WITH_DEVICE_CONDUIT_UCX=ON``,
  :hpx-pr:`8166`) and on NCCL or RCCL (``HPX_WITH_DEVICE_CONDUIT_NCCL=ON``,
  :hpx-pr:`8234`). The UCX conduit can also move large chunks of host memory
  (:hpx-pr:`8242`).

Heap algorithms
===============

The sequential ``hpx::push_heap``, ``hpx::pop_heap``, and ``hpx::sort_heap``
algorithms are available without execution policies (:hpx-issue:`8333`).
Their ``hpx::ranges`` counterparts accept iterator/sentinel pairs or ranges,
with optional comparators and projections. The range overloads return a
``std::ranges::dangling`` result for non-borrowed temporary ranges.

Modules in other repositories
=============================

The new CMake option ``HPX_WITH_EXTERNAL_MODULES`` lists directories or git
repositories with additional modules that are built as a part of |hpx|, including
parcelports. The script ``libs/create_external_module_skeleton.py`` generates the
skeleton of such a module. See :ref:`external_modules`.

Explicit names of localities
============================

A locality can be given an explicit name when it is started, with the
configuration setting ``hpx.locality_name`` (e.g.
``--hpx:ini=hpx.locality_name=model``) or the environment variable
``HPX_LOCALITY_NAME`` (:hpx-issue:`8859`). The name is registered with AGAS on
the root locality, as ``/0/locality#<name>``, before ``hpx_main`` runs, also for
localities that connect later. ``hpx::find_locality(name)`` returns the id of
the locality with the given name, and ``hpx::get_locality_name()`` returns the
name. A name belongs to one locality at a time: a locality whose name is taken
doesn't start. The name is free again once its locality has disconnected or is
found lost, so that a locality replacing it can take it.

Checkpoints of a component storage
==================================

A ``hpx::components::component_storage`` can be saved with
``hpx::util::save_checkpoint`` and restored with
``hpx::util::restore_checkpoint``, also in a new run of the application
(:hpx-issue:`8858`). Components that the stored ones refer to are saved with
it and go on living, if they can be saved: migratable components with a
serialization function that don't opt out (another ``component_storage`` does,
see ``traits::component_supports_checkpoint``). Other references are listed
in the checkpoint; ``bind_restored`` needs a translation for each of them,
except for the console and for localities with an explicit name
(``hpx.locality_name``), which stand for the locality with the same name in
the restoring run.
``component_storage::bind_restored`` gives the restored components new ids and
makes them refer to each other as before.
``hpx::components::migrate_from_storage`` without a template argument re-creates
a stored component without knowing its type: each type that can be saved
registers a loader next to its saver (see ``hpx::components::loader``). A
storage can be migrated itself, with the components stored in it.

``hpx::util::save_checkpoint`` saves the component of a client from any
locality: its state is taken on the locality where it lives (``get_ptr`` works
only there) and sent back if that's another one, which needs the component to
be default constructible and serializable. Components customize what
``save_checkpoint`` and ``hpx::util::restore_checkpoint`` write for their
clients with the customization points ``hpx::util::save_component_state`` and
``hpx::util::restore_component_state``; ``component_storage`` uses an action
of its own there, so a storage is saved from any locality as well.
``save_checkpoint`` now fails if the state of a client's component can't be
taken, instead of writing the error to the checkpoint.
``hpx::util::save_checkpoint_to_file`` writes the checkpoint of a client's
component to a file on the locality where the component lives, and
``hpx::util::restore_checkpoint_from_file`` restores it from a file on a given
locality, which creates the component there: the checkpoint's bytes don't
travel between the localities.
The checkpoint documentation describes all of this, and the example
``checkpoint_storage`` saves a storage to a file on another locality and
restores it.

Plugins of an application's own kinds
=====================================

The new function ``hpx::get_plugin_factory<Factory>(name)`` returns the factory
of any plugin loaded on this locality (the plugins named in the sections
``hpx.plugins.<name>`` of the configuration), cast to ``Factory``. An
application can define kinds of plugins of its own: their factory base class
derives from ``hpx::plugins::plugin_factory_base`` and declares the functions
that create the plugins, with whatever arguments they need. The plugins are
registered with the same macros as the kinds of plugins |hpx| knows, such as
binary filters. ``Factory`` defaults to ``hpx::plugins::plugin_factory_base``;
a plugin that isn't loaded, is disabled, or whose factory isn't a ``Factory``
is reported as ``hpx::error::bad_plugin_type``.

Resident part of recycled stacks
================================

The new configuration setting ``hpx.stacks.keep_resident`` (environment
variable ``HPX_STACKS_KEEP_RESIDENT``) gives the number of bytes at the top of
a recycled thread stack that ``hpx.stacks.unbind_on_reset`` never advises. The
check that decides whether a stack is advised at all moves to the bottom of
that part: a thread that stays within it costs nothing when it is recycled,
and for a deeper thread only the pages below it are advised. The default,
``0``, keeps one page, as before. Larger values help where ``madvise`` and the
page faults after it are expensive.

Releasing thread stacks when a worker is idle
=============================================

``hpx.stacks.unbind_on_reset=3`` (environment variable
``HPX_STACKS_UNBIND_ON_RESET``) takes ``madvise`` off the path of a thread
that ends: its stack is only marked, and a worker thread that has been idle
long enough advises the marked stacks of its queues with ``MADV_FREE``.
Recycling a thread then costs what it costs without any advice (mode ``0``),
and the memory is still given back when the program is idle (after
``hpx.max_idle_loop_count`` rounds without work in a row, fewer in fast idle
mode: a worker thread that always gets work again before that, for instance
from frequent timers, keeps its stacks). The local, local-priority (and the
static schedulers built on them), work-requesting and shared-priority
schedulers support it. It is the new default; ``1``, the previous default,
advises each stack with ``MADV_FREE`` when its thread ends, which still gives
the memory back where workers are rarely idle.

Breaking changes
================

- The policies ``par`` and ``par_unseq`` now use
  ``shared_suspending_fork_join_executor`` instead of ``parallel_executor``, and
  the parallel algorithms choose their cores and chunks from the size of the
  loop's body (:hpx-pr:`8529`). The number of tasks a loop creates and the
  threads that run it can therefore differ from earlier releases. To get the
  earlier behavior back, build |hpx| with
  ``HPX_WITH_SUSPENDING_FORK_JOIN_EXECUTOR_AS_DEFAULT=OFF`` and
  ``HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS=OFF``. To change the executor only,
  give it to the policy:
  ``hpx::execution::par.on(hpx::execution::parallel_executor{})``.
- If |hpx| is built with a data-parallel backend, ``reduce`` and
  ``transform_reduce`` of floating point values with ``seq`` and ``par`` may
  group the values differently than before, as the standard allows. The result
  can differ in the rounding. Set ``HPX_WITH_DATAPAR_BACKEND=NONE`` to build
  |hpx| without vectorized algorithms (:hpx-pr:`8656`).
- With ``HPX_WITH_CONTRACTS=OFF``, the default, the contracts of |hpx|'s
  functions are now disabled also if the compiler supports C++26 contracts:
  ``HPX_PRE`` and ``HPX_POST`` expand to nothing, and ``HPX_CONTRACT_ASSERT`` is
  ``HPX_ASSERT``. Set ``HPX_WITH_CONTRACTS=ON`` to have them checked
  (:hpx-pr:`7716`).
- Builds with Tracy or ITT no longer record the events of locks by default, as
  this made them slow. Set ``HPX_WITH_TRACING_LOCK_EVENTS=ON`` to get the events
  back (:hpx-pr:`8001`).
- The namespace
  ``hpx::execution::experimental::stdexec_non_standard_tag_invoke``, which
  exported the ``tag_invoke`` of |stdexec|_, has been removed, as newer versions
  of |stdexec|_ don't have it anymore. Use member functions to customize senders
  and receivers (:hpx-pr:`7973`).
- The registry of a locality's supervision is now registered with AGAS under the
  name ``/0/supervision_dispatch/registry/<id>`` instead of
  ``/<id>/supervision_dispatch/registry``. Use
  ``hpx::supervision::registry_name(locality_id)`` to get the name
  (:hpx-pr:`8724`).
- The headers below ``hpx/components/process/util/`` and the namespaces
  ``hpx::components::process::util``, ``posix``, and ``windows`` are gone. The
  utilities that start and control local processes are now in the core module
  ``process_local``, in the namespace ``hpx::process``: include
  ``hpx/modules/process_local.hpp``. ``hpx/include/process.hpp`` and the names
  in ``hpx::components::process`` are still there (:hpx-pr:`8330`).
- The CMake option ``HPX_WITH_FETCH_GASNET`` has been removed. The GASNet
  parcelport needs an installed GASNet-EX, see
  :ref:`using_the_gasnet_parcelport`.
- The CMake option ``HPX_WITH_EXAMPLES_QTHREADS`` and the benchmarks for
  Qthreads have been removed, as well as the OpenMP benchmark
  ``openmp_homogeneous_timed_task_spawn`` (:hpx-pr:`7997`).
- ``hpx::components::target`` and ``hpx::components::colocated`` are now
  ``inline constexpr`` variables instead of symbols of the |hpx| library. Code
  that uses them doesn't change, but has to be recompiled (:hpx-pr:`8844`).
- A ``hpx::components::component_storage`` client created from the id of a
  storage refers to that storage, like any other client. Before, it created a
  new storage, also where |hpx| creates clients from ids (``hpx::new_`` for
  several storages, ``hpx::local_new``, ``hpx::util::restore_checkpoint``).
  Created from the id of a locality, it throws ``hpx::exception`` with
  ``hpx::error::bad_parameter`` and creates nothing: create a storage with
  ``hpx::new_<hpx::components::component_storage>(locality)`` instead.

- ``hpx::util::thread_mapper::get_thread_label`` now returns an owning
  ``std::string`` so unregistration cannot invalidate the result. Store the
  string before taking a ``std::string_view`` of it, and update explicitly
  typed member-function pointers to use the new return type.

- The execution-policy overloads of ``hpx::ranges::all_of``, ``any_of``,
  ``none_of``, ``count``, ``count_if``, ``contains``, ``equal``,
  ``starts_with``, ``ends_with``, ``contains_subrange``, ``is_partitioned``,
  and ``lexicographical_compare`` now follow P3179. Range arguments must model
  ``std::ranges::random_access_range`` and ``std::ranges::sized_range``;
  iterator/sentinel arguments must model ``std::random_access_iterator`` and
  ``std::sized_sentinel_for``. Overloads without an execution policy retain
  their existing constraints. In particular, the ``contains``
  iterator/sentinel overload requires both types to model
  ``std::input_iterator``.
- The P3179-aligned overloads use standard ranges callable defaults and pass
  predicates and projections by value. Their concept-based constraints may
  produce different diagnostics than the previous iterator ``static_assert``
  checks. Code that explicitly names HPX's former default callable types may
  need to use the corresponding ``std::ranges`` callable types.
- The ``count`` and ``contains`` task-policy overloads store an owned copy of
  copyable search values in their asynchronous operation state. Noncopyable
  lvalues, including arrays, are borrowed and must remain valid until the
  returned future becomes ready, even if the future is discarded.
- The task size facilities (``hpx::threads::task_size``,
  ``hpx::task_size_duration``, ``hpx::bulk_task_size``,
  ``hpx::traits::get_task_size`` and ``hpx::traits::get_task_size_for``) moved
  from the ``functional`` module to the ``thread_support`` module. Their names
  are unchanged. Code that included
  ``hpx/functional/traits/get_task_size.hpp`` directly has to include
  ``hpx/modules/thread_support.hpp`` instead; ``hpx/functional.hpp`` and
  ``hpx/modules/functional.hpp`` still provide them.
- The thread enumerations (``hpx::threads::thread_schedule_state``,
  ``thread_restart_state``, ``thread_priority``, ``thread_stacksize``, the
  scheduling hints and ``thread_schedule_hint``) moved from the ``coroutines``
  module to the ``thread_support`` module. Their names are unchanged.
  ``hpx::threads::thread_state`` stays in ``coroutines``. Code that included
  ``hpx/coroutines/thread_enums.hpp`` directly for the enumerations has to
  include ``hpx/modules/thread_support.hpp`` instead.
- ``hpx::optional`` and ``hpx::variant`` are now always ``std::optional`` and
  ``std::variant``. |hpx| doesn't have its own implementations anymore. The
  configuration tests ``HPX_WITH_CXX17_COPY_ELISION`` and
  ``HPX_WITH_CXX17_OPTIONAL_COPY_ELISION`` and the CMake option
  ``HPX_DATASTRUCTURES_WITH_ADAPT_STD_VARIANT`` were removed. Code that used
  ``hpx::optional_ns`` or ``hpx::variant_ns`` has to use ``std`` instead.
- The CMake option ``HPX_COROUTINES_WITH_THREAD_SCHEDULE_HINT_RUNS_AS_CHILD``
  is now ``HPX_THREAD_SUPPORT_WITH_THREAD_SCHEDULE_HINT_RUNS_AS_CHILD``, and the
  macro it defines is now
  ``HPX_THREAD_SUPPORT_HAVE_THREAD_SCHEDULE_HINT_RUNS_AS_CHILD``. The old option
  name is still accepted with a deprecation warning.
- A component type has to be registered in exactly one module. Registering a
  component that a library already registers and has marked as such is now a
  compile time error (:hpx-issue:`8075`). Before, this went unnoticed on Linux
  and failed only at run time on Windows with ``duplicate_component_id``. In
  particular, ``partitioned_vector`` and ``coarray`` for ``double``, ``int``,
  ``long long`` and ``std::string`` are predefined by the
  ``partitioned_vector`` library when |hpx| is linked dynamically, and
  applications that register one of these types unconditionally no longer
  compile. Register them only if |hpx| is linked statically:

  .. code-block:: c++

     #if defined(HPX_HAVE_STATIC_LINKING)
     HPX_REGISTER_PARTITIONED_VECTOR(double);
     #endif

  Libraries that register components on behalf of their users can mark them
  with ``HPX_COMPONENT_REGISTERED_ELSEWHERE`` in the part of their headers
  that is visible to their users only (not while compiling the library
  itself), which turns a second registration of these components into a
  compile time error as well.
- A locality id is no longer given out again once its locality has left
  (:hpx-issue:`8892`). A locality that asks for an id (``hpx.locality``, for
  instance from ``--hpx:node``) gets it only if no locality had it before,
  a new one otherwise, as it did already if the id was in use. A locality
  that connects again therefore gets a new id; give it an explicit name
  (``hpx.locality_name``, see :hpx-issue:`8859`) to find it again with
  ``hpx::find_locality(name)``. State
  that is kept per locality id and released asynchronously, such as the
  record of a lost locality or an explicit locality name, can't be taken for
  the state of a later locality this way.
- The ``HPX_WITH_DYNAMIC_HPX_MAIN`` CMake option has been removed
  (:hpx-issue:`8071`, :hpx-pr:`8081`). On Linux and macOS the program's entry
  point is now always redirected at link time, all other platforms keep
  renaming ``main()`` with a macro. ``HPX_HAVE_DYNAMIC_HPX_MAIN`` is no longer
  defined and ``HPX_WITH_DYNAMIC_HPX_MAIN`` is no longer exported to dependent
  CMake projects. On Linux and macOS, code that includes
  ``hpx/hpx_main.hpp`` has to link ``HPX::wrap_main`` (or
  ``HPX::auto_wrap_main``), which was previously avoidable by setting the
  option to ``OFF``.
- The CMake option ``HPX_WITH_RUN_MAIN_EVERYWHERE``, deprecated since V1.11.0,
  has been removed. Define ``HPX_HAVE_RUN_MAIN_EVERYWHERE`` for the targets that
  should run ``hpx_main`` on all localities instead, for instance with
  ``target_compile_definitions(my_app PRIVATE HPX_HAVE_RUN_MAIN_EVERYWHERE)``.
- Every binary built against |hpx| now refers to the symbol
  ``hpx_check_version_2_1_0`` of the core library, on all platforms. On
  platforms with SONAMEs (not Windows and Android), the SONAME of the |hpx|
  libraries now holds the full version as well (for instance
  ``libhpx.so.2.1.0`` instead of ``libhpx.so.2``); ``libhpx_core`` had no
  version in its SONAME before. |hpx| keeps no ABI compatibility between
  releases: a binary built against one release no longer starts with the
  libraries of another one, instead of running with a mismatched ABI.
  Binaries built against earlier releases don't carry this check, and the
  libraries of those releases still find the new core library under its
  unversioned name: remove an earlier installation before installing this
  release into the same location, and rebuild the binaries built against it.
  Defining ``HPX_NO_VERSION_CHECK`` before including any |hpx| header leaves
  out the reference to the symbol and Boost's version header, for code that
  uses |hpx| headers without linking with its libraries.
- In builds with C++26 reflection (``HPX_WITH_CXX26_REFLECTION``), the names
  that serialization and actions derive from types and functions are the same
  for every compiler and platform now, with the exceptions below
  (``hpx::util::qualified_name_of``, moved to the type_support module):
  integer types are named by their size, for instance ``std::uint32_t``,
  template arguments that aren't types are part of the name, and functions
  are named with their parameter types, for instance
  ``app::scale(std::int32_t)``, which changes the names of actions made with
  ``hpx::actions::reflect_action``. Names that still depend on the compiler
  are those of template arguments that are floating point numbers, class type
  values, pointers or templates, and those of types without a name of their
  own, such as closure types. These names differ from those of earlier
  releases, so archives written by an earlier release can't be read with
  types that are named automatically. Registering two types under the same
  serialization name now throws a ``serialization_error``; give one of them
  another name with ``HPX_SERIALIZATION_REGISTER_CLASS_NAME``.
- The deprecated Vc backend of the data-parallel algorithms has been removed
  (``HPX_WITH_DATAPAR_BACKEND=VC``, ``HPX_WITH_DATAPAR_VC_NO_LIBRARY``,
  ``HPX_HAVE_DATAPAR_VC``). Use ``EVE``, which supports MSVC now, or
  ``STD_EXPERIMENTAL_SIMD`` instead. ``hpx/serialization/datapar.hpp`` is
  still there, but empty: Vc's packs were the only ones it could serialize.
- The data-parallel algorithms have a backend for the C++26 ``std::simd``
  (``HPX_WITH_DATAPAR_BACKEND=STD_SIMD``, ``HPX_HAVE_DATAPAR_STD_SIMD``), so
  far available with libstdc++ 16 and later on x86. It is the default backend
  when |hpx| is built with C++26 (``HPX_WITH_CXX_STANDARD=26``) and the
  standard library has ``<simd>``; such builds had no data-parallel support
  before unless a backend was chosen. Set ``HPX_WITH_DATAPAR_BACKEND=NONE``
  to keep that.
- The data-parallel algorithms have a backend for the RISC-V vector extension
  (``HPX_WITH_DATAPAR_BACKEND=RVV``, ``HPX_HAVE_DATAPAR_RVV``) using the
  library `rvv <https://github.com/TheHPXProject/rvv>`_, which can be fetched
  with ``HPX_WITH_FETCH_RVV=ON``. The vector length is fixed at compile time,
  for instance with ``HPX_WITH_DATAPAR_ARCH=RVV512``; unless cross-compiling,
  it is detected if it isn't given. It is the default backend on RISC-V where
  the library is found or fetched and the vector length is known.
- Without C++26 ``std::simd``, ``STD_EXPERIMENTAL_SIMD`` is the default backend
  of the data-parallel algorithms where the standard library supports
  ``<experimental/simd>`` (libstdc++, except on RISC-V). Otherwise it is
  ``EVE``, where EVE is found (``Eve_ROOT`` as a CMake or environment variable,
  or the prefix paths) or fetched (``HPX_WITH_FETCH_EVE=ON``) and supports the
  target. Such builds had no data-parallel support before unless a backend was
  chosen. Where none of them is available, the configuration says so and the
  backend stays ``NONE``. Set ``HPX_WITH_DATAPAR_BACKEND=NONE`` to keep the
  earlier behavior without the message.
- |hpx| can be built with several backends of the data-parallel algorithms:
  ``HPX_WITH_DATAPAR_BACKENDS`` lists those to use in addition to the default
  one (``HPX_WITH_DATAPAR_BACKEND``), and a policy names the one to use, for
  instance ``par_simd.with(hpx::execution::datapar_backend::eve)``. The macros
  ``HPX_HAVE_DATAPAR_EVE``, ``HPX_HAVE_DATAPAR_STD_SIMD`` etc. now say that
  |hpx| was built with that backend, more than one of them can be defined. The
  default backend is given by ``HPX_HAVE_DATAPAR_DEFAULT_EVE``,
  ``HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD`` etc.
- ``hpx::supervision::check_admission()`` now rejects an epoch older than the
  target's current one (see "Supervision Module" below). In particular,
  ``check_admission(target)`` with the default epoch ``0`` now returns
  ``dispatch_outcome::rejected_fenced`` for every target that has moved past
  epoch 0, for instance any locality once its ``hpx::supervision::init()``
  has completed. ``hpx::supervision::dispatch_work()`` checks
  the epoch it is given against the current epoch of the target's locality
  (not against the epoch of a component it targets). Under an outdated epoch,
  such as a ``join_epoch`` from before the peer started a newer epoch, it now
  fails with ``hpx::error::target_fenced`` instead of running the action. Pass
  the current epoch of the target's locality instead. Note that a
  ``join_epoch`` is the epoch last observed for a peer: ``registry::join()``
  for a peer that is already joined returns that same value without asking
  the peer, while ``query_state(locality, locality)`` asks the locality for
  its current state. The locality can still move on to a newer epoch before
  the dispatch arrives, in which case the dispatch is fenced.
- The asynchronous ``hpx::supervision::publish_event(locality, target, ev,
  epoch)`` now returns once the event is recorded by the supervision manager
  on ``locality``, as documented, instead of once all observers were
  notified. A publication on the calling locality is recorded before the call
  returns. The observers are notified in the background, in the order the
  events were recorded, separately for each locality of observers. Callers
  that relied on the returned future to wait for the observers must use the
  synchronous overload (``hpx::launch::sync``) or the local
  ``publish_event(target, ev, epoch)`` instead, both of which still wait,
  with one exception: a non-terminal event published while earlier events of
  the target are still being delivered in the background is delivered after
  them, in the background as well, and the call returns without waiting
  for its observers. Code that needs an observer's reaction before it goes on
  must have that observer acknowledge it rather than rely on the publication
  returning (:hpx-pr:`8982`).
- ``hpx::parcelset::parcelport::remove_from_connection_cache`` has a second
  parameter, ``forced``: true if the locality was disconnected with
  ``hpx::force_disconnect``, false if it left with ``hpx::disconnect``.
  Parcelports in other repositories that override it have to add the parameter;
  those whose connections tell when the other side is done can ignore it.
- ``hpx::any_cast<T>`` of a ``const`` ``any`` now returns a ``T`` by value, as
  ``std::any_cast`` does, instead of a reference into the ``any``, which
  dangled once a temporary ``any`` was destroyed. Use
  ``hpx::any_cast<T const&>`` to get a reference to the stored value. A new
  overload for an rvalue ``any`` moves the value out instead of copying it.
  Binding the result to a non-``const`` reference or casting to a move-only
  ``T`` from a ``const`` ``any`` no longer compiles, and
  ``auto const& x = hpx::any_cast<T>(a)`` now refers to a copy.

Process launch
==============

- The new initializer ``hpx::process::on_host`` runs a program on another host:
  ``hpx::process::execute`` starts a launcher on this machine, which is
  ``hpx::process::ssh`` by default, ``hpx::process::srun``, or any other command
  given with ``hpx::process::launcher_command``. The other initializers (the
  program, its arguments, its environment, and its directory) describe the
  program on that host, which needs a POSIX shell.
- ``hpx::components::process::launch_connecting_locality`` accepts ``on_host``
  as its first argument. The new locality then runs on that host and connects
  back to this application via TCP.
- The new function ``hpx::string_util::shell_quote`` quotes a string for a POSIX
  shell.
- The handle of a process started by ``hpx::process::execute`` is now called
  ``hpx::process::process_handle`` (declared in
  ``hpx/process_local/process_handle.hpp``), to tell it apart from the client
  of the process component, ``hpx::components::process::child``. The old name
  ``hpx::process::child`` is deprecated; it stays the name of the class during
  the deprecation period (``hpx::process::process_handle`` is an alias of it),
  so that code that declares it with ``struct`` or ``class`` still compiles. On
  Windows the member function that returns the handle of the process is now
  called ``native_handle()``; its old name ``process_handle()`` is deprecated.
  If a launch fails after the process was started (an initializer threw from
  its ``on_fork_success``, on Windows ``on_CreateProcess_success``),
  ``hpx::process::execute`` now ends the process before it throws, instead of
  leaving it running without a handle.
- The new member function ``hpx::components::process::child::locality()``
  returns a future of the id of the locality a child process runs if it was
  launched as a new locality of the application (by
  ``hpx::components::process::launch_connecting_locality`` or with the
  initializer ``hpx::components::process::wait_on_latch``), and of
  ``hpx::invalid_id`` otherwise. As these wait until the new locality has
  connected, the future is ready once they have returned the child: the id is
  ``child.locality().get()``, or ``child.locality(hpx::launch::sync)``. The
  new locality now sends its id to a promise the launcher registers under the
  name given in ``HPX_ON_STARTUP_WAIT_ON_LATCH``
  (``hpx.on_startup.wait_on_latch``), instead of arriving at a latch
  registered under it. The launching and the launched locality therefore have
  to use the same version of |hpx|. The name is registered before the process
  is started, so a launch under a name that another launch holds fails without
  starting a process, and it is unregistered once the id has arrived.
- ``hpx::components::process::launch_connecting_locality`` with
  ``hpx::launch::async`` as its first argument returns the child as soon as the
  process has started, without waiting for it to connect. Its ``locality()``
  becomes ready once the new locality has connected, and fails with
  ``hpx::error::network_error`` if the process ended before, so a caller can
  bound the wait and end the process if it doesn't connect in time.

AGAS
====

- ``hpx::agas::find_symbols`` returns the names held by the remaining
  localities while a locality is being lost, instead of failing with
  ``hpx::error::locality_was_disconnected`` (:hpx-pr:`8883`).
- The error HPX reports for a call to a lost locality names that locality:
  ``hpx::parcelset::is_locality_lost_error(e, locality_id)`` tells whether
  ``e`` reports the loss of ``locality_id``, and
  ``hpx::parcelset::with_lost_locality`` adds the locality to such an error.
  An error that came back from another locality names none, so a caller that
  gathers results from several localities can tell a lost locality from one
  whose answer failed because of another (:hpx-pr:`8883`).

Parcel transport
================

- The TCP parcelport gives up on a refused connect to a locality that went
  away after a few attempts once the runtime runs, on any thread. On threads
  other than |hpx| threads (an I/O thread, for instance) it used to retry for
  up to 100 seconds, as for the connects at startup, which kept that thread
  busy and stalled the parcel layer meanwhile (:hpx-pr:`8882`).

Supervision Module
==================

- A peer fenced by failure detection is now removed from the registry, so
  ``snapshot_peers()`` no longer lists it; its fence is kept
  (:hpx-pr:`7922`). That removal no longer drops a peer that came back with a
  new epoch while it was being removed, which left the peer unmonitored, and
  the eviction a terminal lifecycle notification schedules no longer removes
  a peer that started a newer epoch meanwhile (:hpx-issue:`7924`,
  :hpx-pr:`8027`). The removal now also keeps a peer whose new epoch changed
  its local state before the registry was notified of it, as for a registry
  that joined its own locality, as long as that happened before the removal's
  final check of the local state (:hpx-issue:`8030`).
- ``hpx::supervision::check_admission()`` returns
  ``dispatch_outcome::rejected_fenced`` for an epoch older than the target's
  current one, whether or not that epoch latched a terminal event, instead of
  admitting it. ``hpx::supervision::dispatch_work()`` and
  ``hpx::supervision::invoke_fenced_action()``, which check the epoch against
  the target's locality, therefore fail with ``hpx::error::target_fenced`` for
  such an epoch, on the caller's and on the target's locality alike. This
  matches the rest of the module: ``publish_event()`` already rejected such an
  epoch as stale, and ``await_terminal()`` waiters for it failed with
  ``hpx::error::stale_state``. An epoch newer than the current one, and a
  target that is unknown locally, are still admitted (:hpx-issue:`7834`,
  :hpx-pr:`8439`).
- A locality that leaves (``hpx::supervision::finalize()``) records
  ``event::completed`` before it goes on, and waits at most one heartbeat
  interval for its observers to be told. The supervision dispatcher passes
  the changes of the state it mirrors for a peer on to the observers of that
  state, without waiting for them, and publishes ``event::losing_locality``
  into it as a suspicion once the peer has missed two heartbeat intervals:
  the peer's next heartbeat clears it (``losing_locality -> running``), a
  suspected peer may still leave normally (``losing_locality ->
  completed``), and one that stays silent is fenced as before. Only a peer
  whose state is ``running`` or ``suspending`` is suspected: a peer that is
  still in ``started`` (it is initializing) and stops pulsing is fenced
  without ``losing_locality`` first. A suspected peer is still admitted
  (:hpx-pr:`8982`).
- A parcelport that notices by itself that it has lost a locality tells the
  supervision dispatcher, which suspects the locality at once, and fences it
  after about one failure-detection timeout of silence instead of two
  (:hpx-pr:`9019`).
- The poll timeout of the failure detector can be configured with the new
  setting ``hpx.supervision.failure_detection_timeout`` (in milliseconds,
  default ``60000``, also through the environment variable
  ``HPX_SUPERVISION_FAILURE_DETECTION_TIMEOUT``) and changed at runtime with
  ``hpx::supervision::set_failure_detection_timeout()``. The default timeout
  of ``hpx::supervision::await_terminal()`` follows it, instead of a fixed
  60 s. ``await_terminal()`` waiters are now completed each on a thread of
  their own, so a continuation that blocks no longer holds up the other
  waiters, among them the failure detector's (:hpx-pr:`8875`).
- The new setting ``hpx.startup_timeout`` (in seconds, off by default, also
  through the environment variable ``HPX_STARTUP_TIMEOUT``) limits how long a
  locality that connects to a running application may take to start. Without
  it, such a locality could wait forever if locality 0 was lost meanwhile. Now
  its process ends with exit code 70 once the time has passed.
