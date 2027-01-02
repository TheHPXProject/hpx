..
    Copyright (c) 2019 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_segmented_algorithms:

====================
segmented_algorithms
====================

Segmented algorithms extend the usual parallel :ref:`modules_algorithms` by
providing overloads that work with distributed containers, such as partitioned vectors.

``hpx::set_union`` and ``hpx::ranges::set_union`` accept sorted segmented
input ranges and a segmented destination with sufficient space for the result.
As with the ordinary set algorithms, the destination must not overlap either
input range.
Sequenced policies merge bounded blocks on the calling locality. Parallel
policies with stateless, trivially copyable comparators and projections split
the sorted inputs into key intervals, count their results on input-owning
localities, and read them again to send bounded output blocks directly to
destination owners. Equal keys stay in one interval. This two-pass method
avoids retaining the complete result in memory, but reads both inputs twice.
Ranges with at most 1 MiB of input values, an unsplittable key interval,
one-locality runs, and stateful callables use the coordinator merge path.
The byte limit is a heuristic to avoid the setup cost of the two-pass method
for small ranges.
The stateful-callable fallback preserves the existing API.
The inputs must remain unchanged between the count and write passes. The
returned destination iterator points past the written result.
The segmented overload supports ordinary sequenced, parallel, and task
policies; scheduler-backed policies retain their existing generic overload.
If an exception occurs after a block has been written, earlier writes remain
in the destination.

``hpx::set_symmetric_difference`` and
``hpx::ranges::set_symmetric_difference`` also support sorted segmented
inputs and a segmented destination. They use the same bounded block transfers
and serial comparison stage. Matching elements cancel in pairs, including
when duplicate groups cross partition boundaries.

See the :ref:`API reference <modules_segmented_algorithms_api>` of the module for
more details.
