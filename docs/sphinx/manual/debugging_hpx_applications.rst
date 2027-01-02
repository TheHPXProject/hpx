..
    Copyright (C) 2018 Mikael Simberg
    Copyright (C) 2026 Hartmut Kaiser

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

============================
Debugging |hpx| applications
============================

Using a debugger with |hpx| applications
========================================

Using a debugger such as ``gdb`` with |hpx| applications is no problem. However,
there are some things to keep in mind to make the experience somewhat more
productive.

Call stacks in |hpx| can often be quite unwieldy as the library is heavily
templated and the call stacks can be very deep. For this reason it is sometimes
a good idea compile |hpx| in ``RelWithDebInfo`` mode, which applies some
optimizations but keeps debugging symbols. This can often compress call stacks
significantly. On the other hand, stepping through the code can also be more
difficult because of statements being reordered and variables being optimized
away. Also, note that because |hpx| implements user-space threads and context
switching, a debugger only shows the call stacks of the threads that run at
the moment; see :ref:`debugging_hpx_threads` for the others.

|hpx| launches not only worker threads but also a few helper threads. The first
thread is the main thread, which typically does no work in an |hpx| application,
except at startup and shutdown. If using the default settings, |hpx| will spawn
six additional threads (used for service thread pools). The first worker thread
is usually the eighth thread, and most user codes will be run on these worker
threads. The last thread is a helper thread used for |hpx| shutdown.

Finally, since |hpx| is a multi-threaded runtime, the following ``gdb`` options
can be helpful:

.. code-block:: text

   set pagination off
   set non-stop on

Non-stop mode allows users to have a single thread stop on a breakpoint without
stopping all other threads as well.

.. _debugging_hpx_threads:

Inspecting |hpx| threads with ``gdb``
=====================================

A debugger only knows the operating system threads of a process. The |hpx|
threads that are suspended at the moment (waiting for a future, a lock or a
condition variable) or that wait in the queues of the schedulers are not among
them, and ``thread apply all bt`` doesn't show their call stacks. In a hung
|hpx| application all operating system threads often just sit in the
scheduling loops of their thread pools, while the threads that matter are
suspended |hpx| threads.

The file ``tools/gdb/hpx.py`` in the |hpx| source tree adds ``gdb`` commands
for the |hpx| threads of an application. Load it at the ``gdb`` prompt, or add
the line to ``~/.gdbinit``:

.. code-block:: text

   source <hpx source directory>/tools/gdb/hpx.py

The commands are:

``hpx list threads [text]``
   One line per |hpx| thread: its id, thread pool, state, restart state,
   priority, parent thread, description (what it runs) and what it waits for.
   With ``text``, only the lines that contain it.

``hpx thread info <id>``
   All data of one |hpx| thread.

``hpx bt <id> [n]``
   The call stack (``n`` frames, 40 by default) of the |hpx| thread ``<id>``.

``hpx bt all [state] [n]``
   The call stacks of all |hpx| threads that have one, or only of those in
   ``state`` (for instance ``suspended`` or ``pending``).

``hpx thread <id>``, ``hpx thread restore``
   Show the call stack of the |hpx| thread ``<id>`` in the selected operating
   system thread, from frame ``#1`` on (frame ``#0`` stays the operating system
   thread's own frame), so that ``frame``, ``up``, ``down`` and
   ``info locals`` work on it. ``hpx thread restore`` shows the operating
   system thread's own call stack again, continuing the application does that
   as well.

The id of an |hpx| thread is the address of its thread data (what
``hpx::threads::get_self_id_data()`` returns in the thread). An ``<id>`` is a
number or a variable that holds it: a variable of the program, a member of one
(``a.b``, ``p->b``) or a convenience variable (``$t``). Other expressions are
refused, so that no code of the program runs.

The commands don't call any function of the application and don't change its
registers. They work on running applications, on applications that hang while
holding locks, and on core files (see :ref:`debugging_core`). They need the
debugging information of |hpx| (a ``Debug`` or ``RelWithDebInfo`` build). The
call stacks of suspended threads are supported with |hpx|'s own context
switching on x86-64 Linux and with Boost.Context
(:option:`HPX_WITH_GENERIC_CONTEXT_COROUTINES:BOOL`, used on AArch64 for
instance).

On a running application, all its threads have to be stopped while the
``hpx`` commands run, as in ``gdb``'s default all-stop mode. In non-stop mode
(see above), stop them with ``interrupt -a`` first: otherwise an |hpx| thread
can resume while a command reads its state and its call stack, and the command
shows a stale or inconsistent call stack. ``set non-stop off`` has to be given
before the application is started or attached to.

For example, an application that hangs in the destructor of an executor
(output shortened):

.. code-block:: text

   (gdb) hpx list threads
   thread             pool       state       restart   priority parent             description / waits on
   0x7f9fd001fc00     default    pending     signaled  normal   0x0                hpx_main / suspending_fork_join_executor::stop_workers
   0x7f9fd8020b60     default    pending     signaled  low      0x7f9fd001fc00     suspending_fork_join_executor: thread (0) / <unknown>
   2 HPX threads
   (gdb) hpx bt all 6
   == HPX thread 0x7f9fd001fc00 (default, pending), hpx_main / suspending_fork_join_executor::stop_workers
   #1  ... in hpx::threads::coroutines::detail::lx::swap_context (from=..., to=...) at .../context_linux_x86.hpp:614
   #2  ... in hpx::threads::coroutines::detail::context_base<...>::do_yield (this=...) at .../context_base.hpp:394
   ...
   #6  ... in hpx::threads::execution_agent::do_yield (this=..., desc=... "suspending_fork_join_executor::stop_workers", ...)
   == HPX thread 0x7f9fd8020b60 (default, pending), suspending_fork_join_executor: thread (0) / <unknown>
   HPX thread 0x7f9fd8020b60 has not run yet: it has no stack to show

``hpx_main`` waits in a loop that yields (it is pending again and again) for
the executor's worker thread, which has a lower priority and has never run.

Some things to keep in mind:

* An |hpx| thread in the state ``active`` runs on an operating system thread
  at the moment. Its saved registers are out of date, its call stack is that of
  an operating system thread (``info threads``, ``thread apply all bt``). A
  thread that waits in a loop that yields is active or pending most of the
  time.
* A thread that has not run yet has no call stack. The data of a terminated
  thread may already belong to a new thread.
* To attach to an application that runs in a container, use the ``gdb`` of the
  host and ``set sysroot /proc/<pid>/root`` before ``attach <pid>``.

``tools/gdb/README.md`` describes how the commands find the threads and their
call stacks, and has more notes on debugging hangs, for instance on adding
diagnostics that don't make a hang that depends on timing go away.

Using sanitizers with |hpx| applications
========================================

.. warning::

   Not all parts of |hpx| are sanitizer clean. This means that users may end up
   with false positives from |hpx| itself when using sanitizers for their
   applications.

To use sanitizers with |hpx|, turn on ``HPX_WITH_SANITIZERS`` and turn
off ``HPX_WITH_STACKOVERFLOW_DETECTION`` during |cmake|_ configuration. It's
recommended to also build |boost| with the same sanitizers that will be
used for |hpx|. The appropriate sanitizers can then be enabled using |cmake| by
appending ``-fsanitize=address -fno-omit-frame-pointer`` to ``CMAKE_CXX_FLAGS``
and ``-fsanitize=address`` to ``CMAKE_EXE_LINKER_FLAGS``. Replace ``address``
with the sanitizer that you want to use.

|hpx| threads run on their own stacks, and a worker thread switches between
them. For ThreadSanitizer (``-fsanitize=thread``), |hpx| tells the sanitizer
about each switch: every |hpx| thread runs on its own ThreadSanitizer fiber, and
a recycled thread gets a new one. Races are then reported with the stacks of
the |hpx| threads involved, also when a suspended thread resumes on another
worker thread. This needs LLVM/clang 9 or GCC 10 or newer, i.e. the fiber
annotations of ``<sanitizer/tsan_interface.h>``; the build defines
``HPX_HAVE_THREAD_SANITIZER`` when they are available. ThreadSanitizer is not
supported on Windows, the Windows fiber backend of |hpx| is not annotated.

Configure a ThreadSanitizer build of |hpx| like this::

    cmake . -Bbuild -GNinja \
        -DCMAKE_BUILD_TYPE=Debug \
        -DHPX_WITH_MALLOC=system \
        -DHPX_WITH_SANITIZERS=On \
        -DHPX_WITH_STACKOVERFLOW_DETECTION=Off \
        -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" \
        -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=thread"

``-fsanitize=thread`` is needed for every link step, since the runtime is linked
into the test and application executables. Applications that are built against
this |hpx| have to use the same flags.

Stack sizes
    ThreadSanitizer keeps a shadow stack and per-fiber state for every frame
    of every stack, so it needs considerably more stack per |hpx| thread.
    Sanitizer builds therefore get a default small stack size of 256 kB and a
    default medium stack size of 1 MB instead of the 64 kB and 128 kB of a
    native build. That happens when ``HPX_HAVE_THREAD_SANITIZER`` or
    ``HPX_HAVE_ADDRESS_SANITIZER`` is defined, which
    ``HPX_WITH_SANITIZERS=On`` arranges for, and it also happens when the
    compiler reports the sanitizer through ``__has_feature``, i.e. for clang 9
    and newer and for GCC 14 and newer. With an older GCC, enable the
    sanitizers through ``HPX_WITH_SANITIZERS=On``: with only
    ``-fsanitize=thread`` on the command line the stack sizes stay at their
    native defaults. If your application uses more stack than that, raise it
    with ``--hpx:ini=hpx.stacks.small_size=<size in bytes>`` rather than by
    changing the build, so that the same binary keeps working. Stack overflow
    detection has to stay off (``HPX_WITH_STACKOVERFLOW_DETECTION=Off``), as
    for the other sanitizers.

Suppressions
    ``tools/tsan.supp`` is where the suppressions of third-party code belong,
    like ``tools/asan.supp`` and ``tools/ubsan.supp``. It has no entries at
    the moment, because nothing that a ThreadSanitizer run of |hpx| reports
    comes from third-party code. Pass it to ThreadSanitizer with::

        export TSAN_OPTIONS=suppressions=$PWD/tools/tsan.supp:halt_on_error=1

    Add your own suppressions to a copy of that file, with the reason for each
    entry, and keep the reports of |hpx| itself visible: they are what this
    build finds.

Limitations
    - A switch between fibers adds a happens-before edge between the two |hpx|
      threads involved. That matches what happens on one worker thread, where
      the scheduler and the |hpx| threads run strictly one after the other, so
      the scheduler data handed over across a switch is not reported. The price
      is that a race between two |hpx| threads that only ever run one after the
      other on the same worker thread is not reported either; races between
      |hpx| threads on different worker threads are.
    - ThreadSanitizer does not model ``std::atomic_thread_fence``. Code that
      synchronizes with a standalone fence instead of an acquire or release
      operation is reported as racing, and GCC warns about each fence with
      ``-Wtsan``. |hpx| routes its own fences through
      ``hpx::atomic_thread_fence``, which is the one place where that warning
      is suppressed, and prefers ordered atomic operations where they are
      enough.
    - The node pool of ``hpx::lockfree::queue`` recycles its nodes: the first
      word of a node is the atomic ``next`` pointer while the node is in the
      queue and the plain link of a free-list node while it is back in the
      pool (``freelist_stack.hpp``, ``tagged_ptr_ptrcompression.hpp``). The
      tag in that word keeps the algorithm correct, but ThreadSanitizer cannot
      derive a happens-before edge for those plain accesses, so it reports
      them (``queue.hpp``, ``tagged_ptr_ptrcompression.hpp``). The reports on
      the state of a coroutine in ``context_base.hpp`` come from the same
      hand-over, which goes through those queues: a suspended |hpx| thread is
      resumed from the queue by another worker thread. A program that starts
      the |hpx| runtime therefore still gets reports from |hpx| itself. The
      tests of the |hpx| threads print them and are not gated on them, while
      the coroutine tests and the negative test run clean; see
      `#8499 <https://github.com/TheHPXProject/hpx/issues/8499>`_ for the
      state of that work.

Fuzzing the serialization library
=================================

``HPX_WITH_FUZZING`` builds the libFuzzer targets (Clang only). Each target
reads arbitrary bytes the way |hpx| reads a message from another locality, so
combine it with AddressSanitizer and UndefinedBehaviorSanitizer as described
above, for instance with
``-fsanitize=address,undefined -fno-sanitize-recover=undefined
-fno-omit-frame-pointer`` in ``CMAKE_CXX_FLAGS`` and
``-fsanitize=address,undefined`` in ``CMAKE_EXE_LINKER_FLAGS`` and
``CMAKE_SHARED_LINKER_FLAGS``. Without ``-fno-sanitize-recover=undefined``,
UndefinedBehaviorSanitizer only prints its reports and the fuzzer doesn't stop at
them. The tests only run the seed inputs once. To fuzz, let a target write its
seeds, then run it with a new directory for the inputs it finds and the seeds:

.. code-block:: shell-session

   $ ./bin/input_archive_fuzzer --write-seeds seeds
   $ mkdir new_inputs
   $ ./bin/input_archive_fuzzer new_inputs seeds

.. _debugging_core:

Debugging applications using core files
========================================

For |hpx| to generate useful core files, |hpx| has to be compiled without signal
and exception handlers
:option:`HPX_WITH_DISABLED_SIGNAL_EXCEPTION_HANDLERS:BOOL`. If this option is
not specified, the signal handlers change the application state. For example,
after a segmentation fault the stack trace will show the signal handler.
Similarly, unhandled exceptions are also caught by these handlers and the
stack trace will not point to the location where the unhandled exception was
thrown.

In general, core files are a helpful tool to inspect the state of the
application at the moment of the crash (post-mortem debugging), without the need
of attaching a debugger beforehand. This approach to debugging is especially
useful if the error cannot be reliably reproduced, as only a single crashed
application run is required to gain potentially helpful information like a
stacktrace.

To debug with core files, the operating system first has to be told to actually
write them. On most Unix systems this can be done by calling:

.. code-block:: shell-session

   $ ulimit -c unlimited

in the shell. Now the debugger can be started up with:

.. code-block:: shell-session

   $ gdb <application> <core file name>

The debugger should now display the last state of the application. The default
file name for core files is ``core``.
The commands for |hpx| threads (see :ref:`debugging_hpx_threads`) work on
core files as well. A core file of a hung application can be written with
``gcore <pid>`` (or ``gcore`` in ``gdb`` after attaching to it).
