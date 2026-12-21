..
    Copyright (c) 2020-2021 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_lci:

==============
parcelport_lci
==============

A parcelport based on the Lightweight Communication Interface (LCI), built with
``HPX_WITH_PARCELPORT_LCI=ON``. LCI itself is set up by
:ref:`modules_lci_base`. The parcelport is used only if the application was
started by a launcher that sets one of the environment variables listed in
``hpx.parcel.lci.env`` (``mpirun`` and ``srun`` do), and no other enabled
parcelport has a higher priority. Its priority is 50, so if the MPI parcelport
(priority 100) is enabled as well, ``hpx.parcel.lci.priority`` has to be raised
above it to use LCI. The LCW parcelport (:ref:`modules_parcelport_lcw`) has the
same priority. If both are enabled, their ``priority`` settings decide which
one is used: with different priorities only the one with the higher priority is
started; with equal priorities both are started, and parcels go through the one
that was attached first. With the default priorities it's best to enable only
one of them.

Unlike the TCP parcelport it doesn't keep connections. The header of a message
is sent as an LCI active message (``hpx.parcel.lci.protocol=putsendrecv``, the
default) or as a tagged send (``sendrecv``), and the rest of the message
follows as sends and receives. By default the completions are taken from LCI
completion queues, and the worker threads progress the network.
``hpx.parcel.lci.progress_type=rp`` uses dedicated threads in a separate thread
pool (``lci-progress-pool``) instead, unless |hpx| runs with a single worker
thread (``hpx.os_threads``): then a progress thread outside of |hpx| is used
(``pthread``). See :ref:`using_the_lci_parcelport` for how to build, run and
tune it.

See the :ref:`API reference <modules_parcelport_lci_api>` of this module for more
details.

