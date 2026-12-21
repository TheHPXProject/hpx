..
    Copyright (c) 2020-2021 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelset:

=========
parcelset
=========

This module implements the parcel layer, which sends the parcels that carry
actions to other localities and turns the parcels it receives back into |hpx|
threads. Its entry point is ``hpx::parcelset::parcelhandler``. Each locality
has one; it owns the enabled parcelports, starts and stops them, and sends each
parcel through the parcelport with the highest priority that the destination
has an endpoint for. The parcelport used while the localities start up and
connect to each other is the one named by ``hpx.parcel.bootstrap``. It is
``tcp`` by default, but the MPI, LCI, LCW and GASNet parcelports set it to
themselves when they detect at startup that they are running, so an application
started with ``mpirun`` bootstraps over MPI if the MPI parcelport is built and
enabled. If the named parcelport isn't enabled, the enabled parcelport with the
highest priority that can bootstrap is used instead. ``hpx::parcelset::parcel``
is the parcel type itself: the destination, the action and its arguments.

The parcelports are built on ``hpx::parcelset::parcelport_impl``, a class
template that implements the ``parcelport`` interface for a parcelport's
connection handler and is customized through ``connection_handler_traits``. It
does what all parcelports have in common: it encodes parcels into messages and
decodes them again (``encode_parcels``, ``decode_parcels``, ``parcel_buffer``),
including the zero-copy chunks of large arguments, and it runs the parcelport's
thread pool, connection cache and background work. An action declared with
``HPX_ACTION_USES_MESSAGE_COALESCING`` goes through the parcel coalescing
message handler if |hpx| is built with ``HPX_WITH_PARCEL_COALESCING=ON`` (the
default) and ``hpx.parcel.message_handlers`` isn't set to 0. The settings of
the parcel layer are listed in :ref:`the hpx.parcel section <ini_hpx_parcel>`.

See the :ref:`API reference <modules_parcelset_api>` of this module for more
details.

