..
    Copyright (c) 2019-2022 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_collectives:

===========
collectives
===========

The collectives module exposes a set of distributed collective operations. Those
can be used to exchange data between participating sites in a coordinated way.
At this point the module exposes the following collective primitives:

* :hpx:func:`hpx::collectives::all_gather`: receives a set of values from all
  participating sites.
* :hpx:func:`hpx::collectives::all_reduce`: performs a reduction on data from
  each participating site to each participating site.
* :hpx:func:`hpx::collectives::all_to_all`: each participating site provides its
  element of the data to collect while all participating sites receive the data
  from every other site.
* :hpx:func:`hpx::collectives::broadcast_to` and
  :hpx:func:`hpx::collectives::broadcast_from`: performs a broadcast operation
  from a root site to all participating sites.
* :hpx:func:`hpx::collectives::exclusive_scan`: performs an exclusive scan operation
  on a set of values received from all call sites operating on the given base name.
* :hpx:func:`hpx::collectives::gather_here` and
  :hpx:func:`hpx::collectives::gather_there`: gathers values from all
  participating sites.
* :hpx:func:`hpx::collectives::inclusive_scan`: performs an inclusive scan operation
  on a set of values received from all call sites operating on the given base name.
* :hpx:func:`hpx::collectives::reduce_here` and
  :hpx:func:`hpx::collectives::reduce_there`: performs a reduction on data from each
  participating site to a root site.
* :hpx:func:`hpx::collectives::scatter_to` and
  :hpx:func:`hpx::collectives::scatter_from`: receives an element of a set of values
  operating on the given base name.

* :hpx:func:`hpx::lcos::broadcast`: performs a given action on all given global
  identifiers.
* :hpx:class:`hpx::distributed::barrier`: distributed barrier.
* :hpx:func:`hpx::lcos::fold`: performs a fold with a given action on all given
  global identifiers.
* :hpx:class:`hpx::distributed::latch`: distributed latch.
* :hpx:func:`hpx::lcos::reduce`: performs a reduction on data from each
  given global identifiers.
* :hpx:class:`hpx::lcos::spmd_block`: performs the same operation on a local
  image while providing handles to the other images.

See the :ref:`API reference <modules_collectives_api>` of the module for more
details.

Hierarchical collectives
------------------------

Hierarchical communicators split a collective into sub-communicators arranged as
a tree. This reduces the number of participants in each individual operation,
but it also means that one user-visible hierarchical call can touch several
internal communicators.

Using a hierarchical communicator
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Create a :hpx:struct:`hpx::collectives::hierarchical_communicator` with
:hpx:func:`hpx::collectives::create_hierarchical_communicator`. Every
participating site has to call it with the same base name, number of sites,
arity, generation, root site, and flat fallback threshold, and with its own site
index. These arguments decide the tree of communicators that each site builds,
so a mismatch can make the collective operations hang:

.. literalinclude:: ../../../../../libs/full/collectives/examples/hierarchical_collectives.cpp
   :language: c++
   :start-after: //[hierarchical_collectives_create
   :end-before: //]

The resulting communicator can be passed to the collective operations in place
of a flat communicator. All of
:hpx:func:`hpx::collectives::all_gather`,
:hpx:func:`hpx::collectives::all_reduce`,
:hpx:func:`hpx::collectives::all_to_all`,
:hpx:func:`hpx::collectives::broadcast_to` and
:hpx:func:`hpx::collectives::broadcast_from`,
:hpx:func:`hpx::collectives::gather_here` and
:hpx:func:`hpx::collectives::gather_there`,
:hpx:func:`hpx::collectives::reduce_here` and
:hpx:func:`hpx::collectives::reduce_there`,
:hpx:func:`hpx::collectives::scatter_to` and
:hpx:func:`hpx::collectives::scatter_from`,
:hpx:func:`hpx::collectives::inclusive_scan`,
:hpx:func:`hpx::collectives::exclusive_scan`, and ``hpx::collectives::barrier``
accept it. The example below runs three different operations on one shared
communicator. It keeps a single generation counter and increments it for every
call, whatever the operation, as described in the next section:

.. literalinclude:: ../../../../../libs/full/collectives/examples/hierarchical_collectives.cpp
   :language: c++
   :start-after: //[hierarchical_collectives_use
   :end-before: //]

The complete program is
:hpx-header:`libs/full/collectives/examples,hierarchical_collectives.cpp`. It
runs ``hpx_main`` on all localities, so start it on several localities, for
example with ``hpxrun.py -l 4 -t 1 bin/hierarchical_collectives -- --arity=2``.

A few rules apply to all hierarchical collectives:

* The arity is the number of children of each node in the tree. It must be at
  least 2 and defaults to 2. A small arity gives a deeper tree with fewer
  participants per sub-communicator, a large arity gives a flatter tree with
  fewer steps. The number of sites does not have to be a power of the arity.
* If the number of sites is smaller than the flat fallback threshold
  (:hpx:struct:`hpx::collectives::flat_fallback_threshold_arg`, 16 by
  default), the communicator collapses to a single flat communicator spanning
  all sites. Pass ``flat_fallback_threshold_arg(0)`` to disable this fallback.
  The communicator is still a single flat communicator if the arity is not
  smaller than the number of sites.
* Any site can be the root of the tree, but all sites have to pass the same
  ``root_site_arg``. Only the root site may call the root-side operations
  (``broadcast_to``, ``gather_here``, ``reduce_here``, and ``scatter_to``).
  The operations that take a ``root_site_arg`` although every site receives
  the result (``all_gather``, ``all_reduce``, the scans, and ``barrier``)
  accept only 0 (the default) or the root of the communicator, and report
  ``bad_parameter`` for any other site.
* The futures returned by the asynchronous hierarchical operations chain tree
  levels and internal phases without blocking the calling thread. Keeping
  multiple hierarchical operations in flight on the same communicator requires
  explicit generation numbers: because calls no longer block, back-to-back
  operations using the default generation can reach lower-level
  sub-communicators in either order.

Generation model
~~~~~~~~~~~~~~~~

Hierarchical collectives use two internal generations for each user generation.
For a user generation ``k``, the first internal phase uses ``2k - 1`` and the
second uses ``2k``. Single-pass hierarchical operations and the inter-group
exchange of :hpx:func:`hpx::collectives::all_to_all` advance the communicator by
two generations in one step so that shared hierarchical communicators stay
aligned with two-phase collectives.

When a hierarchical communicator instance is shared between collective
operations, callers must pass explicit, strictly consecutive positive
generation numbers. Two-phase hierarchical collectives, including
:hpx:func:`hpx::collectives::all_gather`,
:hpx:func:`hpx::collectives::all_reduce`,
:hpx:func:`hpx::collectives::all_to_all`,
:hpx:func:`hpx::collectives::inclusive_scan`,
:hpx:func:`hpx::collectives::exclusive_scan`, and
:hpx:class:`hpx::distributed::barrier`, reject the default generation because
their phase generations are derived from the explicit user generation.

Direct collectives engine
-------------------------

Setting ``hpx.lcos.collectives.engine=direct`` (the default is ``server``)
enables a peer-to-peer collective engine for flat ``communicator`` instances.
The direct engine supports all ten collectives: ``all_reduce``, ``reduce``,
``broadcast``, ``all_gather``, ``gather``, ``scatter``, ``all_to_all``,
``inclusive_scan``, ``exclusive_scan``, and ``barrier``.

The server path stays in use for communicators created with
``create_local_communicator``, single-site communicators
(``num_sites == 1``), and ``hierarchical_communicator`` sub-communicators.
The one-shot ``basename`` overloads bypass the direct collectives engine: they
use server communicators or, for ``all_to_all`` with a pairwise threshold, the
existing pairwise channel dispatch.

On direct engine communicators, the rooted operations ``broadcast_to``,
``reduce_here``, ``gather_here``, and ``scatter_to`` must be called from the
communicator's fixed ``root_site`` (default ``0``). ``reduce_there`` carries
no operator; it gathers the values to the root site, where ``reduce_here``
folds them.

Failure propagation
~~~~~~~~~~~~~~~~~~~

When an operator throws or an input size check fails on a direct-engine
communicator, the failing site sends error notifications to downstream peers
so waiting participants complete with an exception rather than hanging, and
the communicator remains usable for later generations (assuming the underlying
transport can deliver notifications). However, unlike
``communicator_server``, which caches one server-side outcome for every site,
peer-to-peer exchanges do not add an extra completion acknowledgement round.
Peers that have already finished their local work (such as non-root
``reduce_there`` senders, or sites in an already-completed round) may complete
before a late error occurs on another site.

Shared-memory acceleration
~~~~~~~~~~~~~~~~~~~~~~~~~~

Optional POSIX shared-memory acceleration is controlled by
``hpx.lcos.collectives.shared_memory=1`` and the CMake option
``HPX_COLLECTIVES_WITH_SHARED_MEMORY``, which defines the macro
``HPX_COLLECTIVES_HAVE_SHARED_MEMORY``.

* It applies on POSIX platforms when multiple distinct localities share a
  host.
* Localities automatically agree on the transport and fall back to the parcel
  mailbox engine when shared memory is disabled, unavailable, or when segment
  creation or attachment fails on any locality.
* At compile time, bitwise-safe scalar types satisfy
  ``std::is_trivially_copyable_v<T>``,
  ``hpx::traits::is_bitwise_serializable_v<T>``,
  ``std::is_default_constructible_v<T>``,
  ``std::is_copy_assignable_v<T>``, and
  ``std::is_move_assignable_v<T>``, and exclude pointers, member
  pointers, references, and ``bool``.
* ``all_reduce``, ``broadcast``, ``inclusive_scan``, and ``exclusive_scan``
  use shared memory for bitwise-safe scalars and for ``std::vector<E>`` whose
  element type ``E`` is a bitwise-safe scalar. ``all_reduce`` and the scans
  also require contiguous site ranges per node; otherwise they fall back to
  the parcel mailbox engine.
* ``reduce``, ``gather``, ``all_gather``, ``scatter``, and ``all_to_all`` use
  shared memory for a bitwise-safe scalar element type ``T``. Thus ``scatter``
  and ``all_to_all`` over ``std::vector<T>`` use shared memory when ``T`` is a
  bitwise-safe scalar, while vector-valued elements such as
  ``std::vector<std::vector<double>>``, and ``reduce``, ``gather``, or
  ``all_gather`` over ``std::vector<double>``, use the parcel mailbox engine.
* ``barrier`` always uses shared memory when shared memory is active on the
  communicator.
* All other serializable types use the parcel mailbox engine. A per-slot
  mailbox handles overflow for oversized payloads or occupied slots.
* The slot size is configurable with
  ``hpx.lcos.collectives.shared_memory_slot_size`` (default ``8192`` bytes)
  and the slot depth with ``hpx.lcos.collectives.shared_memory_slot_depth``
  (default ``16``).
