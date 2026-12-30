..
    Copyright (c) 2026 The STE||AR Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _building_with_bazel:

=====================================
Building and using |hpx| with Bazel
=====================================

|hpx| provides an experimental Bazel 9+ (Bzlmod) build supporting both
traditional header-based consumption and C++20 modules (``HPX.Core`` and
``HPX.Full``).

.. note::

   The Bazel build is currently tested on Linux and covers ``libs/core``,
   ``libs/full`` (with the TCP parcelport), ``init/``, and ``wrap/``
   (``hpx/hpx_main.hpp``). Optional SDK modules (CUDA/HIP/SYCL, MPI, GASNet,
   LCI, LCW, OpenSHMEM, NCCL, UCX, Likwid, Tracy) and ``components/`` (such as
   ``hpx::cout``, performance counters, and the parcel coalescing plugin) are
   not currently part of the Bazel build.

Using |hpx| from a Bazel project
================================

Add ``hpx`` to your project's ``MODULE.bazel`` (for example via
``git_override`` or ``local_path_override`` until published on the Bazel
Central Registry):

.. code-block:: python

   bazel_dep(name = "hpx", version = "2.1.0")
   bazel_dep(name = "rules_cc", version = "0.2.31")

|hpx| requires C++20 or newer. Because Bazel does not read ``.bazelrc`` files
from external modules, configure your own project's ``.bazelrc`` to enable
C++20 (or newer):

.. code-block:: bash

   build --cxxopt=-std=c++20

Available targets
-----------------

- ``@hpx//:hpx_core``: Local runtime library (``libs/core``).
- ``@hpx//:hpx_core_headers``: Header-only target for ``libs/core``.
- ``@hpx//:hpx_full``: Distributed runtime library (``libs/full``, depends on
  ``@hpx//:hpx_core``).
- ``@hpx//:hpx_full_headers``: Header-only target for ``libs/full``.
- ``@hpx//:hpx_init``: Distributed ``hpx::init`` / ``hpx_main`` entry-point
  support (depends on ``@hpx//:hpx_full``).
- ``@hpx//:hpx_wrap``: "Magic Main" wrapper (``hpx/hpx_main.hpp``, links with
  ``-Wl,-wrap=main`` on Linux; depends on ``@hpx//:hpx_full`` and
  ``@hpx//:hpx_init``).
- ``@hpx//:hpx_core_module`` *(manual)*: C++20 module exporting ``HPX.Core``.
- ``@hpx//:hpx_full_module`` *(manual)*: C++20 module exporting ``HPX.Full``
  (depends on ``@hpx//:hpx_core_module`` and ``@hpx//:hpx_full``).

Example (headers)
-----------------

.. code-block:: python

   load("@rules_cc//cc:cc_binary.bzl", "cc_binary")

   cc_binary(
       name = "my_app",
       srcs = ["main.cpp"],
       deps = [
           "@hpx//:hpx_full",
           "@hpx//:hpx_init",
       ],
   )

Example (C++20 modules and ``import std;``)
-------------------------------------------

To consume ``HPX.Core`` and/or ``HPX.Full`` as C++20 modules, enable Bazel's
C++20 modules support in your ``.bazelrc`` (requires Bazel 9+ and Clang 22+):

.. code-block:: bash

   build --cxxopt=-std=c++20
   build --experimental_cpp_modules
   build --features=-layering_check
   build --features=cpp_modules

By default, ``HPX.Core`` and ``HPX.Full`` include standard library headers
textually in their global module fragment (C++20+). If your project builds
with C++23+ and provides its own ``std`` module target, point ``@hpx`` at it
so ``HPX.Core`` and ``HPX.Full`` compile with ``import std;``:

.. code-block:: bash

   build --cxxopt=-std=c++23
   build --@hpx//:std_module=@my_std_module

Then depend on the module target(s) in your ``BUILD.bazel``:

.. code-block:: python

   load("@rules_cc//cc:cc_binary.bzl", "cc_binary")

   cc_binary(
       name = "my_module_app",
       srcs = ["main.cpp"],
       deps = [
           "@hpx//:hpx_core_module",
           "@hpx//:hpx_full_module",
           "@hpx//:hpx_init",
           "@my_std_module",
       ],
   )

Configuration flags
-------------------

- ``--@hpx//:std_module=<target>``: Provide a ``std`` C++23 module target to
  enable ``HPX_HAVE_CXX_MODULE_STD`` (``import std;``). Defaults to an empty
  target (textual standard headers).
- ``--@hpx//:hwloc=<target>``: Override the ``hwloc`` dependency. Defaults to
  the hermetic source-built ``@hwloc`` target defined in
  ``bazel/third_party/hwloc.bzl``.
- ``--@hpx//:with_distributed_runtime=false``: Disable distributed runtime
  defines (matching ``-DHPX_WITH_DISTRIBUTED_RUNTIME=OFF`` in CMake) for
  local-only builds.
- ``--@hpx//:datapar_backend=<auto|std_experimental_simd|emulate|none>``:
  Select the data-parallel (SIMD) algorithm backend (matching CMake's
  ``HPX_WITH_DATAPAR_BACKEND``). Defaults to ``auto``, which enables
  ``STD_EXPERIMENTAL_SIMD`` on ``libstdc++`` whenever ``<experimental/simd>``
  is available (excluding RISC-V and Clang with ``libstdc++`` 12 and AVX-512)
  and falls back to ``none`` otherwise.

Building and testing |hpx| with Bazel
=====================================

Header-based tests:

.. code-block:: bash

   bazel test --test_output=errors \
       //tests/bazel:header_local_runtime_test \
       //tests/bazel:header_full_runtime_test

C++20 module tests (requires Clang 22+):

.. code-block:: bash

   CC=clang bazel test --config=cxx_modules --test_output=errors \
       //tests/bazel:module_local_runtime_test \
       //tests/bazel:module_full_runtime_test

Maintaining the Bazel build files
=================================

Architecture overview
---------------------

- ``MODULE.bazel``: Bazel 9+ Bzlmod dependencies (``asio``, ``stdexec``,
  ``boost.*``, ``rules_cc``, ``platforms``, ``bazel_skylib``) and the hermetic
  ``hwloc`` module extension (``bazel/third_party/hwloc.bzl``). Also serves as
  the single source of truth for Bazel's ``HPX_VERSION_{MAJOR,MINOR,SUBMINOR}``
  via ``module_version()``.
- ``BUILD.bazel``: Core targets (``//:hpx_core_headers``, ``//:hpx_core``,
  ``//:hpx_core_module``), full distributed targets (``//:hpx_full_headers``,
  ``//:hpx_full``, ``//:hpx_init``, ``//:hpx_full_module``), and configuration
  flags (``//:std_module``, ``//:hwloc``, ``//:with_distributed_runtime``).
- ``bazel/codegen.bzl``: Pure-Starlark rules (``hpx_generated_files``,
  ``hpx_full_generated_files``) expanding |hpx|'s existing ``.in`` templates
  via ``ctx.actions.expand_template`` and writing per-module
  ``config/defines.hpp`` files via ``ctx.actions.write``. Mirrors CMake's
  ``configure_file(... @ONLY)`` steps.
- ``bazel/standard_headers.bzl``: Module extension that reads
  ``cmake/standard_headers.inc`` directly into ``@hpx_std_headers//:defs.bzl``.
- ``bazel/default_defines.bzl``: Hand-maintained Linux default ``HPX_HAVE_*``
  defines matching CMake defaults (verified against a real CMake configure via
  ``tools/sync_bazel.py --check-cmake-defines <cmake-build-dir>``).
- ``bazel/core_modules.bzl`` and ``bazel/full_modules.bzl``: Declarative
  module metadata generated from ``libs/{core,full}/*/CMakeLists.txt`` by
  ``tools/sync_bazel.py``.

What does not need manual edits
-------------------------------

- Adding, removing, or renaming ``.cpp`` source files under
  ``libs/core/<mod>/src/``, ``libs/full/<mod>/src/``, or ``init/src/`` (unless
  gated on an optional SDK or compression library).
- Adding, removing, or renaming ``.hpp``/``.h`` headers under
  ``libs/core/<mod>/include/``, ``libs/full/<mod>/include/``, or
  ``init/include/`` (``detail/`` headers are automatically skipped and
  ``hpx/<mod>/macros.hpp`` is auto-detected).
- Editing ``cmake/standard_headers.inc`` (read directly by
  ``bazel/standard_headers.bzl``).
- Editing existing ``.in`` templates without adding new ``@VAR@`` placeholders
  (``//tests/bazel:generated_templates_test`` fails if an unexpanded
  placeholder is left behind).

Step-by-step update procedures
------------------------------

1. **Sync CMake module metadata**:

   Whenever ``libs/{core,full}/*/CMakeLists.txt`` changes
   (``ADD_TO_GLOBAL_HEADER``, ``EXCLUDE_FROM_GLOBAL_HEADER``,
   ``MACRO_HEADERS``, ``GLOBAL_HEADER_GEN``, ``GLOBAL_HEADER_MODULE_GEN``,
   or new/removed modules), run:

   .. code-block:: bash

      python3 tools/sync_bazel.py
      python3 tools/sync_bazel.py --check

   If a new optional-SDK module was added under ``libs/core/`` or
   ``libs/full/`` (e.g. a new GPU or parcelport backend), add its directory
   name to ``OPTIONAL_SDK_MODULES`` or ``OPTIONAL_FULL_SDK_MODULES`` in
   ``tools/sync_bazel.py`` before running the sync.

2. **Update default defines or excluded sources** (``bazel/default_defines.bzl``
   and ``BUILD.bazel``):

   - *Default ``HPX_HAVE_*`` defines*: Edit ``CORE_DEFAULT_DEFINES``,
     ``DISTRIBUTED_DEFAULT_DEFINES``, or ``MODULE_DEFAULT_DEFINES`` in
     ``bazel/default_defines.bzl``. To verify against a configured CMake build
     directory, run:

     .. code-block:: bash

        python3 tools/sync_bazel.py --check-cmake-defines <cmake-build-dir>

   - *New optional ``.cpp`` source* (e.g. requiring zlib/bzip2 or an optional
     SDK): Add its path to ``exclude`` in ``_CORE_SRCS`` or ``_FULL_SRCS`` in
     ``BUILD.bazel``.

3. **Update configured header templates** (``bazel/codegen.bzl``):

   Only needed when |hpx| adds a new ``.in`` template, adds a new ``@VAR@``
   placeholder to an existing ``.in`` template, or changes release date/tag:

   - Add any new ``.in`` file as an ``attr.label(allow_single_file = True)``
     on ``hpx_generated_files`` or ``hpx_full_generated_files`` and expand it
     with ``_expand(...)``.
   - Add any new ``@VAR@`` key to the corresponding ``substitutions`` dict.
   - For release bumps, update ``version`` in ``MODULE.bazel`` (picked up
     automatically via ``module_version()``) and ``_VERSION_DATE`` /
     ``_VERSION_TAG`` in ``bazel/codegen.bzl``.

4. **Update external dependencies** (``MODULE.bazel`` and ``BUILD.bazel``):

   - Prefer Bazel Central Registry (BCR) modules (``bazel_dep(...)`` in
     ``MODULE.bazel`` and add the target to ``_BOOST_DEPS`` or ``deps`` in
     ``BUILD.bazel``).
   - For non-BCR dependencies (such as ``hwloc``), add or update a repository
     rule / module extension under ``bazel/third_party/``.

Verification
------------

Run all applicable checks after updating Bazel files:

.. code-block:: bash

   # 1. Metadata sync check
   python3 tools/sync_bazel.py --check

   # 2. Header builds and runtime tests
   bazel test --test_output=errors \
       //tests/bazel:header_local_runtime_test \
       //tests/bazel:header_full_runtime_test

   # 3. C++20 module (HPX.Core & HPX.Full) builds and tests (Clang 22+)
   CC=clang bazel test --config=cxx_modules --test_output=errors \
       //tests/bazel:module_local_runtime_test \
       //tests/bazel:module_full_runtime_test

   # 4. C++23 `import std;` mode (when testing with a `std` module target)
   CC=clang bazel test --config=cxx_modules --config=cxx23 \
       --@hpx//:std_module=<std_module_target> \
       //tests/bazel:module_local_runtime_test \
       //tests/bazel:module_full_runtime_test

Conventions
-----------

- Every new file must include the BSL-1.0 SPDX license header required by
  ``REUSE.toml``.
- Keep ``//:hpx_core_module`` and ``//:hpx_full_module`` tagged ``manual`` so
  plain ``bazel build //...`` works without ``--experimental_cpp_modules``.
- Do not reference external/downstream repositories in comments or code.
