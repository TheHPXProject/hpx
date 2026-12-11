..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_gasnet:

=================
parcelport_gasnet
=================

A parcelport based on GASNet-EX. Enable it with
``HPX_WITH_PARCELPORT_GASNET=ON`` and select the GASNet conduit with
``HPX_WITH_PARCELPORT_GASNET_CONDUIT`` (``smp``, ``udp``, ``mpi``, ``ofi`` or
``ucx``, ``udp`` by default). An installed GASNet-EX is used unless
``HPX_WITH_FETCH_GASNET=ON`` is set, in which case it is downloaded and built
together with |hpx|.

At runtime the parcelport reads its settings from the ``hpx.parcel.gasnet``
section, for instance ``hpx.parcel.gasnet.enable`` and
``hpx.parcel.gasnet.priority``. The detection of the GASNet environment is in
the :ref:`modules_gasnet_base` module.
