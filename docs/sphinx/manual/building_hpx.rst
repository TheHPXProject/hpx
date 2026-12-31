..
    Copyright (c) 2021 Dimitra Karatza
    Copyright (c) 2015 Adrian Serio
    Copyright (c) 2015 Harris Brakmic
    Copyright (C) 2014 Thomas Heller
    Copyright (C) 2007-2013 Hartmut Kaiser

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _building_hpx:

==============
Building |hpx|
==============

.. _info:

Basic information
=================

The build system for |hpx| is based on |cmake|_, a cross-platform
build-generator tool which is not responsible for building the project
but rather generates the files needed by your build tool (GNU make, Visual
Studio, etc.) for building |hpx|. If CMake is not already installed in your
system, you can download it and install it here: |cmake_download|_.

Once |cmake|_ has been run, the build process can be started. The build process consists of the following parts:

* The |hpx| core libraries (target ``core``): This forms the basic set of |hpx|
  libraries.
* |hpx| Examples (target ``examples``): This target is enabled by default and
  builds all |hpx| examples (disable by setting
  :option:`HPX_WITH_EXAMPLES:BOOL`\ ``=Off``). |hpx| examples are part of the
  ``all`` target and are included in the installation if enabled.
* |hpx| Tests (target ``tests``): This target builds the |hpx| test suite and is
  enabled by default (disable by setting :option:`HPX_WITH_TESTS:BOOL`
  ``=Off``). They are not built by the ``all`` target and have to be built
  separately.
* |hpx| Documentation (target ``docs``): This target builds the documentation,
  and is not enabled by default (enable by setting
  :option:`HPX_WITH_DOCUMENTATION:BOOL`\ ``=On``. For more information see
  :ref:`documentation`.


The |hpx| build process is highly configurable through |cmake|_, and various |cmake|_ variables
influence the build process. A list with the most important |cmake|_ variables can be found in
the section that follows, while the complete list of available |cmake|_ variables is in
:ref:`cmake_variables`. These variables can be used to refine the recipes that can be found at
:ref:`build_recipes`, a section that shows some basic steps on how to build |hpx| for a
specific platform.

In order to use |hpx|, only the core libraries are required. In order to use the optional
libraries, you need to specify them as link dependencies in your build (See
:ref:`creating_hpx_projects`).

.. _important_cmake_options:

Most important |cmake| options
==============================

While building |hpx|, you are provided with multiple CMake options which correspond
to different configurations. Below, there is a set of the most important and frequently
used CMake options.

.. option:: HPX_WITH_MALLOC

   Use a custom allocator. Using a custom allocator tuned for multithreaded applications is very
   important for the performance of |hpx| applications. When debugging applications, it's useful to set
   this to ``system``, as custom allocators can hide some memory-related bugs. Note that setting this to
   something other than ``system`` requires an external dependency.

.. option:: HPX_WITH_CUDA

   Enable support for CUDA. Use ``CMAKE_CUDA_COMPILER`` to set the CUDA compiler. This is a standard
   |cmake|_ variable, like ``CMAKE_CXX_COMPILER``.

   |hpx|'s sender/receiver support is based on stdexec, which supports clang and nvc++ as CUDA
   compilers, but not nvcc. |hpx| applies its own patches to the stdexec version it fetches, which
   lets nvcc compile the |hpx| headers on a best-effort basis, but not with MSVC as the host
   compiler. On Windows, use clang as the CUDA compiler instead, see :ref:`windows_cuda`.

.. option:: HPX_WITH_PARCELPORT_MPI

   Enable the MPI parcelport. This enables the use of MPI for the networking operations in the HPX runtime.
   The default value is ``OFF`` because it's not available on all systems and/or requires another dependency. However,
   it is the recommended parcelport.

.. option:: HPX_WITH_PARCELPORT_TCP

   Enable the TCP parcelport. Enables the use of TCP for networking in the runtime. The default value is ``ON``.
   However, it's only recommended for debugging purposes, as it is slower than the MPI parcelport.

.. option:: HPX_WITH_PARCELPORT_LCI

   Enable the LCI parcelport. This enables the use of LCI for the networking operations in the HPX runtime.
   The default value is ``OFF`` because it's not available on all systems and/or requires another dependency. However,
   this experimental parcelport may provide better performance than the MPI parcelport. Please refer to
   :ref:`using_the_lci_parcelport` for more information about the LCI parcelport.

.. option:: HPX_WITH_PARCELPORT_OPENSHMEM

   Enable the OpenSHMEM parcelport. This enables the use of OpenSHMEM for the networking operations in the HPX
   runtime. The default value is ``OFF`` because it requires Open MPI built with OpenSHMEM. Please refer to
   :ref:`using_the_openshmem_parcelport` for how to build and run |hpx| with the OpenSHMEM parcelport.

.. option:: HPX_WITH_PARCELPORT_GASNET

   Enable the GASNet parcelport. This enables the use of GASNet-EX for the networking operations in the HPX
   runtime. The default value is ``OFF`` because it requires a GASNet-EX installation. Please refer to
   :ref:`using_the_gasnet_parcelport` for how to build and run |hpx| with the GASNet parcelport.

.. option:: HPX_WITH_EXTERNAL_MODULES

   A list of repositories with additional modules, which are built as a part of |hpx|. Each entry is a directory,
   or the URL of a git repository, optionally followed by ``#`` and a tag or a commit. The default is an empty
   list. See :ref:`external_modules` for how such a repository is structured.

.. option:: HPX_WITH_APEX

   Enable APEX integration. `APEX <https://uo-oaciss.github.io/apex/quickstarthpx/>`_ can be used to profile |hpx|
   applications. In particular, it provides information about individual tasks in the |hpx| runtime.

.. option:: HPX_WITH_TRACY

   Enable |tracy|_ integration. Tracy shows task lifecycle, work stealing, suspension, and (with
   :option:`HPX_WITH_PARCEL_PROFILING`) distributed parcel events. See :ref:`optimizing_with_tracy` for
   build and attach instructions.

.. option:: HPX_WITH_TRACY_VERBOSE

   Enable extra Tracy client diagnostic messages in Debug builds. Off by
   default so those messages do not change application output.

.. option:: HPX_WITH_ITTNOTIFY

   Enable |ittnotify|_ integration. Building needs only the ITT API header
   and library, for example from the open-source ``ittapi`` project; point
   ``Amplifier_ROOT`` at the install (the name is historical, any ITT API
   installation works). To view the events you need a tool that reads them,
   such as |vtune|. Task lifecycle and work-stealing events are emitted as
   well, see :option:`HPX_WITH_TRACING_LIFECYCLE_EVENTS` and
   :option:`HPX_WITH_TRACING_WORK_STEALING_EVENTS`. Lock events need
   :option:`HPX_WITH_TRACING_LOCK_EVENTS`, and parcel markers need
   :option:`HPX_WITH_PARCEL_PROFILING`. No events are emitted
   unless ITTNotify is enabled at runtime with
   ``--hpx:ini=hpx.use_itt_notify=1``. See :ref:`profiling_with_itt`.

.. option:: HPX_WITH_PARCEL_PROFILING

   Enable per-parcel profiling data. Adds per-parcel identifier and timestamp fields (creation time,
   start time, parcel id) that are carried on the wire and surfaced to whichever tracing backend is
   enabled. Defaults to ``ON`` when :option:`HPX_WITH_APEX` is on, ``OFF`` otherwise.

.. option:: HPX_WITH_TRACING_LIFECYCLE_EVENTS

   Emit per-task lifecycle events (staged, created, executing, yielded, suspended, resumed, completed,
   deleted). Defaults to ``ON``. Turn ``OFF`` to compile out the per-task hooks and their runtime
   connection check when profiling a workload where only causal or work-stealing events matter. The
   saving applies on Tracy and ITTNotify builds; the other backends already treat these hooks as
   no-ops. On ITTNotify builds, turning this ``OFF`` means no task lifecycle events are emitted.

.. option:: HPX_WITH_TRACING_CAUSAL_EVENTS

   Emit causal-chain events (``future_fulfilled``, ``future_exception_set``, ``continuation_run``,
   ``continuation_finished``, ``handle_on_completed_fired``). Defaults to ``ON``. Turning this ``OFF``
   also elides the active-continuations counter update in ``continuation_run`` /
   ``continuation_finished``. The saving applies on Tracy builds; the other backends already treat
   these hooks as no-ops.

.. option:: HPX_WITH_TRACING_WORK_STEALING_EVENTS

   Emit the work-stealing signal when a worker steals a task from another worker. Defaults to ``ON``.
   Turn ``OFF`` when profiling a workload with heavy work stealing where the signal itself is not
   being consumed. The saving applies on Tracy and ITTNotify builds; the other backends already
   treat this hook as a no-op. On ITTNotify builds, turning this ``OFF`` means no work-stealing
   events are emitted.

.. option:: HPX_WITH_TRACING_LOCK_EVENTS

   Emit lock events for ``hpx::mutex``, ``hpx::spinlock`` and ``hpx::util::spinlock``, so that the
   profiler can show when a lock is taken and released. Defaults to ``OFF``. With this ``ON`` on
   Tracy builds, every lock is registered with Tracy when it is created, even when no profiler is
   connected (but not while ``hpx.tracing.enabled`` is ``0``). Every future holds a lock, so this
   slows down programs with many small tasks, and the memory used grows with the number of locks
   created. On ITTNotify builds, lock events are only sent when ITTNotify is enabled at runtime.
   With this ``OFF``, locks have no tracing code at all. Applies to Tracy and ITTNotify builds;
   the other backends do not record locks.

.. option:: HPX_WITH_TRACING_MESSAGE_CALLSTACKS

   Record the call stack, up to 10 frames deep, with every message that |hpx| sends to Tracy.
   Defaults to ``OFF``, because a call stack makes every message slower while a profiler is
   connected, and |hpx| sends a few messages for every task. If Tracy is configured with
   ``-DTRACY_NO_CALLSTACK=ON``, messages have no call stacks even with this ``ON``. If Tracy was
   built with ``TRACY_NO_CALLSTACK`` but |hpx| is not compiled with that define, for example
   because a ``tracy::tracy`` target defined before |hpx| is configured does not carry it, a
   Debug Tracy server asserts on these messages and a Release server usually shows them without
   a call stack. Applies to Tracy builds only.

.. option:: HPX_WITH_TRACING_SAMPLE_RATE

   1-in-N sampling rate for the per-task lifecycle events on Tracy builds. Defaults to ``1``
   (every task sampled). This sets the initial rate; the runtime value can be overridden
   via the ``hpx.tracing.sample_rate`` INI entry (see
   :ref:`the hpx.tracing section <ini_hpx_tracing>`). Must be a
   positive integer; the CMake configure step rejects non-integer or non-positive values.
   Only the lifecycle events are sampled - causal events fire unconditionally so the
   causal-chain view stays intact at any rate. ``task_staged`` is also unconditional
   because it fires before per-task state exists to consult. The ITTNotify backend ignores
   the rate and emits every task; the other backends already treat lifecycle hooks as no-ops.

.. option:: HPX_WITH_GENERIC_CONTEXT_COROUTINES

   Enable Boost. Context for task context switching. It must be enabled for non-x86 architectures such as ARM and Power.

.. option:: HPX_WITH_MAX_CPU_COUNT

   Set the maximum CPU count supported by |hpx|. The default value is 64, and should be set to a number at least as
   high as the number of cores on a system including virtual cores such as hyperthreads.

.. option:: HPX_WITH_CXX_STANDARD

   Set a specific C++ standard version e.g. ``HPX_WITH_CXX_STANDARD=23``.
   The default and minimum value is ``20``. Possible values are ``20``, ``23``, or ``26``.

.. option:: HPX_WITH_DATAPAR_BACKEND

   Select the library the data-parallel (vectorized) algorithms use, that is, the algorithms
   called with the execution policies ``simd``, ``par_simd``, ``fixed_size_simd<N>`` and
   ``par_fixed_size_simd<N>``. Some algorithms use them with the other policies as well (``seq``,
   ``par`` and their unsequenced variants) when the vectorized code applies to the call, for
   instance ``hpx::equal`` and ``hpx::mismatch`` on contiguous ranges of arithmetic values (not
   with ``EMULATE``, see below).
   Possible values are ``STD_SIMD`` (the C++26 ``std::simd`` of ``<simd>``, so far only in
   libstdc++ 16 and later, on x86), ``STD_EXPERIMENTAL_SIMD`` (``<experimental/simd>`` from
   libstdc++), ``EVE``, ``SVE``, ``RVV``, ``EMULATE`` and ``NONE`` (no data-parallel support).

   The default is the first of these that is supported:

   #. ``STD_SIMD``, if :option:`HPX_WITH_CXX_STANDARD` is 26 or later and the standard library has
      ``<simd>``.
   #. ``RVV``, on RISC-V only, if the library is found or fetched (``HPX_WITH_FETCH_RVV=ON``) and the
      vector length is known: given, for instance with ``HPX_WITH_DATAPAR_ARCH=RVV256``, or, unless
      cross-compiling, detected on the configuring machine. Otherwise the configuration prints a
      warning. The length has to be the one of the hardware |hpx| will run on.
   #. ``STD_EXPERIMENTAL_SIMD``, if the standard library has a complete ``<experimental/simd>`` whose
      native packs have more than one lane (with libstdc++ they have a single one on RISC-V). With
      Clang, only some versions of libstdc++ support AVX-512, which the configuration checks.
   #. ``EVE``, if it is found (``Eve_ROOT`` as a CMake or environment variable, or the prefix paths)
      or fetched (``HPX_WITH_FETCH_EVE=ON``), and supports the target: it knows the instruction set
      the compiler targets and, unless cross-compiling, the configuring machine has it.
   #. ``NONE``. The configuration says why; it doesn't when ``HPX_WITH_DATAPAR_BACKEND`` is set
      (``NONE`` included).

   ``HPX_WITH_DATAPAR=OFF`` turns the data-parallel support off whatever the default is. To use
   ``EVE`` where ``std::experimental::simd`` is supported, set ``HPX_WITH_DATAPAR_BACKEND=EVE``.

   ``RVV`` uses the library `rvv <https://github.com/TheHPXProject/rvv>`_, an implementation of
   ``std::experimental::simd`` for the RISC-V vector extension (RVV 1.0). It is fetched with
   ``HPX_WITH_FETCH_RVV=ON`` (``HPX_WITH_RVV_TAG`` selects the tag or branch, default:
   ``v0.1.0``), otherwise
   ``Rvv_ROOT`` has to point to an installed one. It needs GCC 14 or later (or another compiler that supports
   ``-mrvv-vector-bits=zvl``) and a vector length fixed at compile time, see
   :option:`HPX_WITH_DATAPAR_ARCH`. Use it instead of ``STD_EXPERIMENTAL_SIMD`` on RISC-V, where
   the native packs of libstdc++ have a single lane.

   ``EMULATE`` uses |hpx|'s own emulation of ``std::experimental::simd`` and is meant for platforms
   without a vectorization library, for instance MSVC, mainly to build and test the data-parallel
   algorithms. It runs each operation on a pack as a loop over the lanes, so the data-parallel
   algorithms are usually slower with it than with the ``seq`` and ``par`` policies.

.. option:: HPX_WITH_DATAPAR_BACKENDS

   A list of vectorization libraries to build the data-parallel algorithms for in addition to
   :option:`HPX_WITH_DATAPAR_BACKEND`, for instance
   ``-DHPX_WITH_DATAPAR_BACKEND=STD_EXPERIMENTAL_SIMD "-DHPX_WITH_DATAPAR_BACKENDS=EVE"``. The default
   is empty. The policies use ``HPX_WITH_DATAPAR_BACKEND`` unless they name another backend:

   .. code-block:: c++

      namespace ex = hpx::execution;
      hpx::transform(ex::par_simd.with(ex::datapar_backend::eve), ...);

   The names are ``eve``, ``std_simd``, ``std_experimental_simd``, ``sve``, ``rvv`` and ``emulate``.
   Naming a backend |hpx| wasn't built with is a compile error. Only one of
   ``STD_EXPERIMENTAL_SIMD``, ``SVE``, ``RVV`` and ``EMULATE`` can be used in a build,
   ``HPX_WITH_DATAPAR_BACKEND`` included; ``EVE`` and ``STD_SIMD`` can be combined with each of them and
   with each other. ``HPX_WITH_DATAPAR_BACKEND`` can't be ``NONE`` when this option is set.

.. option:: HPX_WITH_DATAPAR_ARCH

   Select the instruction set |hpx| and the code using it are compiled for, and with it the width
   of the native vector packs (``simd`` and ``par_simd``) of the data-parallel backends ``EVE``,
   ``STD_EXPERIMENTAL_SIMD``, ``SVE`` and ``RVV``. It isn't offered with ``EMULATE``, whose native packs
   are always 32 bytes wide, nor without a backend (``NONE``); a value given there is ignored.
   Empty (the default) leaves the compiler's default. With ``RVV`` the default is the vector length
   of the configuring machine, unless cross-compiling or building a binary package. The values
   depend on the target:

   * x86 (64 and 32 bit): ``SSE2``, ``SSE4.2``, ``AVX``, ``AVX2``, ``AVX512`` and ``AUTO``. On
     32-bit x86, GCC and Clang also get ``-mfpmath=sse``, so that the scalar floating-point math
     doesn't use the x87 unit.
   * AArch64: ``NEON``, ``SVE128``, ``SVE256``, ``SVE512``, ``SVE1024``, ``SVE2048`` and ``AUTO``
     (MSVC: ``NEON`` and ``AUTO``). ``NEON`` adds no flags, since every AArch64 CPU has it. The
     vector length of SVE is chosen by the hardware, but the data-parallel backends need it at
     compile time, so the ``SVE`` values name it in bits (``-msve-vector-bits``); binaries compiled
     for one length don't run correctly on a machine with another.
   * RISC-V (64 bit): ``RVV128``, ``RVV256``, ``RVV512``, ``RVV1024`` and ``AUTO``. They compile
     for ``rv64gcv`` with the named vector length in bits (``-mrvv-vector-bits=zvl``); binaries
     compiled for one length don't run correctly on a machine with another. To use more extensions
     of a CPU, leave the option empty and set the flags, for instance
     ``CMAKE_CXX_FLAGS="-mcpu=sifive-x280 -mrvv-vector-bits=zvl"``; code using |hpx| then needs the
     same flags.
   * Every target, GCC and Clang only: ``native`` (``-march=native``).

   ``AUTO`` runs a test program while configuring and picks the widest of the values for the
   target that the CPU and the operating system of the configuring machine support (on AArch64,
   SVE with the vector length of the machine on Linux, ``NEON`` otherwise; on RISC-V, the vector
   length of the machine); the binaries then need
   a machine with at least that instruction set (with SVE and RVV: the same vector length). It can't be
   used when cross-compiling or with ``HPX_WITH_BUILD_BINARY_PACKAGE``. Unlike ``native``, it sets
   only the vector instruction set, not the tuning for the CPU.

   The flags (``/arch:...`` with MSVC, ``-m...`` with GCC and Clang) are public: targets linking to
   |hpx| are compiled with them as well, since the pack widths have to agree between |hpx| and its
   users. ``fixed_size_simd<N>`` isn't limited by the instruction set: its packs may be wider than
   a register.

.. option:: HPX_WITH_JCC_ERRATUM_MITIGATION

   Work around the Intel JCC erratum (default ``OFF``, x86 only). With the microcode update for
   it, processors derived from Skylake (Skylake to Cascade Lake, Comet Lake) don't keep a 32-byte
   block of code in the decoded instruction cache if a jump crosses its end or ends on it. A loop
   with such a jump runs from the legacy decoders, which can make it much slower, so the speed of
   tight loops then depends on where the compiler happens to place their jumps. The option pads
   the jumps off these boundaries: ``-Wa,-mbranches-within-32B-boundaries`` with GCC (binutils
   2.34 or later), ``-mbranches-within-32B-boundaries`` with Clang, ``/QIntel-jcc-erratum`` with
   MSVC. If the compiler doesn't take the flag, configuring warns and builds without it. The
   flag is public: most of |hpx|'s code (its algorithms, for instance) is compiled as part of the
   applications, so targets linking to |hpx| are compiled with it as well. The padding makes the
   code a little larger; other processors don't gain from it.

.. option:: HPX_WITH_EXAMPLES

   Build examples.

.. option:: HPX_WITH_TESTS

   Build tests.

.. option:: HPX_WITH_DEBUG_POSTFIX

   Set the postfix for debug libraries. The default is ``d``. This variable is used to set ``CMAKE_DEBUG_POSTFIX`` and is only relevant for Debug builds or multi-configuration generators. The default rarely needs to be changed. It ensures that generated debug binaries have a different name than release binaries, which is important to avoid ABI problems when both debug and release binaries are installed on the same system.

For a complete list of available |cmake|_ variables that influence the build of
|hpx|, see :ref:`cmake_variables`.

.. _build_types:

Build types
===========

|cmake|_ can be configured to generate project files suitable for builds that
have enabled debugging support or for an optimized build (without debugging
support). The |cmake|_ variable used to set the build type is
``CMAKE_BUILD_TYPE`` (for more information see the `CMake Documentation
<https://cmake.org/cmake/help/latest/variable/CMAKE_BUILD_TYPE.html>`_).
Available build types are:

* **Debug**: Full debug symbols are available as well as additional assertions to
  help debugging. To enable the debug build type for the |hpx| API, the C++ Macro
  ``HPX_DEBUG`` is defined.
* **RelWithDebInfo**: Release build with debugging symbols. This is most useful
  for profiling applications
* **Release**: Release build. This disables assertions and enables default
  compiler optimizations.
* **RelMinSize**: Release build with optimizations for small binary sizes.

.. important::

   We currently don't guarantee ABI compatibility between Debug and Release
   builds. Please make sure that applications built against |hpx| use the same
   build type as you used to build |hpx|. For CMake builds, this means that
   the ``CMAKE_BUILD_TYPE`` variables have to match and for projects not using
   |cmake|_, the ``HPX_DEBUG`` macro has to be set in debug mode.

.. _cmake_presets:

Using CMake Presets
===================

|hpx| provides a ``CMakePresets.json`` file which includes a variety of pre-defined build configurations.
These presets allow you to easily configure the build for common scenarios without needing to manually specify multiple CMake variables.

To use a preset, you can use the ``--preset`` option with CMake:

.. code-block:: shell-session

    $ cmake --preset <preset-name>
    $ cmake --build --preset <preset-name>

Some of the available presets include:

* ``default``: Standard release build with tests and examples enabled.
* ``minimal``: Minimal build with only core features (no tests, examples, or tools).
* ``godbolt-minimal``: Static, local-only build for Compiler Explorer (no
  distributed runtime, networking, tests, examples, documentation, or tools).
* ``full``: Full build with all standard features enabled.
* ``debug``: Debug build with symbols and debug-optimized settings.
* ``performance``: Build optimized for performance analysis with APEX profiling.
* ``cuda``: Build with CUDA support (requires CUDA toolkit).
* ``windows-clang-cuda``: Build with CUDA support on Windows, using clang as the C++ and CUDA
  compiler (experimental, see :ref:`windows_cuda`).
* ``sycl``: Build with SYCL support (requires compatible compiler).
* ``sanitizer-address``: Build with AddressSanitizer enabled.

For a full list of available presets, you can run:

.. code-block:: shell-session

    $ cmake --list-presets

.. _build_recipes:

Platform specific build recipes
===============================

.. _unix_installation:

Unix variants
-------------

Once you have the source code and the dependencies and assuming all your dependencies are in paths
known to |cmake|_, the following gets you started:

#. First, set up a separate build directory to configure the project:

   .. code-block:: shell-session

      $ mkdir build && cd build

#. To configure the project you have the following options:

   * To build the core |hpx| libraries and examples, and install them to your chosen location (recommended):

    .. code-block:: shell-session

        $ cmake -DCMAKE_INSTALL_PREFIX=/install/path ..

    .. tip::

       If you want to change |cmake|_ variables for your build, it is usually a good
       idea to start with a clean build directory to avoid configuration problems.
       It is especially important that you use a clean build directory when changing
       between ``Release`` and ``Debug`` modes.

   * To install |hpx| to the default system folders, simply leave out the ``CMAKE_INSTALL_PREFIX`` option:

    .. code-block:: shell-session

        $ cmake ..

   * If your dependencies are in custom locations, you may need to tell |cmake|_
     where to find them by passing one or more options to |cmake|_ as shown below:

    .. code-block:: shell-session

        $ cmake -DBoost_ROOT=/path/to/boost
              -DHwloc_ROOT=/path/to/hwloc
              -DTcmalloc_ROOT=/path/to/tcmalloc
              -DJemalloc_ROOT=/path/to/jemalloc
              [other CMake variable definitions]
              /path/to/source/tree

    For instance:

    .. code-block:: shell-session

        $ cmake -DBoost_ROOT=~/packages/boost -DHwloc_ROOT=/packages/hwloc -DCMAKE_INSTALL_PREFIX=~/packages/hpx ~/downloads/hpx_1.5.1

   * If you want to try |hpx| without using a custom allocator pass ``-DHPX_WITH_MALLOC=system`` to |cmake|_:

    .. code-block:: shell-session

        $ cmake -DCMAKE_INSTALL_PREFIX=/install/path -DHPX_WITH_MALLOC=system ..

    .. note::
       Please pay special attention to the section about :option:`HPX_WITH_MALLOC:STRING` as this is crucial for getting decent performance.

   .. important::

       If you are building |hpx| for a system with more than 64 processing units,
       you must change the |cmake|_ variable ``HPX_WITH_MAX_CPU_COUNT`` (to a value at least as big as the
       number of (virtual) cores on your system). Note that the default value is 64.

   .. caution::

       Compiling and linking |hpx| needs a considerable amount of memory. It is
       advisable that at least 2 GB of memory per parallel process is available.

#. Once the configuration is complete, to build the project you run:

  .. code-block:: shell-session

      $ cmake --build . --target install

.. _windows_installation:

Windows
-------

.. note::

   The following build recipes are mostly user-contributed and may be outdated.
   We always welcome updated and new build recipes.

To build |hpx| under Windows 10 x64 with Visual Studio 2015:

* Download the CMake V3.19 installer (or latest version) from `here
  <https://blog.kitware.com/cmake-3-19-0-available-for-download/>`__
* Download the hwloc V1.11.0 (or the latest version) from `here
  <https://www.open-mpi.org/software/hwloc/v2.11/>`__
  and unpack it.
* Download the latest Boost libraries from `here
  <https://www.boost.org/users/download/>`__ and unpack them.
* Build the Boost DLLs and LIBs by using these commands from Command Line (or
  PowerShell). Open CMD/PowerShell inside the Boost dir and type in:

  .. code-block:: bash

     .\bootstrap.bat

  This batch file will set up everything needed to create a successful build.
  Now execute:

  .. code-block:: bash

     .\b2.exe link=shared variant=release,debug architecture=x86 address-model=64 threading=multi --build-type=complete install

  This command will start a (very long) build of all available Boost libraries.
  Please, be patient.

* Open CMake-GUI.exe and set up your source directory (input field 'Where is the
  source code') to the *base directory* of the source code you downloaded from
  |hpx|'s GitHub pages. Here's an example of CMake path settings, which point to
  the ``Documents/GitHub/hpx`` folder:

  .. _win32_cmake_settings1:

  .. figure:: ../_static/images/cmake_settings1.png

     Example CMake path settings.

  Inside 'Where is the source-code' enter the base directory of your |hpx|
  source directory (do not enter the "src" sub-directory!). Inside 'Where to
  build the binaries' you should put in the path where all the building processes
  will happen. This is important because the building machinery will do an
  "out-of-tree" build. CMake will not touch or change the original source files
  in any way. Instead, it will generate Visual Studio Solution Files, which
  will build |hpx| packages out of the |hpx| source tree.

* Set new configuration variables (in CMake, not in Windows environment):
  ``Boost_ROOT``, ``Hwloc_ROOT``, ``Asio_ROOT``, ``CMAKE_INSTALL_PREFIX``. The meaning of
  these variables is as follows:

  * ``Boost_ROOT`` the |hpx| root directory of the unpacked Boost headers/cpp files.
  * ``Hwloc_ROOT`` the |hpx| root directory of the unpacked Portable Hardware Locality
    files.
  * ``Asio_ROOT`` the |hpx| root directory of the unpacked ASIO files. Alternatively use
    ``HPX_WITH_FETCH_ASIO`` with value ``True``.
  * ``CMAKE_INSTALL_PREFIX`` the |hpx| root directory where the future builds of |hpx|
    should be installed.

    .. note::

       |hpx| is a very large software collection, so it is not recommended to use the
       default ``C:\Program Files\hpx``. Many users may prefer to use simpler paths *without*
       whitespace, like ``C:\bin\hpx`` or ``D:\bin\hpx`` etc.

  To insert new env-vars click on "Add Entry" and then insert the name inside
  "Name", select ``PATH`` as Type and put the path-name in the "Path" text field.
  Repeat this for the first three variables.

  This is how variable insertion will look:

  .. _win32_cmake_settings2:

  .. figure:: ../_static/images/cmake_settings2.png

     Example CMake adding entry.

  Alternatively, users could provide ``Boost_LIBRARYDIR`` instead of
  ``Boost_ROOT``; the difference is that ``Boost_LIBRARYDIR`` should point to
  the subdirectory inside Boost root where all the compiled DLLs/LIBs are. For
  example, ``Boost_LIBRARYDIR`` may point to the ``bin.v2`` subdirectory under
  the Boost rootdir. It is important to keep the meanings of these two variables
  separated from each other: ``Boost_DIR`` points to the ROOT folder of the
  Boost library. ``Boost_LIBRARYDIR`` points to the subdir inside the Boost root
  folder where the compiled binaries are.

* Click the 'Configure' button of CMake-GUI. You will be immediately presented with a
  small window where you can select the C++ compiler to be used within Visual
  Studio. This has been tested using the latest v14 (a.k.a C++ 2015) but older
  versions should be sufficient too. Make sure to select the 64Bit compiler.

* After the generate process has finished successfully, click the 'Generate'
  button. Now, CMake will put new VS Solution files into the BUILD folder you
  selected at the beginning.

* Open Visual Studio and load the ``HPX.sln`` from your build folder.

* Go to ``CMakePredefinedTargets`` and build the ``INSTALL`` project:

  .. _win32_vs_targets:

  .. figure:: ../_static/images/vs_targets_install.png

     Visual Studio INSTALL target.

  It will take some time to compile everything, and in the end you should see an
  output similar to this one:

  .. _win32_vs_build_output:

  .. figure:: ../_static/images/vs_build_output.png

     Visual Studio build output.

.. _windows_cuda:

Building with CUDA on Windows (experimental)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

nvcc can't compile the |hpx| headers that use stdexec (the sender/receiver support, and with it
the CUDA executors and the Thrust integration) with MSVC as the host compiler. On Windows, |hpx|
can instead be built with clang as the CUDA compiler. |cmake|_ requires the same clang front end
for all languages, so clang (``clang++``, with its GNU-like command line) compiles the C++ sources
too, using the MSVC ABI and standard library. This requires the Ninja generator: the Visual Studio
generators always compile CUDA sources with nvcc.

.. warning::

   Building |hpx| with CUDA on Windows is experimental. It requires:

   * clang 22.1 or newer (as included with Visual Studio 2026),
   * CUDA 13.4 or newer, with CCCL 3.4 or newer,
   * the standard library and Windows SDK of Visual Studio 2026, as far as the CUDA version
     supports them (the standard library of Visual Studio 2022, MSVC 14.44, doesn't compile with
     clang in CUDA mode),
   * Ninja.

   |cmake|_ checks the versions of clang, CUDA and CCCL.

The toolchain file ``cmake/toolchains/Windows-Clang-CUDA.cmake`` selects the compilers: by default
the newest clang of an LLVM installation or a Visual Studio installation (set ``HPX_CLANG_ROOT`` to
the directory containing ``bin/clang.exe`` to choose another one), and the CUDA toolkit given by
``CUDAToolkit_ROOT`` or the ``CUDA_PATH`` environment variable. Configure and build |hpx| from a
Visual Studio developer command prompt (x64), which provides the standard library and the Windows
SDK:

.. code-block:: bat

   cmake -G Ninja -S hpx -B build ^
       -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/Windows-Clang-CUDA.cmake ^
       -DHPX_WITH_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=89
   cmake --build build

The ``windows-clang-cuda`` preset does the same (``cmake --preset windows-clang-cuda``). Set
``CMAKE_CUDA_ARCHITECTURES`` to the architecture of your GPU (89 in the example above), the default
is 75. The value ``native`` doesn't work with clang on Windows.

When the dependencies come from vcpkg, use vcpkg's toolchain file and let it load the |hpx| one:

.. code-block:: bat

   -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake ^
   -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=%CD%/hpx/cmake/toolchains/Windows-Clang-CUDA.cmake

To build in Visual Studio, open the |hpx| source directory as a folder (*File > Open > Folder*),
which uses ``CMakePresets.json``, and select the ``windows-clang-cuda`` configuration. Local
settings go into a ``CMakeUserPresets.json`` next to it, for example:

.. code-block:: json

   {
       "version": 4,
       "configurePresets": [
           {
               "name": "my-windows-clang-cuda",
               "inherits": "windows-clang-cuda",
               "toolchainFile": "C:/vcpkg/scripts/buildsystems/vcpkg.cmake",
               "cacheVariables": {
                   "VCPKG_CHAINLOAD_TOOLCHAIN_FILE": "${sourceDir}/cmake/toolchains/Windows-Clang-CUDA.cmake",
                   "VCPKG_TARGET_TRIPLET": "x64-windows",
                   "CMAKE_CUDA_ARCHITECTURES": "89"
               }
           }
       ]
   }

Cross-compiling for iOS
-----------------------

|hpx| provides ``cmake/toolchains/iOS.cmake`` for cross-compiling to iOS and the
iOS Simulator on macOS. By default, it targets the ``arm64`` iOS Simulator with
a minimum deployment target of iOS 16.4 (``HPX_IOS_SIMULATOR=ON``). To target a
physical iOS device instead, pass ``-DHPX_IOS_SIMULATOR=OFF``.

.. code-block:: sh

   cmake -B build_ios_sim -G Ninja \
       -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/iOS.cmake \
       -DHPX_WITH_NETWORKING=OFF \
       -DHPX_WITH_EXAMPLES=OFF \
       -DHPX_WITH_TESTS=OFF \
       -DHPX_WITH_MALLOC=system \
       -DHPX_WITH_FETCH_BOOST=ON \
       -DHPX_WITH_FETCH_ASIO=ON \
       -DHPX_WITH_FETCH_HWLOC=ON
   cmake --build build_ios_sim -j8

If you use pre-installed dependencies instead of fetching them, add their
installation prefixes to ``CMAKE_FIND_ROOT_PATH`` so CMake can locate them under
the toolchain's ``ONLY`` root-path search mode.

.. note::

   The iOS Simulator build (``HPX_IOS_SIMULATOR=ON``) has been verified to
   compile, link, and run unit tests (``futures.future`` and
   ``threading.thread``) in the simulator via ``xcrun simctl spawn`` (with
   ``CMAKE_MACOSX_BUNDLE=OFF``). Building for a physical device
   (``HPX_IOS_SIMULATOR=OFF``) has not yet been tested.

To build and run the standalone iOS UIKit demo app in
``examples/ios_hello_world/``, install |hpx| to a prefix and point
``CMAKE_FIND_ROOT_PATH`` to that prefix:

.. code-block:: sh

   cmake --install build_ios_sim --prefix build_ios_sim_install
   cmake -S examples/ios_hello_world -B build_ios_demo -G Ninja \
       -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/iOS.cmake \
       -DCMAKE_FIND_ROOT_PATH=$PWD/build_ios_sim_install
   cmake --build build_ios_demo
   xcrun simctl install booted build_ios_demo/HPXiOSDemo.app
   xcrun simctl launch booted org.stellar-group.hpx.ios-demo
