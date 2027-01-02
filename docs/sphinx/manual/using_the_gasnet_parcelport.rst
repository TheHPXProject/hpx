..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _using_the_gasnet_parcelport:

===========================
Using the GASNet parcelport
===========================

.. _info_gasnet:

Basic information
=================

The GASNet parcelport transports parcels with `GASNet-EX`_. Every locality
attaches one registered GASNet segment, and parcels are moved as pages with
one-sided remote memory access (RMA) into ring buffers carved out of that
segment. The parcelport issues GASNet calls from several threads at once, so it
requires a GASNet-EX installation built in PAR (thread-multiple) mode.

GASNet-EX supports several networks through its *conduits*. |hpx| is built for
exactly one conduit, selected with ``HPX_WITH_PARCELPORT_GASNET_CONDUIT``. The
``mpi`` conduit runs everywhere an MPI library is available and is started like
an MPI program. The ``ibv`` conduit needs InfiniBand: it does not support RoCE
or iWARP networks.

.. _`GASNet-EX`: https://gasnet.lbl.gov

.. _build_gasnet:

Build GASNet-EX
===============

|hpx| does not download or build GASNet-EX; install it first. The build must
fulfill these requirements, which |cmake|_ checks while configuring |hpx|:

* PAR threading mode (``--enable-par``). SEQ and PARSYNC builds are rejected.
* Position-independent code (``-fPIC`` for all compiler and linker flags):
  GASNet-EX installs static libraries, which are linked into |hpx|'s shared
  libraries.
* The conduit selected for |hpx| (for example ``--enable-mpi``).
* For the ``mpi`` conduit: the MPI library used to build GASNet-EX, and a UCX
  installation built with multithreading support (``--enable-mt``) that
  ``pkg-config`` can find as ``ucx``.

A configuration known to work, with the C and C++ compilers of the system and an
MPI library installed in ``$MPI_ROOT``:

.. code-block:: shell-session

   $ ./configure --prefix=$GASNET_ROOT \
       --with-cflags="-O3 -fPIC" --with-cxxflags="-O3 -fPIC" \
       --with-ldflags="-fPIC" --with-mpi-cflags="-O3 -fPIC" \
       --enable-par --enable-pthreads --enable-segment-large \
       --enable-mpi --with-mpi-cc=$MPI_ROOT/bin/mpicc \
       --enable-smp --enable-udp --enable-ibv --disable-ucx --disable-ofi
   $ make -j && make install

GASNet-EX describes each conduit and threading mode in a ``pkg-config`` file,
for example ``$GASNET_ROOT/lib/pkgconfig/gasnet-mpi-par.pc``. |hpx| finds
GASNet-EX only through these files.

GASNet-EX may be built with a different compiler than |hpx|. Its
``pkg-config`` files then name the runtime library directory of that compiler;
|hpx| drops these entries, so that |hpx| links against the runtime of its own
compiler.

.. _build_gasnet_pp:

Build |hpx| with the GASNet parcelport
======================================

Make the ``pkg-config`` files of GASNet-EX visible, either through
``PKG_CONFIG_PATH`` or by passing the installation prefix, and enable the
parcelport:

.. code-block:: shell-session

   $ export PKG_CONFIG_PATH=$GASNET_ROOT/lib/pkgconfig:$PKG_CONFIG_PATH
   $ cmake -S hpx -B build \
       -DHPX_WITH_PARCELPORT_GASNET=ON \
       -DHPX_WITH_PARCELPORT_GASNET_CONDUIT=mpi \
       -DHPX_WITH_PARCELPORT_MPI=ON -DMPI_HOME=$MPI_ROOT

.. option:: HPX_WITH_PARCELPORT_GASNET

   Enable the GASNet parcelport. The default value is ``OFF``. All the following
   variables only take effect when this variable is set to ``ON``.

.. option:: HPX_WITH_PARCELPORT_GASNET_CONDUIT

   The GASNet-EX conduit |hpx| is built for, one of ``smp``, ``udp``, ``mpi``,
   ``ofi``, ``ucx`` and ``ibv``. The default value is ``udp``. |hpx| uses the
   ``pkg-config`` module ``gasnet-<conduit>-par``. With the ``mpi`` conduit,
   |hpx| also sets up MPI, so ``MPI_HOME`` (or the MPI compiler wrappers on
   ``PATH``) must point to the MPI library GASNet-EX was built with.

.. option:: GASNet_ROOT

   The installation prefix of GASNet-EX. It is added to ``CMAKE_PREFIX_PATH``,
   which ``pkg-config`` searches as well. Setting ``PKG_CONFIG_PATH`` instead
   works as well.

.. _run_gasnet_pp:

Run |hpx| applications with the GASNet parcelport
=================================================

An |hpx| application built with the GASNet parcelport has to be started by the
job launcher of the GASNet-EX conduit: every locality is one GASNet process, and
the localities find each other through the conduit's bootstrap. For the ``mpi``
conduit that launcher is ``mpiexec`` (or ``mpirun``, or ``srun`` with an MPI
library built with Slurm support).

Make the GASNet parcelport the one that carries the parcels and bootstraps the
localities, and switch off the other parcelports of the build: the MPI, LCI and
LCW parcelports would initialize MPI in every GASNet process, and the OpenSHMEM
parcelport would start its own runtime. The ``key!=value`` form is accepted also
for parcelports that are not part of the build:

.. code-block:: shell-session

   $ mpiexec -n 4 ./my_hpx_application \
       --hpx:ini=hpx.parcel.gasnet.priority=1000 \
       --hpx:ini=hpx.parcel.gasnet.enable=1 \
       --hpx:ini=hpx.parcel.bootstrap=gasnet \
       --hpx:ini=hpx.parcel.mpi.enable!=0 \
       --hpx:ini=hpx.parcel.lci.enable!=0 \
       --hpx:ini=hpx.parcel.lcw.enable!=0 \
       --hpx:ini=hpx.parcel.tcp.enable!=0 \
       --hpx:ini=hpx.parcel.openshmem.enable!=0 \
       --hpx:ini=hpx.max_idle_loop_count=0

Pass each setting in its own ``--hpx:ini`` option. Parcels arriving through
GASNet do not wake idle worker threads; ``hpx.max_idle_loop_count=0`` keeps
them polling, which avoids a delay of about 80 ms per message for applications
with many round trips.

GASNet is started only if the GASNet parcelport is enabled and bootstraps the
job (``hpx.parcel.bootstrap=gasnet``; the default is TCP): both settings are
required. Without them, an application of a build with the GASNet parcelport
runs with another parcelport and doesn't start GASNet; a launch with only
``hpx.parcel.gasnet.enable=1`` starts independent single-locality runs.

``hpxrun.py`` adds all these settings with ``-p gasnet``. The run wrapper ``-r
gasnet`` starts the application with ``mpiexec -n <localities>``, which fits the
``mpi`` conduit and conduits started through GASNet's MPI spawner. The run wrapper ``-r
gasnet-smp`` is meant for the ``smp`` conduit: it starts the application once
with ``GASNET_PSHM_NODES=<localities>``, and GASNet-EX forks the processes on
the local node:

.. code-block:: shell-session

   $ hpxrun.py ./my_hpx_application -l 4 -t 8 -p gasnet -r gasnet

Both run wrappers set ``GASNET_QUIET=yes``. Other conduits and spawners are
started with the launchers that GASNet-EX installs in ``$GASNET_ROOT/bin`` (for
example ``gasnetrun_ibv``), as described in the README of each conduit; pass the
settings above to the application in that case.

Launch one locality per GASNet process: the parcelport does not support more
than one |hpx| locality in a process. The number of worker threads of a
locality is set as usual with ``--hpx:threads``.

A launcher that binds each process to a single core makes all worker threads of
a locality share that core. Open MPI's ``mpiexec`` does that by default for
small numbers of processes; pass ``--bind-to none`` to it (``hpxrun.py`` does
this for ``-r gasnet``) and let |hpx| bind the worker threads.

How parcels are sent
--------------------

The worker threads of a locality drive the network from their background work:
they send queued messages, check for pages that arrived, and decode received
messages. The parcelport starts no threads of its own for this unless
``hpx.parcel.gasnet.worker_progress`` is ``0``.

Each pair of localities has a ring of pages for each direction, and only one
message is in flight to a destination at a time. A parcel to a destination
that nothing is being sent to goes out immediately as a message of its own.
With ``hpx.parcel.gasnet.worker_progress=1`` (the default) the thread that sends
the parcel hands as much of it to the network as there are free pages, and the
background work does the rest.
While a message to a destination is in flight, further parcels to it are
queued, and once the destination is free, all queued parcels are encoded into
one message and sent together. Isolated parcels so get the lowest latency, and
many parcels to one destination are sent in few messages.
``hpx.parcel.gasnet.sendimm=0`` queues every parcel instead, as the other
parcelports do by default.

How parcels are received
------------------------

A worker thread that finds a complete message from a source decodes it and
runs the actions of its parcels on the same thread. Before it does that, it
releases the source, so that the next message from that source can be received
while the actions run. An action may suspend or wait for further messages
without stopping the network.

While the runtime starts up, the worker threads don't run yet. A thread of the
parcelport drives the network until the runtime tells the parcelport that its
bootstrap is complete, and the worker threads take over from then on.

Worker threads or I/O threads
-----------------------------

Worker progress gives the lowest latency, since no thread hands the messages
over to another one. Between two localities on one node, a round trip took about
19 microseconds with worker progress, 33 to 42 microseconds with I/O threads,
and 41 to 51 microseconds with the TCP parcelport. With worker progress the
network makes progress only while worker threads run their background work,
between two tasks or while they are idle. A worker thread that runs a long task
without suspending does not drive the network in the meantime. Applications with
such tasks should run enough worker threads, or use I/O threads
(``hpx.parcel.gasnet.worker_progress=0``), each of which needs a core of its
own.

Runtime settings
----------------

The following settings configure the parcelport at runtime. ``mtu``, ``slots``
and ``checksum`` are part of the wire protocol and must be the same on all
localities; at startup the parcelport compares them across all localities
unless ``hpx.parcel.gasnet.uniform_check`` is ``0``. Invalid values of ``mtu`` and
``slots`` on any locality end the whole job.

.. option:: --hpx:ini=hpx.parcel.gasnet.mtu=<bytes>

   Size of a page, the unit in which parcels are transferred. The default value
   ``0`` selects it automatically: as large as 1 MiB, but smaller for large jobs,
   so that the receive and send rings stay within about 256 MiB of the
   registered segment. Other values must be a multiple of 64 and at least 4096.
   A parcel that needs more than 1048576 pages can't be sent.

.. option:: --hpx:ini=hpx.parcel.gasnet.slots=<n>

   Number of pages in flight between each pair of localities. The value must be
   a power of two, ``0`` is the same as ``1``. The default value is ``8``.

.. option:: --hpx:ini=hpx.parcel.gasnet.checksum=<0|1>

   Verify a checksum over every received page. The default value is ``0``:
   GASNet delivers each page completely before the counter that publishes it,
   and the headers of the pages are checked in any case. The checksum costs a
   pass over every page on the sending and on the receiving side (about
   160 us per MiB on each side on a Skylake core); turn it on to look for
   damaged pages.

.. option:: --hpx:ini=hpx.parcel.gasnet.uniform_check=<0|1>

   Compare ``mtu``, ``slots`` and ``checksum`` across all localities at startup.
   The default value is ``1``.

.. option:: --hpx:ini=hpx.parcel.gasnet.scan_window=<n>

   Maximum number of source localities checked for new pages in one pass of the
   receiver. ``0`` checks all of them in every pass. The default value is
   ``8``.

.. option:: --hpx:ini=hpx.parcel.gasnet.worker_progress=<n>

   Which threads make progress on the network: ``1`` (the default) all worker
   threads, ``n`` > 1 the worker threads ``0`` to ``n-1``, ``0`` dedicated I/O
   threads of the parcelport instead of the worker threads. The I/O threads
   poll the network continuously, each on its own core.

.. option:: --hpx:ini=hpx.parcel.gasnet.io_pool_size=<n>

   Number of I/O threads with ``worker_progress=0``; each of them serves a part
   of the source localities. The default value is ``2``. Without I/O threads
   (``worker_progress`` not ``0``) the setting has no effect.

.. option:: --hpx:ini=hpx.parcel.gasnet.sendimm=<0|1>

   ``1`` (the default) sends a parcel immediately if nothing is being sent to
   its destination, and queues it otherwise; the queued parcels to a
   destination are sent together in one message once it is free (see
   :ref:`run_gasnet_pp`). ``0`` queues all parcels.

.. option:: --hpx:ini=hpx.parcel.gasnet.progress_interval=<n>

   Poll GASNet-EX for network progress on every ``n``-th pass of the
   parcelport's background work (``1``: every pass). The default value is
   ``1``.

.. option:: --hpx:ini=hpx.parcel.gasnet.flush_timeout=<milliseconds>

   How long shutdown waits for parcels that aren't sent yet when no send
   completes any more, e.g. as a peer has stopped responding. These parcels fail
   after the timeout. ``0`` waits without a limit. The default value is
   ``30000``, values above ``600000`` are limited to that.

.. option:: --hpx:ini=hpx.parcel.gasnet.stop_timeout=<seconds>

   How long shutdown waits for the last pages in flight when no transfer makes
   progress any more. Parcels still in flight after the timeout are dropped. The
   default value is ``30``.

The parcelport sets ``GASNET_NETWORKDEPTH=64`` unless the variable is already
set. All other GASNet-EX environment variables (for example
``GASNET_MAX_SEGSIZE`` or ``GASNET_IBV_PORTS``) are passed to GASNet-EX
unchanged.
