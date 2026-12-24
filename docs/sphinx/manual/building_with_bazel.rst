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

   The Bazel build currently covers ``libs/core``, ``libs/full`` (with the TCP
   parcelport), and ``init/``. Optional SDK modules (CUDA/HIP/SYCL, MPI,
   GASNet, LCI, LCW, OpenSHMEM, NCCL, UCX, Likwid, Tracy), ``components/``
   (such as ``hpx::cout``, performance counters, and the parcel coalescing
   plugin), and ``wrap/`` (``hpx/hpx_main.hpp``) are not currently part of the
   Bazel build.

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

   build --cxxopt=-std=c++20       # Linux / macOS
   # build --cxxopt=/std:c++20     # Windows

Available targets
-----------------

- ``@hpx//:hpx_core``: Local runtime library (``libs/core``).
- ``@hpx//:hpx_core_headers``: Header-only target for ``libs/core``.
- ``@hpx//:hpx_full``: Distributed runtime library (``libs/full``, depends on
  ``@hpx//:hpx_core``).
- ``@hpx//:hpx_full_headers``: Header-only target for ``libs/full``.
- ``@hpx//:hpx_init``: Distributed ``hpx::init`` / ``hpx_main`` entry-point
  support (depends on ``@hpx//:hpx_full``).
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

Regular additions, removals, or renames of ``.cpp`` source files and public
``.hpp``/``.h`` headers under ``libs/core/``, ``libs/full/``, and ``init/``
are picked up automatically via ``glob`` and do not require Bazel edits.

For metadata that mirrors CMake, run the sync script after CMake changes:

.. code-block:: bash

   python3 tools/sync_bazel.py
   python3 tools/sync_bazel.py --check

``tools/sync_bazel.py`` regenerates and drift-checks:

- ``bazel/core_modules.bzl`` (from ``libs/core/*/CMakeLists.txt``)
- ``bazel/full_modules.bzl`` (from ``libs/full/*/CMakeLists.txt``)
- ``bazel/standard_headers.bzl`` (from ``cmake/standard_headers.inc``)
- ``bazel/default_defines.bzl`` (from ``CMakeLists.txt`` and module
  ``CMakeLists.txt``)

Manual edits are only needed when:

- Adding a new relevant default-on root CMake option (add it to
  ``_TRACKED_ROOT_CORE_OPTIONS``, ``_TRACKED_ROOT_PLATFORM_CORE_OPTIONS``, or
  ``_TRACKED_ROOT_DISTRIBUTED_OPTIONS`` in ``tools/sync_bazel.py`` and re-run
  it).
- Adding a new ``.in`` configured header template or a new ``@VAR@``
  placeholder (update ``bazel/codegen.bzl``).
- Adding a new optional-SDK module or feature-gated header/source (update
  ``tools/sync_bazel.py`` or ``exclude`` in ``BUILD.bazel``).
- Bumping |hpx|'s release version (update ``version`` in ``MODULE.bazel`` and
  ``_VERSION_DATE``/``_VERSION_TAG`` in ``bazel/codegen.bzl``).
- Adding a new external dependency (update ``MODULE.bazel`` and
  ``BUILD.bazel``).
