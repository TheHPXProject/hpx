..
    Copyright (c) 2020-2021 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_lcw:

==============
parcelport_lcw
==============

A parcelport based on the Lightweight Communication Wrapper (LCW), a thin layer
that provides active messages, sends and receives, completion queues and
devices on top of MPI (with or without the MPICH VCI and continuation
extensions) or LCI. It is built with ``HPX_WITH_PARCELPORT_LCW=ON``, and LCW
itself is set up by :ref:`modules_lcw_base`. The parcelport works like the LCI
parcelport (:ref:`modules_parcelport_lci`) and is selected the same way: the
launcher has to set one of the environment variables listed in
``hpx.parcel.lcw.env``, and no other enabled parcelport may have a higher
priority (LCW has 50, MPI 100). LCI has the same priority as LCW. If both are
enabled, their ``priority`` settings decide which one is used: with different
priorities only the one with the higher priority is started; with equal
priorities both are started, and parcels go through the one that was attached
first. With the default priorities it's best to enable only one of them.

Its settings are in the ``hpx.parcel.lcw`` section, for instance
``progress_type``, ``ndevices`` and ``backlog_queue``. With ``backlog_queue=1``
(off by default, and only used together with ``sendimm=1``, which is the
default), a send that LCW can't take right away is put into a queue of the
sending thread and tried again later, instead of the thread retrying it until
it goes through. See :ref:`using_the_lcw_parcelport` for how to build and run
it.

See the :ref:`API reference <modules_parcelport_lcw_api>` of this module for more
details.

