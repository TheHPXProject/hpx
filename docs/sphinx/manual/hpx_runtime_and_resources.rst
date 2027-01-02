..
    Copyright (C) 2020      ETH Zurich
    Copyright (C) 2013      Patricia Grubel
    Copyright (C) 2007-2014 Hartmut Kaiser

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

===========================
|hpx| runtime and resources
===========================

.. _schedulers:

|hpx| thread scheduling policies
================================

The |hpx| runtime has six thread scheduling policies: local-priority,
static-priority, local, static, local-workrequesting-fifo, and abp-priority. 
These policies can be specified from the command line using the command line
option :option:`--hpx:queuing`. In order to use a particular scheduling policy,
the runtime system must be built with the appropriate scheduler flag turned on
(e.g. ``cmake -DHPX_THREAD_SCHEDULERS=local``, see :ref:`cmake_variables` for
more information).

Priority local scheduling policy (default policy)
-------------------------------------------------

The priority local scheduling policy maintains one queue per operating system
(OS) thread. The OS thread pulls its work from this queue. By default the number
of high priority queues is equal to the number of OS threads; the number of high
priority queues can be specified on the command line using
:option:`--hpx:high-priority-threads`. High priority threads are executed by any
of the OS threads before any other work is executed. When a queue is empty, work
will be taken from high priority queues first. There is one low priority queue
from which threads will be scheduled only when there is no other work.

The command line option :option:`--hpx:numa-sensitive` controls NUMA-sensitive
work stealing for this policy. At level ``0`` all workers may steal across NUMA
domains, preferring nearer domains. At the default level ``1`` only boundary
workers may steal from the nearest NUMA domains. At level ``2`` workers may not
steal across NUMA domains.

This scheduler is enabled at build time by default using the FIFO
(first-in-first-out) queueing policy. This policy can be invoked using
:option:`--hpx:queuing`\ ``local-priority-fifo``. The scheduler can also be
enabled using the LIFO (last-in-first-out) policy. This is not the default
policy and must be invoked using the command line option
:option:`--hpx:queuing`\ ``local-priority-lifo``.

Tuned priority local scheduling policy
--------------------------------------

* invoke using: :option:`--hpx:queuing`\ ``local-priority-tuned-fifo``

This scheduler places, queues and steals threads like the priority local
scheduling policy (with FIFO queueing), but takes the rules that decide whom to
wake up for new threads and what an idle worker thread does next from a
tunable scheduling policy. The numbers and switches of these rules are
settings that a *tuner* may change while the scheduler runs. A tuner is made
of *parts*, each of which decides some of the settings; they are selected with
``hpx.scheduler_tuner``, a comma separated list of part names in any order
(see :ref:`ini_hpx`). Two parts can't decide the same setting. The default,
``static``, a tuner without parts, keeps the configured values, so that the scheduler decides like
the priority local scheduling policy. The settings of the rules are listed in
:ref:`ini_hpx_scheduler_policy`. A tuner reads and changes each setting as its
type (``hpx::threads::policies::tuning_parameter_type``): switches, counts and
sizes as ``std::uint32_t``, the idle backoff times (in microseconds) as
``float``. Applications can register their own tuner parts with
``hpx::threads::policies::register_scheduler_tuner_part`` before the runtime
is started.

The scheduler counts what it does where it makes its decisions: the threads it
creates, runs and steals by their size, whom it wakes up for new threads, and
how the idle periods of its worker threads end and how long they were. A
part with a period
(``hpx::threads::policies::scheduler_tuner_part::period``) reads these
counters every period, run by a worker of the scheduler's pool in its scheduling
loop (the tuner has no thread of its own), and may change
its settings in response. The tuner updates as often as its part with the
shortest period asks for, and runs a part with a longer period every few
updates. The ``record`` part changes no setting and writes the counters and
the settings to a CSV file after every update, once all parts have decided,
to collect what a tuner would see from real workloads and to check what the
other parts decided against what they saw (see
:ref:`ini_hpx_scheduler_tuner`); ``hpx.scheduler_tuner.record`` adds it to
any tuner. The ``adaptive-spin`` part learns the idle spin time of each worker thread
(``hpx.min_idle_backoff_time``) from how long its idle periods were: it spins
through the backoff steps that the periods seen so far are expected to end in
and sleeps through the others, weighing the time spent spinning against what
it costs to wake up a sleeping worker thread (``hpx.scheduler_tuner.adaptive-spin.wake_cost``
and ``hpx.scheduler_tuner.adaptive-spin.spin_weight``), once for each step slept through
after the spin, or once for a worker thread without a spin, which sleeps
through a single long period. In fast idle mode, with
``hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale``, it also chooses how many empty
scheduling loop iterations each worker thread runs before a backoff step
(``hpx.idle_backoff_rounds_scale``), from the idle periods that ended in them.
With ``hpx.scheduler_tuner.adaptive-spin.tune_sentinel`` it also turns the
pool's sentinel (``hpx.scheduler_policy.idle_sentinel``) off while its spins
cost more than the wake ups its finds saved, and on again to see whether it
pays.
The ``polling-rule`` part sets how many worker threads may hold the role of
polling the network at once (``hpx.polling_workers``, see :ref:`ini_hpx`):
it raises the number while the holders' tasks keep them from polling, and
lowers it while they wait for the network or fewer of them would poll often
enough (see :ref:`ini_hpx_scheduler_tuner`).

A tuner part derives from ``hpx::threads::policies::scheduler_tuner_part``
and names the settings it writes (``settings``). In an update it reads the
counters and its own settings only, never what another part decided in the
same update, so that the parts can be combined in any order; a part that
looks at the final settings does so in ``after_update``. The example
below lowers the idle spin time (``hpx.min_idle_backoff_time``, a ``float``
in microseconds) of worker threads whose spins mostly run out without finding
work, and raises it while their spins mostly find work. It finds the setting
by name in ``attach``, compares the counters with its last reading in every
``update`` (they are ``std::uint32_t`` and wrap around, so it subtracts as
``std::uint32_t``), reads its period from an entry of its own
(``hpx.scheduler_tuner.spin_period``), and is registered under the name
``spin`` before the runtime is started:

.. literalinclude:: ../../examples/quickstart/scheduler_tuner_docs.cpp
   :language: c++
   :start-after: //[scheduler_tuner_docs
   :end-before: //]

A tuner is created with the scheduler of each thread pool that uses it, before
the worker threads start, and only one ``update`` runs at a time, so a tuner
needs no locks of its own. ``update`` isn't run on an |hpx| thread: a worker
thread of the pool it tunes calls it directly, on its OS thread, in a round of
its scheduling loop. It has to return quickly and must not block or suspend
(no locks that wait, no waiting on futures, no |hpx| functions that suspend
the calling thread); anything that blocks, such as writing to a file, belongs
on an I/O thread.

Static priority scheduling policy
---------------------------------

* invoke using: :option:`--hpx:queuing`\ ``static-priority`` (or ``-qs``)

The static scheduling policy maintains one queue per OS thread from which each
OS thread pulls its tasks (user threads). Threads are distributed in a round
robin fashion. There is no thread stealing in this policy.

Local scheduling policy
-----------------------

* invoke using: :option:`--hpx:queuing`\ ``local`` (or ``-ql``)
* flag to turn on for build: ``HPX_THREAD_SCHEDULERS=all`` or
  ``HPX_THREAD_SCHEDULERS=local``

The local scheduling policy maintains one queue per OS thread from which each OS
thread pulls its tasks (user threads).

.. note::

   This scheduler ignores all thread priorities. In particular,
   ``thread_priority::bound`` and ``thread_priority::initially_bound`` only
   determine the initial placement of a thread. A thread can subsequently be
   stolen by, or resumed on, any other worker thread. If a thread must stay on
   the OS thread it was assigned to (for instance because it holds a lock tied
   to that OS thread), use a scheduler that supports priorities, such as the
   default local priority scheduler (:option:`--hpx:queuing`\
   ``local-priority-fifo``), the work-requesting schedulers, or the shared
   priority scheduler. The static scheduling policy also keeps threads in place
   because it does not steal.

Static scheduling policy
------------------------

* invoke using: :option:`--hpx:queuing`\ ``static``
* flag to turn on for build: ``HPX_THREAD_SCHEDULERS=all`` or
  ``HPX_THREAD_SCHEDULERS=static``

The static scheduling policy maintains one queue per OS thread from which each
OS thread pulls its tasks (user threads). Threads are distributed in a round
robin fashion. There is no thread stealing in this policy.

Priority ABP scheduling policy
------------------------------

* invoke using: :option:`--hpx:queuing`\ ``abp-priority-fifo``
* flag to turn on for build: ``HPX_THREAD_SCHEDULERS=all`` or
  ``HPX_THREAD_SCHEDULERS=abp-priority``

Priority ABP policy maintains a double ended lock free queue for each OS thread.
By default the number of high priority queues is equal to the number of OS
threads; the number of high priority queues can be specified on the command line
using :option:`--hpx:high-priority-threads`. High priority threads are executed
by the first OS threads before any other work is executed. When a queue is empty
work will be taken from high priority queues first. There is one low priority
queue from which threads will be scheduled only when there is no other work.
The command line option :option:`--hpx:numa-sensitive` controls NUMA-sensitive
work stealing for this policy. The scheduler checks queues in the same NUMA
domain first. At level ``0`` all workers may then steal across NUMA domains. At
the default level ``1`` only boundary workers may steal from the nearest NUMA
domains. At level ``2`` workers may not steal across NUMA domains.

This scheduler can be used with two underlying queuing policies (FIFO:
first-in-first-out, and LIFO: last-in-first-out). In order to use the LIFO
policy use the command line option
:option:`--hpx:queuing`\ ``abp-priority-lifo``.

..
    Questions, concerns and notes:

    Are all the work queues FIFO except perhaps the deque ABP?

    What is the low priority thread for priority policies?
    One of the comments says that there are exactly one queue per OS threads
    then an additional number of high-priority-threads queues plus an additional
    low priority queue.

    Is numa-sensitive only for local priority??? I know it says that in the
    documentation and error messages but seems to be available for abp
    priority and periodic priority

    There should be some way of verifying which policy is being used.

    --hpx-high-priority-threads option ********* it seems to me this option
    should be =< number of OS threads but command line accepts any number.
    Okay so I'm confused, in the documentation for command line options it
    states: the number of operating system threads maintaining a high priority
    queue (default: number of OS threads), valid for
    --hpx:queuing=local-priority only examples/spell_check/example_text.txt
    but in hpx_init.cpp the comment states: local scheduler with priority queue
    (one queue for each OS threads plus one separate queue for high priority
    HPX-threads)

    SCHEDULER
    initialization parameters:
    max count per queue (1000) this is for all policies
    number of queues  (OS threads) all except global
    number of high priority queues (selectable on command line  local priority,
    periodic and abp priority policies)
    minimum add thread count (10)  for periodic priority policy the number of
    threads will be incremented in steps of this count

    maximum number of active threads = 1000 is that per queue? I don't understand
    the comment:
    The maximum number of active threads this thread manager should

    // create. This number will be a constraint only as long as the work
    // items queue is not empty. Otherwise the number of active threads
    // will be incremented in steps equal to the \a min_add_new_count
    // specified above.
    enum { max_thread_count = 1000 };

    I see both FIFO and double ended queues in ABP policies?

Work requesting scheduling policies
-----------------------------------

* invoke using: :option:`--hpx:queuing`\ ``local-workrequesting-fifo``,
  using :option:`--hpx:queuing`\ ``local-workrequesting-lifo``,
  or using :option:`--hpx:queuing`\ ``local-workrequesting-mc``

The work-requesting policies rely on a different mechanism of balancing work
between cores (compared to the other policies listed above). Instead of actively
trying to steal work from other cores, requesting work relies on a less
disruptive mechanism. If a core runs out of work, instead of actively looking at
the queues of neighboring cores, in this case a request is posted to another
core. This core now (whenever it is not busy with other work) either responds to
the original core by sending back work or passes the request on to the next
possible core in the system. In general, this scheme avoids contention on the
work queues as those are always accessed by their own cores only.

Requests first try workers in the same NUMA domain. At level ``0`` all workers
may request work across NUMA domains. At the default level ``1`` only boundary
workers may request work from the nearest NUMA domains. At level ``2`` workers
may not request work across NUMA domains.

The policy :option:`--hpx:queuing`\ ``local-workrequesting-tuned-fifo`` works
like ``local-workrequesting-fifo``, but takes the rules that decide whom to wake
up and what an idle worker thread does next from tunable settings, as the tuned
priority local scheduling policy does. Its tuner (``hpx.scheduler_tuner``) also
sees what becomes of the steal requests (see
:ref:`scheduler_tuning_counters`). Other than ``local-workrequesting-fifo`` it
wakes up single worker threads: the one a nano or small thread was placed on (or
one other), the one that gets the answer to its steal request, and one that gets
a steal request while there is work.


The |hpx| resource partitioner
==============================

The |hpx| resource partitioner lets you take the execution resources available
on a system---processing units, cores, and numa domains---and assign them to
thread pools. By default |hpx| creates a single thread pool name ``default``.
While this is good for most use cases, the resource partitioner lets you create
multiple thread pools with custom resources and options.

Creating custom thread pools is useful for cases where you have tasks which
absolutely need to run without interference from other tasks. An example of this
is when using |mpi|_ for distribution instead of the built-in mechanisms in
|hpx| (useful in legacy applications). In this case one can create a thread pool
containing a single thread for |mpi| communication. |mpi| tasks will then
always run on the same thread, instead of potentially being stuck in a queue
behind other threads.

Note that |hpx| thread pools are completely independent from each other in the
sense that task stealing will never happen between different thread pools.
However, tasks running on a particular thread pool can schedule tasks on another
thread pool.

.. note::

   It is simpler in some situations to schedule important tasks with high
   priority instead of using a separate thread pool.

.. _using_resource_partitioner:

Using the resource partitioner
------------------------------

The :hpx:class:`hpx::resource::partitioner` is now created during |hpx| runtime
initialization without explicit action needed from the user. To specify some of
the initialization parameters you can use the :hpx:struct:`hpx::init_params`.

.. literalinclude:: ../../libs/core/resource_partitioner/examples/simplest_resource_partitioner_1.cpp
   :start-after: //[body
   :end-before: //body]

The resource partitioner callback is the interface to add thread pools to the
|hpx| runtime and to assign resources to the thread pools.  In order to create
custom thread pools you can specify the resource partitioner callback
:hpx:member:`hpx::init_params::rp_callback` which will be called once the
resource partitioner will be created , see the example below. You can also
specify other parameters, see :hpx:struct:`hpx::init_params`.

To add a thread pool use the
:hpx:member:`hpx::resource::partitioner::create_thread_pool` method. If you
simply want to use the default scheduler and scheduler options, it is enough to
call ``rp.create_thread_pool("my-thread-pool")``.

Then, to add resources to the thread pool you can use the
:hpx:member:`hpx::resource::partitioner::add_resource` method. The resource
partitioner exposes the hardware topology retrieved using |hwloc|_ and lets you
iterate through the topology to add the wanted processing units to the thread
pool. Below is an example of adding all processing units from the first NUMA
domain to a custom thread pool, unless there is only one NUMA domain in which
case we leave the first processing unit for the default thread pool:

.. literalinclude:: ../../libs/core/resource_partitioner/examples/simplest_resource_partitioner_2.cpp
   :start-after: //[body
   :end-before: //body]

.. note::

   Whatever processing units are not assigned to a thread pool by the time
   :hpx:func:`hpx::init` is called will be added to the default thread pool. It
   is also possible to explicitly add processing units to the default thread
   pool, and to create the default thread pool manually (in order to e.g. set
   the scheduler type).

.. tip::

   The command line option :option:`--hpx:print-bind` is useful for checking
   that the thread pools have been set up the way you expect.

Difference between the old and new version
------------------------------------------

In the old version, you had to create an instance of the
:hpx:class:`resource_partitioner` with ``argc`` and ``argv``.

.. code-block:: c++

    int main(int argc, char** argv)
    {
        hpx::resource::partitioner rp(argc, argv);
        hpx::init();
    }

From |hpx| 1.5.0 onwards, you just pass ``argc`` and ``argv`` to ``hpx::init()``
or ``hpx::start()`` for the binding options to be parsed by the resource
partitioner.

.. code-block:: c++

    int main(int argc, char** argv)
    {
        hpx::init_params init_args;
        hpx::init(argc, argv, init_args);
    }

In the old version, when creating a custom thread pool, you just called the
utilities on the resource partitioner instantiated previously.

.. code-block:: c++

    int main(int argc, char** argv)
    {
        hpx::resource::partitioner rp(argc, argv);

        rp.create_thread_pool("my-thread-pool");

        bool one_numa_domain = rp.numa_domains().size() == 1;
        bool skipped_first_pu = false;

        hpx::resource::numa_domain const& d = rp.numa_domains()[0];

        for (const hpx::resource::core& c : d.cores())
        {
            for (const hpx::resource::pu& p : c.pus())
            {
                if (one_numa_domain && !skipped_first_pu)
                {
                    skipped_first_pu = true;
                    continue;
                }

                rp.add_resource(p, "my-thread-pool");
            }
        }

        hpx::init();
    }

You now specify the resource partitioner callback which will tie the resources
to the resource partitioner created during runtime initialization.

.. code-block:: c++

    void init_resource_partitioner_handler(hpx::resource::partitioner& rp)
    {
        rp.create_thread_pool("my-thread-pool");

        bool one_numa_domain = rp.numa_domains().size() == 1;
        bool skipped_first_pu = false;

        hpx::resource::numa_domain const& d = rp.numa_domains()[0];

        for (const hpx::resource::core& c : d.cores())
        {
            for (const hpx::resource::pu& p : c.pus())
            {
                if (one_numa_domain && !skipped_first_pu)
                {
                    skipped_first_pu = true;
                    continue;
                }

                rp.add_resource(p, "my-thread-pool");
            }
        }
    }

    int main(int argc, char* argv[])
    {
        hpx::init_params init_args;
        init_args.rp_callback = &init_resource_partitioner_handler;

        hpx::init(argc, argv, init_args);
    }

Advanced usage
--------------

It is possible to customize the built in schedulers by passing scheduler options
to :hpx:member:`hpx::resource::partitioner::create_thread_pool`. It is also possible
to create and use custom schedulers.

.. note::

   It is not recommended to create your own scheduler. The |hpx| developers use
   this to experiment with new scheduler designs before making them available to
   users via the standard mechanisms of choosing a scheduler (command line
   options). If you would like to experiment with a custom scheduler the
   resource partitioner example ``shared_priority_queue_scheduler.cpp`` contains
   a fully implemented scheduler with logging, etc. to make exploration easier.

To choose a scheduler and custom mode for a thread pool, pass additional options
when creating the thread pool like this::

    rp.create_thread_pool("my-thread-pool",
        hpx::resource::policies::local_priority_lifo,
        hpx::policies::scheduler_mode(
            hpx::policies::scheduler_mode::default |
            hpx::policies::scheduler_mode::enable_elasticity));

The available schedulers are documented here:
:hpx:enum:`hpx::resource::scheduling_policy`, and the available scheduler modes
here: :hpx:enum:`hpx::threads::policies::scheduler_mode`. Also see the examples
folder for examples of advanced resource partitioner usage:
``simple_resource_partitioner.cpp`` and
``oversubscribing_resource_partitioner.cpp``.
