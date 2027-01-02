..
    Copyright (c) 2019 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _module_structure:

================
Module structure
================

This section explains the structure of an |hpx| module.

The tool `create_module_skeleton.py
<https://github.com/TheHPXProject/hpx/blob/master/libs/create_module_skeleton.py>`_
can be used to generate a basic skeleton. Run the tool in the ``libs``
subdirectory with the library that the module belongs to (``core`` or ``full``)
and the name of the module as arguments:

.. code-block:: shell-session

    $ cd libs
    $ ./create_module_skeleton.py <core|full> <module_name>

This creates a skeleton with the necessary files for an |hpx| module, and adds the
module to the files ``CMakeLists.txt`` and ``modules.rst`` of the library. The tool
generates these two files, so they should not be edited. After a module was
renamed or removed, ``./create_module_skeleton.py <core|full> --recreate-index``
recreates them. The tool will not create any actual source files. The structure of
the skeleton is as follows:

* ``<lib_name>/``

  * ``README.rst``
  * ``CMakeLists.txt``
  * ``cmake``
  * ``docs/``

    * ``index.rst``

  * ``examples/``

    * ``CMakeLists.txt``

  * ``include/``

    * ``hpx/``

      * ``<lib_name>``

  * ``src/``

    * ``CMakeLists.txt``

  * ``tests/``

    * ``CMakeLists.txt``
    * ``unit/``

      * ``CMakeLists.txt``

    * ``regressions/``

      * ``CMakeLists.txt``

    * ``performance/``

      * ``CMakeLists.txt``

A ``README.rst`` should be always included which explains the basic purpose of
the library and a link to the generated documentation.

A main ``CMakeLists.txt`` is created in the root directory of the module. By
default it contains a call to ``add_hpx_module`` which takes care of most of the
boilerplate required for a module. You only need to fill in the source and
header files in most cases.

``add_hpx_module`` requires a module name. Optional flags are:

Optional single-value arguments are:

* ``INSTALL_BINARIES``: Install the resulting library.

Optional multi-value arguments-are:

* ``SOURCES``: List of source files.
* ``HEADERS``: List of header files.
* ``COMPAT_HEADERS``: List of compatibility header files.
* ``DEPENDENCIES``: Libraries that this module depends on, such as other modules.
* ``CMAKE_SUBDIRS``: List of subdirectories to add to the module.
* ``MACRO_HEADERS``: List of header files that define macros, see
  :ref:`cxx_modules_headers`.
* ``THIRD_PARTY_HEADERS``: List of headers of other libraries that the header
  files of the module include, see :ref:`cxx_modules_headers`.

The ``include`` directory should contain only headers that other libraries need.
For each of those headers, an automatic header test to check for self
containment will be generated. Private headers should be placed under the
``src`` directory. This allows for clear separation. The ``cmake`` subdirectory
may include additional |cmake|_ scripts needed to generate the respective build
configurations.

Compatibility headers (forwarding headers for headers whose location is changed
when creating a module, if moving them from the main library) should be placed
in an ``include_compatibility`` directory. This directory is not created by
default.

Documentation is placed in the ``docs`` folder. A empty skeleton for the index
is created, which is picked up by the main build system and will be part of the
generated documentation. Each header inside the ``include`` directory will
automatically be processed by Doxygen and included into the documentation.

Tests are placed in suitable subdirectories of ``tests``.

When in doubt, consult existing modules for examples on how to structure the
module.

.. _cxx_modules_headers:

Support for C++20 modules
=========================

If |hpx| is built with ``HPX_WITH_CXX_MODULES=ON``, the headers of all modules
that set ``GLOBAL_HEADER_MODULE_GEN ON`` become part of the C++ modules
``HPX.Core`` and ``HPX.Full``. This includes :ref:`external modules
<external_modules>`. The headers need some preparation:

* Mark what should be visible outside of the module with
  ``HPX_CXX_CORE_EXPORT`` (in ``libs/core``) or ``HPX_CXX_EXPORT`` (in
  ``libs/full``).
* Wrap the ``#include`` of standard headers in ``#if
  defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)``, except for those that define macros.
  |cmake|_ finds these headers and adds them to the generated file
  ``hpx/config/std_headers.hpp``.
* List the headers of other libraries as ``THIRD_PARTY_HEADERS`` of
  ``add_hpx_module``, for instance ``THIRD_PARTY_HEADERS my_library.h``. They are
  added to the generated file ``hpx/config/third_party_headers.hpp``.
* C++ modules don't export macros. List the header files that define them as
  ``MACRO_HEADERS``, in addition to ``HEADERS``.

.. _external_modules:

Modules in other repositories
=============================

Modules don't have to be part of the |hpx| repository. |hpx| builds the modules
of all repositories listed in the |cmake|_ option
:option:`HPX_WITH_EXTERNAL_MODULES` as if they were its own:

.. code-block:: shell-session

    $ cmake -DHPX_WITH_EXTERNAL_MODULES="/path/to/modules;https://example.org/more.git#v1.0" ...

An entry is a directory, or the URL of a git repository. The URL can be followed
by ``#`` and a tag or a commit. Without it, |hpx| uses the latest commit of the
repository's default branch, and looks for a newer one each time |cmake|_ runs.
This needs the network, unless ``FETCHCONTENT_UPDATES_DISCONNECTED=ON`` is set.
Use a tag or a commit if a build has to be reproducible.

The modules become part of the |hpx| libraries: applications include their
headers (``hpx/modules/<module>.hpp``) and link to ``HPX::hpx`` as usual, also
with an installed |hpx|. This way a repository can also contain a parcelport.

Such a repository has the same structure as |hpx|:

* ``hpx_external_modules.cmake``
* ``cmake/`` (optional)
* ``libs/core/<module>/`` (for modules of the core library)
* ``libs/full/<module>/`` (for modules of the full library)

A repository can have modules for only one of the two libraries. The modules are
written like those of |hpx| and use ``add_hpx_module``. |hpx| adds them after its
own modules. They can depend on modules of |hpx|, but not the other way around.

The tool `create_external_module_skeleton.py
<https://github.com/TheHPXProject/hpx/blob/master/libs/create_external_module_skeleton.py>`_
generates the skeleton of a module in such a repository:

.. code-block:: shell-session

    $ libs/create_external_module_skeleton.py <repository> <core|full> <module>

It creates the repository if needed, and adds the module to
``hpx_external_modules.cmake``. The skeleton of the module is the same as for the
modules of |hpx|. Use ``--copyright`` to set the copyright holder.

For a new repository, the tool also creates a ``CMakeLists.txt``. It fetches |hpx|
and builds it with the modules of the repository, so that they can be developed
and tested without any other preparation:

.. code-block:: shell-session

    $ cmake -S <repository> -B build -DHPX_WITH_TESTS=ON -DHPX_WITH_TESTS_HEADERS=ON
    $ cmake --build build --target check

The target ``check`` builds and runs the tests of these modules only. The file
contains the commit of |hpx| to use, ``-DHPX_COMMIT=<commit>`` selects another one,
and ``-DFETCHCONTENT_SOURCE_DIR_HPX=<directory>`` uses existing sources. |hpx|
ignores this file if the repository is listed in ``HPX_WITH_EXTERNAL_MODULES``.

The tool also creates a GitHub workflow, ``.github/workflows/tests.yml``, which
does the same for each pull request. Every night, it tests the modules with the
current ``master`` branch of |hpx|.

The file ``hpx_external_modules.cmake`` lists the modules, and defines their
options:

.. code-block:: cmake

    hpx_add_external_modules(
      my_modules
      MINIMUM_HPX_VERSION 2.1.0
      CORE my_module
      FULL parcelport_my_network
      PACKAGE_INCLUDES HPX_SetupMyModule
    )

    hpx_option(HPX_WITH_PARCELPORT_MY_NETWORK BOOL "Enable my parcelport." OFF)
    if(HPX_WITH_PARCELPORT_MY_NETWORK)
      hpx_add_config_define(HPX_HAVE_PARCELPORT_MY_NETWORK)
    endif()

* ``MINIMUM_HPX_VERSION``: The oldest version of |hpx| that the modules work with.
* ``CORE``, ``FULL``: The modules in ``libs/core`` and ``libs/full``. Leave out the
  one that the repository has no modules for. The modules in ``libs/full`` are left
  out if |hpx| is built with ``HPX_WITH_DISTRIBUTED_RUNTIME=OFF``.
* ``PACKAGE_INCLUDES``: Files in the directory ``cmake`` (without the extension
  ``.cmake``) that ``find_package(HPX)`` includes as well.

The directory ``cmake`` is added to the module path of |cmake|_ and is installed
together with the |cmake|_ files of |hpx|. Its files, like the modules, need names
that |hpx| doesn't use.

A parcelport has to add itself to ``HPX_STATIC_PARCELPORT_PLUGINS`` in the
``CMakeLists.txt`` of its module, as the parcelports of |hpx| do, and needs a
priority that no other parcelport has. |hpx| reports an error if
``hpx_external_modules.cmake`` changes that list, as this is too early.

There are some limitations:

* The documentation of |hpx| doesn't include the one of external modules.
* Building the tests of |hpx| with an installed |hpx| leaves out those of external
  modules.
* Modules use interfaces of |hpx| that can change at any time. Between two
  releases the version of |hpx| stays the same, so ``MINIMUM_HPX_VERSION`` can't
  detect this. Test the modules with a fixed commit of |hpx|.

The directory ``tests/unit/build/external_modules/repository`` contains a small
example.

Finding circular dependencies
=============================

Our CI will perform a check to see if there are circular dependencies between
modules. In cases where it's not clear what is causing the circular dependency,
running the |cppdependencies|_ tool manually can be helpful. It can give you
detailed information on exactly which files are causing the circular dependency.
If you do not have the ``cpp-dependencies`` tool already installed, one way of
obtaining it is by using our docker image. This way you will have exactly the
same environment as on the CI. See :ref:`using_docker` for details on how to use
the docker image.

To produce the graph produced by CI run the following command (``HPX_SOURCE`` is
assumed to hold the path to the |hpx| source directory):

.. code-block:: shell-session

   $ cpp-dependencies --dir $HPX_SOURCE/libs --graph-cycles circular_dependencies.dot

This will produce a ``dot`` file in the current directory. You can inspect this
manually with a text editor. You can also convert this to an image if you have
``graphviz`` installed:

.. code-block:: shell-session

   $ dot circular_dependencies.dot -Tsvg -o circular_dependencies.svg

This produces an ``svg`` file in the current directory which shows the circular
dependencies. Note that if there are no cycles the image will be empty.

You can use ``cpp-dependencies`` to print the include paths between two modules.

.. code-block:: shell-session

   $ cpp-dependencies --dir $HPX_SOURCE/libs --shortest <from> <to>

prints all possible paths from the module ``<from>`` to the module ``<to>``. For
example, as most modules depend on ``config``, the following should give you a
long list of paths from ``algorithms`` to ``config``:

.. code-block:: shell-session

   $ cpp-dependencies --dir $HPX_SOURCE/libs --shortest algorithms config

The following should report that it can't find a path between the two modules:

.. code-block:: shell-session

   $ cpp-dependencies --dir $HPX_SOURCE/libs --shortest config algorithms
