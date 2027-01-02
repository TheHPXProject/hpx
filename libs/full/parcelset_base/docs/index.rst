..
    Copyright (c) 2020-2021 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelset_base:

==============
parcelset_base
==============

This module contains the interfaces of the parcel layer that the action,
component and AGAS modules need. It is separate from :ref:`modules_parcelset`
because that module depends on actions and components in turn. It defines the
abstract base classes ``hpx::parcelset::parcelport`` and
``hpx::parcelset::detail::parcel_base``, and ``hpx::parcelset::locality``, the
address of a locality as one parcelport sees it. The ``locality``
implementations themselves are in the parcelport modules, one for each
parcelport type. It also defines ``hpx::parcelset::device_conduit``, the
interface of the device conduits that move device memory between localities
below the parcelports (see :ref:`modules_device_conduit_ucx` and
:ref:`modules_device_conduit_nccl`).

The module further contains the message handler policy that the parcel
coalescing plugin implements, the traits that let an action choose a message
handler or a serialization filter (``action_message_handler``,
``action_serialization_filter``), and ``hpx::set_parcel_write_handler``, which
replaces the default handler that is called once a parcel has been sent.

See the :ref:`API reference <modules_parcelset_base_api>` of this module for more
details.

