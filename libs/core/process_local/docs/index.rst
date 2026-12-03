..
    Copyright (c) 2026 TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_process_local:

=============
process_local
=============

This module starts and controls child processes on the local machine, on
Windows and on POSIX systems alike. It needs neither the |hpx| runtime nor the
distributed runtime.

``hpx::process::execute`` starts a program and returns a ``hpx::process::child``.
What it starts and how is given by initializers, for instance
``hpx::process::run_exe`` (the program), ``hpx::process::set_args`` (its
command line), ``hpx::process::set_env`` (its environment),
``hpx::process::start_in_dir`` (its working directory) and
``hpx::process::throw_on_error`` (throw if it can't be started). A pipe
(``hpx::process::create_pipe``) can be connected to the standard streams of
the child. ``hpx::process::wait_for_exit`` waits for a child to exit and returns
its exit code, ``hpx::process::terminate`` ends it. ``hpx::process::search_path``
finds a program in the ``PATH``, ``hpx::process::shell_path`` returns the path
of the shell.

The process component (``hpx::components::process``) uses this module to start
child processes on any locality, with the same initializers.

See the :ref:`API reference <modules_process_local_api>` of this module for more
details.
