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

``hpx::process::execute`` starts a program and returns its
``hpx::process::process_handle`` (the process id on POSIX systems). This type
was called ``hpx::process::child`` before; that name is deprecated, but still
available. What it starts and how is given by initializers, for instance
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

``hpx::process::on_host`` runs the program on another host instead, which needs
a POSIX shell. It starts a launcher on this machine: ``hpx::process::ssh`` (the
default), ``hpx::process::srun``, or any other one given with
``hpx::process::launcher_command``. The other initializers describe the program
on that host:

.. code-block:: c++

    using namespace hpx::process;

    process_handle c = execute(on_host("node07", ssh("-p 2222")),
        run_exe("/opt/app/bin/solver"),
        set_args(std::vector<std::string>{"solver", "--steps=10"}),
        set_env(std::vector<std::string>{"APP_LOG=1"}),
        start_in_dir("/scratch/run"), throw_on_error());

The child is the launcher. The standard streams and the exit code are those of
the program, but ending the launcher doesn't always end the program. ``ssh``
never asks for a password, so the host has to accept a key. ``srun`` needs a
host that belongs to the Slurm allocation of this process.

The process component (``hpx::components::process``) uses this module to start
child processes on any locality, with the same initializers. Its function
``hpx::components::process::launch_connecting_locality`` launches a program as a
new locality of the running application, on another host if ``on_host``
precedes the program. Without a launch policy, the function returns once the
new locality has connected, so its id is known then. The ``locality()`` of the
child it returns is a future of that id. It asks the child component for the
id, which doesn't wait for the locality, but the future may still be pending
until that component has answered: ``locality().get()`` or
``locality(hpx::launch::sync)`` waits for it and is the id.

With ``hpx::launch::async`` as its first argument, the function returns as soon
as the process has started, before the locality has connected. The future
``locality()`` returns then becomes ready once the locality has connected, and
fails with ``hpx::error::network_error`` if the process (or the launcher that
started it on another host) ends before. A caller that doesn't want to wait
indefinitely bounds the wait with ``wait_for()`` on that future, and ends the
process with ``terminate()`` if the locality hasn't connected in time.

See the :ref:`API reference <modules_process_local_api>` of this module for more
details.
