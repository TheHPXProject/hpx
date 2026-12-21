..
    Copyright (c) 2020-2021 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_tcp:

==============
parcelport_tcp
==============

The default parcelport. It sends parcels over TCP/IP using Asio (see
:ref:`modules_asio`) and is built when |hpx| is built with networking and
``HPX_WITH_PARCELPORT_TCP=ON``, which is the default. Each locality listens on
the address and port given by ``hpx.parcel.address`` and ``hpx.parcel.port``
(or ``--hpx:hpx``). A locality opens connections to the others as it needs them
and keeps them in a cache. ``hpx.parcel.tcp.max_connections_per_locality``
limits the connections to one locality, and ``hpx.parcel.tcp.max_connections``
is the size the cache tries to keep to: it grows beyond it when a new locality
needs a connection and no idle one can be closed. Both settings are raised to 2
if they are set lower, and |hpx| throws an error during initialization if
``max_connections_per_locality`` is larger than ``max_connections``. The
sockets are served by the parcelport's own thread pool, ``parcel-pool-tcp``.

The TCP parcelport has priority 1, lower than the MPI and GASNet (100), LCI and
LCW (50) parcelports, so if one of those is enabled as well, parcels go through
that one. TCP is also the default bootstrap parcelport
(``hpx.parcel.bootstrap``), but only as long as none of the MPI, LCI, LCW or
GASNet parcelports detects at startup that it is running. Those set
``hpx.parcel.bootstrap`` to themselves, so with ``mpirun`` and the MPI
parcelport built and enabled, MPI is used for bootstrapping.
Its settings are described in
:ref:`the hpx.parcel.tcp section <ini_hpx_parcel_tcp>`.

See the :ref:`API reference <modules_parcelport_tcp_api>` of this module for more
details.

