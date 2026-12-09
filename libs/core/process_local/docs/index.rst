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
the child, and ``hpx::process::read_pipe`` reads from it, waiting at most a
given time for something to come. ``hpx::process::wait_for_exit`` waits for a
child to exit and returns its exit code, ``hpx::process::terminate`` ends it.
``hpx::process::search_path`` finds a program in the ``PATH`` as ``execvp``
does, and ``hpx::process::run_exe_from_path`` runs a program found as the
system finds one given by name. ``hpx::process::shell_path`` returns the path
of the shell.

A child started with ``hpx::process::start_in_group`` runs in a
``hpx::process::process_group`` (a process group of its own on POSIX systems,
a job object on Windows), together with everything it starts, so that all of
it can be stopped at once. ``hpx::process::time_limit`` stops such a group
once it has run longer than its limit, as the ``timeout`` command does. On
POSIX systems the group gets ``SIGTERM`` at the limit and ``SIGKILL`` after a
grace period; on Windows the job object is terminated at the limit, which ends
all of it at once. ``hpx::process::wait_until_exited`` waits for a child
without collecting it, so that its group can still be stopped safely until
``hpx::process::wait_for_exit`` collects it.

The process component (``hpx::components::process``) uses this module to start
child processes on any locality, with the same initializers.

See the :ref:`API reference <modules_process_local_api>` of this module for more
details.
